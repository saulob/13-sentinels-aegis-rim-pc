// What an eboot.bin or sce_module file is: a supported build's, byte for byte or in everything the boot image takes from
// it, or why it is none. The installer, the readiness check and the diagnostics all decide it here.
// scripts/ps4_module.py computes the same canonical identity.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tsr {

struct GameBuild;

struct ProgramHeader {
    uint32_t type, flags;
    uint64_t offset, vaddr, paddr, filesz, memsz, align;
};

enum class SelfState {
    kWhole,
    kIncomplete,        // empty, cut off or without a segment the loader needs
    kCorrupted,         // the headers contradict each other
    kUnsupportedFormat, // not a plaintext PS4 SELF
};

// A plaintext PS4 SELF (fake-signed or decrypted dump) back to its ELF image.
struct SelfImage {
    SelfState state = SelfState::kWhole;
    std::string problem; // why it is not kWhole
    std::vector<uint8_t> elf;
    std::vector<ProgramHeader> headers;
    std::vector<bool> present; // per header: its bytes are in `elf`
    uint64_t entry = 0;
};
SelfImage ReadSelf(std::span<const uint8_t> file);

// The canonical identity: SHA-256 of kCanonicalAlgorithm and everything the boot image can take from the file, which is
// the ELF type, machine and entry, and each program header with its bytes. The build comment and the library version list
// are left out, because no loader maps them, and so are the file offsets, digests and signature around the segments.
// Files with the same canonical identity give the same boot image.
inline constexpr char kCanonicalAlgorithm[] = "13S-CANON-EXE-V1";

struct CanonicalIdentity {
    std::string sha256;  // lower-case hex, empty when it cannot be told
    std::string problem; // why it is empty
};
CanonicalIdentity CanonicalIdentityOf(std::span<const uint8_t> file, const SelfImage& image);

// For the log: the SDK version, whether the digest the file carries is the one of its contents, and each segment's place
// and SHA-256. Nothing of the contents themselves.
std::vector<std::string> DescribeSelf(std::span<const uint8_t> file, const SelfImage& image);

// The parts of a whole file its canonical identity covers, in the order of its program headers.
struct SegmentPrint {
    size_t index = 0;
    ProgramHeader header{};
    std::string sha256;
};
std::vector<SegmentPrint> LoadedSegments(const SelfImage& image);

enum class FileKind {
    kOfficial,     // the build's own file
    kKnownVariant, // a registered other packaging of it
    kEquivalent,   // an unregistered packaging with the canonical identity of either
    kOtherBuild,   // another supported build's, exact or equivalent
    kUnknown,      // whole, but no supported build's
    kIncomplete,
    kCorrupted,
    kUnsupportedFormat,
    kUnreadable,
};
const char* FileKindName(FileKind kind);

struct FileIdentity {
    FileKind kind = FileKind::kUnreadable;
    uint64_t size = 0;
    std::string sha256;               // of the whole file
    std::string canonical_sha256;     // the registered one for an exact match, else computed
    const GameBuild* build = nullptr; // the supported build the file is from
    bool exact = false;               // recognized by its SHA-256
    size_t packaging = 0;             // of `build`: 0 its own eboot.bin, n its alternate_eboots[n - 1]
    std::string problem;              // why the file is no build's, when its structure tells
    bool accepted() const {
        return kind == FileKind::kOfficial || kind == FileKind::kKnownVariant || kind == FileKind::kEquivalent;
    }
};

// Recognizes an executable by its SHA-256, and only when no build has that by its canonical identity. `named` is the build
// param.sfo names, nullptr for none; of builds that share a file, `named` comes first, then a build of `title_id`.
FileIdentity IdentifyExecutable(std::span<const uint8_t> file, const GameBuild* named, std::string_view title_id,
                                std::span<const GameBuild> builds);
FileIdentity IdentifyExecutable(const std::filesystem::path& file, const GameBuild& named, std::span<const GameBuild> builds);
// The same for the sce_module file kBundledModules[module].
FileIdentity IdentifyModule(std::span<const uint8_t> file, size_t module, const GameBuild* named, std::string_view title_id,
                            std::span<const GameBuild> builds);
FileIdentity IdentifyModule(const std::filesystem::path& file, size_t module, const GameBuild& named,
                            std::span<const GameBuild> builds);

} // namespace tsr
