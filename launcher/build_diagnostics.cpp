#include "build_diagnostics.h"

#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>

#include "install_fs.h"
#include "utf8.h"

namespace tsr {
namespace {

namespace fs = std::filesystem;

using Bytes = std::vector<uint8_t>;

constexpr uint64_t kMaxExecutable = 128ull << 20;
constexpr uint64_t kMaxModule = 64ull << 20;
constexpr size_t kMaxSourceFiles = 5000;
constexpr size_t kMaxListedFiles = 60;

// The other releases of the game, so that a package of one is told apart from an unrelated game.
class FolderSource final : public GameSource {
public:
    explicit FolderSource(const fs::path& root) : root_(installfs::Extended(root)) {}

    std::string Kind() const override { return "game folder"; }

    std::vector<SourceEntry> Files() const override {
        std::vector<SourceEntry> files;
        std::error_code ec;
        for (fs::recursive_directory_iterator it(root_, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end && files.size() < kMaxSourceFiles; it.increment(ec)) {
            std::error_code item_ec;
            if (!it->is_regular_file(item_ec) || item_ec) {
                continue;
            }
            std::string relative = Utf8(it->path().lexically_relative(root_));
            std::replace(relative.begin(), relative.end(), '\\', '/');
            files.push_back({std::move(relative), it->file_size(item_ec)});
        }
        return files;
    }

    bool Read(const std::string& path, uint64_t max_bytes, Bytes& out) const override {
        out.clear();
        std::error_code ec;
        const fs::path file = LocalPath(path);
        const uint64_t size = fs::file_size(file, ec);
        if (ec || size > max_bytes) {
            return false;
        }
        std::ifstream in(file, std::ios::binary);
        out.resize(static_cast<size_t>(size));
        if (!in || !in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size))) {
            out.clear();
            return false;
        }
        return true;
    }

    bool ReadRange(const std::string& path, uint64_t offset, size_t length, Bytes& out) const override {
        out.clear();
        std::ifstream in(LocalPath(path), std::ios::binary);
        out.resize(length);
        if (!in || !in.seekg(static_cast<std::streamoff>(offset)) ||
            !in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(length))) {
            out.clear();
            return false;
        }
        return true;
    }

    fs::path LocalPath(const std::string& path) const { return installfs::Extended(root_ / PathFromUtf8(path)); }

private:
    fs::path root_;
};

class PackageSource final : public GameSource {
public:
    explicit PackageSource(Package& package) : package_(package), files_(package.Files()) {}

    std::string Kind() const override { return "package"; }

    std::vector<SourceEntry> Files() const override {
        std::vector<SourceEntry> files;
        for (const PackageFile& file : files_) {
            if (files.size() >= kMaxSourceFiles) {
                break;
            }
            files.push_back({file.path, file.size});
        }
        return files;
    }

    bool Read(const std::string& path, uint64_t max_bytes, Bytes& out) const override {
        return package_.ReadFile(path, max_bytes, out).ok();
    }

    bool ReadRange(const std::string& path, uint64_t offset, size_t length, Bytes& out) const override {
        return package_.ReadFileRange(path, offset, length, out).ok();
    }


private:
    Package& package_;
    std::vector<PackageFile> files_;
};

class Lines {
public:
    __attribute__((format(printf, 2, 3))) void Add(const char* format, ...) {
        va_list args;
        va_start(args, format);
        va_list copy;
        va_copy(copy, args);
        const int length = std::vsnprintf(nullptr, 0, format, copy);
        va_end(copy);
        std::string text(length > 0 ? static_cast<size_t>(length) : 0, '\0');
        if (length > 0) {
            std::vsnprintf(text.data(), text.size() + 1, format, args);
        }
        va_end(args);
        // Names and values of the game's files can hold anything; a line of the log stays one line.
        std::replace_if(text.begin(), text.end(), [](unsigned char c) { return c < 0x20 || c == 0x7f; }, '?');
        lines_.push_back(std::move(text));
    }
    std::vector<std::string>& Take() { return lines_; }

private:
    std::vector<std::string> lines_;
};

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string Shown(const std::string& value) {
    return value.empty() ? "(missing)" : value;
}

bool KnownTitleId(const std::string& title_id) {
    const auto supported = SupportedBuilds();
    return std::any_of(supported.begin(), supported.end(), [&](const GameBuild& build) { return title_id == build.title_id; });
}

