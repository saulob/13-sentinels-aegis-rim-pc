// Issue 4: a supported game whose eboot.bin is not the registered file. Made-up executables that the real boot image
// builder accepts go through the identity, the installer, the readiness check and the diagnostics; the local game files and
// boot images, when there are any, are only read.
#include "install_fixture.h"

#include <cstdlib>
#include <memory>
#include <optional>
#include <set>

#include "build_diagnostics.h"
#include "capture_readback.h"
#include "executable_identity.h"
#include "exit_game.h"
#include "log_scrubber.h"
#include "lzcnt_compat.h"
#include "pkg_extract.h"
#include "skip_intro.h"
#include "tsr_launcher.h"
#include "tsr_resolution.h"

using namespace fixture;
using namespace tsr;

namespace {

constexpr PackageKind kAny = PackageKind::kAny, kBase = PackageKind::kBase, kUpdate = PackageKind::kUpdate;
constexpr InstallSource kFolder = InstallSource::kFolder, kPackage = InstallSource::kPackage;
using Status = InstallStatus;

constexpr char kUsa100[] = "CUSA19610-1.00", kUsa101[] = "CUSA19610-1.01", kUsa102[] = "CUSA19610-1.02";
constexpr char kEurope100[] = "CUSA19620-1.00", kEurope101[] = "CUSA19620-1.01";

// What the log of issue 4 shows of the player's files.
constexpr char kReportedEboot[] = "bcee9bea5f6a146efbdec240cfd6cf43ce8bdc63165b2d4aebc7feac9a4f8039";
constexpr uint64_t kReportedEbootSize = 15083161;
constexpr const char* kReportedModules[] = {"563d2245c3527c63c68aa20ab0fefd43d5be6b726701ce4e8bf73c31a15901ea",
                                            "5c0b66d684eb83190f9d0ef487d3196d1423c8fed320ac3ff1e1cecbecd6bdc6",
                                            "0a27321f79ce7d5c20464174c6f9d6f3a3c58909e9e8fc18c4f61839761e15d5"};
constexpr char kNotHere[] = "the executable reported in issue 4 is not on this system: whether it is compatible stays unproven";

bool Has(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }

bool Says(const InstallResult& result, std::string_view part) {
    const InstallMessage message = DescribeInstall(result);
    return Has(message.title + "\n" + message.text, part);
}

std::string Joined(const std::vector<std::string>& lines) {
    std::string text;
    for (const std::string& line : lines) {
        text += line + "\n";
    }
    return text;
}

bool HasLine(const std::vector<std::string>& lines, std::string_view line) {
    return std::find(lines.begin(), lines.end(), line) != lines.end();
}

bool IsDigest(std::string_view text) {
    return text.size() == 64 && text.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

std::span<const uint8_t> Bytes(std::string_view data) { return {reinterpret_cast<const uint8_t*>(data.data()), data.size()}; }

template <typename T> T ValueAt(const std::string& data, size_t at) {
    T value;
    std::memcpy(&value, data.data() + at, sizeof(T));
    return value;
}
template <typename T> void SetValue(std::string& data, size_t at, T value) { std::memcpy(data.data() + at, &value, sizeof(T)); }

// ------------------------------------------------------- made-up executables ---

constexpr uint32_t kLoad = 1, kDynamic = 2, kInterp = 3, kNote = 4, kTls = 7;
constexpr uint32_t kRelro = 0x61000010, kLinking = 0x61000000, kProcParam = 0x61000001, kModuleParam = 0x61000002;
constexpr uint32_t kComment = 0x6fffff00, kVersions = 0x6fffff01;
constexpr uint32_t kSdk = 0x07008001, kOlderSdk = 0x05050001, kUnregisteredSdk = 0x04508001;

struct Part {
    uint32_t type, flags;
    uint64_t address, memory;
    std::string bytes;
    uint64_t align = 0x4000;
    int inside = -1; // its bytes are the first `size` of that part
    uint64_t size = 0;
};

struct Spec {
    uint16_t type = 0xfe10;
    uint64_t entry = 0x10;
    std::vector<Part> parts;
    std::string signature = "signed by nobody";
    uint64_t physical = 0;
    size_t gap = 0;
    bool reversed = false, true_digest = true;
};

using Ranges = std::vector<std::pair<size_t, size_t>>; // begin, end

struct Packed {
    std::string file;
    Ranges loaded, unused; // the bytes of the segments the loader takes, and bytes no loader looks at
};

std::string Fixed(std::string text, size_t size) {
    text.resize(size);
    return text;
}

size_t Aligned(size_t at) { return (at + 15) & ~size_t(15); }

std::string RawSha256(std::string_view data) {
    const std::vector<uint8_t> digest = FromHex(Sha256(data));
    return std::string(digest.begin(), digest.end());
}

Packed Pack(const Spec& spec) {
    const size_t count = spec.parts.size();
    std::vector<size_t> offsets(count);
    size_t elf_size = 64 + count * 56;
    for (size_t i = 0; i < count; ++i) {
        if (spec.parts[i].inside < 0) {
            offsets[i] = Aligned(elf_size) + spec.gap;
            elf_size = offsets[i] + spec.parts[i].bytes.size();
        }
    }
    std::string elf("\x7F" "ELF\2\1\1", 7);
    elf.resize(16);
    AppendLe(elf, spec.type);
    AppendLe(elf, uint16_t(62));
    AppendLe(elf, uint32_t(1));
    AppendLe(elf, spec.entry);
    AppendLe(elf, uint64_t(64));
    AppendLe(elf, uint64_t(0));
    AppendLe(elf, uint32_t(0));
    for (const size_t field : {size_t(64), size_t(56), count, size_t(0), size_t(0), size_t(0)}) {
        AppendLe(elf, uint16_t(field));
    }
    for (size_t i = 0; i < count; ++i) {
        const Part& part = spec.parts[i];
        const bool inside = part.inside >= 0;
        const uint64_t offset = offsets[inside ? size_t(part.inside) : i], size = inside ? part.size : part.bytes.size();
        const uint64_t physical = spec.physical ? spec.physical + part.address : 0;
        AppendLe(elf, part.type);
        AppendLe(elf, part.flags);
        for (const uint64_t field : {offset, part.address, physical, size, part.memory, part.align}) {
            AppendLe(elf, field);
        }
    }

    std::string whole = elf;
    whole.resize(elf_size);
    std::vector<size_t> stored;
    for (size_t i = 0; i < count; ++i) {
        const Part& part = spec.parts[i];
        if (part.inside < 0) {
            whole.replace(offsets[i], part.bytes.size(), part.bytes);
            if (!part.bytes.empty() && part.type != kVersions) {
                stored.push_back(i);
            }
        }
    }
    if (spec.reversed) {
        std::reverse(stored.begin(), stored.end());
    }

    Packed packed;
    const size_t head = 32 + stored.size() * 2 * 32;
    std::string info = elf;
    info.resize(Aligned(info.size()) + 32);
    const size_t digest_at = head + info.size();
    info += spec.true_digest ? RawSha256(whole) : std::string(32, '\xEE');
    info += spec.signature;
    const size_t body_at = head + info.size();
    packed.unused.emplace_back(digest_at, body_at);

    std::string entries, body;
    const auto store = [&](size_t part, uint64_t flags, const std::string& bytes) {
        const size_t at = body_at + body.size();
        for (const uint64_t field : {uint64_t(part) << 20 | flags, uint64_t(at), uint64_t(bytes.size()), uint64_t(bytes.size())}) {
            AppendLe(entries, field);
        }
        body += bytes;
        return std::pair(at, at + bytes.size());
    };
    for (const size_t part : stored) {
        packed.unused.push_back(store(part, 0x10004, RawSha256(spec.parts[part].bytes)));
    }
    for (const size_t part : stored) {
        body.resize(Aligned(body_at + body.size()) - body_at + spec.gap);
        const std::pair<size_t, size_t> range = store(part, 0x804, spec.parts[part].bytes);
        (spec.parts[part].type == kComment ? packed.unused : packed.loaded).push_back(range);
    }

    std::string& file = packed.file;
    file.assign("\x4F\x15\x3D\x1D", 4);
    file.resize(12);
    AppendLe(file, uint16_t(body_at));
    AppendLe(file, uint16_t(0));
    AppendLe(file, uint64_t(body_at + body.size()));
    AppendLe(file, uint16_t(stored.size() * 2));
    file.resize(32);
    file += entries + info + body;
    const size_t tail = file.size();
    for (const Part& part : spec.parts) {
        file += part.type == kVersions ? part.bytes : std::string();
    }
    packed.unused.emplace_back(tail, file.size());
    return packed;
}

// `name` tells one made-up file's code and link fingerprint from another's.
Spec MakeSpec(const std::string& name, uint32_t sdk, bool module) {
    std::string parameters;
    AppendLe(parameters, uint64_t(0x58));
    parameters += module ? "PSMP" : "ORBI";
    AppendLe(parameters, uint32_t(1));
    AppendLe(parameters, sdk);

    std::string dynamic;
    for (const uint64_t value : {0x61000035ull, 8ull, 0x61000037ull, 8ull, 0x61000039ull, 16ull, 0x6100003Full, 24ull, 0x61000029ull, 40ull,
                                 0x6100002Dull, 0ull, 0x6100002Full, 40ull, 0x61000031ull, 24ull, 0ull, 0ull}) {
        AppendLe(dynamic, value);
    }
    std::string linking = RawSha256(name).substr(0, 8) + std::string(32, '\0');
    for (const uint64_t value : {0x8060ull, 8ull, 0x20ull}) {
        AppendLe(linking, value);
    }
    const std::string code = std::string("\x64\x48\x8B\x04\x25\0\0\0\0", 9) + "made-up code of " + name;

    Spec spec;
    spec.type = module ? 0xfe18 : 0xfe10;
    spec.entry = module ? 0 : 0x10;
    spec.parts = {{kLoad, 5, 0, 0x100, Fixed(code, 0x100)},
                  {kRelro, 4, 0x4000, 0x40, Fixed("made-up constants", 0x40)},
                  {kLoad, 6, 0x8000, 0x200, Fixed(Fixed(parameters, 0x58) + "made-up data", 0xA0)},
                  {module ? kModuleParam : kProcParam, 4, 0x8000, 0x58, "", 8, 2, 0x58},
                  {kDynamic, 4, 0, 0x90, dynamic, 8},
                  {kInterp, 4, 0, 0x10, Fixed("/made-up.elf", 0x10), 1}};
    if (!module) {
        spec.parts.push_back({kTls, 4, 0x4000, 0x40, "", 16});
    }
    spec.parts.push_back({kLinking, 4, 0, 0, linking, 16});
    spec.parts.push_back({kComment, 0, 0, 0, "made-up comment", 16});
    spec.parts.push_back({kVersions, 0, 0, 0, "made-up versions", 16});
    return spec;
}

size_t IndexOf(const Spec& spec, uint32_t type, size_t skip = 0) {
    for (size_t i = 0; i < spec.parts.size(); ++i) {
        if (spec.parts[i].type == type && !skip--) {
            return i;
        }
    }
    throw std::runtime_error("no such part");
}
Part& PartOf(Spec& spec, uint32_t type, size_t skip = 0) { return spec.parts[IndexOf(spec, type, skip)]; }
void Drop(Spec& spec, uint32_t type) { spec.parts.erase(spec.parts.begin() + std::ptrdiff_t(IndexOf(spec, type))); }

struct Change {
    const char* what;
    void (*apply)(Spec& spec);
};

constexpr char kSameSizeComment[] = "another build comment of the same size", kCodeByte[] = "one byte of code", kDataByte[] = "one byte of data";
constexpr char kConstantsByte[] = "one byte of constants", kSdkVersion[] = "the SDK version", kOtherPackaging[] = "its other packaging";
constexpr char kAnotherBuild[] = "another build's";

// What a packer can write differently around the same segments.
const Change kPackagingChanges[] = {
    {kSameSizeComment, [](Spec& s) { PartOf(s, kComment).bytes = "MADE-UP COMMENT"; }},
    {"a longer build comment", [](Spec& s) { PartOf(s, kComment).bytes = "a comment of another length, made later"; }},
    {"no build comment", [](Spec& s) { Drop(s, kComment); }},
    {"another library version list", [](Spec& s) { PartOf(s, kVersions).bytes = "other versions, and more of them"; }},
    {"no library version list", [](Spec& s) { Drop(s, kVersions); }},
    {"another signature", [](Spec& s) { s.signature = "signed by somebody else, with a longer signature"; }},
    {"a digest that is not the one of its contents", [](Spec& s) { s.true_digest = false; }},
    {"other offsets in the file", [](Spec& s) { s.gap = 0x120; }},
    {"segments stored in another order", [](Spec& s) { s.reversed = true; }},
    {"physical addresses", [](Spec& s) { s.physical = 0x400000; }},
};

enum class Loaded { kCode, kData, kInformation };
enum class Effect { kBootImage, kNone }; // whether the boot image shows the change

struct LoadedChange {
    Change change;
    Loaded what;
    Effect effect;
};

// What the loader maps, links or starts from.
const LoadedChange kLoadedChanges[] = {
    {{kCodeByte, [](Spec& s) { PartOf(s, kLoad).bytes[0x80] ^= 1; }}, Loaded::kCode, Effect::kBootImage},
    {{"the first byte of code", [](Spec& s) { PartOf(s, kLoad).bytes[0] ^= 0x10; }}, Loaded::kCode, Effect::kBootImage},
    {{"the last byte of code", [](Spec& s) { PartOf(s, kLoad).bytes.back() ^= 1; }}, Loaded::kCode, Effect::kBootImage},
    {{kConstantsByte, [](Spec& s) { PartOf(s, kRelro).bytes[0x20] ^= 1; }}, Loaded::kData, Effect::kBootImage},
    {{kDataByte, [](Spec& s) { PartOf(s, kLoad, 1).bytes[0x90] ^= 1; }}, Loaded::kData, Effect::kBootImage},
    {{kSdkVersion, [](Spec& s) { SetValue(PartOf(s, kLoad, 1).bytes, 16, kUnregisteredSdk); }}, Loaded::kInformation, Effect::kBootImage},
    {{"the memory of the data", [](Spec& s) { PartOf(s, kLoad, 1).memory = 0x210; }}, Loaded::kData, Effect::kBootImage},
    {{"the address of the constants", [](Spec& s) { PartOf(s, kRelro).address = 0x5000; }}, Loaded::kInformation, Effect::kBootImage},
    {{"the rights of the code", [](Spec& s) { PartOf(s, kLoad).flags = 7; }}, Loaded::kInformation, Effect::kBootImage},
    {{"the entry point", [](Spec& s) { s.entry = 0x20; }}, Loaded::kInformation, Effect::kBootImage},
    {{"the thread storage", [](Spec& s) { PartOf(s, kTls).memory = 0x50; }}, Loaded::kInformation, Effect::kBootImage},
    {{"no thread storage", [](Spec& s) { Drop(s, kTls); }}, Loaded::kInformation, Effect::kBootImage},
    {{"a relocation", [](Spec& s) { PartOf(s, kLinking).bytes[56] = 0x28; }}, Loaded::kInformation, Effect::kBootImage},
    {{"the size of the relocation table", [](Spec& s) { PartOf(s, kDynamic).bytes[0x78] = 0; }}, Loaded::kInformation, Effect::kBootImage},
    {{"the link fingerprint", [](Spec& s) { PartOf(s, kLinking).bytes[0] ^= 1; }}, Loaded::kInformation, Effect::kNone},
    {{"the interpreter", [](Spec& s) { PartOf(s, kInterp).bytes[1] ^= 1; }}, Loaded::kInformation, Effect::kNone},
    {{"the alignment of the code", [](Spec& s) { PartOf(s, kLoad).align = 0x1000; }}, Loaded::kInformation, Effect::kNone},
    {{"the ELF type", [](Spec& s) { s.type = 0xfe00; }}, Loaded::kInformation, Effect::kNone},
    {{"the order of the program headers", [](Spec& s) { std::swap(PartOf(s, kInterp), PartOf(s, kTls)); }}, Loaded::kInformation, Effect::kNone},
    {{"one more segment", [](Spec& s) { s.parts.push_back({kNote, 4, 0, 0, "a note", 4}); }}, Loaded::kInformation, Effect::kNone},
};

Spec Applied(Spec spec, const Change& change) {
    change.apply(spec);
    return spec;
}
std::string Changed(const Spec& spec, const Change& change) { return Pack(Applied(spec, change)).file; }

std::string Changed(const Spec& spec, std::string_view what) {
    for (const Change& change : kPackagingChanges) {
        if (what == change.what) {
            return Changed(spec, change);
        }
    }
    for (const LoadedChange& loaded : kLoadedChanges) {
        if (what == loaded.change.what) {
            return Changed(spec, loaded.change);
        }
    }
    throw std::runtime_error("no change " + std::string(what));
}

std::string Canonical(std::string_view file) { return CanonicalIdentityOf(Bytes(file), ReadSelf(Bytes(file))).sha256; }

// Everything the boot image builder can read of a file, taken from its headers here and not by the identity.
std::string LoadedContents(std::string_view file) {
    const SelfImage image = ReadSelf(Bytes(file));
    std::string contents;
    if (image.state != SelfState::kWhole) {
        return contents;
    }
    contents.append(reinterpret_cast<const char*>(image.elf.data()) + 16, 4);
    AppendLe(contents, image.entry);
    for (const ProgramHeader& p : image.headers) {
        if (p.type != kComment && p.type != kVersions) {
            for (const uint64_t field : {uint64_t(p.type), uint64_t(p.flags), p.vaddr, p.filesz, p.memsz, p.align}) {
                AppendLe(contents, field);
            }
            contents.append(reinterpret_cast<const char*>(image.elf.data()) + p.offset, static_cast<size_t>(p.filesz));
        }
    }
    return contents;
}

// Where the file keeps the entry of a segment's bytes, its ELF header and a program header of that type.
size_t EntryOf(const std::string& file, size_t header) {
    const size_t end = 32 + size_t(ValueAt<uint16_t>(file, 24)) * 32;
    for (size_t at = 32; at < end; at += 32) {
        const uint64_t flags = ValueAt<uint64_t>(file, at);
        if ((flags & 0x800) && (flags >> 20 & 4095) == header) {
            return at;
        }
    }
    throw std::runtime_error("the segment is not stored");
}
size_t ElfOf(const std::string& file) { return 32 + size_t(ValueAt<uint16_t>(file, 24)) * 32; }
size_t HeaderOf(const std::string& file, uint32_t type) {
    const size_t elf = ElfOf(file), count = ValueAt<uint16_t>(file, elf + 56);
    for (size_t i = 0; i < count; ++i) {
        if (ValueAt<uint32_t>(file, elf + 64 + i * 56) == type) {
            return i;
        }
    }
    throw std::runtime_error("no such program header");
}

// ------------------------------------------------------------ the nine builds ---

Spec EbootSpec(const GameBuild& build, size_t packaging = 0) {
    return MakeSpec(RealBuild(build).eboot_sha256, packaging ? kOlderSdk : kSdk, false);
}
std::string LabEboot(const GameBuild& build, size_t packaging = 0) { return Pack(EbootSpec(build, packaging)).file; }
std::string LabEboot(const GameBuild& build, std::string_view change) { return Changed(EbootSpec(build), change); }

Files LabModules(const GameBuild& build) {
    const std::span<const char* const> real = RealBuild(build).modules;
    Files files;
    for (size_t i = 0; i < real.size(); ++i) {
        files[std::string("sce_module/") + kBundledModules[i]] = Pack(MakeSpec(real[i], kSdk, true)).file;
    }
    return files;
}

// The supported builds with the identities of the made-up files; builds that share a real file share the made-up one.
class Lab {
public:
    Lab() {
        for (const GameBuild& real : SupportedBuilds()) {
            GameBuild build = real;
            std::vector<std::string> alternates, modules;
            for (size_t i = 0; i < real.alternate_eboots.size(); ++i) {
                alternates.push_back(LabEboot(real, i + 1));
            }
            for (const char* module : kBundledModules) {
                modules.push_back(LabModules(real).at(std::string("sce_module/") + module));
            }
            const std::string eboot = LabEboot(real);
            build.eboot_sha256 = Keep(Sha256(eboot));
            build.eboot_canonical_sha256 = Keep(Canonical(eboot));
            build.alternate_eboots = Hashes(alternates, [](const std::string& file) { return Sha256(file); });
            build.alternate_canonical_sha256 = Hashes(alternates, [](const std::string& file) { return Canonical(file); });
            build.modules = Hashes(modules, [](const std::string& file) { return Sha256(file); });
            build.module_canonical_sha256 = Hashes(modules, [](const std::string& file) { return Canonical(file); });
            builds_.push_back(build);
        }
    }
    Lab(const Lab&) = delete;
    Lab& operator=(const Lab&) = delete;
    std::span<const GameBuild> builds() const { return builds_; }

private:
    const char* Keep(std::string text) { return texts_.emplace_back(std::move(text)).c_str(); }
    std::span<const char* const> Hashes(const std::vector<std::string>& files, std::string (*hash)(const std::string&)) {
        std::vector<const char*>& list = lists_.emplace_back();
        for (const std::string& file : files) {
            list.push_back(Keep(hash(file)));
        }
        return list;
    }

    std::deque<std::string> texts_;
    std::deque<std::vector<const char*>> lists_;
    std::vector<GameBuild> builds_;
};

std::span<const GameBuild> Labs() {
    static const Lab lab;
    return lab.builds();
}

const GameBuild& Find(std::span<const GameBuild> builds, std::string_view key) {
    for (const GameBuild& build : builds) {
        if (BuildKey(build) == key) {
            return build;
        }
    }
    throw std::runtime_error("no build " + std::string(key));
}
const GameBuild& LabBuild(std::string_view key) { return Find(Labs(), key); }

FileIdentity Identify(std::string_view file, const GameBuild& named, std::span<const GameBuild> builds = Labs()) {
    return IdentifyExecutable(Bytes(file), &named, named.title_id, builds);
}

bool Is(const FileIdentity& found, FileKind kind, const std::string& what) {
    if (found.kind != kind) {
        std::printf("%s: %s instead of %s (%s)\n", what.c_str(), FileKindName(found.kind), FileKindName(kind), found.problem.c_str());
    }
    return found.kind == kind;
}

bool Accepted(FileKind kind) { return kind == FileKind::kOfficial || kind == FileKind::kKnownVariant || kind == FileKind::kEquivalent; }

struct Damage {
    std::string what, file;
    FileKind kind;
    const char* problem;
};

std::vector<Damage> Damages(const GameBuild& build) {
    const std::string whole = LabEboot(build);
    const size_t elf = ElfOf(whole), first = EntryOf(whole, 0);
    const auto edited = [&](const auto& edit) {
        std::string file = whole;
        edit(file);
        return file;
    };
    const auto flags = [&](uint32_t type, size_t skip, uint64_t set, uint64_t clear) {
        const size_t at = EntryOf(whole, IndexOf(EbootSpec(build), type, skip));
        return edited([&](std::string& file) { SetValue(file, at, (ValueAt<uint64_t>(file, at) | set) & ~clear); });
    };
    const auto packed = [&](const auto& edit) {
        Spec spec = EbootSpec(build);
        edit(spec);
        return Pack(spec).file;
    };
    using K = FileKind;
    return {
        {"half of it", whole.substr(0, whole.size() / 2), K::kIncomplete, "out of bounds"},
        {"its first 40 bytes", whole.substr(0, 40), K::kIncomplete, "out of bounds"},
        {"nothing", "", K::kIncomplete, "the file is empty"},
        {"its data left out", flags(kLoad, 1, 0, 0x800), K::kIncomplete, "required segment 2 is unavailable"},
        {"its dynamic section left out", flags(kDynamic, 0, 0, 0x800), K::kIncomplete, "required segment 4 is unavailable"},
        {"a segment twice", edited([&](std::string& f) { f.replace(32, 32, f.substr(first, 32)); }), K::kCorrupted, "segment 0 is there twice"},
        {"a segment without program header", edited([&](std::string& f) { SetValue<uint64_t>(f, first, uint64_t(200) << 20 | 0x804); }),
         K::kCorrupted, "invalid segment index"},
        {"a segment of another size", edited([&](std::string& f) { SetValue<uint64_t>(f, first + 16, 0xFF); }), K::kCorrupted,
         "unsupported blocked segment layout"},
        {"no program headers", edited([&](std::string& f) { SetValue<uint16_t>(f, elf + 56, 0); }), K::kCorrupted, "unsupported program headers"},
        {"a segment past 512 MiB", edited([&](std::string& f) { SetValue<uint64_t>(f, elf + 64 + 8, uint64_t(1) << 40); }), K::kCorrupted,
         "image exceeds 512 MiB limit"},
        {"an encrypted segment", flags(kLoad, 0, 2, 0), K::kUnsupportedFormat, "encrypted/compressed SELF segment is unsupported"},
        {"a compressed segment", flags(kLoad, 0, 8, 0), K::kUnsupportedFormat, "encrypted/compressed SELF segment is unsupported"},
        {"the bare ELF", whole.substr(elf), K::kUnsupportedFormat, "expected PS4 SELF"},
        {"another processor", edited([&](std::string& f) { SetValue<uint16_t>(f, elf + 18, 183); }), K::kUnsupportedFormat,
         "expected little-endian x86-64 ELF"},
        {"no executable", "not an executable", K::kUnsupportedFormat, "expected PS4 SELF"},
        {"its linking data left out", flags(kLinking, 0, 0, 0x800), K::kUnknown, "segment 7 is not in the file"},
        {"bytes after its end", whole + "more", K::kUnknown, "the header declares "},
        {"its last byte cut off", whole.substr(0, whole.size() - 1), K::kUnknown, "the header declares "},
        {"segments that overlap", packed([](Spec& s) { PartOf(s, kRelro).address = 0x80; }), K::kUnknown, "segments 0 and 1 overlap"},
        {"a segment larger than its memory", packed([](Spec& s) { PartOf(s, kLoad, 1).memory = 0x10; }), K::kUnknown,
         "segment 2 does not fit in the image"},
        {"no dynamic section", packed([](Spec& s) { Drop(s, kDynamic); }), K::kUnknown, "it has no dynamic linking data"},
    };
}

// What the loader takes of a made-up file, told from the plan it is packed from: no code of the port has a part in it.
std::string PlannedContents(const Spec& spec) {
    std::string contents;
    AppendLe(contents, spec.type);
    AppendLe(contents, spec.entry);
    for (const Part& part : spec.parts) {
        if (part.type != kComment && part.type != kVersions) {
            const std::string bytes = part.inside < 0 ? part.bytes : spec.parts[size_t(part.inside)].bytes.substr(0, part.size);
            for (const uint64_t field : {uint64_t(part.type), uint64_t(part.flags), part.address, part.memory, part.align, uint64_t(bytes.size())}) {
                AppendLe(contents, field);
            }
            contents += bytes;
        }
    }
    return contents;
}

struct Sample {
    std::string what, eboot;
    FileKind kind;
    std::string planned = {}; // PlannedContents, empty for a damaged file
};

const GameBuild& AnotherBuild(const GameBuild& build) { return LabBuild(BuildKey(build) == kUsa102 ? kUsa100 : kUsa102); }

// Files of every kind as the eboot.bin of a build; the empty one is a missing file to a folder and tested apart.
std::vector<Sample> Samples(const GameBuild& build) {
    std::vector<Sample> samples;
    const auto add = [&](std::string what, const Spec& spec, FileKind kind) {
        samples.push_back({std::move(what), Pack(spec).file, kind, PlannedContents(spec)});
    };
    const Spec own = EbootSpec(build), other = EbootSpec(AnotherBuild(build));
    add("its own", own, FileKind::kOfficial);
    for (size_t i = 0; i < build.alternate_eboots.size(); ++i) {
        add(kOtherPackaging, EbootSpec(build, i + 1), FileKind::kKnownVariant);
    }
    for (const Change& change : kPackagingChanges) {
        add(change.what, Applied(own, change), FileKind::kEquivalent);
    }
    for (const LoadedChange& loaded : kLoadedChanges) {
        add(loaded.change.what, Applied(own, loaded.change), FileKind::kUnknown);
    }
    add(kAnotherBuild, other, FileKind::kOtherBuild);
    add("another build's, repackaged", Applied(other, kPackagingChanges[0]), FileKind::kOtherBuild);
    for (const Damage& damage : Damages(build)) {
        if (!damage.file.empty()) {
            samples.push_back({damage.what, damage.file, damage.kind});
        }
    }
    return samples;
}

std::vector<Sample> OnePerKind(const GameBuild& build) {
    std::vector<Sample> chosen;
    std::set<FileKind> kinds;
    for (const Sample& sample : Samples(build)) {
        if (kinds.insert(sample.kind).second) {
            chosen.push_back(sample);
        }
    }
    return chosen;
}

std::string LineStarting(const std::vector<std::string>& lines, std::string_view start) {
    const auto line = std::find_if(lines.begin(), lines.end(), [&](const std::string& text) { return text.starts_with(start); });
    return line == lines.end() ? "(no such line)" : *line;
}

constexpr char kRecognizedAs[] = "  recognized as: ", kCompatibility[] = "  compatibility ";

const std::map<FileKind, std::string> kReasons = {{FileKind::kOfficial, "proven: the supported file itself"},
                                                  {FileKind::kKnownVariant, "proven: a known packaging of the supported executable"},
                                                  {FileKind::kEquivalent, "proven: everything the loader uses is the supported executable's"},
                                                  {FileKind::kOtherBuild, "refused: the executable of another build than param.sfo names"},
                                                  {FileKind::kUnknown, "unknown: "},
                                                  {FileKind::kIncomplete, "none: the file is empty, cut off or lacks a segment"},
                                                  {FileKind::kCorrupted, "none: the file is damaged"},
                                                  {FileKind::kUnsupportedFormat, "unknown: only a decrypted PS4 executable can be read"}};

bool ReportAgrees(const std::vector<std::string>& lines, FileKind kind) {
    return LineStarting(lines, kRecognizedAs) == std::string(kRecognizedAs) + FileKindName(kind) &&
           LineStarting(lines, kCompatibility).starts_with(kCompatibility + kReasons.at(kind));
}

std::string WhyIdentified(const FileIdentity& found) {
    if (found.build) {
        return std::string(found.exact ? "its SHA-256" : "its canonical identity") + " is registered for " + found.build->label +
               (found.packaging ? ", packaging " + std::to_string(found.packaging) : "");
    }
    return found.problem.empty() ? "no build has its SHA-256 or its canonical identity" : found.problem;
}

void PrintDivergence(const char* scenario, const GameBuild& named, const Sample& sample, const FileIdentity& found,
                     const std::vector<std::string>& report = {}) {
    std::printf("divergence in \"%s\": the sample \"%s\" as the eboot.bin of %s\n", scenario, sample.what.c_str(), named.label);
    std::printf("  classification: expected %s, received %s\n", FileKindName(sample.kind), FileKindName(found.kind));
    std::printf("  accepted: expected %s, received %s\n", Accepted(sample.kind) ? "yes" : "no", found.accepted() ? "yes" : "no");
    if (!report.empty()) {
        std::printf("  report line: expected \"%s%s\", received \"%s\"\n", kRecognizedAs, FileKindName(sample.kind),
                    LineStarting(report, kRecognizedAs).c_str());
        std::printf("  report line: expected \"%s%s\", received \"%s\"\n", kCompatibility, kReasons.at(sample.kind).c_str(),
                    LineStarting(report, kCompatibility).c_str());
    }
    std::printf("  why: %s\n", WhyIdentified(found).c_str());
}

// ------------------------------------------------------------- games and ports ---

Files WithEboot(Files game, const std::string& eboot) {
    game["eboot.bin"] = eboot;
    return game;
}
Files LabGame(const GameBuild& build) {
    return WithEboot(Overlay(CompleteGame(Build(BuildKey(build))), LabModules(build)), LabEboot(build));
}
Files LabUpdate(const GameBuild& build) {
    const Files files = WithEboot(UpdateAlone(Build(BuildKey(build))), LabEboot(build));
    return build.update_modules ? Overlay(files, LabModules(build)) : files;
}

fs::path Put(const Port& port, InstallSource from, const std::string& name, const Files& files) {
    if (from == kFolder) {
        return port.Source(name, files);
    }
    const fs::path package = port.temp() / "player" / (name + ".pkg");
    Write(package, FakePackage(files));
    return package;
}

InstallHooks Replacing() {
    InstallHooks hooks;
    hooks.replace_active = true;
    return hooks;
}

// With the real boot image builder.
InstallResult LabInstall(const Port& port, InstallSource from, const fs::path& path, PackageKind kind = kAny, InstallHooks hooks = {}) {
    hooks.expected = kind;
    return InstallGame(from, path, port.roots(), hooks, Labs());
}

GameCheck LabCheck(const Port& port, const GameBuild& build) { return CheckGameFiles(port.Paths(build), Labs()); }
bool LabReady(const Port& port, const GameBuild& build) {
    const GameCheck check = LabCheck(port, build);
    return check.state == GameFileState::kValid && check.build == &build;
}
bool LabHolds(const Port& port, const GameBuild& build, const Files& files) {
    Files installed = ReadTree(port.Paths(build).app0);
    return LabReady(port, build) && installed.erase(kPreparedMarker) == 1 && installed == files;
}

void Prepare(const Port& port, const GameBuild& build, const Files& files) {
    const fs::path source = port.Source("installed " + BuildKey(build), files);
    CHECK(Expect(LabInstall(port, kFolder, source, kAny, Replacing()), Status::kInstalled));
    CHECK(LabHolds(port, build, files));
    Remove(source);
}
void Prepare(const Port& port, const GameBuild& build) { Prepare(port, build, LabGame(build)); }

// Refused, cancelled or failed: the player's files, the installed games and the settings are as they were.
InstallResult Refused(const Port& port, InstallSource from, const fs::path& path, PackageKind kind, Status status,
                      const InstallHooks& hooks = Replacing()) {
    const Snapshot originals = Take(port.temp() / "player");
    const Files games = port.GameFiles();
    const InstallResult result = LabInstall(port, from, path, kind, hooks);
    CHECK(Expect(result, status));
    CHECK(Take(port.temp() / "player") == originals);
    CHECK(port.GameFiles() == games);
    CHECK(port.UserFilesIntact());
    CHECK(port.Clean());
    return result;
}

Status ExpectedStatus(FileKind kind, InstallSource from) {
    switch (kind) {
    case FileKind::kOfficial:
    case FileKind::kKnownVariant:
    case FileKind::kEquivalent: return Status::kInstalled;
    case FileKind::kOtherBuild: return Status::kMixedFiles;
    case FileKind::kIncomplete:
    case FileKind::kCorrupted: return Status::kReadFailed;
    default: return from == kFolder ? Status::kUnknownExecutable : Status::kUnsupportedBuild;
    }
}

struct BootImage {
    std::string error, boot, report;
};
BootImage ImageOf(const Files& files) {
    const TempFolder temp;
    WriteTree(temp.path() / "game", files);
    BootImage image;
    image.error = BuildBootImage(temp.path() / "game", temp.path() / "image");
    image.boot = Read(temp.path() / "image" / "boot.bin");
    image.report = Read(temp.path() / "image" / "image.json");
    return image;
}
BootImage ImageOf(const GameBuild& build, const std::string& eboot) {
    return ImageOf(Overlay(LabModules(build), {{"eboot.bin", eboot}, {"sce_sys/param.sfo", GameSfo(build)}}));
}

// ------------------------------------------------------------- local game files ---

std::string ReadWhole(const fs::path& file) {
    std::error_code ec;
    const uint64_t size = fs::is_regular_file(file, ec) ? fs::file_size(file, ec) : 0;
    std::string data(ec ? 0 : static_cast<size_t>(size), '\0');
    std::ifstream(file, std::ios::binary).read(data.data(), static_cast<std::streamsize>(data.size()));
    return data;
}

fs::path SourceFolder() { return PathFromUtf8(TSR_SOURCE_DIR); }

// The extracted game of a supported build below game\, empty when there is none.
fs::path RealGame(const GameBuild& real) {
    const fs::path game = SourceFolder() / "game";
    for (const fs::path& folder : {game / "prepared" / real.folder, game / "work" / (std::string("view-") + real.version)}) {
        const GameCheck named = CheckSfoIdentity(ReadWhole(folder / "sce_sys" / "param.sfo"));
        if (named.state == GameFileState::kValid && named.build == &real && Exists(folder / "eboot.bin")) {
            return folder;
        }
    }
    return {};
}

// scripts\ps4_module.py computed the registered identities; this program has to find the same ones in the same files.
bool RealFilesMatch(const GameBuild& real) {
    const fs::path game = RealGame(real);
    if (game.empty()) {
        return false;
    }
    const FileIdentity eboot = IdentifyExecutable(game / "eboot.bin", real, SupportedBuilds());
    CHECK(Is(eboot, FileKind::kOfficial, real.label) && eboot.exact);
    CHECK(Canonical(ReadWhole(game / "eboot.bin")) == real.eboot_canonical_sha256);
    for (size_t i = 0; i < std::size(kBundledModules); ++i) {
        const fs::path module = game / "sce_module" / kBundledModules[i];
        CHECK(Is(IdentifyModule(module, i, real, SupportedBuilds()), FileKind::kOfficial, std::string(real.label) + " " + kBundledModules[i]));
        CHECK(Canonical(ReadWhole(module)) == real.module_canonical_sha256[i]);
    }
    return true;
}

std::string WithOtherComment(std::string file) {
    const size_t at = ValueAt<uint64_t>(file, EntryOf(file, HeaderOf(file, kComment)) + 8);
    file[at] = static_cast<char>(file[at] ^ 1);
    return file;
}

// The local CUSA19620 1.00 and the same game with other build comments in its eboot.bin and libc.prx.
struct RealPair {
    Files own, repackaged;
    BootImage own_image, repackaged_image;
};
const RealPair* RealRepackaged() {
    static const std::unique_ptr<const RealPair> pair = []() -> std::unique_ptr<const RealPair> {
        const fs::path game = RealGame(Find(SupportedBuilds(), kEurope100));
        if (game.empty()) {
            return nullptr;
        }
        auto found = std::make_unique<RealPair>();
        for (const std::string name : {"eboot.bin", "sce_sys/param.sfo", "sce_module/libc.prx", "sce_module/libSceFios2.prx",
                                       "sce_module/libSceNpToolkit2.prx"}) {
            found->own[name] = ReadWhole(game / name);
        }
        found->repackaged = found->own;
        for (const std::string name : {"eboot.bin", "sce_module/libc.prx"}) {
            found->repackaged[name] = WithOtherComment(found->own[name]);
        }
        found->own_image = ImageOf(found->own);
        found->repackaged_image = ImageOf(found->repackaged);
        return found;
    }();
    return pair.get();
}

void SkipReal(const GameBuild& real) { Skip(std::string("no local ") + real.label + " files (game\\prepared, game\\work)"); }

// ------------------------------------------------------------------- identity ---

void NineBuilds() {
    CHECK(SupportedBuilds().size() == 9);
    std::map<std::string, std::string> canonicals, files;
    const auto paired = [&](std::string_view sha256, std::string_view canonical) {
        CHECK(IsDigest(sha256) && IsDigest(canonical) && sha256 != canonical);
        CHECK(canonicals.emplace(sha256, canonical).first->second == canonical);
        CHECK(files.emplace(canonical, sha256).first->second == sha256);
    };
    for (const GameBuild& real : SupportedBuilds()) {
        paired(real.eboot_sha256, real.eboot_canonical_sha256);
        CHECK(real.alternate_canonical_sha256.size() == real.alternate_eboots.size());
        for (size_t i = 0; i < real.alternate_eboots.size(); ++i) {
            paired(real.alternate_eboots[i], real.alternate_canonical_sha256[i]);
        }
        CHECK(real.modules.size() == std::size(kBundledModules) && real.module_canonical_sha256.size() == real.modules.size());
        for (size_t i = 0; i < real.modules.size(); ++i) {
            paired(real.modules[i], real.module_canonical_sha256[i]);
        }
        CHECK(IsBuildExecutable(real, real.eboot_sha256) && IsBuildCanonical(real, real.eboot_canonical_sha256));
        CHECK(!IsBuildExecutable(real, real.eboot_canonical_sha256) && !IsBuildCanonical(real, real.eboot_sha256));
        CHECK(!IsBuildCanonical(real, ""));
    }
    for (const GameBuild& build : Labs()) {
        CHECK(Is(Identify(LabEboot(build), build), FileKind::kOfficial, build.label));
        for (size_t i = 0; i < std::size(kBundledModules); ++i) {
            const std::string module = LabModules(build).at(std::string("sce_module/") + kBundledModules[i]);
            CHECK(Is(IdentifyModule(Bytes(module), i, &build, build.title_id, Labs()), FileKind::kOfficial, build.label));
        }
    }
    for (const char* key : {kUsa102, "CUSA10602-1.00", "CUSA10602-1.03", "CUSA10602-1.04", "CUSA18093-1.00"}) {
        const GameBuild& real = Find(SupportedBuilds(), key); // the others have scenarios of their own
        if (!RealFilesMatch(real)) {
            SkipReal(real);
        }
    }
}

void KnownExecutable(const char* key) {
    const GameBuild& build = LabBuild(key);
    const FileIdentity found = Identify(LabEboot(build), build);
    CHECK(Is(found, FileKind::kOfficial, build.label) && found.accepted());
    CHECK(found.exact && found.packaging == 0 && found.build == &build && found.problem.empty());
    CHECK(found.canonical_sha256 == build.eboot_canonical_sha256);
    const GameCheck check = CheckExecutable(found, build, Labs());
    CHECK(check.state == GameFileState::kValid && check.build == &build && !check.foreign);
    CHECK(check.detail.empty() && check.eboot_sha256 == build.eboot_sha256);
    if (!RealFilesMatch(RealBuild(build))) {
        SkipReal(RealBuild(build));
    }
}

void EuropeanBase() { KnownExecutable(kEurope100); }
void EuropeanUpdate() { KnownExecutable(kEurope101); }
void AmericanBase() { KnownExecutable(kUsa100); }
void AmericanUpdate() { KnownExecutable(kUsa101); }

void EuropeanAlternate() {
    const GameBuild &europe = LabBuild(kEurope101), &usa = LabBuild(kUsa101);
    const std::string file = LabEboot(europe, 1);
    const FileIdentity found = Identify(file, europe);
    CHECK(Is(found, FileKind::kKnownVariant, "the alternate") && found.exact && found.packaging == 1 && found.build == &europe);
    CHECK(found.canonical_sha256 == europe.alternate_canonical_sha256[0]);
    CHECK(found.canonical_sha256 != europe.eboot_canonical_sha256);
    CHECK(CheckExecutable(found, europe, Labs()).state == GameFileState::kValid);
    CHECK(Is(Identify(file, usa), FileKind::kOtherBuild, "the alternate as the American update"));

    const std::string repackaged = Changed(EbootSpec(europe, 1), kSameSizeComment);
    const FileIdentity equivalent = Identify(repackaged, europe);
    CHECK(Is(equivalent, FileKind::kEquivalent, "the alternate, repackaged") && !equivalent.exact && equivalent.packaging == 1);
    CHECK(Is(Identify(repackaged, usa), FileKind::kOtherBuild, "the same as the American update"));

    const GameBuild& real = RealBuild(europe);
    CHECK(real.alternate_eboots.size() == 1 && std::string_view(real.alternate_eboots[0]).starts_with("123730cd"));
    CHECK(real.alternate_canonical_sha256[0] != std::string_view(real.eboot_canonical_sha256));
}

void SharedIdentity() {
    const GameBuild &usa = LabBuild(kUsa101), &europe = LabBuild(kEurope101);
    CHECK(std::string_view(RealBuild(usa).eboot_sha256) == RealBuild(europe).eboot_sha256);
    const std::string file = LabEboot(usa);
    CHECK(file == LabEboot(europe));
    for (const GameBuild* build : {&usa, &europe}) {
        const FileIdentity found = Identify(file, *build);
        CHECK(Is(found, FileKind::kOfficial, build->label) && found.build == build);
        const FileIdentity repackaged = Identify(LabEboot(*build, kSameSizeComment), *build);
        CHECK(Is(repackaged, FileKind::kEquivalent, build->label) && repackaged.build == build);
    }
    // Next to another build's param.sfo the title decides whose file it is called.
    CHECK(Identify(file, LabBuild(kEurope100)).build == &europe);
    CHECK(Identify(file, LabBuild(kUsa100)).build == &usa);
    const FileIdentity unnamed = IdentifyExecutable(Bytes(file), nullptr, "CUSA19620", Labs());
    CHECK(Is(unnamed, FileKind::kOtherBuild, "no supported param.sfo") && unnamed.build == &europe && !unnamed.accepted());
    for (size_t i = 0; i < std::size(kBundledModules); ++i) {
        CHECK(std::string_view(usa.modules[i]) == europe.modules[i]);
    }
}

void WrongRegion() {
    size_t refused = 0, shared = 0;
    for (const GameBuild& named : Labs()) {
        for (const GameBuild& other : Labs()) {
            const bool same = std::string_view(named.eboot_sha256) == other.eboot_sha256;
            const std::string what = std::string(other.label) + " as " + named.label;
            for (const bool repackaged : {false, true}) {
                const FileIdentity found = Identify(repackaged ? LabEboot(other, kSameSizeComment) : LabEboot(other), named);
                CHECK(found.exact != repackaged);
                if (same) {
                    ++shared;
                    CHECK(Is(found, repackaged ? FileKind::kEquivalent : FileKind::kOfficial, what));
                    continue;
                }
                ++refused;
                CHECK(Is(found, FileKind::kOtherBuild, what) && !found.accepted());
                CHECK(found.build && std::string_view(found.build->eboot_sha256) == other.eboot_sha256);
                const GameCheck check = CheckExecutable(found, named, Labs());
                CHECK(check.state == GameFileState::kDifferentVersion && check.foreign == found.build && check.file == "eboot.bin");
                CHECK(Has(check.detail, found.sha256) && Has(check.detail, named.label) && Has(check.detail, found.build->label));
            }
        }
    }
    CHECK(shared == 2 * 11 && refused == 2 * 70);
}

void UnknownExecutable() {
    const GameBuild& build = LabBuild(kEurope100);
    const std::string file = LabEboot(build, kCodeByte);
    const FileIdentity found = Identify(file, build);
    CHECK(Is(found, FileKind::kUnknown, "a changed executable") && !found.build && !found.exact && !found.accepted());
    CHECK(found.sha256 == Sha256(file) && found.size == file.size() && IsDigest(found.canonical_sha256));
    const GameCheck check = CheckExecutable(found, build, Labs());
    CHECK(check.state == GameFileState::kDifferentVersion && !check.foreign && check.file == "eboot.bin");
    CHECK(Has(check.detail, "eboot.bin is not the supported build: SHA-256 " + found.sha256));
    CHECK(Has(check.detail, build.eboot_sha256));
    for (const InstallSource from : {kFolder, kPackage}) {
        const Port port;
        const fs::path path = Put(port, from, "game", WithEboot(LabGame(build), file));
        const InstallResult result = Refused(port, from, path, kBase, ExpectedStatus(FileKind::kUnknown, from));
        CHECK(result.file == "eboot.bin" && !result.diagnostics.empty());
        CHECK(!port.Installed(build));
        CHECK(Says(result, "Executable not recognized"));
        CHECK(Says(result, from == kFolder ? "The folder is a supported version" : "The package is a supported version"));
        CHECK(Says(result, "nothing was installed") && Says(result, "share the latest log"));
    }
}

void ReportedHash() {
    for (const GameBuild& real : SupportedBuilds()) {
        CHECK(!IsBuildExecutable(real, kReportedEboot) && !IsBuildCanonical(real, kReportedEboot));
    }
    FileIdentity reported;
    reported.kind = FileKind::kUnknown;
    reported.size = kReportedEbootSize;
    reported.sha256 = kReportedEboot;
    const GameBuild& europe = Find(SupportedBuilds(), kEurope100);
    const GameCheck check = CheckExecutable(reported, europe);
    CHECK(check.state == GameFileState::kDifferentVersion && !check.foreign);
    CHECK(Has(check.detail, kReportedEboot) && Has(check.detail, europe.eboot_sha256));

    const fs::path game = RealGame(europe);
    if (game.empty() || Sha256Hex(game / "eboot.bin") != kReportedEboot) {
        Skip(kNotHere);
        return;
    }
    const FileIdentity found = IdentifyExecutable(game / "eboot.bin", europe, SupportedBuilds());
    std::printf("note: the reported executable is here: %s, canonical identity %s\n", FileKindName(found.kind),
                found.canonical_sha256.c_str());
    CHECK(found.accepted() == IsBuildCanonical(europe, found.canonical_sha256));
}

void ReportedSize() {
    const GameBuild& build = LabBuild(kEurope100);
    const std::string own = LabEboot(build);
    for (const char* change : {kCodeByte, kDataByte, kSdkVersion, "the entry point"}) {
        const std::string file = LabEboot(build, change);
        CHECK(file.size() == own.size() && Is(Identify(file, build), FileKind::kUnknown, change));
    }
    CHECK(LabEboot(build, kSameSizeComment).size() == own.size());
    CHECK(LabEboot(build, "a longer build comment").size() != own.size());
    CHECK(Is(Identify(LabEboot(build, "a longer build comment"), build), FileKind::kEquivalent, "a longer build comment"));

    const GameBuild& europe = RealBuild(build);
    const fs::path game = RealGame(europe);
    if (game.empty()) {
        SkipReal(europe);
        return;
    }
    std::error_code ec;
    CHECK(fs::file_size(game / "eboot.bin", ec) == kReportedEbootSize);
    CHECK(Sha256Hex(game / "eboot.bin") == europe.eboot_sha256 && europe.eboot_sha256 != std::string_view(kReportedEboot));
}

void ReportedModules() {
    const GameBuild& europe = Find(SupportedBuilds(), kEurope100);
    CHECK(BuildsWithModule(0, kReportedModules[0]).empty());
    for (const size_t module : {size_t(1), size_t(2)}) {
        CHECK(Has(BuildsWithModule(module, kReportedModules[module]), europe.label));
        CHECK(std::string_view(europe.modules[module]) == kReportedModules[module]);
    }

    // The same situation with made-up files: known modules prove nothing about the executable next to them.
    const GameBuild& build = LabBuild(kEurope100);
    const Files libc{{"sce_module/libc.prx", Changed(MakeSpec(RealBuild(build).modules[0], kSdk, true), kCodeByte)}};
    const TempFolder temp;
    WriteTree(temp.path(), Overlay(LabGame(build), libc));
    const GameCheck own = CheckGameTree(temp.path(), Labs());
    CHECK(own.state == GameFileState::kValid);
    CHECK(Has(own.detail, "sce_module/libc.prx is not the known one of CUSA19620 1.00 Europe: SHA-256 " + Sha256(libc.begin()->second)));
    for (const Files& modules : {Files{}, libc}) {
        WriteTree(temp.path(), Overlay(WithEboot(LabGame(build), LabEboot(build, kCodeByte)), modules));
        const GameCheck unknown = CheckGameTree(temp.path(), Labs());
        CHECK(unknown.state == GameFileState::kDifferentVersion && unknown.file == "eboot.bin");
    }
}

// --------------------------------------------------------- canonical identity ---

void IdenticalFile() {
    const GameBuild& build = LabBuild(kEurope100);
    const std::string file = LabEboot(build), copy = LabEboot(build);
    CHECK(file == copy && Canonical(file) == Canonical(copy));
    const TempFolder temp;
    Write(temp.path() / "eboot.bin", file);
    const FileIdentity here = Identify(file, build), there = IdentifyExecutable(temp.path() / "eboot.bin", build, Labs());
    CHECK(Is(there, FileKind::kOfficial, "the file on disk") && there.build == here.build && there.size == file.size());
    CHECK(there.sha256 == here.sha256 && there.canonical_sha256 == here.canonical_sha256);
    const SelfImage image = ReadSelf(Bytes(file));
    CHECK(image.state == SelfState::kWhole && image.problem.empty() && image.headers.size() == EbootSpec(build).parts.size());
    CHECK(CanonicalIdentityOf(Bytes(file), image).problem.empty());
}

void ProvenEquivalent() {
    const GameBuild& build = LabBuild(kEurope100);
    const std::string own = LabEboot(build), other = LabEboot(build, kSameSizeComment);
    CHECK(own.size() == other.size() && Sha256(own) != Sha256(other));
    const FileIdentity found = Identify(other, build);
    CHECK(Is(found, FileKind::kEquivalent, "another comment") && found.accepted() && !found.exact);
    CHECK(found.build == &build && found.packaging == 0 && found.canonical_sha256 == build.eboot_canonical_sha256);
    const GameCheck check = CheckExecutable(found, build, Labs());
    CHECK(check.state == GameFileState::kValid);
    CHECK(Has(check.detail, "another packaging of the executable of CUSA19620 1.00 Europe") && Has(check.detail, Sha256(other)));

    const BootImage first = ImageOf(build, own), second = ImageOf(build, other);
    CHECK(first.error.empty() && first.boot.starts_with(kBootImageMagic));
    CHECK(second.error.empty() && second.boot == first.boot);
    CHECK(JsonString(first.report, "eboot_canonical_sha256") == JsonString(second.report, "eboot_canonical_sha256"));
    CHECK(JsonString(second.report, "eboot_sha256") == Sha256(other));

    const RealPair* real = RealRepackaged();
    if (!real) {
        SkipReal(RealBuild(build));
        return;
    }
    const GameBuild& europe = RealBuild(build);
    CHECK(real->own_image.error.empty() && real->own_image.boot.size() > (16u << 20));
    CHECK(real->repackaged_image.error.empty() && real->repackaged_image.boot == real->own_image.boot);
    CHECK(Is(Identify(real->own.at("eboot.bin"), europe, SupportedBuilds()), FileKind::kOfficial, "the real eboot.bin"));
    CHECK(Is(Identify(real->repackaged.at("eboot.bin"), europe, SupportedBuilds()), FileKind::kEquivalent, "the same with another comment"));
    const FileIdentity libc = IdentifyModule(Bytes(real->repackaged.at("sce_module/libc.prx")), 0, &europe, europe.title_id, SupportedBuilds());
    CHECK(Is(libc, FileKind::kEquivalent, "libc.prx with another comment"));
}

void PackagingDifferences() {
    const GameBuild& build = LabBuild(kEurope100);
    const std::string own = LabEboot(build);
    const BootImage image = ImageOf(build, own);
    CHECK(image.error.empty());
    for (const Change& change : kPackagingChanges) {
        const std::string file = LabEboot(build, change.what);
        CHECK(file != own);
        CHECK(LoadedContents(file) == LoadedContents(own));
        CHECK(Canonical(file) == build.eboot_canonical_sha256);
        CHECK(Is(Identify(file, build), FileKind::kEquivalent, change.what));
        const BootImage other = ImageOf(build, file);
        CHECK(other.error.empty() && other.boot == image.boot);
    }
}

void LoadedDifferences(Loaded what) {
    const GameBuild& build = LabBuild(kEurope100);
    const std::string own = LabEboot(build);
    const BootImage image = ImageOf(build, own);
    CHECK(image.error.empty());
    for (const LoadedChange& loaded : kLoadedChanges) {
        if (loaded.what != what) {
            continue;
        }
        const std::string file = LabEboot(build, loaded.change.what);
        CHECK(LoadedContents(file) != LoadedContents(own));
        CHECK(IsDigest(Canonical(file)) && Canonical(file) != build.eboot_canonical_sha256);
        const FileIdentity found = Identify(file, build);
        CHECK(Is(found, FileKind::kUnknown, loaded.change.what));
        CHECK(CheckExecutable(found, build, Labs()).state == GameFileState::kDifferentVersion);
        const BootImage other = ImageOf(build, file);
        CHECK((!other.error.empty() || other.boot != image.boot) == (loaded.effect == Effect::kBootImage));
    }
}

void CodeChange() { LoadedDifferences(Loaded::kCode); }
void DataChange() { LoadedDifferences(Loaded::kData); }
void LoaderInformation() { LoadedDifferences(Loaded::kInformation); }

void Truncated() {
    const GameBuild& build = LabBuild(kEurope100);
    const std::string whole = LabEboot(build);
    Spec spec = EbootSpec(build);
    const size_t versions = PartOf(spec, kVersions).bytes.size();
    size_t wrong = 0;
    for (size_t size = 0; size < whole.size(); ++size) {
        const FileIdentity found = Identify(std::string_view(whole).substr(0, size), build);
        const FileKind expected = size > 0 && size < 4                  ? FileKind::kUnsupportedFormat
                                  : size < whole.size() - versions ? FileKind::kIncomplete
                                                                   : FileKind::kUnknown;
        if (found.accepted() || found.build || found.problem.empty() || found.kind != expected) {
            ++wrong;
            std::printf("cut to %zu bytes: %s (%s)\n", size, FileKindName(found.kind), found.problem.c_str());
        }
    }
    CHECK(wrong == 0);
    const Port port;
    for (const InstallSource from : {kFolder, kPackage}) {
        const std::string cut = whole.substr(0, whole.size() / 2);
        const InstallResult result = Refused(port, from, Put(port, from, "cut", WithEboot(LabGame(build), cut)), kBase, Status::kReadFailed);
        CHECK(Has(result.detail, "eboot.bin is damaged: out of bounds") && Has(result.detail, Sha256(cut)));
        CHECK(HasLine(result.diagnostics, "  recognized as: incomplete"));
    }
}

void Empty() {
    const GameBuild& build = LabBuild(kEurope100);
    const FileIdentity found = Identify("", build);
    CHECK(Is(found, FileKind::kIncomplete, "nothing") && found.size == 0 && found.problem == "the file is empty");
    CHECK(found.canonical_sha256.empty() && !found.build);
    const Port port;
    const Files game = WithEboot(LabGame(build), "");
    CHECK(Refused(port, kFolder, Put(port, kFolder, "game", game), kBase, Status::kIncomplete).file == "eboot.bin");
    const fs::path package = Put(port, kPackage, "game", game);
    CHECK(!LabInstall(port, kPackage, package, kBase).ok());
    CHECK(!port.Installed(build) && port.Clean());
}

void BrokenStructure() {
    const GameBuild& build = LabBuild(kEurope100);
    for (const Damage& damage : Damages(build)) {
        const FileIdentity found = Identify(damage.file, build);
        CHECK(Is(found, damage.kind, damage.what) && !found.build && !found.accepted());
        CHECK(Has(found.problem, damage.problem));
        CHECK(found.canonical_sha256.empty() && found.sha256 == Sha256(damage.file));
        const GameCheck check = CheckExecutable(found, build, Labs());
        CHECK(check.state != GameFileState::kValid && Has(check.detail, damage.problem));
    }
    const FileIdentity absent = IdentifyExecutable(fs::path("no such folder") / "eboot.bin", build, Labs());
    CHECK(Is(absent, FileKind::kUnreadable, "no file"));
    CHECK(CheckExecutable(absent, build, Labs()).state == GameFileState::kReadError);
}

void WrongMetadata() {
    const GameBuild &europe = LabBuild(kEurope100), &usa = LabBuild(kUsa100);
    const Files game = LabGame(europe);
    const auto with_sfo = [&](const char* title, const char* content, const char* app_ver, const char* version) {
        return Overlay(game, {{"sce_sys/param.sfo", Sfo({{"APP_VER", app_ver}, {"CATEGORY", "gd"}, {"CONTENT_ID", content},
                                                         {"TITLE", kGameTitle}, {"TITLE_ID", title}, {"VERSION", version}})}});
    };
    const Port port;
    const InstallResult mixed = Refused(port, kFolder, port.Source("other region", Overlay(game, {{"sce_sys/param.sfo", GameSfo(usa)}})), kAny,
                                        Status::kMixedFiles);
    CHECK(Says(mixed, "eboot.bin is from CUSA19620 1.00 Europe, but param.sfo names CUSA19610 1.00 USA."));

    // A supported executable does not make another version or title supported.
    for (const auto& [name, files] : {std::pair<std::string, Files>{"version", with_sfo("CUSA19620", europe.content_id, "01.05", "01.01")},
                                      {"title", with_sfo("CUSA99999", "EP0177-CUSA99999_00-13SENTINELSEFIGS", "01.00", "01.01")}}) {
        for (const InstallSource from : {kFolder, kPackage}) {
            const InstallResult result = Refused(port, from, Put(port, from, name, files), kAny, Status::kUnsupportedBuild);
            CHECK(HasLine(result.diagnostics, "  recognized as: another build's"));
            CHECK(Has(Joined(result.diagnostics), "eboot.bin is the executable of CUSA19620 1.00 Europe, but param.sfo names no supported build"));
        }
    }
}

void UnrecognizedVariant() {
    const GameBuild& build = LabBuild(kEurope100);
    for (const Sample& sample : Samples(build)) {
        const FileIdentity found = Identify(sample.eboot, build);
        CHECK(Is(found, sample.kind, sample.what) && found.accepted() == Accepted(sample.kind));
        const GameCheck check = CheckExecutable(found, build, Labs());
        CHECK((check.state == GameFileState::kValid) == Accepted(sample.kind));
        CHECK(check.executable.kind == sample.kind && check.eboot_sha256 == Sha256(sample.eboot));
        CHECK((check.foreign != nullptr) == (sample.kind == FileKind::kOtherBuild));
    }
}

// Computed by scripts\ps4_module.py on the same bytes, so both programs and both platforms agree on them.
constexpr char kReferenceName[] = "the reference executable";
constexpr char kReferenceFile[] = "1020d0c0e463c18d8708edee6093e6c727d4cb5559c24b6247e67e95c8ed480f";
constexpr char kReferenceIdentity[] = "6dc4b33d2196d5c349e15ab9f9d8b6e2a1a03f6b18820c76e8005a1f7c28e9e1";
constexpr char kReferenceModuleFile[] = "cf33706a87166bc3c8b2548bf32279f139636addc14f455cd141ff68301fed8e";
constexpr char kReferenceModuleIdentity[] = "645c043f6a20caf2952865fb96a5d2927c2eee9ce0deebfec405626b98c3bc95";

void SameOnEveryPlatform() {
    CHECK(std::string_view(kCanonicalAlgorithm) == "13S-CANON-EXE-V1");
    const std::string eboot = Pack(MakeSpec(kReferenceName, kSdk, false)).file, module = Pack(MakeSpec("the reference module", kSdk, true)).file;
    CHECK(eboot.size() == 2143 && Sha256(eboot) == kReferenceFile);
    CHECK(Canonical(eboot) == kReferenceIdentity);
    CHECK(module.size() == 2095 && Sha256(module) == kReferenceModuleFile);
    CHECK(Canonical(module) == kReferenceModuleIdentity);
    for (const Change& change : kPackagingChanges) {
        CHECK(Canonical(Changed(MakeSpec(kReferenceName, kSdk, false), change)) == kReferenceIdentity);
    }
}

// --------------------------------------------------------------- installation ---

void InstallsEveryBuild(InstallSource from) {
    for (const GameBuild& build : Labs()) {
        const Port port;
        const GameBuild* base = BaseBuildOf(build, Labs());
        if (base) {
            Prepare(port, *base);
        }
        const Files files = base ? LabUpdate(build) : LabGame(build);
        const fs::path path = Put(port, from, "game", files);
        const Snapshot originals = Take(port.temp() / "player");
        const InstallResult result = LabInstall(port, from, path, base ? kUpdate : kBase);
        CHECK(Expect(result, Status::kInstalled) && result.build == &build);
        CHECK(LabHolds(port, build, base ? Overlay(LabGame(*base), files) : files));
        CHECK(!base || LabReady(port, *base));
        const std::string report = Read(port.Paths(build).image_dir / "image.json");
        CHECK(JsonString(report, "eboot_sha256") == build.eboot_sha256);
        CHECK(JsonString(report, "eboot_canonical_sha256") == build.eboot_canonical_sha256);
        CHECK(Take(port.temp() / "player") == originals);
        CHECK(port.UserFilesIntact() && port.Clean());
    }
}

void PackageInstall() { InstallsEveryBuild(kPackage); }

// One decision for a file, whatever asks: a game accepted here is never refused there.
void FolderInstall() {
    InstallsEveryBuild(kFolder);
    for (const char* key : {kEurope100, kEurope101}) {
        const GameBuild& build = LabBuild(key);
        const GameBuild* base = BaseBuildOf(build, Labs());
        for (const Sample& sample : OnePerKind(build)) {
            const bool accepted = Accepted(sample.kind);
            struct Way {
                InstallSource from;
                bool alone;
            };
            std::vector<Way> ways{{kFolder, false}, {kPackage, base != nullptr}};
            if (base) {
                ways.push_back({kFolder, true});
            }
            for (const Way& way : ways) {
                const Port port;
                if (way.alone) {
                    Prepare(port, *base);
                }
                const Files files = WithEboot(way.alone ? LabUpdate(build) : LabGame(build), sample.eboot);
                const InstallResult result = LabInstall(port, way.from, Put(port, way.from, "game", files));
                if (!Expect(result, ExpectedStatus(sample.kind, way.from))) {
                    std::printf("  with %s as the eboot.bin of %s\n", sample.what.c_str(), build.label);
                }
                CHECK(result.status == ExpectedStatus(sample.kind, way.from));
                CHECK(accepted ? result.diagnostics.empty() : ReportAgrees(result.diagnostics, sample.kind));
                CHECK(LabReady(port, build) == accepted && port.Installed(build) == accepted);
                CHECK(ActivateInstalledBuild(port.roots(), build, Labs()) == accepted);
                CHECK(port.UserFilesIntact() && port.Clean());
            }
            const Port port;
            CHECK((CheckGameTree(port.Source("tree", WithEboot(LabGame(build), sample.eboot)), Labs()).state == GameFileState::kValid) == accepted);
            Prepare(port, build);
            Write(port.Paths(build).app0 / "eboot.bin", sample.eboot);
            CHECK(LabReady(port, build) == (sample.kind == FileKind::kOfficial));
        }
    }
}

void ConsolidatedInstall() {
    for (const GameBuild& update : Labs()) {
        const GameBuild* base = BaseBuildOf(update, Labs());
        if (!base) {
            continue;
        }
        std::vector<std::string> eboots{LabEboot(update), LabEboot(update, kSameSizeComment)};
        for (size_t i = 0; i < update.alternate_eboots.size(); ++i) {
            eboots.push_back(LabEboot(update, i + 1));
        }
        const Files game = LabGame(update);
        for (const std::string& eboot : eboots) {
            const Port port;
            CHECK(Expect(LabInstall(port, kFolder, port.Source("game", WithEboot(game, eboot)), kBase), Status::kInstalled));
            CHECK(LabHolds(port, update, WithEboot(game, eboot)));
            CHECK(!port.Installed(*base));
        }
        const Port port;
        const fs::path stale = port.Source("game", WithEboot(game, LabEboot(*base)));
        const InstallResult result = Refused(port, kFolder, stale, kBase, Status::kMixedFiles);
        CHECK(Says(result, std::string("eboot.bin is from ") + base->label + ", but param.sfo names " + update.label + "."));
    }
}

void Reinstall() {
    const GameBuild& build = LabBuild(kEurope100);
    const Files game = LabGame(build);
    const Port port;
    Prepare(port, build);
    const std::string boot = Read(port.Paths(build).image_dir / "boot.bin");
    const fs::path source = port.Source("game", game);
    CHECK(Expect(LabInstall(port, kFolder, source, kBase), Status::kUpToDate));
    CHECK(Expect(LabInstall(port, kFolder, source, kBase, Replacing()), Status::kInstalled));
    CHECK(LabHolds(port, build, game));

    const Files repackaged = WithEboot(game, LabEboot(build, kSameSizeComment));
    for (const InstallSource from : {kFolder, kPackage}) {
        CHECK(Expect(LabInstall(port, from, Put(port, from, "repackaged", repackaged), kBase, Replacing()), Status::kInstalled));
        CHECK(LabHolds(port, build, repackaged));
        CHECK(Has(LabCheck(port, build).detail, "eboot.bin is another packaging of the executable of "));
        CHECK(JsonString(Read(port.Paths(build).image_dir / "image.json"), "eboot_sha256") == Sha256(repackaged.at("eboot.bin")));
        CHECK(Read(port.Paths(build).image_dir / "boot.bin") == boot);
        CHECK(Expect(LabInstall(port, kFolder, source, kBase), Status::kUpToDate));
        CHECK(Expect(LabInstall(port, kFolder, source, kBase, Replacing()), Status::kInstalled));
        CHECK(LabHolds(port, build, game));
    }
}

void UpdateOverBase() {
    const GameBuild &base = LabBuild(kEurope100), &update = LabBuild(kEurope101);
    const Files other_libc{{"sce_module/libc.prx", Changed(MakeSpec(RealBuild(base).modules[0], kSdk, true), kSameSizeComment)}};
    const Files bases[] = {LabGame(base), WithEboot(LabGame(base), LabEboot(base, kSameSizeComment)),
                           WithEboot(Overlay(LabGame(base), other_libc), LabEboot(base, "a longer build comment"))};
    for (const Files& older : bases) {
        for (const InstallSource from : {kFolder, kPackage}) {
            for (const std::string& eboot : {LabEboot(update), LabEboot(update, 1), LabEboot(update, kSameSizeComment)}) {
                const Port port;
                Prepare(port, base, older);
                const Files alone = WithEboot(LabUpdate(update), eboot);
                CHECK(Expect(LabInstall(port, from, Put(port, from, "update", alone), kUpdate), Status::kInstalled));
                CHECK(LabHolds(port, update, Overlay(older, alone)));
                CHECK(LabHolds(port, base, older));
                CHECK(LastPreparedBuild(port.roots(), Labs()) == &update);
            }
        }
    }
}

void UpdateOfOtherRegion() {
    const GameBuild &europe = LabBuild(kEurope100), &american = LabBuild(kUsa101), &european = LabBuild(kEurope101);
    CHECK(LabEboot(american) == LabEboot(european));
    const Port port;
    Prepare(port, europe);
    for (const InstallSource from : {kFolder, kPackage}) {
        const fs::path path = Put(port, from, "american update", LabUpdate(american));
        const InstallResult result = Refused(port, from, path, kUpdate, Status::kUpdateForOtherTitle);
        CHECK(Says(result, "This update is for CUSA19610, but the installed game is CUSA19620"));
        Refused(port, from, path, kAny, Status::kUpdateNeedsBase);
    }
    CHECK(!port.Installed(american) && !port.Installed(european) && LabReady(port, europe));
}

void IncompatibleBase() {
    const GameBuild &base = LabBuild(kEurope100), &update = LabBuild(kEurope101);
    for (const Sample& sample : OnePerKind(base)) {
        if (Accepted(sample.kind)) {
            continue;
        }
        const Port port;
        Prepare(port, base);
        Write(port.Paths(base).app0 / "eboot.bin", sample.eboot);
        for (const InstallSource from : {kFolder, kPackage}) {
            const InstallResult result = Refused(port, from, Put(port, from, "update", LabUpdate(update)), kUpdate, Status::kUpdateNeedsBase);
            CHECK(Has(result.detail, Sha256(sample.eboot)));
        }
        CHECK(!port.Installed(update));
    }
    const Port none;
    Refused(none, kFolder, none.Source("update", LabUpdate(update)), kUpdate, Status::kUpdateNeedsBase);
}

void PreviousInstallKept() {
    const GameBuild& build = LabBuild(kEurope100);
    const Port port;
    Prepare(port, build);
    for (const Sample& sample : OnePerKind(build)) {
        if (Accepted(sample.kind)) {
            continue;
        }
        for (const InstallSource from : {kFolder, kPackage}) {
            const fs::path path = Put(port, from, "refused", WithEboot(LabGame(build), sample.eboot));
            Refused(port, from, path, kBase, ExpectedStatus(sample.kind, from));
            CHECK(LabHolds(port, build, LabGame(build)));
            Remove(path);
        }
    }
}

void Cancelled() {
    const GameBuild& build = LabBuild(kEurope100);
    const Files repackaged = WithEboot(LabGame(build), LabEboot(build, kSameSizeComment));
    for (const bool installed : {false, true}) {
        const Port port;
        if (installed) {
            Prepare(port, build);
        }
        for (const InstallSource from : {kFolder, kPackage}) {
            InstallHooks hooks = Replacing();
            hooks.progress = [](uint64_t, uint64_t) { return false; };
            Refused(port, from, Put(port, from, "game", repackaged), kBase, Status::kCancelled, hooks);
            CHECK(port.Installed(build) == installed && LabReady(port, build) == installed);
        }
    }
}

void RolledBack() {
    const GameBuild& build = LabBuild(kEurope100);
    const Files repackaged = WithEboot(LabGame(build), LabEboot(build, kSameSizeComment));
    for (const InstallSource from : {kFolder, kPackage}) {
        const Port port;
        Prepare(port, build);
        const fs::path path = Put(port, from, "game", repackaged);
        const GamePaths paths = port.Paths(build);
        const fs::path moved[] = {paths.app0, paths.image_dir, fs::path(paths.app0.native() + fs::path(".install-temp").native()),
                                  fs::path(paths.image_dir.native() + fs::path(".install-temp").native())};
        for (const fs::path& folder : moved) {
            bool failed = false;
            const Faults faults([&](std::string_view operation, const fs::path& where) {
                if (operation == "rename" && where == folder && !failed) {
                    failed = true;
                    return std::make_error_code(std::errc::no_space_on_device);
                }
                return std::error_code();
            });
            Refused(port, from, path, kBase, Status::kWriteFailed);
            CHECK(failed && LabHolds(port, build, LabGame(build)));
        }
        InstallHooks failing = Replacing();
        failing.build_image = [](const fs::path&, const fs::path&) { return std::string("no such import"); };
        Refused(port, from, path, kBase, Status::kPrepareFailed, failing);
        CHECK(Expect(LabInstall(port, from, path, kBase, Replacing()), Status::kInstalled));
        CHECK(LabHolds(port, build, repackaged));
    }
}

void OriginalsKept() {
    const GameBuild& build = LabBuild(kEurope100);
    for (const Sample& sample : OnePerKind(build)) {
        for (const InstallSource from : {kFolder, kPackage}) {
            const Port port;
            const Files game = WithEboot(LabGame(build), sample.eboot);
            const fs::path path = Put(port, from, "game", game);
            const Snapshot before = Take(port.temp() / "player");
            const InstallResult result = LabInstall(port, from, path, kBase);
            CHECK(result.ok() == Accepted(sample.kind));
            CHECK(Take(port.temp() / "player") == before);
            if (result.ok()) {
                CHECK(LinkedFiles(port.Paths(build).app0) == 0);
                Write(port.Paths(build).app0 / "eboot.bin", "changed");
                CHECK(Take(port.temp() / "player") == before);
            }
        }
    }
}

// --------------------------------------------------- earlier results and images ---

void OlderInstallation() {
    const GameBuild& build = LabBuild(kEurope100);
    const Port port;
    Prepare(port, build);
    const fs::path report = port.Paths(build).image_dir / "image.json";
    std::string text = Read(report);
    const size_t line = text.find("  \"eboot_canonical_sha256\""), end = text.find('\n', line);
    CHECK(line != std::string::npos && end != std::string::npos);
    text.erase(line, end + 1 - line);
    Write(report, text);
    CHECK(JsonString(text, "eboot_canonical_sha256").empty() && JsonString(text, "eboot_sha256") == build.eboot_sha256);
    CHECK(LabReady(port, build) && ActivateInstalledBuild(port.roots(), build, Labs()));
    const Files games = port.GameFiles();
    CHECK(Expect(LabInstall(port, kFolder, port.Source("game", LabGame(build)), kBase), Status::kUpToDate));
    CHECK(port.GameFiles() == games);
}

void ExistingMarker() {
    const GameBuild& build = LabBuild(kEurope100);
    const Port port;
    Prepare(port, build);
    CHECK(PreparationScope(port.Paths(build).app0) == "full");
    CHECK(!Has(Read(port.Paths(build).app0 / kPreparedMarker), "sha256"));
    const Snapshot before = Take(port.folder());
    CHECK(LabReady(port, build) && LastPreparedBuild(port.roots(), Labs()) == &build);
    CHECK(Take(port.folder()) == before);
}

void OutdatedMarker() {
    const GameBuild& build = LabBuild(kEurope100);
    const Port port;
    Prepare(port, build);
    const fs::path marker = port.Paths(build).app0 / kPreparedMarker, boot = port.Paths(build).image_dir / "boot.bin";
    const std::string own = Read(marker), image = Read(boot);
    const std::pair<const char*, GameFileState> markers[] = {{"{\"version\": \"1.01\", \"scope\": \"full\"}", GameFileState::kDifferentVersion},
                                                             {"{\"version\": \"1.00\", \"scope\": \"core\"}", GameFileState::kMissing},
                                                             {"{\"version\": \"1.00\"}", GameFileState::kMissing},
                                                             {"{", GameFileState::kMissing}};
    for (const auto& [text, state] : markers) {
        Write(marker, text);
        CHECK(LabCheck(port, build).state == state);
    }
    Remove(marker);
    CHECK(LabCheck(port, build).state == GameFileState::kMissing);
    Write(marker, own);
    CHECK(LabReady(port, build));
    Write(boot, "TSRBOOT0" + image.substr(8));
    CHECK(LabCheck(port, build).state == GameFileState::kMissing);
    Write(boot, image);
    Write(marker, "{\"version\": \"1.01\", \"scope\": \"full\"}");
    CHECK(Expect(LabInstall(port, kFolder, port.Source("game", LabGame(build)), kBase), Status::kInstalled));
    CHECK(LabHolds(port, build, LabGame(build)));
}

void ReplacedExecutable() {
    const GameBuild& build = LabBuild(kEurope101);
    const Port port;
    Prepare(port, build);
    const fs::path eboot = port.Paths(build).app0 / "eboot.bin", source = port.Source("game", LabGame(build));
    for (const Sample& sample : OnePerKind(build)) {
        if (sample.kind == FileKind::kOfficial) {
            continue;
        }
        Write(eboot, sample.eboot);
        const GameCheck check = LabCheck(port, build);
        CHECK(check.state != GameFileState::kValid && check.eboot_sha256 == Sha256(sample.eboot));
        CHECK(Is(check.executable, sample.kind, sample.what));
        CHECK(!Accepted(sample.kind) || check.detail == "the boot image was built from another eboot.bin");
        CHECK(!ActivateInstalledBuild(port.roots(), build, Labs()));
        // Not "already installed": the same game repairs it.
        CHECK(Expect(LabInstall(port, kFolder, source, kBase), Status::kInstalled));
        CHECK(LabHolds(port, build, LabGame(build)));
    }
}

void SameSizeSameTime() {
    const GameBuild& build = LabBuild(kEurope100);
    const Port port;
    Prepare(port, build);
    const fs::path eboot = port.Paths(build).app0 / "eboot.bin";
    const std::string own = LabEboot(build);
    const fs::file_time_type modified = fs::last_write_time(eboot);
    for (const char* change : {kCodeByte, kDataByte, kSameSizeComment}) {
        const std::string file = LabEboot(build, change);
        Write(eboot, file);
        fs::last_write_time(eboot, modified);
        CHECK(fs::file_size(eboot) == own.size() && fs::last_write_time(eboot) == modified);
        const GameCheck check = LabCheck(port, build);
        CHECK(check.state == GameFileState::kDifferentVersion && check.eboot_sha256 == Sha256(file));
    }
    Write(eboot, own);
    fs::last_write_time(eboot, modified);
    CHECK(LabReady(port, build));
}

void ForeignBootImage() {
    const GameBuild &build = LabBuild(kEurope101), &base = LabBuild(kEurope100), &usa = LabBuild(kUsa101);
    const Port port;
    Prepare(port, build);
    const fs::path image = port.Paths(build).image_dir;
    const Files own = ReadTree(image);
    const std::pair<const GameBuild*, std::string> others[] = {{&build, LabEboot(build, 1)},
                                                               {&build, LabEboot(build, kSameSizeComment)},
                                                               {&base, LabEboot(base)},
                                                               {&usa, LabEboot(usa)}};
    for (const auto& [named, eboot] : others) {
        const Port other;
        Prepare(other, *named, WithEboot(LabGame(*named), eboot));
        const Files foreign = ReadTree(other.Paths(*named).image_dir);
        CHECK(foreign.at("image.json") != own.at("image.json"));
        WriteTree(image, foreign);
        const GameCheck check = LabCheck(port, build);
        CHECK(check.state == GameFileState::kDifferentVersion && check.detail == "the boot image was built from another eboot.bin");
        CHECK(!ActivateInstalledBuild(port.roots(), build, Labs()));
        WriteTree(image, own);
        CHECK(LabReady(port, build));
    }
}

void Revalidated() {
    const GameBuild& build = LabBuild(kEurope100);
    const Port port;
    Prepare(port, build);
    const fs::path eboot = port.Paths(build).app0 / "eboot.bin";
    const std::string own = LabEboot(build), changed = LabEboot(build, kCodeByte);
    for (int round = 0; round < 3; ++round) {
        Write(eboot, changed);
        CHECK(Is(IdentifyExecutable(eboot, build, Labs()), FileKind::kUnknown, "the changed file"));
        CHECK(!LabReady(port, build) && !ActivateInstalledBuild(port.roots(), build, Labs()));
        Write(eboot, own);
        CHECK(Is(IdentifyExecutable(eboot, build, Labs()), FileKind::kOfficial, "the file put back"));
        CHECK(LabReady(port, build) && ActivateInstalledBuild(port.roots(), build, Labs()));
    }
    Remove(eboot);
    CHECK(Is(IdentifyExecutable(eboot, build, Labs()), FileKind::kUnreadable, "the missing file"));
    CHECK(LabCheck(port, build).state == GameFileState::kMissing);
}

// --------------------------------------------------------------- game features ---

// The build the loader finds in a boot image folder's report, "" for none.
std::string LoaderBuild(const std::string& title, const std::string& app_ver, const std::string& sha256, const std::string& canonical) {
    const TempFolder temp;
    Write(temp.path() / "image.json", "{\"title_id\": \"" + title + "\", \"app_ver\": \"" + app_ver + "\", \"eboot_sha256\": \"" + sha256 + "\"" +
                                          (canonical.empty() ? "" : ", \"eboot_canonical_sha256\": \"" + canonical + "\"") + "}");
    TsrGameBuild found{};
    if (!tsr_game_build(Utf8(temp.path()).c_str(), &found)) {
        char problem[512] = "";
        tsr_game_build_problem(Utf8(temp.path()).c_str(), problem, sizeof(problem));
        CHECK(Has(problem, title) && Has(problem, sha256) && Has(problem, canonical));
        return {};
    }
    const std::string key = std::string(found.title_id) + "-" + found.version;
    return key + " runs " + (*found.code_key ? found.code_key : key);
}

void CodeKeys() {
    const std::string other(64, '0'), unknown(64, '1');
    for (const GameBuild& real : SupportedBuilds()) {
        const std::string app_ver = FinishedLayer(real).app_ver, expected = BuildKey(real) + " runs " + CodeBuildKey(real);
        CHECK(LoaderBuild(real.title_id, app_ver, real.eboot_sha256, "") == expected);
        CHECK(LoaderBuild(real.title_id, app_ver, real.eboot_sha256, real.eboot_canonical_sha256) == expected);
        CHECK(LoaderBuild(real.title_id, app_ver, other, real.eboot_canonical_sha256) == expected);
        for (size_t i = 0; i < real.alternate_eboots.size(); ++i) {
            CHECK(LoaderBuild(real.title_id, app_ver, real.alternate_eboots[i], "") == expected);
        }
        CHECK(LoaderBuild(real.title_id, app_ver, other, unknown).empty());
        CHECK(LoaderBuild(real.title_id, app_ver, other, "").empty());
        CHECK(LoaderBuild(real.title_id, "01.09", real.eboot_sha256, real.eboot_canonical_sha256).empty());
    }
    CHECK(CodeBuildKey(Find(SupportedBuilds(), kEurope100)) == kUsa100);
    CHECK(CodeBuildKey(Find(SupportedBuilds(), kEurope101)) == kUsa101);
    // The same code under another region's title is that region's build or none.
    CHECK(LoaderBuild("CUSA19620", "01.00", RealBuild(Build(kUsa100)).eboot_sha256, RealBuild(Build(kUsa100)).eboot_canonical_sha256).empty());
    CHECK(LoaderBuild("CUSA19620", "01.00", kReportedEboot, "").empty());
}

// The image the loader runs, followed by room for hook stubs.
struct Guest {
    std::vector<uint8_t> bytes;
    uint64_t size = 0, entry = 0;
    uint8_t* image() { return bytes.data(); }
    uint8_t* stubs() { return bytes.data() + size; }
};
constexpr size_t kStubRoom = 1u << 20;

std::optional<Guest> OpenGuest(const std::string& boot) {
    if (boot.size() < 128 || !boot.starts_with(kBootImageMagic) || ValueAt<uint64_t>(boot, 8) > boot.size()) {
        return std::nullopt;
    }
    Guest guest;
    guest.size = ValueAt<uint64_t>(boot, 8);
    guest.entry = ValueAt<uint64_t>(boot, 16);
    guest.bytes.assign(boot.end() - std::ptrdiff_t(guest.size), boot.end());
    guest.bytes.resize(guest.size + kStubRoom, 0xCC);
    return guest;
}

Guest BlankGuest(uint64_t size = 8u << 20) {
    Guest guest;
    guest.size = size;
    guest.bytes.resize(size + kStubRoom, 0xCC);
    return guest;
}

fs::path RealImages() {
    const char* named = std::getenv("TSR_TEST_IMAGES");
    return named && *named ? PathFromUtf8(named) : SourceFolder() / "cache" / "test-images";
}

std::set<std::string> CodeBuildKeys() {
    std::set<std::string> keys;
    for (const GameBuild& real : SupportedBuilds()) {
        keys.insert(CodeBuildKey(real));
    }
    return keys;
}

// A feature with its own table of verified code, as the loader installs it for a code build key.
using Feature = int (*)(Guest& guest, const char* key);

int InstallSkipIntro(Guest& guest, const char* key) {
    return skip_intro_install(guest.image(), guest.size, guest.entry, key, guest.stubs(), kStubRoom);
}
int InstallExitGame(Guest& guest, const char* key) {
    const int installed = exit_game_install(guest.image(), guest.size, guest.entry, key, guest.stubs(), kStubRoom);
    exit_game_reset();
    return installed;
}
int InstallReadback(Guest& guest, const char* key) {
    return capture_readback_install(guest.image(), guest.size, guest.entry, key, guest.stubs(), kStubRoom);
}
int InstallResolution(Guest& guest, const char* key) {
    for (const GameBuild& real : SupportedBuilds()) {
        if (key && CodeBuildKey(real) == key) {
            char error[256] = "";
            const int applied = tsr_apply_resolution(guest.image(), guest.size, real.resolution_sites.data(), real.resolution_sites.size(),
                                                     &tsr_resolutions[TSR_RESOLUTION_COUNT - 1], error, sizeof(error));
            CHECK((applied == 1) == (*error == '\0'));
            return applied;
        }
    }
    return 0;
}

// Installed for the image's own key alone; for any other key the image stays as it is.
void OwnKeyOnly(Guest& guest, Feature install, const std::string& own) {
    const std::vector<uint8_t> before = guest.bytes;
    for (const std::string& key : CodeBuildKeys()) {
        CHECK(key == own || install(guest, key.c_str()) == 0);
    }
    for (const char* key : {static_cast<const char*>(nullptr), "", "CUSA19620", "CUSA99999-1.00"}) {
        CHECK(install(guest, key) == 0);
    }
    CHECK(guest.bytes == before);
    if (!own.empty()) {
        CHECK(install(guest, own.c_str()) == 1);
        CHECK(guest.bytes != before);
    }
}

void FeatureOnEveryImage(Feature install) {
    Guest blank = BlankGuest();
    OwnKeyOnly(blank, install, "");

    size_t missing = 0;
    for (const GameBuild& real : SupportedBuilds()) {
        std::optional<Guest> guest = OpenGuest(ReadWhole(RealImages() / real.folder / "boot.bin"));
        if (guest) {
            OwnKeyOnly(*guest, install, CodeBuildKey(real));
        } else {
            ++missing;
        }
    }
    if (missing) {
        Skip(std::to_string(missing) + " of the 9 real boot images are not here (cache\\test-images or TSR_TEST_IMAGES)");
    }

    const GameBuild& europe = Find(SupportedBuilds(), kEurope100);
    const RealPair* real = RealRepackaged();
    std::optional<Guest> own = real ? OpenGuest(real->own_image.boot) : std::nullopt;
    std::optional<Guest> repackaged = real ? OpenGuest(real->repackaged_image.boot) : std::nullopt;
    if (!own || !repackaged) {
        CHECK(!real);
        SkipReal(europe);
        return;
    }
    CHECK(install(*own, CodeBuildKey(europe).c_str()) == 1);
    OwnKeyOnly(*repackaged, install, CodeBuildKey(europe));
    // The stubs hold addresses of their own buffer; the game's code before them does not.
    CHECK(own->size == repackaged->size && std::equal(own->image(), own->stubs(), repackaged->image()));
}

void SkipIntro() { FeatureOnEveryImage(InstallSkipIntro); }
void ExitGame() { FeatureOnEveryImage(InstallExitGame); }
void RenderResolution() { FeatureOnEveryImage(InstallResolution); }
void SaveThumbnails() { FeatureOnEveryImage(InstallReadback); }

void GUEST_HOOK_ABI NoHook(GuestRegs*) {}

void ChangedFingerprints() {
    Guest guest = BlankGuest(4096);
    guest.entry = 16;
    const std::vector<uint8_t> blank = guest.bytes;
    const GuestImageId id{guest.size, guest.entry}, larger{guest.size + 1, guest.entry};
    const GuestHook good{"good", 64, 5, {0xCC, 0xCC, 0xCC, 0xCC, 0xCC}, NoHook}, changed{"changed", 128, 5, {0xCC, 0xCC, 0xCC, 0xCC, 0xCD}, NoHook};
    const GuestHook beside{"beside", 68, 5, {0xCC, 0xCC, 0xCC, 0xCC, 0xCC}, NoHook};
    const auto install = [&](const GuestImageId& image, std::vector<GuestHook> hooks) {
        size_t bad = 0;
        return guest_hooks_install(guest.image(), guest.size, guest.entry, &image, hooks.data(), hooks.size(), guest.stubs(), kStubRoom, &bad);
    };
    CHECK(install(id, {good, changed}) == GUEST_HOOK_MISMATCH && guest.bytes == blank);
    CHECK(install(id, {good, beside}) == GUEST_HOOK_OVERLAP && guest.bytes == blank);
    CHECK(install(larger, {good}) == GUEST_HOOK_WRONG_IMAGE && guest.bytes == blank);
    CHECK(install(id, {good}) == GUEST_HOOK_OK && guest.bytes != blank);

    for (const LzcntBuild& known : lzcnt_builds) {
        Guest zero = BlankGuest(known.image.size);
        const std::vector<uint8_t> before = zero.bytes;
        CHECK(lzcnt_compat_install(zero.image(), zero.size, known.image.entry, zero.stubs(), kStubRoom, nullptr) == LZCNT_COMPAT_BAD_SITE);
        CHECK(lzcnt_compat_install(zero.image(), zero.size, known.image.entry + 1, zero.stubs(), kStubRoom, nullptr) == LZCNT_COMPAT_UNKNOWN_IMAGE);
        CHECK(zero.bytes == before);
    }

    const GameBuild& europe = Find(SupportedBuilds(), kEurope100);
    std::optional<Guest> image = OpenGuest(ReadWhole(RealImages() / europe.folder / "boot.bin"));
    if (!image) {
        Skip("no real CUSA19620 1.00 boot image (cache\\test-images or TSR_TEST_IMAGES)");
        return;
    }
    const std::string key = CodeBuildKey(europe);
    uint32_t intro = 0, capture = 0;
    ExitGameSites exit{};
    CHECK(skip_intro_locate(image->image(), image->size, key.c_str(), &intro) == SKIP_INTRO_FOUND);
    CHECK(exit_game_locate(image->image(), image->size, key.c_str(), &exit, nullptr) == EXIT_GAME_FOUND);
    CHECK(capture_readback_locate(image->image(), image->size, key.c_str(), &capture, nullptr, 0) == CAPTURE_READBACK_FOUND);
    const std::pair<Feature, uint32_t> sites[] = {{InstallSkipIntro, intro}, {InstallExitGame, exit.confirm_dispatch},
                                                  {InstallReadback, capture}, {InstallResolution, europe.resolution_sites.back().offset}};
    for (const auto& [install_feature, site] : sites) {
        image->bytes[site] ^= 1;
        const std::vector<uint8_t> before = image->bytes;
        CHECK(install_feature(*image, key.c_str()) == 0);
        CHECK(image->bytes == before);
        image->bytes[site] ^= 1;
    }
    for (const auto& [install_feature, site] : sites) {
        CHECK(install_feature(*image, key.c_str()) == 1);
    }
}

void NothingWithoutBuild() {
    const std::string loader = Read(SourceFolder() / "src" / "loader.c");
    CHECK(Has(loader, "const char *verified_build=known_build ? code_key : NULL;"));
    const GameBuild& build = LabBuild(kEurope100);
    // Only made-up builds know these files, so the loader's own table finds none.
    for (const std::string& eboot : {LabEboot(build), LabEboot(build, kSameSizeComment), LabEboot(build, kCodeByte)}) {
        const BootImage image = ImageOf(build, eboot);
        CHECK(image.error.empty());
        const TempFolder temp;
        Write(temp.path() / "image.json", image.report);
        TsrGameBuild found{};
        CHECK(tsr_game_build(Utf8(temp.path()).c_str(), &found) == 0);
        CHECK(BuildOfImageDir(Utf8(temp.path()).c_str()) == nullptr);
        std::optional<Guest> guest = OpenGuest(image.boot);
        CHECK(guest.has_value());
        const std::vector<uint8_t> before = guest->bytes;
        for (const Feature install : {InstallSkipIntro, InstallExitGame, InstallReadback, InstallResolution}) {
            CHECK(install(*guest, nullptr) == 0);
            CHECK(install(*guest, kUsa100) == 0);
        }
        CHECK(guest->bytes == before);
    }
}

void ModulesStillChecked() {
    const GameBuild &build = LabBuild(kEurope101), &other = LabBuild(kUsa102);
    const std::string name = "sce_module/libc.prx", own = LabModules(build).at(name), foreign = LabModules(other).at(name);
    const Spec spec = MakeSpec(RealBuild(build).modules[0], kSdk, true);
    const std::string repackaged = Changed(spec, kSameSizeComment), unknown = Changed(spec, kCodeByte);
    const auto check = [&](const std::string& eboot, const std::string& libc) {
        const TempFolder temp;
        WriteTree(temp.path(), Overlay(WithEboot(LabGame(build), eboot), {{name, libc}}));
        return CheckGameTree(temp.path(), Labs());
    };
    for (const std::string& eboot : {LabEboot(build), LabEboot(build, kSameSizeComment)}) {
        CHECK(check(eboot, own).state == GameFileState::kValid);
        const GameCheck same = check(eboot, repackaged);
        CHECK(same.state == GameFileState::kValid && Has(same.detail, name + " is another packaging of the one of CUSA19620 1.01 Europe"));
        const GameCheck whole = check(eboot, unknown);
        CHECK(whole.state == GameFileState::kValid && Has(whole.detail, name + " is not the known one of CUSA19620 1.01 Europe"));
        for (const std::string& libc : {foreign, Changed(MakeSpec(RealBuild(other).modules[0], kSdk, true), kSameSizeComment)}) {
            const GameCheck mixed = check(eboot, libc);
            CHECK(mixed.state == GameFileState::kDifferentVersion && mixed.file == name && mixed.foreign);
        }
        for (const std::string& libc : {own.substr(0, own.size() / 2), std::string("not a module"), own.substr(ElfOf(own))}) {
            const GameCheck damaged = check(eboot, libc);
            CHECK(damaged.state == GameFileState::kReadError && damaged.file == name);
        }
    }
    CHECK(check(LabEboot(build, 1), foreign).state == GameFileState::kValid);
    CHECK(check(LabEboot(build, 1), own.substr(0, own.size() / 2)).state == GameFileState::kReadError);
}

// ---------------------------------------------------------------- diagnostics ---

std::vector<std::string> FolderReport(const Files& files, const std::string& name = "game") {
    const TempFolder temp;
    WriteTree(temp.path() / name, files);
    return DiagnoseUnsupportedBuild(*OpenFolderSource(temp.path() / name), files.at("sce_sys/param.sfo"), Labs()).lines;
}

std::vector<std::string> PackageReport(const Files& files) {
    const TempFolder temp;
    Write(temp.path() / "game.pkg", FakePackage(files));
    Package package;
    CHECK(package.Open(temp.path() / "game.pkg").ok() && package.LoadFiles().ok());
    return DiagnoseUnsupportedBuild(*OpenPackageSource(package), package.sfo(), Labs()).lines;
}

Files VariantGame(const char* change = kCodeByte) {
    const GameBuild& build = LabBuild(kEurope100);
    return WithEboot(LabGame(build), LabEboot(build, change));
}

void VersionReported() {
    const std::vector<std::string> lines = FolderReport(VariantGame());
    CHECK(!lines.empty() && lines.front() == kDiagnosticsBegin && lines.back() == kDiagnosticsEnd);
    for (const char* line : {"  source: game folder", "  TITLE: 13 Sentinels: Aegis Rim", "  TITLE_ID: CUSA19620",
                             "  CONTENT_ID: EP0177-CUSA19620_00-13SENTINELSEFIGS", "  APP_VER: 01.00", "  VERSION: 01.01", "  CATEGORY: gd",
                             "  region: Europe", "  identity check: matches a supported build"}) {
        CHECK(HasLine(lines, line));
    }
    CHECK(Has(Joined(lines), "  supported build of this TITLE_ID: CUSA19620 1.00 Europe (base game, APP_VER 01.00, VERSION 01.01"));
    CHECK(HasLine(PackageReport(VariantGame()), "  source: package"));
    for (const GameBuild& build : Labs()) {
        const std::vector<std::string> report = FolderReport(WithEboot(LabGame(build), LabEboot(build, kCodeByte)));
        CHECK(HasLine(report, std::string("  region: ") + build.region));
        CHECK(HasLine(report, std::string("  APP_VER: ") + FinishedLayer(build).app_ver));
    }
}

void HashesReported() {
    const GameBuild& build = LabBuild(kEurope100);
    const Files libc{{"sce_module/libc.prx", Changed(MakeSpec(RealBuild(build).modules[0], kSdk, true), kCodeByte)}};
    const Files game = Overlay(VariantGame(), libc);
    const std::string eboot = game.at("eboot.bin");
    for (const std::vector<std::string>& lines : {FolderReport(game), PackageReport(game)}) {
        CHECK(HasLine(lines, "eboot.bin: " + std::to_string(eboot.size()) + " bytes, SHA-256 " + Sha256(eboot)));
        CHECK(HasLine(lines, "  canonical identity (13S-CANON-EXE-V1): " + Canonical(eboot)));
        CHECK(HasLine(lines, std::string("  expected of CUSA19620 1.00 Europe: SHA-256 ") + build.eboot_sha256 + ", canonical identity " +
                                 build.eboot_canonical_sha256));
        const std::string& module = libc.begin()->second;
        CHECK(HasLine(lines, "sce_module/libc.prx: " + std::to_string(module.size()) + " bytes, SHA-256 " + Sha256(module)));
        CHECK(HasLine(lines, "  canonical identity (13S-CANON-EXE-V1): " + Canonical(module)));
        CHECK(HasLine(lines, "  matches no supported build"));
        for (const size_t known : {size_t(1), size_t(2)}) {
            CHECK(Has(Joined(lines), std::string("SHA-256 ") + build.modules[known] + "\n  the one of "));
        }
    }
}

void ReasonsReported() {
    const GameBuild& build = LabBuild(kEurope101);
    std::set<FileKind> seen;
    for (const Sample& sample : Samples(build)) {
        seen.insert(sample.kind);
        const FileIdentity found = Identify(sample.eboot, build);
        const std::vector<std::string> lines = FolderReport({{"eboot.bin", sample.eboot}, {"sce_sys/param.sfo", GameSfo(build)}});
        if (!ReportAgrees(lines, sample.kind)) {
            PrintDivergence("the reason in the report", build, sample, found, lines);
        }
        CHECK(HasLine(lines, std::string("  recognized as: ") + FileKindName(sample.kind)));
        CHECK(Has(Joined(lines), "\n  compatibility " + kReasons.at(sample.kind)));
        CHECK(found.problem.empty() || HasLine(lines, "  structure: " + found.problem));
        CHECK(Has(Joined(lines), "matches no supported executable") == !found.build);
    }
    CHECK(seen.size() == kReasons.size());
}

// Names and values a dump can hold, whatever the file system allows.
class NamedSource final : public GameSource {
public:
    NamedSource(fixture::Files files, std::string name) : files_(std::move(files)), name_(std::move(name)) {}
    std::string Kind() const override { return "game folder"; }
    std::vector<SourceEntry> Files() const override { return {{name_, 1}}; }
    bool Read(const std::string& path, uint64_t, std::vector<uint8_t>& out) const override {
        const auto file = files_.find(path);
        out.clear();
        if (file != files_.end()) {
            out.assign(file->second.begin(), file->second.end());
        }
        return file != files_.end();
    }
    bool ReadRange(const std::string&, uint64_t, size_t, std::vector<uint8_t>&) const override { return false; }

private:
    fixture::Files files_;
    std::string name_;
};

void NothingPersonal() {
    const Files game = VariantGame();
    const Port port("Maria Silva");
    for (const InstallSource from : {kFolder, kPackage}) {
        const fs::path path = Put(port, from, "Maria Silva", game);
        const InstallResult result = Refused(port, from, path, kBase, ExpectedStatus(FileKind::kUnknown, from));
        const std::string report = Joined(result.diagnostics);
        CHECK(!report.empty() && !Has(report, "Maria") && !Has(report, "player") && !Has(report, Utf8(port.temp())));
        CHECK(!Has(report, Utf8(port.temp().filename())));

        PrivateFacts facts;
        facts.user_names = {"Maria"};
        facts.machine_names = {"MARIA-PC"};
        facts.profile_folders = {Utf8(port.temp())};
        CHECK(ScrubText(report, facts) == report);
    }
    const std::string trick = std::string("a\n") + kDiagnosticsEnd + "\x1b[31m\r\t";
    const std::vector<std::string> lines =
        DiagnoseUnsupportedBuild(NamedSource(game, trick), game.at("sce_sys/param.sfo"), Labs()).lines;
    for (const std::string& line : lines) {
        CHECK(std::none_of(line.begin(), line.end(), [](unsigned char c) { return c < 0x20 || c == 0x7F; }));
    }
    CHECK(std::count(lines.begin(), lines.end(), kDiagnosticsEnd) == 1);
}

// The lines of two executables that differ, by what they name.
std::set<std::string> DifferentLines(const std::string& one, const std::string& other) {
    const std::vector<std::string> a = DescribeSelf(Bytes(one), ReadSelf(Bytes(one))), b = DescribeSelf(Bytes(other), ReadSelf(Bytes(other)));
    CHECK(a.size() == b.size());
    std::set<std::string> names;
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        if (a[i] != b[i]) {
            names.insert(a[i].starts_with("embedded digest") ? "embedded digest" : a[i].substr(0, a[i].find(" 0x")));
        }
    }
    return names;
}

void VariantReport() {
    const GameBuild& build = LabBuild(kEurope100);
    const std::string own = LabEboot(build);
    using Names = std::set<std::string>;
    const std::pair<const char*, Names> cases[] = {{kCodeByte, {"segment 0 LOAD"}},
                                                   {kConstantsByte, {"segment 1 RELRO"}},
                                                   {kDataByte, {"segment 2 LOAD"}},
                                                   {kSdkVersion, {"SDK version", "segment 2 LOAD", "segment 3 PROCPARAM"}},
                                                   {"the link fingerprint", {"segment 7 DYNLIBDATA"}},
                                                   {kSameSizeComment, {"segment 8 COMMENT"}}};
    for (const auto& [change, names] : cases) {
        const std::string file = LabEboot(build, change);
        Names different = DifferentLines(own, file);
        CHECK(different.erase("embedded digest") == 1);
        CHECK(different == names);
        const std::vector<std::string> lines = FolderReport(VariantGame(change));
        for (const std::string& line : DescribeSelf(Bytes(file), ReadSelf(Bytes(file)))) {
            CHECK(HasLine(lines, "  " + line));
        }
    }
    CHECK(HasLine(FolderReport(VariantGame("a digest that is not the one of its contents")),
                  "  embedded digest " + std::string(64, 'e') + ", not the one of its contents"));
    // A registered file needs no description: its hash says it all.
    CHECK(!Has(Joined(FolderReport(LabGame(build))), "  segment 0 "));
}

void NoGameData() {
    const Files game = Overlay(VariantGame(), {{"sce_module/libc.prx", Changed(MakeSpec("some module", kSdk, true), kCodeByte)}});
    for (const std::vector<std::string>& lines : {FolderReport(game), PackageReport(game)}) {
        const std::string report = Joined(lines);
        CHECK(report.size() < (32u << 10));
        for (const char* contents : {"made-up", "signed by", "some module", "ORBI", "PSMP", "button atlas", "trophies of"}) {
            CHECK(!Has(report, contents));
        }
        // Long runs of hex digits are hashes, never bytes of a file.
        size_t run = 0, hashes = 0, other = 0;
        for (const char c : report) {
            if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) {
                ++run;
                continue;
            }
            hashes += run == 64;
            other += run > 16 && run != 64;
            run = 0;
        }
        CHECK(hashes > 10 && other == 0);
    }
}

