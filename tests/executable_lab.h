// Made-up PS4 executables and modules that the real boot image builder accepts, the supported builds with their
// identities, and whole games of them. Nothing here comes from the game.
#pragma once

#include "install_fixture.h"

#include "executable_identity.h"

namespace lab {

using namespace fixture;
using namespace tsr;

inline std::span<const uint8_t> Bytes(std::string_view data) { return {reinterpret_cast<const uint8_t*>(data.data()), data.size()}; }

template <typename T> inline T ValueAt(const std::string& data, size_t at) {
    T value;
    std::memcpy(&value, data.data() + at, sizeof(T));
    return value;
}
template <typename T> inline void SetValue(std::string& data, size_t at, T value) { std::memcpy(data.data() + at, &value, sizeof(T)); }

inline fs::path SourceFolder() { return PathFromUtf8(TSR_SOURCE_DIR); }

// ------------------------------------------------------- made-up executables ---

inline constexpr uint32_t kLoad = 1, kDynamic = 2, kInterp = 3, kNote = 4, kTls = 7;
inline constexpr uint32_t kRelro = 0x61000010, kLinking = 0x61000000, kProcParam = 0x61000001, kModuleParam = 0x61000002;
inline constexpr uint32_t kComment = 0x6fffff00, kVersions = 0x6fffff01;
inline constexpr uint32_t kSdk = 0x07008001, kOlderSdk = 0x05050001, kUnregisteredSdk = 0x04508001;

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

inline std::string Fixed(std::string text, size_t size) {
    text.resize(size);
    return text;
}

inline size_t Aligned(size_t at) { return (at + 15) & ~size_t(15); }

inline std::string RawSha256(std::string_view data) {
    const std::vector<uint8_t> digest = FromHex(Sha256(data));
    return std::string(digest.begin(), digest.end());
}

inline Packed Pack(const Spec& spec) {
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
inline Spec MakeSpec(const std::string& name, uint32_t sdk, bool module) {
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

inline size_t IndexOf(const Spec& spec, uint32_t type, size_t skip = 0) {
    for (size_t i = 0; i < spec.parts.size(); ++i) {
        if (spec.parts[i].type == type && !skip--) {
            return i;
        }
    }
    throw std::runtime_error("no such part");
}
inline Part& PartOf(Spec& spec, uint32_t type, size_t skip = 0) { return spec.parts[IndexOf(spec, type, skip)]; }
inline void Drop(Spec& spec, uint32_t type) { spec.parts.erase(spec.parts.begin() + std::ptrdiff_t(IndexOf(spec, type))); }

struct Change {
    const char* what;
    void (*apply)(Spec& spec);
};

inline constexpr char kSameSizeComment[] = "another build comment of the same size", kCodeByte[] = "one byte of code", kDataByte[] = "one byte of data";
inline constexpr char kConstantsByte[] = "one byte of constants", kSdkVersion[] = "the SDK version", kOtherPackaging[] = "its other packaging";
inline constexpr char kAnotherBuild[] = "another build's";

// What a packer can write differently around the same segments.
inline const Change kPackagingChanges[] = {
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
inline const LoadedChange kLoadedChanges[] = {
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

inline Spec Applied(Spec spec, const Change& change) {
    change.apply(spec);
    return spec;
}
inline std::string Changed(const Spec& spec, const Change& change) { return Pack(Applied(spec, change)).file; }

inline std::string Changed(const Spec& spec, std::string_view what) {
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

inline std::string Canonical(std::string_view file) { return CanonicalIdentityOf(Bytes(file), ReadSelf(Bytes(file))).sha256; }

// Everything the boot image builder can read of a file, taken from its headers here and not by the identity.
inline std::string LoadedContents(std::string_view file) {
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
inline size_t EntryOf(const std::string& file, size_t header) {
    const size_t end = 32 + size_t(ValueAt<uint16_t>(file, 24)) * 32;
    for (size_t at = 32; at < end; at += 32) {
        const uint64_t flags = ValueAt<uint64_t>(file, at);
        if ((flags & 0x800) && (flags >> 20 & 4095) == header) {
            return at;
        }
    }
    throw std::runtime_error("the segment is not stored");
}
inline size_t ElfOf(const std::string& file) { return 32 + size_t(ValueAt<uint16_t>(file, 24)) * 32; }
inline size_t HeaderOf(const std::string& file, uint32_t type) {
    const size_t elf = ElfOf(file), count = ValueAt<uint16_t>(file, elf + 56);
    for (size_t i = 0; i < count; ++i) {
        if (ValueAt<uint32_t>(file, elf + 64 + i * 56) == type) {
            return i;
        }
    }
    throw std::runtime_error("no such program header");
}

// ------------------------------------------------------------ the nine builds ---

inline Spec EbootSpec(const GameBuild& build, size_t packaging = 0) {
    return MakeSpec(RealBuild(build).eboot_sha256, packaging ? kOlderSdk : kSdk, false);
}
inline std::string LabEboot(const GameBuild& build, size_t packaging = 0) { return Pack(EbootSpec(build, packaging)).file; }
inline std::string LabEboot(const GameBuild& build, std::string_view change) { return Changed(EbootSpec(build), change); }

inline Files LabModules(const GameBuild& build) {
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

inline std::span<const GameBuild> Labs() {
    static const Lab lab;
    return lab.builds();
}

inline const GameBuild& Find(std::span<const GameBuild> builds, std::string_view key) {
    for (const GameBuild& build : builds) {
        if (BuildKey(build) == key) {
            return build;
        }
    }
    throw std::runtime_error("no build " + std::string(key));
}
inline const GameBuild& LabBuild(std::string_view key) { return Find(Labs(), key); }

inline FileIdentity Identify(std::string_view file, const GameBuild& named, std::span<const GameBuild> builds = Labs()) {
    return IdentifyExecutable(Bytes(file), &named, named.title_id, builds);
}

// ------------------------------------------------------------- games and ports ---

inline Files WithEboot(Files game, const std::string& eboot) {
    game["eboot.bin"] = eboot;
    return game;
}
inline Files LabGame(const GameBuild& build) {
    return WithEboot(Overlay(CompleteGame(Build(BuildKey(build))), LabModules(build)), LabEboot(build));
}
inline Files LabUpdate(const GameBuild& build) {
    const Files files = WithEboot(UpdateAlone(Build(BuildKey(build))), LabEboot(build));
    return build.update_modules ? Overlay(files, LabModules(build)) : files;
}

inline fs::path Put(const Port& port, InstallSource from, const std::string& name, const Files& files) {
    if (from == InstallSource::kFolder) {
        return port.Source(name, files);
    }
    const fs::path package = port.temp() / "player" / (name + ".pkg");
    Write(package, FakePackage(files));
    return package;
}

inline InstallHooks Replacing() {
    InstallHooks hooks;
    hooks.replace_active = true;
    return hooks;
}

// Installs with the real boot image builder and keeps what Expect tells about an unexpected result.
inline InstallResult FollowedInstall(const Port& port, InstallSource from, const fs::path& path, InstallHooks hooks, std::span<const GameBuild> builds) {
    InstallTrace trace;
    trace.stage = "before the first phase";
    hooks.phase = [&trace, phase = hooks.phase](const char* name) {
        trace.stage = name;
        if (phase) {
            phase(name);
        }
    };
    hooks.build_image = [&trace, build = hooks.build_image](const fs::path& app0, const fs::path& image) {
        const std::string error = build ? build(app0, image) : BuildBootImage(app0, image);
        if (!error.empty()) {
            trace.files = StateOfFiles(app0);
        }
        return error;
    };
    const InstallResult result = InstallGame(from, path, port.roots(), hooks, builds);
    const std::string sfo = from == InstallSource::kFolder ? Read(path / "sce_sys" / "param.sfo") : std::string();
    trace.source = from == InstallSource::kPackage
                       ? "package, " + result.recognition
                       : "game folder, " + SfoString(sfo, "TITLE_ID") + " APP_VER " + SfoString(sfo, "APP_VER") + " VERSION " + SfoString(sfo, "VERSION");
    trace.status = result.status;
    trace.detail = result.detail;
    last_install = std::move(trace);
    return result;
}

inline InstallResult LabInstall(const Port& port, InstallSource from, const fs::path& path, PackageKind kind = PackageKind::kAny, InstallHooks hooks = {}) {
    hooks.expected = kind;
    return FollowedInstall(port, from, path, std::move(hooks), Labs());
}

inline GameCheck LabCheck(const Port& port, const GameBuild& build) { return CheckGameFiles(port.Paths(build), Labs()); }
inline bool LabReady(const Port& port, const GameBuild& build) {
    const GameCheck check = LabCheck(port, build);
    return check.state == GameFileState::kValid && check.build == &build;
}
inline bool LabHolds(const Port& port, const GameBuild& build, const Files& files) {
    Files installed = ReadTree(port.Paths(build).app0);
    return LabReady(port, build) && installed.erase(kPreparedMarker) == 1 && installed == files;
}

inline void Prepare(const Port& port, const GameBuild& build, const Files& files) {
    const fs::path source = port.Source("installed " + BuildKey(build), files);
    REQUIRE(Expect(LabInstall(port, InstallSource::kFolder, source, PackageKind::kAny, Replacing()), InstallStatus::kInstalled));
    REQUIRE(LabHolds(port, build, files));
    Remove(source);
}
inline void Prepare(const Port& port, const GameBuild& build) { Prepare(port, build, LabGame(build)); }

// Refused, cancelled or failed: the player's files, the installed games and the settings are as they were.
inline InstallResult Refused(const Port& port, InstallSource from, const fs::path& path, PackageKind kind, InstallStatus status,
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

} // namespace lab