bool NamesGame(const std::string& sfo) {
    const std::string title = Lower(SfoString(sfo, "TITLE")), content = Lower(SfoString(sfo, "CONTENT_ID"));
    return title.find("13 sentinels") != std::string::npos || content.find("13sentinels") != std::string::npos;
}

void DescribeIdentity(Lines& out, const std::string& sfo, const GameSource& source, std::span<const GameBuild> builds) {
    out.Add("Game identification:");
    out.Add("  source: %s", source.Kind().c_str());
    for (const char* key : {"TITLE", "TITLE_ID", "CONTENT_ID", "APP_VER", "VERSION", "CATEGORY"}) {
        out.Add("  %s: %s", key, Shown(SfoString(sfo, key)).c_str());
    }
    const std::string category = SfoString(sfo, "CATEGORY");
    out.Add("  this is %s", category == "gp" ? "an update package or folder (CATEGORY gp)"
                           : category == "gd" ? "a base game package or folder (CATEGORY gd)"
                                              : "of unknown kind (CATEGORY is not gd or gp)");
    const auto title = std::find_if(builds.begin(), builds.end(),
                                    [&](const GameBuild& build) { return SfoString(sfo, "TITLE_ID") == build.title_id; });
    out.Add("  region: %s", title == builds.end() ? "unknown" : title->region);
    for (const GameBuild& build : builds) {
        if (SfoString(sfo, "TITLE_ID") == build.title_id) {
            const PackageLayer& layer = FinishedLayer(build);
            out.Add("  supported build of this TITLE_ID: %s (%s, APP_VER %s, VERSION %s, eboot SHA-256 %s)", build.label,
                    IsUpdateBuild(build) ? "base game with update" : "base game", layer.app_ver, layer.sfo_version,
                    build.eboot_sha256);
        }
    }
    const GameCheck identity = CheckPackageIdentity(sfo, builds);
    out.Add("  identity check: %s", identity.detail.empty() ? "matches a supported build" : identity.detail.c_str());
}

// What the loader would use of a file that is no registered one, for comparing it with another copy by its hashes alone.
void DescribeStructure(Lines& out, const Bytes& bytes, const FileIdentity& found) {
    if (found.exact) {
        return;
    }
    if (!found.problem.empty()) {
        out.Add("  structure: %s", found.problem.c_str());
    }
    for (const std::string& line : DescribeSelf(bytes, ReadSelf(bytes))) {
        out.Add("  %s", line.c_str());
    }
}

void DescribeCanonical(Lines& out, const FileIdentity& found) {
    out.Add("  canonical identity (%s): %s", kCanonicalAlgorithm,
            found.canonical_sha256.empty() ? "none" : found.canonical_sha256.c_str());
}

const char* Compatibility(const FileIdentity& found) {
    switch (found.kind) {
    case FileKind::kOfficial: return "proven: the supported file itself";
    case FileKind::kKnownVariant: return "proven: a known packaging of the supported executable";
    case FileKind::kEquivalent: return "proven: everything the loader uses is the supported executable's";
    case FileKind::kOtherBuild: return "refused: the executable of another build than param.sfo names";
    case FileKind::kUnknown:
        return found.canonical_sha256.empty() ? "unknown: its structure is not the one of a supported executable"
                                              : "unknown: code or data the loader uses is no supported executable's";
    case FileKind::kIncomplete: return "none: the file is empty, cut off or lacks a segment";
    case FileKind::kCorrupted: return "none: the file is damaged";
    case FileKind::kUnsupportedFormat: return "unknown: only a decrypted PS4 executable can be read";
    case FileKind::kUnreadable: return "unknown: the file cannot be read";
    }
    return "unknown";
}