void SameReportOnBothPlatforms() {
    const GameBuild& build = LabBuild(kEurope100);
    const Files game = WithEboot(LabGame(build), Pack(MakeSpec(kReferenceName, kSdk, false)).file);
    std::vector<std::string> folder = FolderReport(game), package = PackageReport(game);
    // scripts\game_report.py --structure prints the same lines.
    for (const char* line :
         {"eboot.bin: 2143 bytes, SHA-256 1020d0c0e463c18d8708edee6093e6c727d4cb5559c24b6247e67e95c8ed480f",
          "  canonical identity (13S-CANON-EXE-V1): 6dc4b33d2196d5c349e15ab9f9d8b6e2a1a03f6b18820c76e8005a1f7c28e9e1", "  recognized as: unknown",
          "  compatibility unknown: code or data the loader uses is no supported executable's", "  SDK version 0x7008001",
          "  embedded digest 91ecea12156cceef7723c628f52bc4ba364639650960756dde3b561db925945a, the one of its contents",
          "  segment 0 LOAD 0x1, flags 0x5, address 0x0, file 0x100, memory 0x100, SHA-256 "
          "8027ab556bc53fc26eeaecb7896d1dca4443930cabff43fb6043d9ab0c3f8e28",
          "  segment 3 PROCPARAM 0x61000001, flags 0x4, address 0x8000, file 0x58, memory 0x58, SHA-256 "
          "860ace1e1cc18cf2ac43e14f26cf7c9251fc118fd780d5cc6bacb1267a04e9dd",
          "  segment 8 COMMENT 0x6fffff00, flags 0x0, address 0x0, file 0xf, memory 0x0, SHA-256 "
          "0261218af08a99027909f5f8234ffa1d3650a780a8f0a5ef7a01289b0e56ef4e, never loaded",
          "  segment 9 LIBVERSION 0x6fffff01, flags 0x0, address 0x0, file 0x10, memory 0x0, never loaded"}) {
        CHECK(HasLine(folder, line));
        CHECK(HasLine(package, line));
    }
    for (std::vector<std::string>* lines : {&folder, &package}) {
        lines->erase(std::find_if(lines->begin(), lines->end(), [](const std::string& line) { return line.starts_with("Files: "); }), lines->end());
        std::erase_if(*lines, [](const std::string& line) { return line.starts_with("  source: "); });
    }
    CHECK(folder.size() > 30 && folder == package);
}

