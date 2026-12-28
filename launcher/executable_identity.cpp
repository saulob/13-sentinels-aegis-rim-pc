#include "executable_identity.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <system_error>
#include <utility>

#include "crypto.h"
#include "game_files.h"
#include "game_profile.h"
#include "install_fs.h"

namespace tsr {
namespace {

using Bytes = std::span<const uint8_t>;

constexpr uint32_t kLoad = 1, kDynamic = 2, kInterp = 3, kNote = 4, kTls = 7;
constexpr uint32_t kDynlibData = 0x61000000, kProcParam = 0x61000001, kModuleParam = 0x61000002, kRelro = 0x61000010;
constexpr uint32_t kEhFrame = 0x6474e550, kComment = 0x6fffff00, kLibraryVersion = 0x6fffff01;
constexpr uint64_t kMaxImage = 512ull << 20;
constexpr size_t kSelfHeader = 32, kSelfEntry = 32, kElfHeader = 64, kProgramHeader = 56;
constexpr uint64_t kBlocked = 0x800, kEncrypted = 2, kCompressed = 8;
constexpr uint8_t kSelfMagic[] = {'O', 0x15, '=', 0x1d};
constexpr uint8_t kElfIdent[] = {0x7f, 'E', 'L', 'F', 2, 1, 1};

struct Refusal : std::runtime_error {
    Refusal(SelfState why, const std::string& text) : std::runtime_error(text), state(why) {}
    SelfState state;
};

std::string Hex(uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(value));
    return text;
}

std::string HexText(const uint8_t (&digest)[32]) {
    static const char digits[] = "0123456789abcdef";
    std::string hex;
    for (const uint8_t byte : digest) {
        hex += digits[byte >> 4];
        hex += digits[byte & 15];
    }
    return hex;
}

std::string Sha256Text(Bytes data) {
    uint8_t digest[32];
    return crypto::Sha256(data.data(), data.size(), digest) ? HexText(digest) : std::string();
}

Bytes Part(Bytes data, uint64_t offset, uint64_t length) {
    if (offset > data.size() || length > data.size() - offset) {
        throw Refusal(SelfState::kIncomplete, "out of bounds: " + Hex(offset) + "+" + Hex(length) + " / " + Hex(data.size()));
    }
    return data.subspan(static_cast<size_t>(offset), static_cast<size_t>(length));
}

template <typename T> T Value(Bytes data, uint64_t offset) {
    T value;
    std::memcpy(&value, Part(data, offset, sizeof(T)).data(), sizeof(T));
    return value;
}

bool NeverLoaded(const ProgramHeader& p) { return p.type == kComment || p.type == kLibraryVersion; }
bool Loadable(const ProgramHeader& p) { return p.type == kLoad || p.type == kRelro; }
bool Required(const ProgramHeader& p) { return Loadable(p) || p.type == kDynamic || p.type == kProcParam; }

void Parse(Bytes file, SelfImage& image) {
    if (file.empty()) {
        throw Refusal(SelfState::kIncomplete, "the file is empty");
    }
    if (file.size() < sizeof(kSelfMagic) || std::memcmp(file.data(), kSelfMagic, sizeof(kSelfMagic)) != 0) {
        throw Refusal(SelfState::kUnsupportedFormat, "expected PS4 SELF");
    }
    const uint16_t count = Value<uint16_t>(file, 24);
    const uint64_t base = kSelfHeader + uint64_t(count) * kSelfEntry;
    const Bytes elf = Part(file, base, kElfHeader);
    if (std::memcmp(elf.data(), kElfIdent, sizeof(kElfIdent)) != 0 || Value<uint16_t>(elf, 18) != 62) {
        throw Refusal(SelfState::kUnsupportedFormat, "expected little-endian x86-64 ELF");
    }
    image.entry = Value<uint64_t>(elf, 24);
    const uint64_t phoff = Value<uint64_t>(elf, 32);
    const uint16_t phentsize = Value<uint16_t>(elf, 54), phnum = Value<uint16_t>(elf, 56);
    if (phentsize != kProgramHeader || phnum == 0 || phnum >= 256 || phoff > kMaxImage) {
        throw Refusal(SelfState::kCorrupted, "unsupported program headers");
    }
    const uint64_t header_end = phoff + uint64_t(phnum) * kProgramHeader;
    const Bytes head = Part(file, base, std::max<uint64_t>(header_end, kElfHeader));
    uint64_t end = head.size();
    for (uint16_t i = 0; i < phnum; ++i) {
        const Bytes at = Part(head, phoff + uint64_t(i) * kProgramHeader, kProgramHeader);
        const ProgramHeader p{Value<uint32_t>(at, 0),  Value<uint32_t>(at, 4),  Value<uint64_t>(at, 8),  Value<uint64_t>(at, 16),
                              Value<uint64_t>(at, 24), Value<uint64_t>(at, 32), Value<uint64_t>(at, 40), Value<uint64_t>(at, 48)};
        if (p.offset > kMaxImage || p.filesz > kMaxImage - p.offset) {
            throw Refusal(SelfState::kCorrupted, "image exceeds 512 MiB limit");
        }
        end = std::max(end, p.offset + p.filesz);
        image.headers.push_back(p);
    }
    image.elf.assign(static_cast<size_t>(end), 0);
    std::memcpy(image.elf.data(), head.data(), static_cast<size_t>(header_end));

    std::vector<std::pair<uint64_t, uint64_t>> covered{{0, header_end}};
    std::vector<bool> mapped(phnum);
    for (uint16_t i = 0; i < count; ++i) {
        const Bytes entry = Part(file, kSelfHeader + uint64_t(i) * kSelfEntry, kSelfEntry);
        const uint64_t flags = Value<uint64_t>(entry, 0), offset = Value<uint64_t>(entry, 8);
        const uint64_t size = Value<uint64_t>(entry, 16), memory = Value<uint64_t>(entry, 24);
        if (!(flags & kBlocked)) {
            continue;
        }
        if (flags & (kEncrypted | kCompressed)) {
            throw Refusal(SelfState::kUnsupportedFormat, "encrypted/compressed SELF segment is unsupported");
        }
        const uint64_t index = (flags >> 20) & 4095;
        if (index >= phnum) {
            throw Refusal(SelfState::kCorrupted, "invalid segment index");
        }
        const ProgramHeader& p = image.headers[index];
        if (size != p.filesz || size != memory) {
            throw Refusal(SelfState::kCorrupted, "unsupported blocked segment layout");
        }
        if (mapped[index]) {
            throw Refusal(SelfState::kCorrupted, "segment " + std::to_string(index) + " is there twice");
        }
        mapped[index] = true;
        const Bytes data = Part(file, offset, size);
        if (!data.empty()) {
            std::memcpy(image.elf.data() + p.offset, data.data(), data.size());
        }
        covered.emplace_back(p.offset, p.offset + size);
    }
    for (size_t i = 0; i < phnum; ++i) {
        const ProgramHeader& p = image.headers[i];
        const bool present = !p.filesz || std::any_of(covered.begin(), covered.end(), [&](const auto& range) {
            return range.first <= p.offset && p.offset + p.filesz <= range.second;
        });
        if (!present && Required(p)) {
            throw Refusal(SelfState::kIncomplete, "required segment " + std::to_string(i) + " is unavailable");
        }
        image.present.push_back(present);
    }
}

// What the SELF header declares plus the library version list, which follows it and which no segment entry covers.
uint64_t DeclaredSize(Bytes file, const SelfImage& image) {
    uint64_t size = Value<uint64_t>(file, 16);
    for (size_t i = 0; size <= file.size() && i < image.headers.size(); ++i) {
        size += !image.present[i] && NeverLoaded(image.headers[i]) ? image.headers[i].filesz : 0;
    }
    return size;
}

std::string LayoutProblem(const SelfImage& image) {
    bool dynamic = false, data = false;
    for (size_t i = 0; i < image.headers.size(); ++i) {
        const ProgramHeader& p = image.headers[i];
        const std::string segment = "segment " + std::to_string(i);
        if (!image.present[i] && !NeverLoaded(p)) {
            return segment + " is not in the file";
        }
        dynamic |= p.type == kDynamic;
        data |= p.type == kDynlibData;
        if (!Loadable(p)) {
            continue;
        }
        if (p.filesz > p.memsz || p.vaddr > kMaxImage || p.memsz > kMaxImage - p.vaddr) {
            return segment + " does not fit in the image";
        }
        for (size_t j = 0; j < i; ++j) {
            const ProgramHeader& other = image.headers[j];
            if (Loadable(other) && p.vaddr < other.vaddr + other.memsz && other.vaddr < p.vaddr + p.memsz) {
                return "segments " + std::to_string(j) + " and " + std::to_string(i) + " overlap";
            }
        }
    }
    return dynamic && data ? "" : "it has no dynamic linking data";
}

const char* TypeName(uint32_t type) {
    switch (type) {
    case kLoad: return "LOAD";
    case kDynamic: return "DYNAMIC";
    case kInterp: return "INTERP";
    case kNote: return "NOTE";
    case kTls: return "TLS";
    case kRelro: return "RELRO";
    case kProcParam: return "PROCPARAM";
    case kModuleParam: return "MODULEPARAM";
    case kDynlibData: return "DYNLIBDATA";
    case kEhFrame: return "EH_FRAME";
    case kComment: return "COMMENT";
    case kLibraryVersion: return "LIBVERSION";
    default: return "other";
    }
}

// The SHA-256 the file carries in its extended information, and whether it is the one of the ELF it holds.
std::string EmbeddedDigest(Bytes file, const SelfImage& image) {
    if (image.state != SelfState::kWhole || DeclaredSize(file, image) != file.size()) {
        return {};
    }
    const uint64_t base = kSelfHeader + uint64_t(Value<uint16_t>(file, 24)) * kSelfEntry;
    const uint64_t headers_end = base + Value<uint64_t>(file, base + 32) + image.headers.size() * kProgramHeader;
    const uint64_t stored_at = ((headers_end + 15) & ~uint64_t(15)) + 32;
    uint8_t stored[32];
    if (stored_at + sizeof(stored) > file.size()) {
        return {};
    }
    std::memcpy(stored, file.data() + stored_at, sizeof(stored));

    std::vector<uint8_t> elf = image.elf;
    uint64_t tail = Value<uint64_t>(file, 16);
    for (size_t i = 0; i < image.headers.size(); ++i) {
        const ProgramHeader& p = image.headers[i];
        if (!image.present[i] && NeverLoaded(p)) {
            std::memcpy(elf.data() + p.offset, file.data() + tail, static_cast<size_t>(p.filesz));
            tail += p.filesz;
        }
    }
    const std::string digest = HexText(stored);
    return digest + (digest == Sha256Text(elf) ? ", the one of its contents" : ", not the one of its contents");
}

// A file a supported build is known to have.
struct Registered {
    const GameBuild* build;
    const char* sha256;
    const char* canonical;
    size_t packaging;
};
using RegisteredFiles = std::vector<Registered>;

const char* At(std::span<const char* const> values, size_t index) { return index < values.size() ? values[index] : ""; }

void AddExecutables(const GameBuild& build, RegisteredFiles& files) {
    files.push_back({&build, build.eboot_sha256, build.eboot_canonical_sha256, 0});
    for (size_t i = 0; i < build.alternate_eboots.size(); ++i) {
        files.push_back({&build, build.alternate_eboots[i], At(build.alternate_canonical_sha256, i), i + 1});
    }
}

// The builds' files in the order that settles a file several of them have: the named build's, its base's, the other
// builds' of the title, the rest.
template <typename AddFiles>
RegisteredFiles InOrder(const GameBuild* named, std::string_view title_id, std::span<const GameBuild> builds, AddFiles add) {
    RegisteredFiles files;
    for (const GameBuild& build : builds) {
        add(build, files);
    }
    const GameBuild* base = named ? BaseBuildOf(*named, builds) : nullptr;
    const auto rank = [&](const Registered& file) {
        return file.build == named ? 0 : file.build == base ? 1 : title_id == file.build->title_id ? 2 : 3;
    };
    std::stable_sort(files.begin(), files.end(), [&](const auto& a, const auto& b) { return rank(a) < rank(b); });
    return files;
}

RegisteredFiles Executables(const GameBuild* named, std::string_view title_id, std::span<const GameBuild> builds) {
    return InOrder(named, title_id, builds, AddExecutables);
}

RegisteredFiles Modules(size_t module, const GameBuild* named, std::string_view title_id, std::span<const GameBuild> builds) {
    return InOrder(named, title_id, builds, [module](const GameBuild& build, RegisteredFiles& files) {
        files.push_back({&build, At(build.modules, module), At(build.module_canonical_sha256, module), 0});
    });
}

FileKind KindOf(SelfState state) {
    switch (state) {
    case SelfState::kWhole: return FileKind::kUnknown;
    case SelfState::kIncomplete: return FileKind::kIncomplete;
    case SelfState::kCorrupted: return FileKind::kCorrupted;
    case SelfState::kUnsupportedFormat: return FileKind::kUnsupportedFormat;
    }
    return FileKind::kUnknown;
}

FileIdentity Identify(Bytes file, const GameBuild* named, const RegisteredFiles& registered) {
    FileIdentity identity;
    identity.size = file.size();
    identity.sha256 = Sha256Text(file);
    if (identity.sha256.empty()) {
        identity.problem = "SHA-256 failed";
        return identity;
    }
    const auto recognize = [&](const Registered& known) {
        identity.build = known.build;
        identity.packaging = known.packaging;
        identity.kind = known.build != named ? FileKind::kOtherBuild
                        : !identity.exact    ? FileKind::kEquivalent
                        : known.packaging    ? FileKind::kKnownVariant
                                             : FileKind::kOfficial;
        return identity;
    };
    for (const Registered& known : registered) {
        if (identity.sha256 == known.sha256) {
            identity.exact = true;
            identity.canonical_sha256 = known.canonical;
            return recognize(known);
        }
    }
    const SelfImage image = ReadSelf(file);
    const CanonicalIdentity canonical = CanonicalIdentityOf(file, image);
    identity.kind = KindOf(image.state);
    identity.canonical_sha256 = canonical.sha256;
    identity.problem = canonical.problem;
    if (canonical.sha256.empty()) {
        return identity;
    }
    for (const Registered& known : registered) {
        if (canonical.sha256 == known.canonical) {
            return recognize(known);
        }
    }
    return identity;
}

FileIdentity IdentifyFile(const std::filesystem::path& path, const GameBuild& named, const RegisteredFiles& registered) {
    FileIdentity unread;
    unread.problem = "cannot be read";
    const std::filesystem::path file = installfs::Extended(path);
    std::error_code ec;
    const uint64_t size = std::filesystem::file_size(file, ec);
    if (ec) {
        return unread;
    }
    if (size > kMaxImage) {
        unread.size = size;
        unread.sha256 = Sha256Hex(path);
        if (!unread.sha256.empty()) {
            unread.kind = FileKind::kUnsupportedFormat;
            unread.problem = "file exceeds 512 MiB limit";
        }
        return unread;
    }
    std::ifstream in(file, std::ios::binary);
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (!in || (size && !in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size)))) {
        return unread;
    }
    return Identify(bytes, &named, registered);
}

} // namespace