void DescribeExecutable(Lines& out, const Bytes& bytes, const std::string& sfo, std::span<const GameBuild> builds) {
    const GameBuild* named = CheckSfoIdentity(sfo, builds).build;
    const FileIdentity found = IdentifyExecutable(bytes, named, SfoString(sfo, "TITLE_ID"), builds);
    out.Add("eboot.bin: %zu bytes, SHA-256 %s", bytes.size(), Shown(found.sha256).c_str());
    DescribeCanonical(out, found);
    const char* what = found.exact ? "the executable" : "another packaging of the executable";
    if (!found.build) {
        out.Add("  eboot.bin matches no supported executable (%s)", SupportedBuildsText().c_str());
        out.Add("  Skip Intro, Exit Game and Render resolution are tied to a supported build's exact code and stay off");
    } else if (found.build != named) {
        out.Add("  eboot.bin is %s of %s, but param.sfo %s: the executable or the update is stale or mismatched", what,
                found.build->label, named ? (std::string("names ") + named->label).c_str() : "names no supported build");
    } else {
        out.Add("  eboot.bin is %s of %s", what, found.build->label);
    }
    if (named && !found.exact) {
        out.Add("  expected of %s: SHA-256 %s, canonical identity %s", named->label, named->eboot_sha256, named->eboot_canonical_sha256);
    }
    out.Add("  recognized as: %s", FileKindName(found.kind));
    out.Add("  compatibility %s", Compatibility(found));
    DescribeStructure(out, bytes, found);
}

void DescribeModule(Lines& out, size_t module, const std::string& path, const Bytes& bytes, const std::string& sfo,
                    std::span<const GameBuild> builds) {
    const FileIdentity found =
        IdentifyModule(bytes, module, CheckSfoIdentity(sfo, builds).build, SfoString(sfo, "TITLE_ID"), builds);
    out.Add("%s: %zu bytes, SHA-256 %s", path.c_str(), bytes.size(), Shown(found.sha256).c_str());
    if (found.exact) {
        out.Add("  the one of %s", BuildsWithModule(module, found.sha256, builds).c_str());
        return;
    }
    DescribeCanonical(out, found);
    out.Add("  %s", found.build ? (std::string("another packaging of the one of ") + found.build->label).c_str()
                                : "matches no supported build");
    DescribeStructure(out, bytes, found);
}

void DescribeExecutables(Lines& out, const GameSource& source, const std::string& sfo, std::span<const GameBuild> builds) {
    Bytes bytes;
    if (source.Read("eboot.bin", kMaxExecutable, bytes)) {
        DescribeExecutable(out, bytes, sfo, builds);
    } else {
        out.Add("eboot.bin: missing or unreadable");
    }
    for (size_t i = 0; i < std::size(kBundledModules); ++i) {
        const std::string path = std::string("sce_module/") + kBundledModules[i];
        if (source.Read(path, kMaxModule, bytes)) {
            DescribeModule(out, i, path, bytes, sfo, builds);
        } else {
            out.Add("%s: missing or unreadable", path.c_str());
        }
    }
}

void DescribeFiles(Lines& out, const std::vector<SourceEntry>& files) {
    out.Add("Files: %zu", files.size());
    for (size_t i = 0; i < files.size() && i < kMaxListedFiles; ++i) {
        out.Add("  %s (%llu bytes)", files[i].path.c_str(), static_cast<unsigned long long>(files[i].size));
    }
}

} // namespace

std::unique_ptr<GameSource> OpenFolderSource(const fs::path& folder) {
    return std::make_unique<FolderSource>(folder);
}

std::unique_ptr<GameSource> OpenPackageSource(Package& package) {
    return std::make_unique<PackageSource>(package);
}

std::optional<FileIdentity> IdentifySourceExecutable(const GameSource& source, const GameBuild& build,
                                                     std::span<const GameBuild> builds) {
    Bytes eboot;
    if (!source.Read("eboot.bin", kMaxExecutable, eboot)) {
        return std::nullopt;
    }
    return IdentifyExecutable(eboot, &build, build.title_id, builds);
}

UnsupportedReport DiagnoseUnsupportedBuild(const GameSource& source, const std::string& sfo, std::span<const GameBuild> builds) {
    UnsupportedReport report;
    if (!KnownTitleId(SfoString(sfo, "TITLE_ID")) && !NamesGame(sfo)) {
        return report;
    }
    Lines out;
    out.Add("%s", kDiagnosticsBegin);
    out.Add("The game was recognized as 13 Sentinels: Aegis Rim, but this exact build is not supported; nothing was installed.");
    DescribeIdentity(out, sfo, source, builds);
    DescribeExecutables(out, source, sfo, builds);
    DescribeFiles(out, source.Files());
    out.Add("%s", kDiagnosticsEnd);
    report.recognized = true;
    report.lines = std::move(out.Take());
    return report;
}

} // namespace tsr