void OnlyThisIssue() {
    const std::string program = "tsr-executable-identity-tests", runner = Read(SourceFolder() / "tools" / "test.ps1");
    const size_t begin = runner.find("$issues = @("), end = runner.find("\n)", begin);
    CHECK(begin != std::string::npos && end != std::string::npos);
    const std::string issues = runner.substr(begin, end - begin);
    size_t entries = 0;
    for (size_t at = issues.find("Number = "); at != std::string::npos;) {
        const size_t next = issues.find("Number = ", at + 1);
        const std::string entry = issues.substr(at, next == std::string::npos ? next : next - at);
        const bool four = entry.starts_with("Number = 4;");
        entries += four;
        CHECK(Has(entry, "'" + program + "'") == four);
        CHECK(!four || entry.find("'tsr-") == entry.rfind("'tsr-"));
        at = next;
    }
    CHECK(entries == 1);
    CHECK(Has(runner, "'" + program + "'),"));
    const std::string linux_build = Read(SourceFolder() / "tools" / "build.sh");
    const size_t list = linux_build.find("linux_tests=(");
    CHECK(list != std::string::npos && Has(linux_build.substr(list, linux_build.find("\n)", list) - list), "    " + program));
    CHECK(Has(Read(SourceFolder() / "CMakeLists.txt"), "tsr_add_test(" + program + " tests/executable_identity_tests.cpp"));
}