SelfImage ReadSelf(Bytes file) {
    SelfImage image;
    try {
        Parse(file, image);
    } catch (const Refusal& refusal) {
        image = {};
        image.state = refusal.state;
        image.problem = refusal.what();
    }
    return image;
}

CanonicalIdentity CanonicalIdentityOf(Bytes file, const SelfImage& image) {
    CanonicalIdentity identity{{}, image.problem};
    if (image.state != SelfState::kWhole) {
        return identity;
    }
    if (const uint64_t declared = DeclaredSize(file, image); declared != file.size()) {
        identity.problem = "the header declares " + std::to_string(declared) + " bytes, the file has " + std::to_string(file.size());
        return identity;
    }
    identity.problem = LayoutProblem(image);
    if (!identity.problem.empty()) {
        return identity;
    }
    crypto::Sha256Stream hash;
    bool ok = hash.Update(kCanonicalAlgorithm, sizeof(kCanonicalAlgorithm));
    const auto add_bytes = [&](uint64_t offset, uint64_t size) {
        ok = ok && (!size || hash.Update(image.elf.data() + offset, static_cast<size_t>(size)));
    };
    const auto add = [&](auto value) { ok = ok && hash.Update(&value, sizeof(value)); };
    add_bytes(0, sizeof(kElfIdent));
    add_bytes(16, 4); // e_type and e_machine
    add(image.entry);
    add(static_cast<uint32_t>(std::count_if(image.headers.begin(), image.headers.end(), [](const auto& p) { return !NeverLoaded(p); })));
    for (const ProgramHeader& p : image.headers) {
        if (NeverLoaded(p)) {
            continue;
        }
        add(p.type);
        add(p.flags);
        for (const uint64_t field : {p.vaddr, p.filesz, p.memsz, p.align}) {
            add(field);
        }
        add_bytes(p.offset, p.filesz);
    }
    uint8_t digest[32];
    if (ok && hash.Finish(digest)) {
        identity.sha256 = HexText(digest);
    } else {
        identity.problem = "SHA-256 failed";
    }
    return identity;
}

