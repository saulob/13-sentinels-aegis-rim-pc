#include "build_diagnostics.h"

#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>

#include "build_map.h"
#include "build_survey.h"
#include "install_fs.h"
#include "utf8.h"

namespace tsr {
namespace {

namespace fs = std::filesystem;

using Bytes = std::vector<uint8_t>;

constexpr uint64_t kMaxExecutable = 128ull << 20;
constexpr size_t kMaxSourceFiles = 5000;
constexpr size_t kMaxListedFiles = 400;
constexpr size_t kMaxShownValue = 120, kMaxShownName = 64, kMaxStructureLines = 64, kMaxLine = 1000;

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

// The first bytes of a text, never half a character.
std::string Cut(const std::string& text, size_t most) {
    if (text.size() <= most) {
        return text;
    }
    size_t end = most;
    while (end && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) {
        --end;
    }
    return text.substr(0, end) + "... (" + std::to_string(text.size()) + " bytes)";
}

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
        lines_.push_back(Cut(text, kMaxLine));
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
    return value.empty() ? "(missing)" : Cut(value, kMaxShownValue);
}

// A file of the game itself. Anything else in a folder can be named after a person.
bool IsGameFileName(std::string_view path) {
    static constexpr std::string_view kRootFiles[] = {"eboot.bin", "keystone", "right.sprx", "sce_discmap.plt", "sce_discmap_patch.plt"};
    static constexpr std::string_view kEndings[] = {".prx", ".sprx", ".sfo", ".png", ".dds", ".at9", ".trp", ".xml",
                                                    ".plt", ".bin",  ".dat", ".json", "/keystone"};
    if (std::find(std::begin(kRootFiles), std::end(kRootFiles), path) != std::end(kRootFiles)) {
        return true;
    }
    const auto plain = [](std::string_view text) {
        return std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-' || c == '.' || c == '/'; });
    };
    if (path.size() > kMaxShownName || !plain(path)) {
        return false;
    }
    if (path.starts_with("ROBO") && path.ends_with(".CPK")) {
        return path.find('/') == std::string_view::npos;
    }
    return (path.starts_with("sce_sys/") || path.starts_with("sce_module/")) &&
           std::any_of(std::begin(kEndings), std::end(kEndings), [&](std::string_view ending) { return path.ends_with(ending); });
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
    out.Add("  update layer: %s", category == "gp" ? "an update, laid over the base game of its TITLE_ID"
                                                   : "none; VERSION tells editions of the base game apart, an update has CATEGORY gp");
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
    const std::vector<std::string> lines = DescribeSelf(bytes, ReadSelf(bytes));
    for (size_t i = 0; i < lines.size() && i < kMaxStructureLines; ++i) {
        out.Add("  %s", lines[i].c_str());
    }
    if (lines.size() > kMaxStructureLines) {
        out.Add("  %zu more lines of its structure left out", lines.size() - kMaxStructureLines);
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

void DescribeExecutable(Lines& out, const GameExecutables::File& file, const GameBuild* named) {
    const Bytes& bytes = file.bytes;
    const FileIdentity& found = file.identity;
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

void DescribeModule(Lines& out, size_t module, const std::string& path, const GameExecutables::File& file,
                    std::span<const GameBuild> builds) {
    const Bytes& bytes = file.bytes;
    const FileIdentity& found = file.identity;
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

void DescribeExecutables(Lines& out, const GameExecutables& files, std::span<const GameBuild> builds) {
    if (files.eboot.read) {
        DescribeExecutable(out, files.eboot, files.named);
    } else {
        out.Add("eboot.bin: missing or unreadable");
    }
    for (size_t i = 0; i < files.modules.size(); ++i) {
        const std::string path = std::string("sce_module/") + kBundledModules[i];
        if (files.modules[i].read) {
            DescribeModule(out, i, path, files.modules[i], builds);
        } else {
            out.Add("%s: missing or unreadable", path.c_str());
        }
    }
}

const SourceEntry* FindFile(const std::vector<SourceEntry>& files, std::string_view path) {
    const auto found = std::find_if(files.begin(), files.end(), [&](const SourceEntry& file) { return file.path == path; });
    return found == files.end() ? nullptr : &*found;
}

// Whether the update of `build` brings the file itself rather than leaving it to the base game.
bool BroughtByUpdate(std::string_view name, const GameBuild& build, const GameBuild& base) {
    const auto is_name = [&](const char* file) { return name == file; };
    return name == "eboot.bin" || (build.update_modules && name.starts_with("sce_module/")) ||
           (std::any_of(build.extra_files.begin(), build.extra_files.end(), is_name) && !is_name(base.regional_archive) &&
            std::none_of(base.extra_files.begin(), base.extra_files.end(), is_name));
}

// What a complete game needs, by the known edition, the build param.sfo names or else the first supported one of its TITLE_ID.
void DescribeRequiredFiles(Lines& out, const std::string& sfo, const RecognizedEdition* edition, const GameBuild* named, bool update_alone,
                           const std::vector<SourceEntry>& files, std::span<const GameBuild> builds) {
    std::vector<std::string> required;
    std::copy_if(std::begin(kSharedGameFiles), std::end(kSharedGameFiles), std::back_inserter(required),
                 [](std::string_view name) { return name != "sce_sys/param.sfo"; }); // a package does not list the one it was named by
    const std::string title = SfoString(sfo, "TITLE_ID");
    const auto first = std::find_if(builds.begin(), builds.end(), [&](const GameBuild& b) { return title == b.title_id; });
    const GameBuild* build = named ? named : first == builds.end() ? nullptr : &*first;
    const GameBuild* below = build ? BaseBuildOf(*build, builds) : nullptr;
    const GameBuild* base = below ? below : build;
    if (edition) {
        for (const RecognizedEdition::File& archive : edition->archives) {
            required.push_back(archive.name);
        }
    } else if (build) {
        required.push_back(build->regional_archive);
        required.insert(required.end(), build->extra_files.begin(), build->extra_files.end());
    }
    const bool update = build && SfoString(sfo, "CATEGORY") == "gp";
    std::string missing, of_update, of_base;
    size_t present = 0;
    for (const std::string& name : required) {
        const SourceEntry* file = FindFile(files, name);
        if (file && file->size) {
            ++present;
            continue;
        }
        std::string& list = !update ? missing : BroughtByUpdate(name, *build, *base) ? of_update : of_base;
        list += (list.empty() ? "" : ", ") + name;
    }
    std::string absent;
    const auto add = [&](const char* what, const std::string& names) { absent += names.empty() ? "" : what + names; };
    add(", missing ", missing);
    add(", missing of the update: ", of_update);
    add(update_alone ? ", expected in the base game, which is not part of this update: " : ", missing of the base game: ", of_base);
    out.Add("Required files of %s: %zu of %zu present%s", edition ? edition->label : build ? build->label : "every build", present,
            required.size(), absent.c_str());
}

void DescribeEdition(Lines& out, const RecognizedEdition& edition, const GameExecutables& files, const std::vector<SourceEntry>& listed) {
    out.Add("Known edition: %s, awaiting validation and not supported", edition.label);
    const auto compare = [&](const char* name, const GameExecutables::File& file, const char* reported) {
        out.Add("  %s: %s", name, !file.read                          ? "missing or unreadable"
                                  : file.identity.sha256 == reported ? "the one reported for this edition"
                                                                     : "another than the one reported for this edition");
    };
    compare("eboot.bin", files.eboot, edition.eboot_sha256);
    for (size_t i = 0; i < files.modules.size() && i < edition.modules.size(); ++i) {
        compare(kBundledModules[i], files.modules[i], edition.modules[i]);
    }
    for (const RecognizedEdition::File& archive : edition.archives) {
        const SourceEntry* file = FindFile(listed, archive.name);
        const unsigned long long size = file ? file->size : 0, reported = archive.size;
        if (!file) {
            out.Add("  %s: missing", archive.name);
        } else if (size == reported) {
            out.Add("  %s: %llu bytes, the reported size", archive.name, size);
        } else {
            out.Add("  %s: %llu bytes, reported with %llu", archive.name, size, reported);
        }
    }
    out.Add("  a file that equals a reported one is not thereby validated: executable, archives and languages still have to be");
}

void DescribeVariant(Lines& out, const ReportedVariant& variant, const GameExecutables& files) {
    out.Add("Known variant: this eboot.bin was reported before for %s. It was never verified and is not accepted.", variant.build);
    for (size_t i = 0; i < files.modules.size() && i < variant.modules.size(); ++i) {
        out.Add("  %s: %s", kBundledModules[i], !files.modules[i].read ? "missing or unreadable"
                                                : files.modules[i].identity.sha256 == variant.modules[i]
                                                    ? "the one reported with it"
                                                    : "another than the one reported with it");
    }
}

void DescribeSurvey(Lines& out, const BuildSurvey& survey) {
    out.Add("Archives:%s", survey.archives.empty() ? " none" : "");
    for (const std::string& line : survey.archives) {
        out.Add("  %s", line.c_str());
    }
    out.Add("Feature diagnosis (the game was only read; nothing was applied, changed or run):");
    for (const FeatureSurvey& feature : survey.features) {
        out.Add("  %s: %s: %s", feature.name, SurveyStateName(feature.state), feature.reason.c_str());
        for (const std::string& detail : feature.details) {
            out.Add("    %s", detail.c_str());
        }
    }
    out.Add("  patch sites found: %zu, overlapping: %zu", survey.patch_sites, survey.overlapping_sites);
}

std::string States(const BuildSurvey& survey) {
    std::string text;
    for (const SurveyState state : {SurveyState::kVerified, SurveyState::kMatched, SurveyState::kAmbiguous, SurveyState::kMissing,
                                    SurveyState::kUnsupported, SurveyState::kNotChecked}) {
        std::string names;
        for (const FeatureSurvey& feature : survey.features) {
            if (feature.state == state) {
                names += (names.empty() ? "" : ", ") + std::string(feature.name);
            }
        }
        if (!names.empty()) {
            text += (text.empty() ? "" : "; ") + std::to_string(survey.Count(state)) + " " + SurveyStateName(state) + " (" + names + ")";
        }
    }
    return text;
}

void DescribeSummary(Lines& out, const std::string& sfo, const DiagnosedGame& game, const GameExecutables& files,
                     const BuildSurvey& survey, std::span<const GameBuild> builds) {
    out.Add("Compatibility summary:");
    out.Add("  game: %s%s", game.name.c_str(), game.edition ? ", a known edition awaiting validation" : files.named ? "" : ", unknown version");
    const GameCheck identity = CheckPackageIdentity(sfo, builds);
    out.Add("  param.sfo: %s", identity.detail.empty() ? "names a supported build" : identity.detail.c_str());
    out.Add("  executable: %s", files.eboot.read ? Compatibility(files.eboot.identity) : "none: missing or unreadable");
    out.Add("  features: %s", States(survey).c_str());
    std::string closest;
    for (const std::string& key : survey.closest) {
        closest += (closest.empty() ? "" : ", ") + key;
    }
    if (closest.empty()) {
        out.Add("  closest structural profile: none");
    } else {
        out.Add("  closest structural profile: %s, %zu of %zu code forms; none of its patches is used for this game", closest.c_str(),
                survey.shared_forms, survey.compared_forms);
    }
    out.Add("  a match is evidence for adding support, not support");
}

void DescribeFiles(Lines& out, const std::vector<SourceEntry>& files) {
    out.Add("Files: %zu", files.size());
    size_t listed = 0, other = 0;
    for (const SourceEntry& file : files) {
        if (!IsGameFileName(file.path)) {
            ++other;
        } else if (listed < kMaxListedFiles) {
            ++listed;
            out.Add("  %s (%llu bytes)", file.path.c_str(), static_cast<unsigned long long>(file.size));
        }
    }
    if (const size_t more = files.size() - other - listed) {
        out.Add("  %zu more files of the game", more);
    }
    if (other) {
        out.Add("  %zu other files, not named here", other);
    }
}

DiagnosedGame Named(const std::string& sfo, const GameExecutables& files) {
    DiagnosedGame game;
    game.title_id = Shown(SfoString(sfo, "TITLE_ID"));
    game.app_ver = Shown(SfoString(sfo, "APP_VER"));
    game.sfo_version = Shown(SfoString(sfo, "VERSION"));
    game.eboot_sha256 = files.eboot.identity.sha256;
    game.edition = EditionOfSfo(sfo);
    game.variant = files.named ? ReportedVariantOf(*files.named, game.eboot_sha256) : nullptr;
    game.name = files.named    ? files.named->label
                : game.edition ? game.edition->label
                               : game.title_id + " APP_VER " + game.app_ver + " VERSION " + game.sfo_version;
    return game;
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
    std::vector<SourceEntry> files = source.Files();
    std::sort(files.begin(), files.end(), [](const SourceEntry& a, const SourceEntry& b) { return a.path < b.path; });
    const GameExecutables executables = ReadExecutables(source, sfo, builds);
    const BuildSurvey survey = SurveyBuild(source, sfo, executables, builds);
    report.game = Named(sfo, executables);
    DescribeIdentity(out, sfo, source, builds);
    DescribeExecutables(out, executables, builds);
    DescribeRequiredFiles(out, sfo, report.game.edition, executables.named, survey.update_alone, files, builds);
    if (report.game.edition) {
        DescribeEdition(out, *report.game.edition, executables, files);
    }
    if (report.game.variant) {
        DescribeVariant(out, *report.game.variant, executables);
    }
    DescribeSurvey(out, survey);
    DescribeSummary(out, sfo, report.game, executables, survey, builds);
    Lines listing;
    DescribeFiles(listing, files);
    const std::vector<std::string>& listed = listing.Take();
    // The log gets every place; what a report cannot hold is left out there, in front of the player's whole log.
    const std::vector<std::string> map = DescribeBuildMap({source, executables, survey, files, builds}, SIZE_MAX);
    for (const std::vector<std::string>* lines : {&map, &listed}) {
        for (const std::string& line : *lines) {
            out.Add("%s", line.c_str());
        }
    }
    out.Add("%s", kDiagnosticsEnd);
    report.recognized = true;
    report.lines = std::move(out.Take());
    return report;
}

} // namespace tsr