// ------------------------------------------------------------- counter-proofs ---

bool Within(const Ranges& ranges, size_t at) {
    return std::any_of(ranges.begin(), ranges.end(), [&](const auto& range) { return range.first <= at && at < range.second; });
}

// No byte the loader takes can change unnoticed, and a file is accepted only with the same loaded contents.
void EveryByte() {
    const GameBuild& build = LabBuild(kEurope100);
    const Packed packed = Pack(EbootSpec(build));
    const std::string loaded = LoadedContents(packed.file);
    size_t accepted = 0, refused = 0, wrong = 0;
    for (size_t at = 0; at < packed.file.size(); ++at) {
        for (const int mask : {0x01, 0x80}) {
            std::string file = packed.file;
            file[at] = static_cast<char>(file[at] ^ mask);
            const bool taken = Identify(file, build).accepted();
            ++(taken ? accepted : refused);
            if (taken ? Within(packed.loaded, at) || LoadedContents(file) != loaded : Within(packed.unused, at)) {
                ++wrong;
                std::printf("byte %zu changed by 0x%02x: %s\n", at, mask, taken ? "accepted" : "refused");
            }
        }
    }
    CHECK(wrong == 0);
    CHECK(accepted > 600 && refused > 1500);
}

using Policy = std::function<bool(const std::string& file)>;