std::vector<std::string> DescribeSelf(Bytes file, const SelfImage& image) {
    std::vector<std::string> lines;
    for (const ProgramHeader& p : image.headers) {
        if ((p.type == kProcParam || p.type == kModuleParam) && p.filesz >= 20) {
            lines.push_back("SDK version " + Hex(Value<uint32_t>(image.elf, p.offset + 16)));
        }
    }
    if (const std::string digest = EmbeddedDigest(file, image); !digest.empty()) {
        lines.push_back("embedded digest " + digest);
    }
    for (size_t i = 0; i < image.headers.size(); ++i) {
        const ProgramHeader& p = image.headers[i];
        std::string line = "segment " + std::to_string(i) + " " + TypeName(p.type) + " " + Hex(p.type) + ", flags " + Hex(p.flags) +
                           ", address " + Hex(p.vaddr) + ", file " + Hex(p.filesz) + ", memory " + Hex(p.memsz);
        if (image.present[i]) {
            line += ", SHA-256 " + Sha256Text(Part(image.elf, p.offset, p.filesz));
        }
        lines.push_back(line + (NeverLoaded(p) ? ", never loaded" : ""));
    }
    return lines;
}

std::vector<SegmentPrint> LoadedSegments(const SelfImage& image) {
    std::vector<SegmentPrint> segments;
    for (size_t i = 0; i < image.headers.size(); ++i) {
        const ProgramHeader& p = image.headers[i];
        if (!NeverLoaded(p)) {
            segments.push_back({i, p, image.present[i] ? Sha256Text(Part(image.elf, p.offset, p.filesz)) : std::string()});
        }
    }
    return segments;
}

