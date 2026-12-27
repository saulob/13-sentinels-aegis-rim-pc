// Diagnostics for a 13 Sentinels: Aegis Rim build the port does not support: the selected game is identified as the game,
// refused, and everything needed to add its support is written to the log and offered for a bug report. Strictly
// read-only, and a result never makes a build supported.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "game_files.h"
#include "pkg_extract.h"

namespace tsr {

struct SourceEntry {
    std::string path; // relative, '/' separated
    uint64_t size = 0;
};

// A read-only view of the game the player selected: an extracted folder or a package.
class GameSource {
public:
    virtual ~GameSource() = default;
    virtual std::string Kind() const = 0;
    virtual std::vector<SourceEntry> Files() const = 0;
    // The file's bytes; false when it is absent, larger than `max_bytes` or unreadable.
    virtual bool Read(const std::string& path, uint64_t max_bytes, std::vector<uint8_t>& out) const = 0;
    virtual bool ReadRange(const std::string& path, uint64_t offset, size_t length, std::vector<uint8_t>& out) const = 0;
};

std::unique_ptr<GameSource> OpenFolderSource(const std::filesystem::path& folder);
// `package` must have loaded its files.
std::unique_ptr<GameSource> OpenPackageSource(Package& package);

// Names the diagnosed game to a bug report.
struct DiagnosedGame {
    std::string name; // the build, the known edition, or its param.sfo versions
    std::string title_id, app_ver, sfo_version;
    std::string eboot_sha256;
    const RecognizedEdition* edition = nullptr; // it is a known edition that awaits validation
    const ReportedVariant* variant = nullptr;   // its eboot.bin is one that players reported and nobody verified
};

struct UnsupportedReport {
    bool recognized = false;        // the selection is 13 Sentinels: Aegis Rim
    DiagnosedGame game;
    std::vector<std::string> lines; // the delimited log block; empty unless recognized
    std::string rejection;          // recognized, but it cannot be described: why
};

inline constexpr char kDiagnosticsBegin[] = "Unsupported 13 Sentinels: Aegis Rim build diagnostics begin";
inline constexpr char kDiagnosticsEnd[] = "Unsupported 13 Sentinels: Aegis Rim build diagnostics end";

// Classifies the selection and, when it is 13 Sentinels: Aegis Rim, describes it. `sfo` is the selection's param.sfo
// (empty when it has none). Nothing is written, and of the game's files the lines hold only the game's own file names,
// sizes, hashes, header fields and where known code was found. They always fit a bug report whole.
UnsupportedReport DiagnoseUnsupportedBuild(const GameSource& source, const std::string& sfo,
                                           std::span<const GameBuild> builds = SupportedBuilds());

// What the source's eboot.bin is next to a param.sfo that names `build`; nothing when it carries none that can be read.
std::optional<FileIdentity> IdentifySourceExecutable(const GameSource& source, const GameBuild& build,
                                                     std::span<const GameBuild> builds = SupportedBuilds());

} // namespace tsr