std::vector<const Sample*> Mistakes(const std::vector<Sample>& samples, const Policy& accepts) {
    std::vector<const Sample*> wrong;
    for (const Sample& sample : samples) {
        if (accepts(sample.eboot) != Accepted(sample.kind)) {
            wrong.push_back(&sample);
        }
    }
    return wrong;
}

bool Names(const std::vector<const Sample*>& samples, std::string_view what) {
    return std::any_of(samples.begin(), samples.end(), [&](const Sample* sample) { return sample->what == what; });
}

// Each shortcut that would have been simpler gives a wrong answer for one of the files above.
void WeakerPolicies() {
    const GameBuild& build = LabBuild(kEurope101);
    const std::string own = LabEboot(build);
    const std::vector<Sample> samples = Samples(build);
    const auto segment = [](const std::string& file, size_t index) {
        const SelfImage image = ReadSelf(Bytes(file));
        if (index >= image.headers.size()) {
            return std::string();
        }
        const ProgramHeader& p = image.headers[index];
        return std::string(reinterpret_cast<const char*>(image.elf.data()) + p.offset, static_cast<size_t>(p.filesz));
    };
    const auto all_but_sdk = [&](const std::string& file) {
        std::string data = segment(file, 2), rest;
        for (const size_t index : {0, 1, 4, 5, 7}) {
            rest += segment(file, index);
        }
        return rest + (data.size() < 20 ? data : data.erase(16, 4));
    };
    const std::vector<const Sample*> divergent = Mistakes(samples, [&](const std::string& file) { return Identify(file, build).accepted(); });
    for (const Sample* sample : divergent) {
        PrintDivergence("counter-proof: weaker checks", build, *sample, Identify(sample->eboot, build));
    }
    CHECK(divergent.size() == 0);

    const struct {
        const char *name, *caught_by;
        Policy accepts;
    } weaker[] = {
        {"TITLE_ID, version and modules alone", kCodeByte, [](const std::string&) { return true; }},
        {"the same size", kCodeByte, [&](const std::string& file) { return file.size() == own.size(); }},
        {"any readable executable", kCodeByte, [](const std::string& file) { return ReadSelf(Bytes(file)).state == SelfState::kWhole; }},
        {"the same code", kDataByte, [&](const std::string& file) { return segment(file, 0) == segment(own, 0); }},
        {"the same code and data", kConstantsByte,
         [&](const std::string& file) { return segment(file, 0) + segment(file, 2) == segment(own, 0) + segment(own, 2); }},
        {"everything but the SDK version", kSdkVersion, [&](const std::string& file) { return all_but_sdk(file) == all_but_sdk(own); }},
        {"any build's executable", kAnotherBuild, [&](const std::string& file) { return Identify(file, build).build != nullptr; }},
        {"SHA-256 alone", kSameSizeComment,
         [&](const std::string& file) { return Identify(file, build).exact && Identify(file, build).accepted(); }},
    };
    for (const auto& [name, caught_by, accepts] : weaker) {
        const std::vector<const Sample*> wrong = Mistakes(samples, accepts);
        if (!Names(wrong, caught_by)) {
            std::printf("the sample \"%s\" does not tell \"%s\" from the real check, %zu others do\n", caught_by, name, wrong.size());
        }
        CHECK(wrong.size() > 0);
        CHECK(Names(wrong, caught_by));
    }
}