const char* FileKindName(FileKind kind) {
    switch (kind) {
    case FileKind::kOfficial: return "official";
    case FileKind::kKnownVariant: return "known variant";
    case FileKind::kEquivalent: return "equivalent";
    case FileKind::kOtherBuild: return "another build's";
    case FileKind::kUnknown: return "unknown";
    case FileKind::kIncomplete: return "incomplete";
    case FileKind::kCorrupted: return "corrupted";
    case FileKind::kUnsupportedFormat: return "unsupported format";
    case FileKind::kUnreadable: return "unreadable";
    }
    return "unknown";
}

FileIdentity IdentifyExecutable(Bytes file, const GameBuild* named, std::string_view title_id, std::span<const GameBuild> builds) {
    return Identify(file, named, Executables(named, title_id, builds));
}

FileIdentity IdentifyExecutable(const std::filesystem::path& file, const GameBuild& named, std::span<const GameBuild> builds) {
    return IdentifyFile(file, named, Executables(&named, named.title_id, builds));
}

FileIdentity IdentifyModule(Bytes file, size_t module, const GameBuild* named, std::string_view title_id,
                            std::span<const GameBuild> builds) {
    return Identify(file, named, Modules(module, named, title_id, builds));
}

FileIdentity IdentifyModule(const std::filesystem::path& file, size_t module, const GameBuild& named,
                            std::span<const GameBuild> builds) {
    return IdentifyFile(file, named, Modules(module, &named, named.title_id, builds));
}

} // namespace tsr