// The tables alone decide: with a hash or an identity more or less the answers change.
void TablesDecide() {
    const std::string unknown = LabEboot(LabBuild(kEurope100), kCodeByte), repackaged = LabEboot(LabBuild(kEurope100), kSameSizeComment);
    const std::string sha256 = Sha256(unknown), canonical = Canonical(unknown);
    const char* const hashes[] = {sha256.c_str()};
    const auto kind = [](const std::string& file, const std::function<void(GameBuild&)>& edit) {
        std::vector<GameBuild> builds(Labs().begin(), Labs().end());
        GameBuild* build = nullptr;
        for (GameBuild& candidate : builds) {
            build = BuildKey(candidate) == kEurope100 ? &candidate : build;
        }
        edit(*build);
        return Identify(file, *build, builds).kind;
    };
    const auto nothing = [](GameBuild&) {};
    CHECK(kind(unknown, nothing) == FileKind::kUnknown);
    CHECK(kind(unknown, [&](GameBuild& build) { build.alternate_eboots = hashes; }) == FileKind::kKnownVariant);
    CHECK(kind(unknown, [&](GameBuild& build) { build.eboot_canonical_sha256 = canonical.c_str(); }) == FileKind::kEquivalent);
    CHECK(kind(repackaged, nothing) == FileKind::kEquivalent);
    CHECK(kind(repackaged, [](GameBuild& build) { build.eboot_canonical_sha256 = ""; }) == FileKind::kUnknown);
    CHECK(kind(LabEboot(LabBuild(kEurope100)), [](GameBuild& build) { build.eboot_canonical_sha256 = ""; }) == FileKind::kOfficial);
    // A file without a canonical identity never matches a build without one.
    CHECK(kind("not an executable", [](GameBuild& build) { build.eboot_canonical_sha256 = ""; }) == FileKind::kUnsupportedFormat);
}

// The SDK version of the older firmware is a registered packaging of one build and a change of the loaded data for the rest.
void OlderFirmware() {
    for (const GameBuild& build : Labs()) {
        const std::string key = BuildKey(build), older = LabEboot(build, 1), changed = LabEboot(build, kSdkVersion);
        const FileKind kind = key == kEurope101 ? FileKind::kKnownVariant : key == kUsa101 ? FileKind::kOtherBuild : FileKind::kUnknown;
        CHECK(older != LabEboot(build) && older != changed);
        const Files game = LabGame(build);
        for (const Sample& sample : {Sample{"the older firmware's SDK version", older, kind}, Sample{kSdkVersion, changed, FileKind::kUnknown}}) {
            const FileIdentity found = Identify(sample.eboot, build);
            CHECK(Is(found, sample.kind, sample.what) && found.accepted() == Accepted(sample.kind));
            CHECK(found.exact == (sample.kind != FileKind::kUnknown));
            const Port port;
            const fs::path source = port.Source("game", WithEboot(game, sample.eboot));
            if (Accepted(sample.kind)) {
                CHECK(Expect(LabInstall(port, kFolder, source, kBase), Status::kInstalled));
                CHECK(LabReady(port, build));
            } else {
                CHECK(ReportAgrees(Refused(port, kFolder, source, kBase, ExpectedStatus(sample.kind, kFolder)).diagnostics, sample.kind));
            }
        }
    }
}

void EverySample() {
    for (const GameBuild& build : Labs()) {
        const std::string sfo = GameSfo(build);
        for (const Sample& sample : Samples(build)) {
            const FileIdentity found = Identify(sample.eboot, build);
            const GameCheck check = CheckExecutable(found, build, Labs());
            const std::vector<std::string> report = DiagnoseUnsupportedBuild(NamedSource({{"eboot.bin", sample.eboot}}, "eboot.bin"), sfo, Labs()).lines;
            const bool decided = found.kind == sample.kind && found.accepted() == Accepted(sample.kind) &&
                                 (check.state == GameFileState::kValid) == Accepted(sample.kind);
            const bool reported = ReportAgrees(report, sample.kind) &&
                                  LineStarting(report, kCompatibility).starts_with("  compatibility proven") == Accepted(sample.kind);
            if (!decided || !reported) {
                PrintDivergence("every sample for every build", build, sample, found, report);
            }
            CHECK(decided);
            CHECK(reported);
        }
    }
}

// The kind a sample has to have, by comparing bytes and plans with those of the registered files and nothing else.
FileKind PlannedKind(const GameBuild& build, const Sample& sample) {
    bool foreign = false, equivalent = false;
    for (const GameBuild& other : Labs()) {
        for (size_t i = 0; i <= other.alternate_eboots.size(); ++i) {
            const Spec spec = EbootSpec(other, i);
            const bool own = &other == &build, same_file = Pack(spec).file == sample.eboot;
            if (own && same_file) {
                return i ? FileKind::kKnownVariant : FileKind::kOfficial;
            }
            const bool same_contents = PlannedContents(spec) == sample.planned;
            equivalent |= own && same_contents;
            foreign |= !own && (same_file || same_contents);
        }
    }
    return equivalent ? FileKind::kEquivalent : foreign ? FileKind::kOtherBuild : FileKind::kUnknown;
}

bool SampleHolds(const GameBuild& build, const Sample& sample) {
    const FileKind planned = PlannedKind(build, sample);
    const bool damaged = sample.planned.empty() && planned == FileKind::kUnknown;
    return damaged ? !Accepted(sample.kind) && sample.kind != FileKind::kOtherBuild : sample.kind == planned;
}

void SamplesHold() {
    for (const GameBuild& build : Labs()) {
        std::map<std::string, std::string> files;
        std::set<std::string> names;
        for (const Sample& sample : Samples(build)) {
            const bool holds = SampleHolds(build, sample);
            if (!holds) {
                std::printf("the sample \"%s\" of %s is called %s, but its bytes make it %s\n", sample.what.c_str(), build.label,
                            FileKindName(sample.kind), FileKindName(PlannedKind(build, sample)));
            }
            CHECK(holds);
            const auto [first, added] = files.emplace(sample.eboot, sample.what);
            if (!added) {
                std::printf("the samples \"%s\" and \"%s\" of %s are the same file\n", first->second.c_str(), sample.what.c_str(), build.label);
            }
            CHECK(added);
            CHECK(names.insert(sample.what).second);
        }
    }
}

void WrongExpectations() {
    const GameBuild& build = LabBuild(kEurope101);
    const Policy real = [&](const std::string& file) { return Identify(file, build).accepted(); };
    for (const auto& [what, wrong] : {std::pair(kOtherPackaging, FileKind::kUnknown), std::pair(kSameSizeComment, FileKind::kUnknown),
                                      std::pair(kSdkVersion, FileKind::kEquivalent), std::pair(kAnotherBuild, FileKind::kOfficial)}) {
        std::vector<Sample> samples = Samples(build);
        const auto sample = std::find_if(samples.begin(), samples.end(), [&](const Sample& candidate) { return candidate.what == what; });
        CHECK(sample != samples.end() && SampleHolds(build, *sample) && Mistakes(samples, real).empty());
        sample->kind = wrong;
        CHECK(!SampleHolds(build, *sample));
        const std::vector<const Sample*> divergent = Mistakes(samples, real);
        CHECK(divergent.size() == 1 && Names(divergent, what));
    }
}

const Scenario kScenarios[] = {
    {1, "all nine builds", NineBuilds},
    {2, "Europe 1.00", EuropeanBase},
    {3, "Europe 1.01", EuropeanUpdate},
    {4, "Europe 1.01, the other packaging", EuropeanAlternate},
    {5, "USA 1.00", AmericanBase},
    {6, "USA 1.01", AmericanUpdate},
    {7, "one executable for two regions", SharedIdentity},
    {8, "every build's executable as every other build's", WrongRegion},
    {9, "an unknown executable", UnknownExecutable},
    {10, "the hash reported in issue 4", ReportedHash},
    {11, "the size reported in issue 4", ReportedSize},
    {12, "the modules reported in issue 4", ReportedModules},
    {13, "the same executable", IdenticalFile},
    {14, "an executable proven equivalent", ProvenEquivalent},
    {15, "packaging differences", PackagingDifferences},
    {16, "changed code", CodeChange},
    {17, "changed data", DataChange},
    {18, "changed information for the loader", LoaderInformation},
    {19, "cut off at every length", Truncated},
    {20, "an empty file", Empty},
    {21, "incomplete, damaged and unsupported files", BrokenStructure},
    {22, "metadata of another build", WrongMetadata},
    {23, "files of every kind", UnrecognizedVariant},
    {24, "the same identity on Windows and Linux", SameOnEveryPlatform},
    {25, "installing packages", PackageInstall},
    {26, "installing folders, and one policy for every way in", FolderInstall},
    {27, "folders with the update applied", ConsolidatedInstall},
    {28, "reinstalling", Reinstall},
    {29, "the European update over its base", UpdateOverBase},
    {30, "another region's update", UpdateOfOtherRegion},
    {31, "an unusable European base", IncompatibleBase},
    {32, "the previous installation after a refusal", PreviousInstallKept},
    {33, "cancelling", Cancelled},
    {34, "rolling back", RolledBack},
    {35, "the player's files", OriginalsKept},
    {36, "an installation of an earlier version", OlderInstallation},
    {37, "an existing marker", ExistingMarker},
    {38, "an outdated marker or image", OutdatedMarker},
    {39, "a replaced executable", ReplacedExecutable},
    {40, "a change of the same size and time", SameSizeSameTime},
    {41, "another variant's boot image", ForeignBootImage},
    {42, "identified again every time", Revalidated},
    {43, "the code build key", CodeKeys},
    {44, "Skip Intro", SkipIntro},
    {45, "Exit Game", ExitGame},
    {46, "Render Resolution", RenderResolution},
    {47, "save thumbnails", SaveThumbnails},
    {48, "changed fingerprints", ChangedFingerprints},
    {49, "no feature without a known build", NothingWithoutBuild},
    {50, "modules are still checked", ModulesStillChecked},
    {51, "the version in the report", VersionReported},
    {52, "the hashes in the report", HashesReported},
    {53, "the reason in the report", ReasonsReported},
    {54, "nothing personal in the report", NothingPersonal},
    {55, "what differs in an unknown variant", VariantReport},
    {56, "no game data in the report", NoGameData},
    {57, "the same report on Windows and Linux", SameReportOnBothPlatforms},
    {58, "issue 4 runs this program alone", OnlyThisIssue},
    {59, "counter-proof: every byte of an executable", EveryByte},
    {60, "counter-proof: weaker checks", WeakerPolicies},
    {61, "counter-proof: the tables decide", TablesDecide},
    {62, "the older firmware's SDK version", OlderFirmware},
    {63, "every sample for every build", EverySample},
    {64, "the samples are what they are called", SamplesHold},
    {65, "counter-proof: wrong expectations", WrongExpectations},
};

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IOLBF, 1 << 12);
    return RunScenarios("executable identity", kScenarios);
}
