#include "game_install.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <cctype>
#include <exception>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <sstream>
#include <vector>

#include "boot_image.h"
#include "build_diagnostics.h"
#include "cpk_patch.h"
#include "file_browser.h"
#include "install_fs.h"
#include "install_lock.h"
#include "installed_files.h"
#include "localization/ui_text.h"
#include "pkg_extract.h"
#include "utf8.h"

namespace tsr {
namespace {

namespace fs = std::filesystem;

constexpr uint64_t kSpaceMargin = 256ull << 20;

InstallResult Failure(InstallStatus status, std::string detail = {}) {
    InstallResult result;
    result.status = status;
    result.detail = std::move(detail);
    return result;
}

InstallResult WriteFailure(const installfs::FsError& error) {
    const installfs::FsProblem problem = error.problem();
    InstallResult result = Failure(problem == installfs::FsProblem::kDiskFull      ? InstallStatus::kNoSpace
                                   : problem == installfs::FsProblem::kPathTooLong ? InstallStatus::kPathTooLong
                                                                                   : InstallStatus::kWriteFailed,
                                   error.Describe());
    result.cause = error;
    return result;
}

const char* ProblemName(installfs::FsProblem problem) {
    switch (problem) {
    case installfs::FsProblem::kNone: break;
    case installfs::FsProblem::kOther: return "other system error";
    case installfs::FsProblem::kPathTooLong: return "path too long";
    case installfs::FsProblem::kAccessDenied: return "access denied";
    case installfs::FsProblem::kInUse: return "in use by another program";
    case installfs::FsProblem::kDiskFull: return "no free space";
    case installfs::FsProblem::kNotFound: return "not found";
    }
    return "none";
}

// The system refused the player's file or folder. The diagnostics leave its path out.
InstallResult AccessFailure(const installfs::FsError& error) {
    InstallResult result = Failure(InstallStatus::kReadFailed, error.Describe());
    result.access = error;
    result.diagnostics = {"The selected game could not be read, so nothing is known about its contents:",
                          "  operation: " + error.operation, "  system: " + error.System(),
                          std::string("  category: ") + ProblemName(error.problem())};
    return result;
}

void EnterPhase(const InstallHooks& hooks, const char* text) {
    if (hooks.phase) {
        hooks.phase(text);
    }
}

bool Present(const fs::path& path) {
    std::error_code ec;
    return fs::exists(installfs::Extended(path), ec);
}

// The same for a name of the installer's own, which a broken link has too.
bool Occupied(const fs::path& path) { return installfs::KindOf(path) != installfs::EntryKind::kMissing; }

bool RemoveFolder(const fs::path& dir) {
    installfs::FsError error;
    return installfs::RemoveTree(dir, error);
}

fs::path WithSuffix(const fs::path& dir, const char* suffix) {
    return dir.parent_path() / (dir.filename().native() + PathFromUtf8(suffix).native());
}

bool IsWithin(const fs::path& child, const fs::path& parent) {
    const fs::path relative = child.lexically_relative(parent);
    return !relative.empty() && *relative.begin() != "..";
}

using installfs::Normal;

// The same for one of the installer's own folders. A link with its name is not followed.
fs::path OwnFolder(const fs::path& path) { return Normal(path.parent_path()) / path.filename(); }

bool RenameWithRetry(const fs::path& from, const fs::path& to) {
    installfs::FsError error;
    return installfs::RenameWithRetry(from, to, error);
}

class StagingGuard {
public:
    explicit StagingGuard(fs::path dir) : dir_(std::move(dir)) {}
    ~StagingGuard() {
        if (armed_) {
            RemoveFolder(dir_);
        }
    }
    void Release() { armed_ = false; }

private:
    fs::path dir_;
    bool armed_ = true;
};

// Skipped as scripts/game_view.py skips them: extraction leftovers and an earlier preparation's marker.
bool IsSkipped(const fs::path& name) {
    const std::string text = Utf8(name);
    return text == ".pkg_extracted" || text == kPreparedMarker || (text.size() > 5 && text.ends_with(".part"));
}

std::string JsonQuote(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
        }
        out += c;
    }
    return out + "\"";
}

using FileTransfer = installfs::CopyOutcome (*)(const fs::path& from, const fs::path& to, uint64_t size,
                                                const std::function<bool(uint64_t)>& progress, installfs::FsError& error);

// Between the installer's own folders only: a hard link costs no space, and a drive without them gets a copy.
installfs::CopyOutcome LinkOrCopy(const fs::path& from, const fs::path& to, uint64_t size,
                                  const std::function<bool(uint64_t)>& progress, installfs::FsError& error) {
    if (installfs::HardLink(from, to, error)) {
        return installfs::CopyOutcome::kCopied;
    }
    error = {};
    return installfs::CopyFileTo(from, to, size, progress, error);
}

// Lays the listed files of `from` into `to`, which holds none of them yet.
InstallResult TransferFiles(const fs::path& from, const std::vector<installfs::TreeFile>& files, uint64_t total,
                            const fs::path& to, const InstallHooks& hooks, FileTransfer transfer) {
    uint64_t done = 0;
    const auto progress = [&](uint64_t current) { return !hooks.progress || hooks.progress(done + current, total); };
    for (const installfs::TreeFile& file : files) {
        const fs::path target = to / file.relative;
        installfs::FsError error;
        if (!installfs::CreateDirectories(target.parent_path(), error)) {
            return WriteFailure(error);
        }
        switch (transfer(from / file.relative, target, file.size, progress, error)) {
        case installfs::CopyOutcome::kCopied: break;
        case installfs::CopyOutcome::kCancelled: return Failure(InstallStatus::kCancelled);
        case installfs::CopyOutcome::kReadFailed: return AccessFailure(error);
        case installfs::CopyOutcome::kWriteFailed: return WriteFailure(error);
        }
        done += file.size;
        if (!progress(0)) {
            return Failure(InstallStatus::kCancelled);
        }
    }
    return {};
}

InstallStatus FromCheck(const GameCheck& check) {
    switch (check.state) {
    case GameFileState::kValid: return InstallStatus::kInstalled;
    case GameFileState::kMissing: return InstallStatus::kIncomplete;
    case GameFileState::kReadError: return InstallStatus::kReadFailed;
    case GameFileState::kDifferentVersion:
        return check.detail.starts_with("param.sfo TITLE_ID") || check.detail.starts_with("param.sfo CONTENT_ID")
                   ? InstallStatus::kWrongGame
                   : InstallStatus::kWrongVersion;
    }
    return InstallStatus::kIncomplete;
}

// A 13 Sentinels: Aegis Rim the port does not support, or whose eboot.bin is damaged, is reported with its diagnostics;
// anything else keeps its failure.
InstallResult UnsupportedOrFailure(const GameCheck& check, const GameSource& source, const std::string& sfo,
                                   std::span<const GameBuild> builds) {
    InstallResult result = Failure(FromCheck(check), check.detail);
    const bool unsupported = check.state == GameFileState::kDifferentVersion;
    if (!unsupported && check.executable.kind != FileKind::kIncomplete && check.executable.kind != FileKind::kCorrupted) {
        return result;
    }
    UnsupportedReport report = DiagnoseUnsupportedBuild(source, sfo, builds);
    if (report.recognized) {
        result.status = unsupported ? InstallStatus::kUnsupportedBuild : result.status;
        result.diagnostics = std::move(report.lines);
        result.diagnosed = std::move(report.game);
    } else if (!report.rejection.empty()) {
        result.detail += "; " + report.rejection;
    }
    return result;
}

InstallResult FileFailure(InstallStatus status, std::string file, std::string detail) {
    InstallResult result = Failure(status, std::move(detail));
    result.file = std::move(file);
    return result;
}

// A file of another supported build means the game mixes two.
InstallResult GameTreeFailure(const GameCheck& check, const GameSource& source, const std::string& sfo,
                              std::span<const GameBuild> builds) {
    if (check.state == GameFileState::kMissing) {
        return FileFailure(InstallStatus::kIncomplete, check.missing, check.detail);
    }
    InstallResult result = UnsupportedOrFailure(check, source, sfo, builds);
    result.file = check.file;
    if (check.foreign) {
        result.status = InstallStatus::kMixedFiles;
        result.mixed = MixedFilesText(check);
    }
    return result;
}

InstallResult GameTreeFailure(const GameCheck& check, const fs::path& folder, std::span<const GameBuild> builds) {
    const std::unique_ptr<GameSource> source = OpenFolderSource(folder);
    std::vector<uint8_t> sfo;
    source->Read("sce_sys/param.sfo", 1u << 20, sfo);
    return GameTreeFailure(check, *source, std::string(sfo.begin(), sfo.end()), builds);
}

// The folders the installer writes: the prepared game and the boot image, each with a staging and a backup folder.
struct Layout {
    explicit Layout(const GamePaths& target)
        : app0(OwnFolder(target.app0)), image(OwnFolder(target.image_dir)), app0_stage(WithSuffix(app0, ".install-temp")),
          app0_backup(WithSuffix(app0, ".install-backup")), image_stage(WithSuffix(image, ".install-temp")),
          image_backup(WithSuffix(image, ".install-backup")), update(WithSuffix(app0, ".install-update")) {}

    bool Overlaps(const fs::path& source) const {
        for (const fs::path& own : {app0, app0_stage, app0_backup, image, image_stage, image_backup}) {
            if (source == own || IsWithin(source, own) || IsWithin(own, source)) {
                return true;
            }
        }
        return false;
    }

    bool Interrupted() const {
        return Occupied(app0_stage) || Occupied(app0_backup) || Occupied(image_stage) || Occupied(image_backup) || Occupied(update);
    }

    fs::path app0, image, app0_stage, app0_backup, image_stage, image_backup, update;
};

// A source inside, or holding, the folders of any supported build is refused before it is read.
bool OverlapsAnyBuild(const fs::path& source, const GameRoots& roots, std::span<const GameBuild> builds) {
    for (const GameBuild& build : builds) {
        if (Layout(BuildPaths(roots, build)).Overlaps(source)) {
            return true;
        }
    }
    return false;
}

bool HoldsFolder(const fs::path& outer, fs::path inner) {
    for (;; inner = inner.parent_path()) {
        std::error_code ec;
        if (inner == outer || (fs::equivalent(installfs::Extended(inner), installfs::Extended(outer), ec) && !ec)) {
            return true;
        }
        if (!inner.has_relative_path()) {
            return false;
        }
    }
}

// The same for the folders that hold every build, with its staging and backup folders, however the paths are spelled.
bool OverlapsGameFolders(const fs::path& source, const GameRoots& roots) {
    for (const fs::path& root : {Normal(roots.prepared), Normal(roots.image)}) {
        if (HoldsFolder(root, source) || HoldsFolder(source, root)) {
            return true;
        }
    }
    return false;
}

// Clears a folder that was replaced and remembers where the files of others went.
bool Retire(const fs::path& folder, InstalledFolder kind, const fs::path& replacement, const fs::path& home, const GameBuild& build,
            std::span<const GameBuild> builds, std::vector<fs::path>& kept) {
    const Retired retired = RetireFolder(folder, kind, replacement, WithSuffix(home, ".kept-files"), build, builds);
    if (!retired.kept.empty()) {
        kept.push_back(retired.kept);
    }
    return retired.done;
}

// Brings back the best complete installation an interrupted one left: the new one when both its folders were already
// built, else the one that was moved aside. A backup is only deleted once the build's folders are complete.
void RecoverInstall(const Layout& layout, std::span<const GameBuild> builds, const GameBuild& build, std::vector<fs::path>& kept) {
    const auto complete = [&] {
        const GameCheck check = CheckGameFiles({layout.app0, layout.image}, builds);
        return check.state == GameFileState::kValid && check.build == &build;
    };
    const auto retire_game = [&](const fs::path& folder, const fs::path& replacement) {
        return Retire(folder, InstalledFolder::kGame, replacement, layout.app0, build, builds, kept);
    };
    const auto retire_image = [&](const fs::path& folder, const fs::path& replacement) {
        return Retire(folder, InstalledFolder::kImage, replacement, layout.image, build, builds, kept);
    };
    bool ready = complete();
    if (!ready && Occupied(layout.app0) && !Occupied(layout.app0_stage) && Occupied(layout.image_stage)) {
        if (!Occupied(layout.image) || (!Occupied(layout.image_backup) && RenameWithRetry(layout.image, layout.image_backup))) {
            ready = RenameWithRetry(layout.image_stage, layout.image) && complete();
        }
    }
    if (!ready && Occupied(layout.app0_backup) &&
        (!retire_game(layout.app0, layout.app0_backup) || !RenameWithRetry(layout.app0_backup, layout.app0))) {
        return;
    }
    if (!ready && Occupied(layout.image_backup) &&
        (!retire_image(layout.image, layout.image_backup) || !RenameWithRetry(layout.image_backup, layout.image))) {
        return;
    }
    for (const fs::path& dir : {layout.app0_stage, layout.image_stage, layout.update}) {
        RemoveFolder(dir);
    }
    retire_game(layout.app0_backup, layout.app0);
    retire_image(layout.image_backup, layout.image);
}

bool RecoverInstalls(const GameRoots& roots, std::span<const GameBuild> builds, std::vector<fs::path>& kept) {
    bool interrupted = false;
    for (const GameBuild& build : builds) {
        if (const Layout layout(BuildPaths(roots, build)); layout.Interrupted()) {
            if (const std::unique_ptr<FileLock> alone = ChangeGameFolder(layout.app0)) {
                RecoverInstall(layout, builds, build, kept);
                interrupted = true;
            }
        }
    }
    return interrupted;
}

InstallResult GameRunning(const Layout& layout) {
    return Failure(InstallStatus::kGameRunning, "a game runs from " + Utf8(layout.app0));
}

// Creates the parent folders and clears old staging folders.
InstallResult PrepareStaging(const Layout& layout) {
    if (!GameFolderFree(layout.app0)) {
        return GameRunning(layout);
    }
    installfs::FsError error;
    for (const fs::path& dir : {layout.app0.parent_path(), layout.image.parent_path()}) {
        if (!installfs::CreateDirectories(dir, error)) {
            return WriteFailure(error);
        }
    }
    if (Occupied(layout.app0_backup) || Occupied(layout.image_backup)) {
        const fs::path& held = Occupied(layout.app0_backup) ? layout.app0_backup : layout.image_backup;
        InstallResult result = Failure(InstallStatus::kWriteFailed, "an earlier installation next to " + Utf8(layout.app0) + " is still in use");
        result.cause = {"clear", held, std::make_error_code(std::errc::device_or_resource_busy)};
        return result;
    }
    for (const fs::path& dir : {layout.app0_stage, layout.image_stage, layout.update}) {
        if (!installfs::RemoveTree(dir, error)) {
            return WriteFailure(error);
        }
    }
    return {};
}

// The marker scripts/game_view.py writes, so the development tools see an installed game as prepared. A marker that is
// a link into an installed game is removed, not written through.
bool WriteMarker(const fs::path& app0, const fs::path& source, size_t linked, size_t copied, const GameBuild& build,
                 const char* scope, installfs::FsError& error) {
    std::ostringstream marker;
    marker << "{\n  \"layers\": [\n    " << JsonQuote(Utf8(source)) << "\n  ],\n  \"description\": \""
           << build.title_id << ' ' << build.version << "\",\n  \"link\": " << linked << ",\n  \"copy\": " << copied
           << ",\n  \"replaced\": 0,\n  \"version\": \"" << build.version << "\",\n  \"scope\": \"" << scope << "\"\n}";
    const std::string text = marker.str();
    const fs::path file = app0 / kPreparedMarker;
    installfs::OpenFile out;
    return installfs::CreateToWrite(file, out, error) && installfs::WriteTo(out, text.data(), text.size(), file, error) &&
           installfs::FinishWriting(out, file, error);
}

struct PhaseText {
    const char* updating;  // laying an update over the base game
    const char* checking;  // the staged files
    const char* preparing; // the boot image
    const char* verifying; // the finished installation
    const char* finishing;
};
constexpr PhaseText kPackagePhases = {"Copying the game files...", "Checking the game files...", "Preparing the game...",
                                      "Verifying the installation...", "Finishing..."};
constexpr PhaseText kFolderPhases = {"Installing update...", "Verifying game files...", "Preparing game...",
                                     "Verifying game files...", "Finishing installation..."};

InstallResult Activate(const Layout& layout, StagingGuard& app0_guard, StagingGuard& image_guard, std::span<const GameBuild> builds, const GameBuild& build);

// Builds the boot image from the staged game, checks both and swaps them in. Until the swap the current installation
// is untouched; a failed swap puts it back.
InstallResult BuildAndActivate(const Layout& layout, StagingGuard& app0_guard, StagingGuard& image_guard,
                               const InstallHooks& hooks, std::span<const GameBuild> builds, const GameBuild& build,
                               uint64_t total, const PhaseText& phases) {
    EnterPhase(hooks, phases.preparing);
    const fs::path app0 = installfs::Extended(layout.app0_stage), image = installfs::Extended(layout.image_stage);
    if (const std::string error = hooks.build_image ? hooks.build_image(app0, image) : BuildBootImage(app0, image); !error.empty()) {
        return Failure(InstallStatus::kPrepareFailed, error);
    }

    EnterPhase(hooks, phases.verifying);
    const GameCheck installed = CheckGameFiles({layout.app0_stage, layout.image_stage}, builds);
    if (installed.state != GameFileState::kValid || installed.build != &build) {
        return Failure(InstallStatus::kPrepareFailed, installed.detail);
    }
    if (hooks.progress && !hooks.progress(total, total)) {
        return Failure(InstallStatus::kCancelled);
    }
    EnterPhase(hooks, phases.finishing);
    return Activate(layout, app0_guard, image_guard, builds, build);
}

// Puts the staged folders in place of the installed ones. A failed step puts the installed folders back.
InstallResult Activate(const Layout& layout, StagingGuard& app0_guard, StagingGuard& image_guard, std::span<const GameBuild> builds,
                       const GameBuild& build) {
    const std::unique_ptr<FileLock> alone = ChangeGameFolder(layout.app0);
    if (!alone) {
        return GameRunning(layout);
    }
    const fs::path &app0 = layout.app0, &image = layout.image;
    const bool had_app0 = Occupied(app0), had_image = Occupied(image);
    const GameCheck earlier = CheckGameFiles({app0, image}, builds);
    installfs::FsError error, undone;
    const auto move = [&](const fs::path& from, const fs::path& to) { return installfs::RenameWithRetry(from, to, error); };
    const auto undo = [&](bool needed, const fs::path& from, const fs::path& to) {
        installfs::FsError failed;
        if (needed && !installfs::RenameWithRetry(from, to, failed) && !undone.failed()) {
            undone = failed;
        }
    };
    const auto failure = [&](const char* step, const fs::path& path) {
        InstallResult result = Failure(InstallStatus::kWriteFailed, std::string(step) + Utf8(path) + ": " + error.System());
        result.cause = error;
        result.rollback = undone.failed() ? undone.System() : std::string();
        return result;
    };
    if (had_app0 && !move(app0, layout.app0_backup)) {
        return failure("cannot move aside ", app0);
    }
    if (!move(layout.app0_stage, app0)) {
        undo(had_app0, layout.app0_backup, app0);
        return failure("cannot activate ", app0);
    }
    const auto restore_app0 = [&] {
        undo(true, app0, layout.app0_stage);
        undo(had_app0, layout.app0_backup, app0);
    };
    if (had_image && !move(image, layout.image_backup)) {
        restore_app0();
        return failure("cannot move aside ", image);
    }
    if (!move(layout.image_stage, image)) {
        undo(had_image, layout.image_backup, image);
        restore_app0();
        return failure("cannot activate ", image);
    }
    app0_guard.Release();
    image_guard.Release();
    InstallResult result;
    result.repaired = (had_app0 || had_image) && earlier.state != GameFileState::kValid;
    std::vector<fs::path> kept;
    Retire(layout.app0_backup, InstalledFolder::kGame, app0, app0, build, builds, kept);
    Retire(layout.image_backup, InstalledFolder::kImage, image, image, build, builds, kept);
    for (const fs::path& folder : kept) {
        result.kept.push_back(Utf8(folder));
    }
    return result;
}

// Lays the files of `from` into `to` as links (copies across volumes); the installed game is not changed.
InstallResult LinkTree(const fs::path& from, const fs::path& to, const InstallHooks& hooks) {
    std::error_code ec;
    std::vector<installfs::TreeFile> files;
    uint64_t total = 0;
    const fs::path root = installfs::Extended(from);
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec)) {
            const uint64_t size = fs::file_size(it->path(), ec);
            files.push_back({it->path().lexically_relative(root), size});
            total += size;
        }
    }
    if (ec) {
        return Failure(InstallStatus::kReadFailed, "cannot list " + Utf8(from) + ": " + ec.message());
    }
    InstallResult result = TransferFiles(from, files, total, to, hooks, LinkOrCopy);
    if (result.access.failed()) { // the port's copy of the base game, not what the player selected
        result.cause = std::exchange(result.access, {});
        result.diagnostics.clear();
    }
    return result;
}

// Lays the files of an unpacked update over the staged game. A staged file is replaced, never written through: it may
// be a link into the installed game.
InstallResult OverlayUpdate(const fs::path& update, const fs::path& staged) {
    std::error_code ec;
    std::vector<fs::path> files;
    const fs::path root = installfs::Extended(update);
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec)) {
            files.push_back(it->path());
        }
    }
    if (ec) {
        return Failure(InstallStatus::kReadFailed, "cannot list " + Utf8(update) + ": " + ec.message());
    }
    for (const fs::path& from : files) {
        const fs::path to = staged / from.lexically_relative(root);
        installfs::FsError error;
        if (!installfs::CreateDirectories(to.parent_path(), error) || !installfs::RemoveTree(to, error) ||
            !installfs::Rename(from, to, error)) {
            return WriteFailure(error);
        }
    }
    return {};
}

InstallStatus FromPackage(PackageResult::Code code) {
    switch (code) {
    case PackageResult::kOk: return InstallStatus::kInstalled;
    case PackageResult::kNotPackage: return InstallStatus::kNotPackage;
    case PackageResult::kUnsupported: return InstallStatus::kUnsupportedPackage;
    case PackageResult::kIncomplete: return InstallStatus::kIncomplete;
    case PackageResult::kReadFailed: return InstallStatus::kReadFailed;
    case PackageResult::kWriteFailed: return InstallStatus::kWriteFailed;
    case PackageResult::kCancelled: return InstallStatus::kCancelled;
    }
    return InstallStatus::kReadFailed;
}

InstallResult PackageFailure(const PackageResult& failed) {
    InstallResult result = failed.code == PackageResult::kWriteFailed ? WriteFailure(failed.error)
                           : failed.error.failed()                    ? AccessFailure(failed.error)
                                                                      : Failure(FromPackage(failed.code));
    result.detail = failed.detail;
    result.fault = failed.fault;
    result.file = failed.file;
    result.bytes_done = failed.bytes_done;
    result.bytes_total = failed.bytes_total;
    result.bytes_present = failed.bytes_present;
    result.bytes_expected = failed.bytes_expected;
    return result;
}

// A package whose build is already completely and correctly prepared needs no (re)installing. Which build is
// effectively active is decided separately, by precedence (LastPreparedBuild): installing an older, already-prepared
// build here never changes it. Nothing is returned when the build still has to be installed.
std::optional<InstallResult> ReuseInstalledBuild(const GameRoots& roots, std::span<const GameBuild> builds,
                                                 const GameBuild& build, bool replace_active) {
    if (replace_active) {
        return std::nullopt; // repairing the active build by reinstalling it is still allowed
    }
    const GamePaths target = BuildPaths(roots, build);
    const GameCheck prepared = CheckGameFiles(target, builds);
    if (prepared.state != GameFileState::kValid || prepared.build != &build) {
        return std::nullopt;
    }
    // Installing an installed build of another region or edition switches to it; its files are already in place.
    if (const GameBuild* active = LastPreparedBuild(roots, builds); active && !SameEdition(*active, build)) {
        std::error_code ec;
        fs::last_write_time(installfs::Extended(target.app0 / kPreparedMarker), fs::file_time_type::clock::now(), ec);
    }
    return Failure(InstallStatus::kUpToDate, build.label);
}

// Install update upgrades the active game: an update of another title is refused, whatever other region is installed.
std::optional<InstallResult> RefuseUpdateOfOtherTitle(const GameRoots& roots, const InstallHooks& hooks,
                                                      std::span<const GameBuild> builds, const GameBuild& update) {
    if (hooks.expected != PackageKind::kUpdate || !IsUpdateBuild(update)) {
        return std::nullopt;
    }
    const GameBuild* active = LastPreparedBuild(roots, builds);
    if (!active || std::string_view(active->title_id) == update.title_id) {
        return std::nullopt;
    }
    InstallResult result = Failure(InstallStatus::kUpdateForOtherTitle,
                                   std::string(update.label) + " is an update of " + update.title_id +
                                       ", the active game is " + active->label);
    result.update_title_id = update.title_id;
    result.installed_title_id = active->title_id;
    return result;
}

// The running game opens its files without the installer's extended paths.
std::optional<InstallResult> RefuseUnreachableFolder(const Layout& layout, const GameBuild& build) {
    std::vector<const char*> names(std::begin(kSharedGameFiles), std::end(kSharedGameFiles));
    names.push_back(build.regional_archive);
    names.insert(names.end(), build.extra_files.begin(), build.extra_files.end());
    for (const char* name : names) {
        if (const fs::path file = layout.app0 / name; !installfs::OpensWithoutPrefix(file)) {
            return Failure(InstallStatus::kPathTooLong, "without long paths Windows cannot open the " +
                                                            std::to_string(file.native().size()) + " characters of " + Utf8(file));
        }
    }
    return std::nullopt;
}

// The first archive of `source` that does not have the size registered for the base build; nothing when all have it.
std::optional<std::string> UnprovenArchive(const GameSource& source, const GameBuild& base) {
    std::vector<std::string> names{base.regional_archive};
    names.insert(names.end(), base.extra_files.begin(), base.extra_files.end());
    if (base.archive_sizes.size() != names.size()) {
        return names.front();
    }
    const std::vector<SourceEntry> files = source.Files();
    for (size_t i = 0; i < names.size(); ++i) {
        const auto file = std::find_if(files.begin(), files.end(), [&](const SourceEntry& entry) { return entry.path == names[i]; });
        if (file == files.end() || file->size != base.archive_sizes[i]) {
            return names[i];
        }
    }
    return std::nullopt;
}

// What a sce_module file is in a finished game that starts with `eboot`.
FileIdentity IdentifyFinalModule(std::span<const uint8_t> bytes, size_t module, const GameBuild& build, const FileIdentity& eboot,
                                 std::span<const GameBuild> builds) {
    FileIdentity found = IdentifyModule(bytes, module, &build, build.title_id, builds);
    if (!found.accepted() && eboot.packaging > 0 && module < build.alternate_modules.size() &&
        found.sha256 == build.alternate_modules[module]) {
        found.kind = FileKind::kKnownVariant;
    }
    return found;
}

constexpr uint64_t kMaxModule = 64ull << 20;

// Tells the player when only the executable of a refused base game stands in the way of installing it with its update.
void OfferCompletingUpdate(InstallResult& refused, const GameSource& source, const FileIdentity& eboot, const GameBuild& build,
                           std::span<const GameBuild> builds) {
    if (eboot.kind != FileKind::kUnknown || IsUpdateBuild(build) || UnprovenArchive(source, build)) {
        return;
    }
    refused.completing_update = UpdateOf(build, builds);
    for (size_t i = 0; i < std::size(kBundledModules); ++i) {
        std::vector<uint8_t> bytes;
        refused.needs_modules |= !source.Read(std::string("sce_module/") + kBundledModules[i], kMaxModule, bytes) ||
                                 !IdentifyModule(bytes, i, &build, build.title_id, builds).accepted();
    }
}

// A package that names a supported build but carries another executable is diagnosed in place, before anything is
// unpacked; nothing is returned when the installation should go on.
std::optional<InstallResult> RejectForeignExecutable(Package& package, const GameBuild& build, std::span<const GameBuild> builds) {
    const std::unique_ptr<GameSource> source = OpenPackageSource(package);
    const std::optional<FileIdentity> found = IdentifySourceExecutable(*source, build, builds);
    if (!found || found->accepted()) {
        return std::nullopt;
    }
    InstallResult refused = GameTreeFailure(CheckExecutable(*found, build, builds), *source, package.sfo(), builds);
    OfferCompletingUpdate(refused, *source, *found, build, builds);
    return refused;
}

InstallResult CheckSpace(const fs::path& dir, uint64_t needed) {
    uint64_t available = 0;
    installfs::FsError error;
    if (!installfs::SpaceAvailable(dir, available, error)) {
        return WriteFailure(error);
    }
    if (available >= needed + kSpaceMargin) {
        return {};
    }
    InstallResult result = Failure(InstallStatus::kNoSpace, "needs " + std::to_string(needed) + " bytes, " +
                                                                std::to_string(available) + " available");
    result.space_needed = needed + kSpaceMargin;
    result.space_available = available;
    return result;
}

// What laying an update over the base takes besides the update itself: nothing where the drive has hard links.
uint64_t BaseCopyBytes(const fs::path& base_app0, const fs::path& dir) {
    const fs::path probe = dir / ".install-link-test";
    installfs::FsError error;
    const bool shared = installfs::RemoveTree(probe, error) && installfs::HardLink(base_app0 / "eboot.bin", probe, error);
    installfs::RemoveTree(probe, error);
    return shared ? 0 : installfs::ListTree(base_app0, {}).bytes;
}

// The same for a package, whose installation goes on when the system does not tell the free space.
InstallResult CheckPackageSpace(const fs::path& dir, uint64_t needed) {
    InstallResult result = CheckSpace(dir, needed);
    return result.status == InstallStatus::kNoSpace ? result : InstallResult();
}

// Checks the staged game and activates it.
InstallResult FinishStaged(const fs::path& source, size_t files, uint64_t total, const Layout& layout, StagingGuard& app0_guard,
                           StagingGuard& image_guard, const InstallHooks& hooks, std::span<const GameBuild> builds,
                           const GameBuild& build, const PhaseText& phases) {
    if (installfs::FsError error; !WriteMarker(layout.app0_stage, source, 0, files, build, "full", error)) {
        return WriteFailure(error);
    }
    EnterPhase(hooks, phases.checking);
    const GameCheck staged = CheckGameTree(layout.app0_stage, builds);
    if (staged.state != GameFileState::kValid || staged.build != &build) {
        return GameTreeFailure(staged, layout.app0_stage, builds);
    }
    InstallResult activated = BuildAndActivate(layout, app0_guard, image_guard, hooks, builds, build, total, phases);
    if (!activated.ok()) {
        return activated;
    }
    InstallResult result = std::move(activated);
    result.bytes = total;
    result.files = files;
    result.build = &build;
    return result;
}

// A package that finishes its build by itself: the base package of a build without updates.
InstallResult InstallBasePackage(const fs::path& source, Package& package, const PackageResult& loaded, const Layout& layout,
                                 const InstallHooks& hooks, std::span<const GameBuild> builds, const GameBuild& build) {
    const auto phase = [&](const char* text) {
        if (hooks.phase) {
            hooks.phase(text);
        }
    };
    if (!loaded.ok()) {
        return PackageFailure(loaded);
    }
    const uint64_t total = package.total_bytes();
    if (InstallResult space = CheckPackageSpace(layout.app0.parent_path(), total); !space.ok()) {
        return space;
    }
    if (InstallResult prepared = PrepareStaging(layout); !prepared.ok()) {
        return prepared;
    }
    StagingGuard app0_guard(layout.app0_stage), image_guard(layout.image_stage);

    phase("Unpacking the game files...");
    if (const PackageResult extracted = package.Extract(layout.app0_stage, hooks.progress); !extracted.ok()) {
        return PackageFailure(extracted);
    }
    return FinishStaged(source, package.file_count(), total, layout, app0_guard, image_guard, hooks, builds, build, kPackagePhases);
}

// `folder` is set when the base game is there, but not complete.
InstallResult BaseNeeded(const GameBuild& base, const fs::path& app0, const GameCheck& check) {
    InstallResult result = Failure(InstallStatus::kUpdateNeedsBase, std::string("the base ") + base.label + " is not installed: " + check.detail);
    result.folder = Occupied(app0) ? std::string("game/prepared/") + base.folder : std::string();
    return result;
}

// An update laid over the installed base build of its title, staged and checked like any other installation.
InstallResult InstallUpdatePackage(const fs::path& source, Package& package, const PackageResult& loaded, const Layout& layout,
                                   const GameRoots& roots, const InstallHooks& hooks, std::span<const GameBuild> builds,
                                   const GameBuild& build) {
    const auto phase = [&](const char* text) {
        if (hooks.phase) {
            hooks.phase(text);
        }
    };
    const GameBuild* base_build = BaseBuildOf(build, builds);
    if (!base_build) {
        return Failure(InstallStatus::kWrongVersion, std::string("no base package for ") + build.label);
    }
    const GamePaths base = BuildPaths(roots, *base_build);
    if (const GameCheck base_check = CheckGameTree(base.app0, builds);
        base_check.state != GameFileState::kValid || base_check.build != base_build) {
        return BaseNeeded(*base_build, base.app0, base_check);
    }
    if (!loaded.ok()) {
        return PackageFailure(loaded);
    }
    const uint64_t total = package.total_bytes();
    const fs::path prepared_root = layout.app0.parent_path();
    if (InstallResult space = CheckPackageSpace(prepared_root, total + BaseCopyBytes(base.app0, prepared_root)); !space.ok()) {
        return space;
    }
    if (InstallResult prepared = PrepareStaging(layout); !prepared.ok()) {
        return prepared;
    }
    StagingGuard app0_guard(layout.app0_stage), image_guard(layout.image_stage), update_guard(layout.update);

    phase("Unpacking the update...");
    if (const PackageResult extracted = package.Extract(layout.update, hooks.progress); !extracted.ok()) {
        return PackageFailure(extracted);
    }
    phase(kPackagePhases.updating);
    if (InstallResult staged = StageUpdate(base.app0, layout.update, layout.app0_stage, hooks); !staged.ok()) {
        return staged;
    }
    return FinishStaged(source, package.file_count(), total, layout, app0_guard, image_guard, hooks, builds, build, kPackagePhases);
}

} // namespace

InstallResult StageUpdate(const fs::path& base_app0, const fs::path& update_dir, const fs::path& staged_app0,
                          const InstallHooks& hooks) {
    if (InstallResult linked = LinkTree(base_app0, staged_app0, hooks); !linked.ok()) {
        return linked;
    }
    return OverlayUpdate(update_dir, staged_app0);
}

bool ActivateInstalledBuild(const GameRoots& roots, const GameBuild& build, std::span<const GameBuild> builds) {
    const GameCheck prepared = CheckGameFiles(BuildPaths(roots, build), builds);
    return prepared.state == GameFileState::kValid && prepared.build == &build;
}

namespace {

constexpr char kRemovingSuffix[] = ".removing";

bool IsLinkOrJunction(const fs::path& named) {
    std::error_code ec;
    const fs::path path = installfs::Extended(named);
    if (fs::is_symlink(fs::symlink_status(path, ec))) {
        return true;
    }
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    return false;
#endif
}

// The build's own two folders, directly in the roots and named after the build; nothing else is ever removed.
bool OwnedFolders(const GameRoots& roots, const GameBuild& build, const Layout& layout) {
    const auto owned = [&](const fs::path& dir, const fs::path& root) {
        return dir.parent_path() == Normal(root) && dir.filename() == PathFromUtf8(build.folder) &&
               !IsLinkOrJunction(dir) && !IsLinkOrJunction(root);
    };
    return owned(layout.app0, roots.prepared) && owned(layout.image, roots.image);
}

void AddDetail(std::string& detail, const std::string& text) {
    detail += (detail.empty() ? "" : "; ") + text;
}

// The two folders of an update on their way out. Files the installer did not put there are kept beside them.
class RemovedFolders {
public:
    RemovedFolders(const GameBuild& build, std::span<const GameBuild> builds, const Layout& layout)
        : build_(build), builds_(builds), layout_(layout),
          app0_(WithSuffix(layout.app0, kRemovingSuffix)), image_(WithSuffix(layout.image, kRemovingSuffix)) {}

    bool MoveAside(std::string& detail) const {
        if (Occupied(layout_.app0) && !RenameWithRetry(layout_.app0, app0_)) {
            AddDetail(detail, Utf8(layout_.app0) + " is in use");
            return false;
        }
        if (Occupied(layout_.image) && !RenameWithRetry(layout_.image, image_)) {
            if (Occupied(app0_)) {
                RenameWithRetry(app0_, layout_.app0);
            }
            AddDetail(detail, Utf8(layout_.image) + " is in use");
            return false;
        }
        return true;
    }

    // A removal that ended between its two renames left the image behind.
    void MoveOrphanedImage() const {
        if (Occupied(app0_) && !Occupied(layout_.app0) && Occupied(layout_.image) && !Occupied(image_)) {
            RenameWithRetry(layout_.image, image_);
        }
    }

    bool Delete(std::string& detail) const {
        const bool game = DeleteOne(app0_, InstalledFolder::kGame, layout_.app0, detail);
        return DeleteOne(image_, InstalledFolder::kImage, layout_.image, detail) && game;
    }

    bool left() const { return Occupied(app0_) || Occupied(image_); }

private:
    bool DeleteOne(const fs::path& aside, InstalledFolder kind, const fs::path& home, std::string& detail) const {
        const Retired retired = RetireFolder(aside, kind, {}, WithSuffix(home, ".kept-files"), build_, builds_);
        if (!retired.kept.empty()) {
            AddDetail(detail, "files that are not part of the game were kept in " + Utf8(retired.kept));
        }
        if (!retired.done) {
            AddDetail(detail, Utf8(aside) + " left for later: " + retired.error.Describe());
        }
        return retired.done;
    }

    const GameBuild& build_;
    std::span<const GameBuild> builds_;
    const Layout& layout_;
    const fs::path app0_, image_;
};

// Under the installation lock.
RemoveResult RemoveUpdate(const GameRoots& roots, const GameBuild& build, std::span<const GameBuild> builds) {
    RemoveResult result;
    const auto fail = [&](RemoveStatus status, std::string detail) {
        result.status = status;
        result.detail = std::move(detail);
        return result;
    };
    const GameBuild* base = BaseBuildOf(build, builds);
    if (!base) {
        return fail(RemoveStatus::kNotUpdate, std::string(build.label) + " is not an update");
    }
    const Layout layout(BuildPaths(roots, build));
    if (!OwnedFolders(roots, build, layout)) {
        return fail(RemoveStatus::kForeignFolder, Utf8(layout.app0) + " is not the update's own folder");
    }
    if (!Present(layout.app0) && !Present(layout.image)) {
        return fail(RemoveStatus::kNotInstalled, std::string(build.label) + " is not installed");
    }
    std::ifstream sfo_file(installfs::Extended(layout.app0 / "sce_sys" / "param.sfo"), std::ios::binary);
    const std::string sfo((std::istreambuf_iterator<char>(sfo_file)), std::istreambuf_iterator<char>());
    sfo_file.close();
    if (Present(layout.app0) && CheckSfoIdentity(sfo, builds).build != &build) {
        return fail(RemoveStatus::kForeignFolder, Utf8(layout.app0) + " does not hold " + build.label);
    }
    const std::unique_ptr<FileLock> alone = ChangeGameFolder(layout.app0);
    if (!alone) {
        return fail(RemoveStatus::kGameRunning, "a game runs from " + Utf8(layout.app0));
    }
    // What an interrupted installation left would bring the update back at the next start.
    if (layout.Interrupted()) {
        return fail(RemoveStatus::kInUse, "an earlier installation next to " + Utf8(layout.app0) + " is still in use");
    }
    const RemovedFolders removed(build, builds, layout);
    if (removed.Delete(result.detail); removed.left()) {
        return fail(RemoveStatus::kInUse, "an earlier removal is still in use: " + result.detail);
    }
    if (!removed.MoveAside(result.detail)) {
        return fail(RemoveStatus::kInUse, result.detail);
    }
    removed.Delete(result.detail);
    // The effective active build is recomputed by precedence (LastPreparedBuild), not forced: removing an update
    // selects the base only when no other update is still installed.
    result.base_selected = LastPreparedBuild(roots, builds) == base;
    return result;
}

} // namespace

RemoveResult RemoveInstalledUpdate(const GameRoots& roots, const GameBuild& build, std::span<const GameBuild> builds) {
    const FileLock lock(InstallLockPath(roots));
    if (!lock.held()) {
        return {RemoveStatus::kBusy, "another launcher is changing the game files"};
    }
    std::vector<fs::path> kept;
    RecoverInstalls(roots, builds, kept);
    return RemoveUpdate(roots, build, builds);
}

std::vector<const GameBuild*> InstalledUpdatesOf(const GameRoots& roots, std::string_view title_id,
                                                 std::span<const GameBuild> builds) {
    std::vector<const GameBuild*> updates;
    for (const GameBuild* build : PreparedBuilds(roots, builds)) {
        if (IsUpdateBuild(*build) && title_id == build->title_id) {
            updates.push_back(build);
        }
    }
    return updates;
}

bool CanRemoveUpdatesOf(const GameRoots& roots, std::string_view title_id, std::span<const GameBuild> builds) {
    const std::vector<const GameBuild*> prepared = PreparedBuilds(roots, builds);
    const bool base = std::any_of(prepared.begin(), prepared.end(), [&](const GameBuild* build) {
        return !IsUpdateBuild(*build) && title_id == build->title_id;
    });
    return base && !InstalledUpdatesOf(roots, title_id, builds).empty();
}

RemoveAllResult RemoveInstalledUpdatesOf(const GameRoots& roots, std::string_view title_id,
                                         std::span<const GameBuild> builds) {
    RemoveAllResult result;
    const FileLock lock(InstallLockPath(roots));
    if (!lock.held()) {
        result.refused = RemoveStatus::kBusy;
        result.detail = "another launcher is changing the game files";
        return result;
    }
    std::vector<fs::path> kept;
    RecoverInstalls(roots, builds, kept);
    for (const GameBuild& build : builds) {
        if (!IsUpdateBuild(build) || title_id != build.title_id) {
            continue;
        }
        const RemoveResult removed = RemoveUpdate(roots, build, builds);
        if (removed.status == RemoveStatus::kRemoved) {
            ++result.removed;
        } else if (removed.status != RemoveStatus::kNotInstalled) {
            ++result.failed;
            result.refused = removed.status == RemoveStatus::kGameRunning ? removed.status : result.refused;
        }
        if (!removed.detail.empty() && removed.status != RemoveStatus::kNotInstalled) {
            result.detail += (result.detail.empty() ? "" : "; ") + removed.detail;
        }
    }
    for (const GameBuild& build : builds) {
        if (IsUpdateBuild(build) || title_id != build.title_id || PreparationScope(BuildPaths(roots, build).app0) != "full") {
            continue;
        }
        if (result.removed > 0) {
            std::error_code ec;
            fs::last_write_time(installfs::Extended(BuildPaths(roots, build).app0 / kPreparedMarker),
                                fs::file_time_type::clock::now(), ec);
        }
        const GameBuild* active = LastPreparedBuild(roots, builds);
        result.base_selected = active == &build;
    }
    return result;
}

bool FinishInterruptedRemovals(const GameRoots& roots, std::span<const GameBuild> builds) {
    const auto each = [&](const auto& act) {
        for (const GameBuild& build : builds) {
            const Layout layout(BuildPaths(roots, build));
            if (!BaseBuildOf(build, builds) || !OwnedFolders(roots, build, layout)) {
                continue;
            }
            if (const RemovedFolders removed(build, builds, layout); removed.left()) {
                act(removed);
            }
        }
    };
    bool clean = true;
    each([&](const RemovedFolders&) { clean = false; });
    if (clean) {
        return true;
    }
    const FileLock lock(InstallLockPath(roots));
    if (!lock.held()) {
        return false;
    }
    clean = true;
    each([&](const RemovedFolders& removed) {
        std::string detail;
        removed.MoveOrphanedImage();
        clean = removed.Delete(detail) && clean;
    });
    return clean;
}

std::string RemovalProblem(const GameRoots& roots, std::string_view title_id, std::span<const GameBuild> builds) {
    for (const GameBuild& build : builds) {
        if (IsUpdateBuild(build) || title_id != build.title_id) {
            continue;
        }
        const GameCheck base = CheckGameFiles(BuildPaths(roots, build), builds);
        if (base.state == GameFileState::kValid && base.build == &build) {
            return {};
        }
        return std::string(build.label) + ": " + (base.detail.empty() ? "not complete" : base.detail);
    }
    return "no base build";
}

bool FinishInterruptedInstalls(const GameRoots& roots, std::span<const GameBuild> builds) {
    const bool interrupted = std::any_of(builds.begin(), builds.end(), [&](const GameBuild& build) {
        return Layout(BuildPaths(roots, build)).Interrupted();
    });
    if (!interrupted) {
        return false;
    }
    const FileLock lock(InstallLockPath(roots));
    std::vector<fs::path> kept;
    return lock.held() && RecoverInstalls(roots, builds, kept);
}

bool RefusedPackageKind(InstallStatus status) {
    return status == InstallStatus::kExpectedBasePackage || status == InstallStatus::kExpectedUpdatePackage;
}

std::string PercentDone(const InstallResult& result) {
    return result.bytes_total ? std::to_string(uint64_t(100.0L * result.bytes_done / result.bytes_total)) + "%" : std::string();
}

namespace {

// "game/prepared/CUSA19610-1.00" for a path in that folder or in one the installer keeps beside it.
std::string PortFolder(const fs::path& path, const GameRoots& roots) {
    const std::pair<fs::path, const char*> known[] = {{Normal(roots.prepared), "game/prepared"}, {Normal(roots.image), "game/image"}};
    for (const auto& [root, name] : known) {
        const fs::path relative = installfs::Extended(path).lexically_relative(installfs::Extended(root));
        if (relative.empty() || *relative.begin() == "..") {
            continue;
        }
        const std::string first = Utf8(*relative.begin());
        return first == "." ? name : name + ("/" + first.substr(0, first.find(".install-")));
    }
    return "game";
}

// The failures whose cause lies in files, the drive or the system; the others say all there is to say.
bool IsTechnical(const InstallResult& result) {
    switch (result.status) {
    case InstallStatus::kReadFailed:
    case InstallStatus::kIncomplete: return result.diagnostics.empty() || result.access.failed();
    case InstallStatus::kNoSpace:
    case InstallStatus::kWriteFailed:
    case InstallStatus::kPathTooLong:
    case InstallStatus::kPrepareFailed:
    case InstallStatus::kUnexpected: return true;
    default: return false;
    }
}

struct Progress {
    std::string stage;
    uint64_t done = 0, total = 0;
};

// What is left of the attempt, and in which state the build's folders are now.
void DescribeAftermath(std::vector<std::string>& lines, const InstallResult& result, const GameRoots& roots, std::span<const GameBuild> builds) {
    const Layout layout(BuildPaths(roots, *result.target));
    std::string left;
    for (const fs::path& dir : {layout.app0_stage, layout.image_stage, layout.update}) {
        installfs::FsError error;
        if (!installfs::RemoveTree(dir, error)) {
            left += (left.empty() ? "" : ", ") + error.System();
        }
    }
    lines.push_back("  temporary files: " + (left.empty() ? "removed" : "some could not be removed: " + left));
    const bool aside = Occupied(layout.app0_backup) || Occupied(layout.image_backup);
    lines.push_back(std::string("  rollback: ") + (!result.rollback.empty() ? "not complete, " + result.rollback : aside ? "not complete" : "nothing is left to put back"));
    const bool present = Occupied(layout.app0) || Occupied(layout.image);
    const bool complete = present && CheckGameFiles({layout.app0, layout.image}, builds).state == GameFileState::kValid;
    lines.push_back(std::string("  installation before this one: ") + (complete ? "complete" : present ? "incomplete" : "none"));
}

// The block for the log and the report. It has no path of this PC and nothing of the files' contents.
void DescribeFailure(InstallResult& result, const Progress& progress, const GameRoots& roots, std::span<const GameBuild> builds) {
    result.stage = progress.stage.empty() ? "Starting" : progress.stage;
    if (result.cause.failed()) {
        result.folder = PortFolder(result.cause.path, roots);
    }
    if (!result.bytes_total) {
        result.bytes_done = progress.done;
        result.bytes_total = progress.total;
    }
    std::vector<std::string>& lines = result.diagnostics;
    const auto add = [&](const char* name, const std::string& value) {
        if (!value.empty()) {
            lines.push_back(std::string("  ") + name + ": " + value);
        }
    };
    const auto number = [](uint64_t value) { return std::to_string(value); };
    lines.push_back("The installation failed during: " + result.stage);
    add("build", result.target ? result.target->label : "not identified");
    add("where", !result.folder.empty()                      ? "the port's folder " + result.folder
                 : result.status == InstallStatus::kPrepareFailed ? "the prepared game"
                 : result.source == InstallSource::kFolder   ? "the selected folder"
                                                             : "the selected package");
    add("file", result.file);
    if (result.cause.failed()) {
        add("operation", result.cause.operation);
        add("system", result.cause.System());
        add("category", ProblemName(result.cause.problem()));
    }
    if (const PackageFault& fault = result.fault; fault.kind != PackageFault::kNone) {
        add("problem", PackageFaultName(fault.kind));
        if (fault.expected) {
            add("position", "offset " + number(fault.offset) + ", expected " + number(fault.expected) + " bytes, received " + number(fault.received));
        }
        if (fault.block_count) {
            add("blocks", "first " + number(fault.first_block) + ", count " + number(fault.block_count) + ", at " + number(fault.block));
        }
        add("unpacking", fault.decompression ? "zlib result " + std::to_string(fault.decompression) : "");
        add("package", fault.source_changed ? "its size or time changed while it was read" : "");
    }
    if (result.bytes_expected) {
        add("package size", number(result.bytes_present) + " of " + number(result.bytes_expected) + " bytes");
    }
    if (result.space_needed) {
        add("space", number(result.space_needed) + " bytes needed, " + number(result.space_available) + " free");
    }
    if (result.bytes_total) {
        add("progress", number(result.bytes_done) + " of " + number(result.bytes_total) + " bytes (" + PercentDone(result) + ")");
    }
    add("error", result.status == InstallStatus::kPrepareFailed ? result.detail : "");
    if (result.target) {
        DescribeAftermath(lines, result, roots, builds);
    }
}

// Runs one installation under the lock, after what an interrupted one left has been put in order.
InstallResult RunInstall(InstallSource source, const GameRoots& roots, const InstallHooks& hooks, std::span<const GameBuild> builds,
                         const std::function<InstallResult(const InstallHooks& hooks, const GameBuild*& target)>& install) {
    const FileLock lock(InstallLockPath(roots));
    if (!lock.held()) {
        InstallResult busy = Failure(InstallStatus::kBusy, "another installation holds " + Utf8(InstallLockPath(roots)));
        busy.source = source;
        return busy;
    }
    std::vector<fs::path> kept;
    RecoverInstalls(roots, builds, kept);
    Progress progress;
    InstallHooks followed = hooks;
    followed.phase = [&](const char* text) {
        progress = {text, 0, 0};
        EnterPhase(hooks, text);
    };
    followed.progress = [&](uint64_t done, uint64_t total) {
        progress.done = done;
        progress.total = total;
        return !hooks.progress || hooks.progress(done, total);
    };
    const GameBuild* target = nullptr;
    InstallResult result;
    try {
        result = install(followed, target);
    } catch (const std::exception& error) {
        result = Failure(InstallStatus::kUnexpected, std::string("unexpected error: ") + error.what());
        result.source = source;
    }
    result.target = target;
    for (std::string& folder : result.kept) {
        folder = PortFolder(PathFromUtf8(folder), roots);
    }
    for (const fs::path& folder : kept) {
        result.kept.push_back(PortFolder(folder, roots));
    }
    if (IsTechnical(result)) {
        DescribeFailure(result, progress, roots, builds);
    }
    return result;
}

} // namespace

InstallResult InstallGame(InstallSource source, const fs::path& path, const GameRoots& roots, const InstallHooks& hooks,
                          std::span<const GameBuild> builds) {
    try {
        if (hooks.base) {
            return InstallBaseWithUpdate(*hooks.base, {source, path}, roots, hooks, builds);
        }
        return source == InstallSource::kFolder ? InstallFromFolder(path, roots, hooks, builds)
                                                : InstallFromPackage(path, roots, hooks, builds);
    } catch (const std::exception& error) {
        InstallResult result = Failure(InstallStatus::kUnexpected, std::string("unexpected error: ") + error.what());
        result.source = source;
        return result;
    }
}

// The package as recognized: its build, whether it is the base or an update, and the base an update goes over.
static std::string PackageRecognition(const fs::path& file, const GameCheck& identity, std::span<const GameBuild> builds) {
    const GameBuild& build = *identity.build;
    std::string text = "package recognized: " + Utf8(file.filename()) + " is " + build.label + " (" +
                       (identity.layer > 0 ? "update" : "base") + ", layer " + std::to_string(identity.layer + 1) + " of " +
                       std::to_string(build.layers.size());
    if (const GameBuild* base = BaseBuildOf(build, builds); base && identity.layer > 0) {
        text += std::string(", laid over ") + base->label;
    }
    return text + ")";
}

// Opens the file the player chose as a package; `source` becomes its full path.
static InstallResult OpenPackageFile(const fs::path& chosen, const GameRoots& roots, std::span<const GameBuild> builds, Package& package,
                                     fs::path& source) {
    source = Normal(chosen);
    bool ordinary = false;
    installfs::FsError error;
    if (!installfs::IsOrdinaryFile(source, ordinary, error)) {
        return AccessFailure(error);
    }
    if (!ordinary) {
        return Failure(InstallStatus::kNotPackage, Utf8(source));
    }
    if (OverlapsAnyBuild(source, roots, builds)) {
        return Failure(InstallStatus::kOverlapping, Utf8(source));
    }
    const PackageResult opened = package.Open(installfs::Extended(source));
    return opened.ok() ? InstallResult() : PackageFailure(opened);
}

static InstallResult InstallPackage(const fs::path& package_file, const GameRoots& roots, const InstallHooks& hooks,
                                    std::span<const GameBuild> builds, const GameBuild*& target) {
    EnterPhase(hooks, "Checking the package...");
    Package package;
    fs::path source;
    if (InstallResult refused = OpenPackageFile(package_file, roots, builds, package, source); !refused.ok()) {
        return refused;
    }
    const GameCheck identity = CheckPackageIdentity(package.sfo(), builds);
    if (identity.state != GameFileState::kValid) {
        if (identity.state == GameFileState::kDifferentVersion && package.LoadFiles().ok()) {
            return UnsupportedOrFailure(identity, *OpenPackageSource(package), package.sfo(), builds);
        }
        return Failure(FromCheck(identity), identity.detail);
    }
    const GameBuild& build = *identity.build;
    target = &build;
    const std::string recognition = PackageRecognition(source, identity, builds);
    const auto recognized = [&](InstallResult result) {
        result.recognition = recognition;
        return result;
    };
    if (hooks.expected == PackageKind::kBase && identity.layer > 0) {
        return recognized(Failure(InstallStatus::kExpectedBasePackage, std::string("update package for ") + build.label));
    }
    if (hooks.expected == PackageKind::kUpdate && identity.layer == 0) {
        return recognized(Failure(InstallStatus::kExpectedUpdatePackage, std::string("base package for ") + build.label));
    }
    if (std::optional<InstallResult> refused = RefuseUpdateOfOtherTitle(roots, hooks, builds, build)) {
        return recognized(*refused);
    }
    if (std::optional<InstallResult> reused = ReuseInstalledBuild(roots, builds, build, hooks.replace_active)) {
        return recognized(*reused);
    }
    const PackageResult loaded = package.LoadFiles();
    if (loaded.ok()) {
        if (std::optional<InstallResult> foreign = RejectForeignExecutable(package, build, builds)) {
            return recognized(*foreign);
        }
    }
    const Layout layout(BuildPaths(roots, build));
    if (std::optional<InstallResult> refused = RefuseUnreachableFolder(layout, build)) {
        return recognized(*refused);
    }
    if (identity.layer > 0) {
        return recognized(InstallUpdatePackage(source, package, loaded, layout, roots, hooks, builds, build));
    }
    return recognized(InstallBasePackage(source, package, loaded, layout, hooks, builds, build));
}

InstallResult InstallFromPackage(const fs::path& package, const GameRoots& roots, const InstallHooks& hooks, std::span<const GameBuild> builds) {
    return RunInstall(InstallSource::kPackage, roots, hooks, builds, [&](const InstallHooks& followed, const GameBuild*& target) {
        return InstallPackage(package, roots, followed, builds, target);
    });
}

namespace {

// An extracted game folder: what it holds and which build it is.
struct FolderGame {
    fs::path path;
    installfs::TreeListing tree;
    const GameBuild* build = nullptr;
    bool update_only = false;
};

InstallResult FolderFailure(const GameCheck& check, const fs::path& folder, std::span<const GameBuild> builds) {
    InstallResult result = GameTreeFailure(check, folder, builds);
    if (result.status == InstallStatus::kUnsupportedBuild && !check.eboot_sha256.empty()) {
        result.status = InstallStatus::kUnknownExecutable;
        OfferCompletingUpdate(result, *OpenFolderSource(folder), check.executable, *check.build, builds);
    }
    return result;
}

InstallResult TreeFailure(const installfs::TreeListing& tree) {
    const std::string where = tree.where.empty() ? std::string("the folder") : Utf8(tree.where);
    switch (tree.problem) {
    case installfs::TreeProblem::kNone: break;
    case installfs::TreeProblem::kLink: return Failure(InstallStatus::kUnsafeFolder, where + " is a link");
    case installfs::TreeProblem::kSpecialFile: return Failure(InstallStatus::kUnsafeFolder, where + " is a special file");
    case installfs::TreeProblem::kTooDeep: return Failure(InstallStatus::kUnsafeFolder, where + " is nested too deep");
    case installfs::TreeProblem::kUnreadable: return AccessFailure(tree.error);
    }
    return {};
}

// The build's first archive in the folder that is not a CPK, or whose contents reach past its end: a cut-off copy.
std::string DamagedArchive(const fs::path& folder, const GameBuild& build, std::string& why) {
    std::vector<const char*> names(build.extra_files.begin(), build.extra_files.end());
    if (build.regional_archive) {
        names.push_back(build.regional_archive);
    }
    for (const char* name : names) {
        const fs::path file = installfs::Extended(folder / name);
        if (!std::string_view(name).ends_with(".CPK") || !Present(file)) {
            continue;
        }
        CpkArchive archive;
        if (!archive.Open(file, &why)) {
            return name;
        }
        std::error_code ec;
        const uint64_t size = fs::file_size(file, ec);
        for (const CpkEntry& entry : archive.entries()) {
            if (ec || entry.size > size || entry.offset > size - entry.size) {
                why = entry.path + " reaches past the end of the archive";
                return name;
            }
        }
    }
    return {};
}

// Finds out what the chosen folder is; the result is a refusal unless ok().
InstallResult RecognizeFolder(const fs::path& chosen, const GameRoots& roots, const InstallHooks& hooks,
                              std::span<const GameBuild> builds, FolderGame& game) {
    EnterPhase(hooks, "Checking game folder...");
    const fs::path named = chosen.has_filename() ? chosen : chosen.parent_path();
    std::error_code ec;
    const fs::file_status status = fs::status(installfs::Extended(named), ec);
    if (!fs::is_directory(status)) {
        const bool absent = status.type() == fs::file_type::not_found || !ec;
        if (!absent) {
            return AccessFailure({"open folder", named, ec});
        }
        return Failure(absent ? InstallStatus::kNotGameFolder : InstallStatus::kReadFailed, Utf8(named) + " is not a readable folder");
    }
    if (installfs::IsLink(named)) {
        return Failure(InstallStatus::kUnsafeFolder, Utf8(named) + " is a link");
    }
    game.path = Normal(named);
    if (OverlapsAnyBuild(game.path, roots, builds) || OverlapsGameFolders(game.path, roots)) {
        return Failure(InstallStatus::kOverlapping, Utf8(game.path));
    }
    const char* const identity_files[] = {"eboot.bin", "sce_sys/param.sfo"};
    const bool has_eboot = Present(game.path / identity_files[0]), has_sfo = Present(game.path / identity_files[1]);
    if (!has_eboot && !has_sfo) {
        return Failure(InstallStatus::kNotGameFolder, Utf8(game.path));
    }
    if (!has_eboot || !has_sfo) {
        const char* missing = identity_files[has_eboot ? 1 : 0];
        return FileFailure(InstallStatus::kIncomplete, missing, std::string("missing ") + missing);
    }
    game.tree = installfs::ListTree(game.path, IsSkipped);
    if (InstallResult refused = TreeFailure(game.tree); !refused.ok()) {
        return refused;
    }

    EnterPhase(hooks, "Checking game version...");
    const std::unique_ptr<GameSource> folder = OpenFolderSource(game.path);
    std::vector<uint8_t> bytes;
    folder->Read(identity_files[1], 1u << 20, bytes);
    const std::string sfo(bytes.begin(), bytes.end());
    if (SfoFields(sfo).empty()) {
        return FileFailure(InstallStatus::kReadFailed, identity_files[1], "param.sfo is damaged");
    }
    const GameCheck identity = CheckSfoIdentity(sfo, builds);
    if (identity.state != GameFileState::kValid) {
        return UnsupportedOrFailure(identity, *folder, sfo, builds);
    }
    game.build = identity.build;
    game.update_only = HoldsUpdateOnly(game.path, *game.build, builds);
    return {};
}

InstallResult InstallRecognizedFolder(const FolderGame& game, const GameRoots& roots, const InstallHooks& hooks,
                                      std::span<const GameBuild> builds) {
    const GameBuild& build = *game.build;
    if (hooks.expected == PackageKind::kBase && game.update_only) {
        return Failure(InstallStatus::kExpectedBasePackage, std::string("update folder for ") + build.label);
    }
    if (hooks.expected == PackageKind::kUpdate && !IsUpdateBuild(build)) {
        return Failure(InstallStatus::kExpectedUpdatePackage, std::string("base folder for ") + build.label);
    }
    const GameCheck check = game.update_only ? CheckUpdateTree(game.path, builds) : CheckGameTree(game.path, builds);
    if (check.state != GameFileState::kValid) {
        return FolderFailure(check, game.path, builds);
    }
    std::string why;
    if (std::string damaged = DamagedArchive(game.path, build, why); !damaged.empty()) {
        return FileFailure(InstallStatus::kReadFailed, damaged, damaged + ": " + why);
    }
    if (std::optional<InstallResult> refused = RefuseUpdateOfOtherTitle(roots, hooks, builds, build)) {
        return *refused;
    }
    if (std::optional<InstallResult> reused = ReuseInstalledBuild(roots, builds, build, hooks.replace_active)) {
        return *reused;
    }
    const Layout layout(BuildPaths(roots, build));
    if (std::optional<InstallResult> refused = RefuseUnreachableFolder(layout, build)) {
        return *refused;
    }
    const fs::path prepared = layout.app0.parent_path();
    uint64_t needed = game.tree.bytes;
    fs::path base_app0;
    if (game.update_only) {
        const GameBuild* base = BaseBuildOf(build, builds);
        base_app0 = BuildPaths(roots, *base).app0;
        if (const GameCheck installed = CheckGameTree(base_app0, builds);
            installed.state != GameFileState::kValid || installed.build != base) {
            return BaseNeeded(*base, base_app0, installed);
        }
        needed += BaseCopyBytes(base_app0, prepared);
    }

    EnterPhase(hooks, "Preparing installation...");
    if (InstallResult space = CheckSpace(prepared, needed); !space.ok()) {
        return space;
    }
    if (InstallResult ready = PrepareStaging(layout); !ready.ok()) {
        return ready;
    }
    StagingGuard app0_guard(layout.app0_stage), image_guard(layout.image_stage), update_guard(layout.update);
    EnterPhase(hooks, "Copying game files...");
    if (InstallResult copied = TransferFiles(game.path, game.tree.files, game.tree.bytes,
                                             game.update_only ? layout.update : layout.app0_stage, hooks, installfs::CopyFileTo);
        !copied.ok()) {
        return copied;
    }
    if (game.update_only) {
        EnterPhase(hooks, kFolderPhases.updating);
        if (InstallResult staged = StageUpdate(base_app0, layout.update, layout.app0_stage, hooks); !staged.ok()) {
            return staged;
        }
    }
    InstallResult result = FinishStaged(game.path, game.tree.files.size(), game.tree.bytes, layout, app0_guard, image_guard, hooks,
                                        builds, build, kFolderPhases);
    if (result.ok()) {
        EnterPhase(hooks, "Installation complete");
    }
    return result;
}

} // namespace

InstallResult InstallFromFolder(const fs::path& source_dir, const GameRoots& roots, const InstallHooks& hooks,
                                std::span<const GameBuild> builds) {
    return RunInstall(InstallSource::kFolder, roots, hooks, builds, [&](const InstallHooks& followed, const GameBuild*& target) {
        FolderGame game;
        InstallResult result = RecognizeFolder(source_dir, roots, followed, builds, game);
        if (result.ok()) {
            target = game.build;
            result = InstallRecognizedFolder(game, roots, followed, builds);
            result.recognition = "folder recognized: " + Utf8(game.path.filename()) + " is " + game.build->label + " (" +
                                 (game.update_only                ? "update alone"
                                  : IsUpdateBuild(*game.build)    ? "complete, with the update applied"
                                                                  : "base game") +
                                 ", " + std::to_string(game.tree.files.size()) + " files)";
        }
        result.source = InstallSource::kFolder;
        return result;
    });
}

namespace {

// The base game or the update of a joint installation, opened and recognized.
struct JointPart {
    InstallSource source = InstallSource::kPackage;
    fs::path path;
    Package package;
    std::unique_ptr<GameSource> files;
    std::string sfo;
    installfs::TreeListing tree; // of a folder
    uint64_t bytes = 0;
    size_t count = 0;
    const GameBuild* build = nullptr;
    bool update = false;
};

InstallResult OpenPackagePart(const InstallPart& chosen, const GameRoots& roots, std::span<const GameBuild> builds, JointPart& part) {
    if (InstallResult refused = OpenPackageFile(chosen.path, roots, builds, part.package, part.path); !refused.ok()) {
        return refused;
    }
    part.sfo = part.package.sfo();
    const GameCheck identity = CheckPackageIdentity(part.sfo, builds);
    const PackageResult loaded = part.package.LoadFiles();
    if (identity.state != GameFileState::kValid) {
        return loaded.ok() ? UnsupportedOrFailure(identity, *OpenPackageSource(part.package), part.sfo, builds)
                           : Failure(FromCheck(identity), identity.detail);
    }
    if (!loaded.ok()) {
        return PackageFailure(loaded);
    }
    part.files = OpenPackageSource(part.package);
    part.bytes = part.package.total_bytes();
    part.count = part.package.file_count();
    part.build = identity.build;
    part.update = identity.layer > 0;
    return {};
}

InstallResult OpenFolderPart(const InstallPart& chosen, const GameRoots& roots, const InstallHooks& hooks, std::span<const GameBuild> builds,
                             JointPart& part) {
    FolderGame game;
    if (InstallResult refused = RecognizeFolder(chosen.path, roots, hooks, builds, game); !refused.ok()) {
        return refused;
    }
    part.path = game.path;
    part.files = OpenFolderSource(game.path);
    std::vector<uint8_t> sfo;
    part.files->Read("sce_sys/param.sfo", 1u << 20, sfo);
    part.sfo.assign(sfo.begin(), sfo.end());
    part.bytes = game.tree.bytes;
    part.count = game.tree.files.size();
    part.tree = std::move(game.tree);
    part.build = game.build;
    part.update = game.update_only;
    return {};
}

InstallResult OpenPart(const InstallPart& chosen, const GameRoots& roots, const InstallHooks& hooks, std::span<const GameBuild> builds,
                       JointPart& part) {
    part.source = chosen.source;
    InstallResult result = chosen.source == InstallSource::kFolder ? OpenFolderPart(chosen, roots, hooks, builds, part)
                                                                   : OpenPackagePart(chosen, roots, builds, part);
    result.source = chosen.source;
    return result;
}

InstallResult RefusedPart(const JointPart& part, InstallResult result) {
    result.source = part.source;
    return result;
}

InstallResult PlacePart(JointPart& part, const fs::path& to, const InstallHooks& hooks) {
    if (part.source == InstallSource::kFolder) {
        return RefusedPart(part, TransferFiles(part.path, part.tree.files, part.tree.bytes, to, hooks, installfs::CopyFileTo));
    }
    const PackageResult extracted = part.package.Extract(to, hooks.progress);
    return extracted.ok() ? InstallResult() : PackageFailure(extracted);
}

// The base game's own executable may be unknown, since the update replaces it; any other fault of it refuses the base game.
InstallResult CheckJointBase(const JointPart& base, std::span<const GameBuild> builds) {
    if (IsUpdateBuild(*base.build)) {
        return Failure(InstallStatus::kExpectedBasePackage, std::string("the selected base game is ") + base.build->label);
    }
    const std::optional<FileIdentity> eboot = IdentifySourceExecutable(*base.files, *base.build, builds);
    if (!eboot) {
        return FileFailure(InstallStatus::kIncomplete, "eboot.bin", "missing eboot.bin");
    }
    if (!eboot->accepted() && eboot->kind != FileKind::kUnknown) {
        return GameTreeFailure(CheckExecutable(*eboot, *base.build, builds), *base.files, base.sfo, builds);
    }
    if (const std::optional<std::string> archive = UnprovenArchive(*base.files, *base.build)) {
        return FileFailure(InstallStatus::kUnprovenBase, *archive, *archive + " does not have the size registered for " + base.build->label);
    }
    return {};
}

InstallResult CheckJointUpdate(const JointPart& update, const GameBuild& base, std::span<const GameBuild> builds, FileIdentity& eboot) {
    if (std::string_view(update.build->title_id) != base.title_id) {
        InstallResult result = Failure(InstallStatus::kUpdateForOtherTitle, std::string(update.build->label) + " does not go over " + base.label);
        result.update_title_id = update.build->title_id;
        return result;
    }
    if (!update.update || BaseBuildOf(*update.build, builds) != &base) {
        return Failure(InstallStatus::kExpectedUpdatePackage, std::string("not an update alone: ") + update.build->label);
    }
    const std::optional<FileIdentity> found = IdentifySourceExecutable(*update.files, *update.build, builds);
    if (!found) {
        return FileFailure(InstallStatus::kIncomplete, "eboot.bin", "the update brings no eboot.bin");
    }
    if (!found->accepted()) {
        return GameTreeFailure(CheckExecutable(*found, *update.build, builds), *update.files, update.sfo, builds);
    }
    eboot = *found;
    return {};
}

// Every module of the finished game, taken from `update` where it brings one, else from `base`.
InstallResult CheckJointModules(const GameSource& base, const GameSource& update, const GameBuild& build, const FileIdentity& eboot,
                                std::span<const GameBuild> builds) {
    for (size_t i = 0; i < std::size(kBundledModules); ++i) {
        const std::string name = std::string("sce_module/") + kBundledModules[i];
        std::vector<uint8_t> bytes;
        const bool brought = update.Read(name, kMaxModule, bytes);
        if ((!brought && !base.Read(name, kMaxModule, bytes)) || bytes.empty()) {
            return FileFailure(InstallStatus::kIncomplete, name, "missing " + name);
        }
        const FileIdentity found = IdentifyFinalModule(bytes, i, build, eboot, builds);
        if (found.accepted()) {
            continue;
        }
        const std::string detail = name + (brought ? " of the update is " : " of the base game is ") + FileKindName(found.kind) + ": SHA-256 " + found.sha256;
        if (found.kind == FileKind::kOtherBuild) {
            InstallResult result = FileFailure(InstallStatus::kMixedFiles, name, detail);
            result.mixed = name + Tr(" is from ") + found.build->label + Tr(", but the game would be ") + build.label + ".";
            return result;
        }
        return FileFailure(found.kind == FileKind::kUnknown ? InstallStatus::kUnprovenModule : InstallStatus::kReadFailed, name, detail);
    }
    return {};
}

// Lays the base game without its executable, then the update, into the staging folder.
InstallResult StageJoint(JointPart& base, JointPart& update, const Layout& layout, const InstallHooks& hooks,
                         std::span<const GameBuild> builds) {
    EnterPhase(hooks, "Copying the base game...");
    if (InstallResult placed = PlacePart(base, layout.app0_stage, hooks); !placed.ok()) {
        return placed;
    }
    installfs::FsError error;
    if (!installfs::RemoveTree(layout.app0_stage / "eboot.bin", error)) {
        return WriteFailure(error);
    }
    EnterPhase(hooks, "Copying the update...");
    if (InstallResult placed = PlacePart(update, layout.update, hooks); !placed.ok()) {
        return placed;
    }
    const GameCheck check = CheckUpdateTree(layout.update, builds);
    if (check.state != GameFileState::kValid || check.build != update.build) {
        return RefusedPart(update, GameTreeFailure(check, layout.update, builds));
    }
    EnterPhase(hooks, kFolderPhases.updating);
    if (InstallResult laid = OverlayUpdate(layout.update, layout.app0_stage); !laid.ok()) {
        return laid;
    }
    std::string why;
    if (std::string damaged = DamagedArchive(layout.app0_stage, *update.build, why); !damaged.empty()) {
        return FileFailure(InstallStatus::kReadFailed, damaged, damaged + ": " + why);
    }
    const std::unique_ptr<GameSource> staged = OpenFolderSource(layout.app0_stage);
    const GameSource& files = *staged;
    return CheckJointModules(files, files, *update.build, check.executable, builds);
}

InstallResult InstallJoint(JointPart& base, JointPart& update, const GameRoots& roots, const InstallHooks& hooks,
                           std::span<const GameBuild> builds) {
    if (InstallResult refused = CheckJointBase(base, builds); !refused.ok()) {
        return RefusedPart(base, std::move(refused));
    }
    FileIdentity eboot;
    if (InstallResult refused = CheckJointUpdate(update, *base.build, builds, eboot); !refused.ok()) {
        return RefusedPart(update, std::move(refused));
    }
    const GameBuild& build = *update.build;
    if (InstallResult refused = CheckJointModules(*base.files, *update.files, build, eboot, builds); !refused.ok()) {
        UnsupportedReport report = DiagnoseUnsupportedBuild(*base.files, base.sfo, builds);
        refused.diagnostics = std::move(report.lines);
        refused.diagnosed = std::move(report.game);
        return RefusedPart(base, std::move(refused));
    }
    if (std::optional<InstallResult> reused = ReuseInstalledBuild(roots, builds, build, hooks.replace_active)) {
        return *reused;
    }
    const Layout layout(BuildPaths(roots, build));
    if (std::optional<InstallResult> refused = RefuseUnreachableFolder(layout, build)) {
        return *refused;
    }
    const uint64_t total = base.bytes + update.bytes;
    if (InstallResult space = CheckSpace(layout.app0.parent_path(), total); !space.ok()) {
        return RefusedPart(base, std::move(space));
    }
    if (InstallResult ready = PrepareStaging(layout); !ready.ok()) {
        return ready;
    }
    StagingGuard app0_guard(layout.app0_stage), image_guard(layout.image_stage), update_guard(layout.update);
    if (InstallResult staged = StageJoint(base, update, layout, hooks, builds); !staged.ok()) {
        return staged;
    }
    return FinishStaged(base.path, base.count + update.count, total, layout, app0_guard, image_guard, hooks, builds, build, kFolderPhases);
}

} // namespace

InstallResult InstallBaseWithUpdate(const InstallPart& base, const InstallPart& update, const GameRoots& roots, const InstallHooks& hooks,
                                    std::span<const GameBuild> builds) {
    return RunInstall(InstallSource::kPackage, roots, hooks, builds, [&](const InstallHooks& followed, const GameBuild*& target) {
        EnterPhase(followed, "Checking the base game...");
        JointPart base_part, update_part;
        if (InstallResult refused = OpenPart(base, roots, followed, builds, base_part); !refused.ok()) {
            return refused;
        }
        EnterPhase(followed, "Checking the update...");
        if (InstallResult refused = OpenPart(update, roots, followed, builds, update_part); !refused.ok()) {
            return refused;
        }
        target = update_part.build;
        InstallResult result = InstallJoint(base_part, update_part, roots, followed, builds);
        result.recognition = std::string("base game recognized: ") + base_part.build->label + "; update recognized: " + update_part.build->label;
        return result;
    });
}

InstallMessage DescribeInstall(InstallStatus status) {
    switch (status) {
    case InstallStatus::kInstalled:
        return {Tr("Game installed"), Tr("The game files are in place.")};
    case InstallStatus::kCancelled:
        return {Tr("Installation cancelled"), Tr("The installed game was not changed.")};
    case InstallStatus::kNotPackage:
        return {Tr("Not a PS4 package"), Tr("Select the 13 Sentinels: Aegis Rim .pkg file.")};
    case InstallStatus::kUnsupportedPackage:
        return {Tr("This package cannot be unpacked"),
                Tr("It is encrypted for a PS4 console. Select a decrypted (fake) PKG of the game.")};
    case InstallStatus::kNotGameFolder:
        return {Tr("Not a game folder"),
                Tr("Select the folder that contains eboot.bin, sce_module and sce_sys.")};
    case InstallStatus::kWrongGame:
        return {Tr("Wrong game"), Tr("This is not 13 Sentinels: Aegis Rim.")};
    case InstallStatus::kWrongVersion:
        return {Tr("Different version of 13 Sentinels: Aegis Rim"),
                Tr("This port supports ") + SupportedBuildsText() + "."};
    case InstallStatus::kIncomplete:
        return {Tr("Game files missing"),
                Tr("The package is incomplete or some of the game's files are missing. Copy or download it again.")};
    case InstallStatus::kReadFailed:
        return {Tr("Could not read the game files"),
                Tr("The package could not be read or is damaged. Check the file, then try again.")};
    case InstallStatus::kOverlapping:
        return {Tr("Choose another file"),
                Tr("Select your game package, not a file inside the port's own game folder.")};
    case InstallStatus::kNoSpace:
        return {Tr("Not enough free space"),
                Tr("The game needs up to 5 GB and an update up to 1.3 GB more. Free up disk space and try again.")};
    case InstallStatus::kWriteFailed:
        return {Tr("Could not install the game"), Tr("The game files could not be written next to the port.")};
    case InstallStatus::kPrepareFailed:
        return {Tr("Could not prepare the game"),
                Tr("The game's code could not be prepared. The log has the details.")};
    case InstallStatus::kUpdateNeedsBase:
        return {Tr("Base game required"),
                Tr("This package is an update. Install the base game package of the same title ID (CUSA number) "
                   "first, then install the update.")};
    case InstallStatus::kUpToDate:
        return {Tr("Already installed"), Tr("This version is already installed.")};
    case InstallStatus::kExpectedBasePackage:
        return {Tr("This is an update package"),
                Tr("Install game needs the base game. Use Install update for an update package.")};
    case InstallStatus::kExpectedUpdatePackage:
        return {Tr("This is the base game package"),
                Tr("Install update needs an update package. Use Install game for the base game.")};
    case InstallStatus::kUpdateForOtherTitle:
        return {Tr("Update for another game version"),
                Tr("Install the matching game version before applying this update.")};
    case InstallStatus::kUnsupportedBuild:
        return {Tr("13 Sentinels: Aegis Rim version not supported yet"),
                Tr("Nothing was installed. A technical report of this version was made and written to the latest log. "
                   "Sharing it, here or on GitHub, helps to add support; no game files are needed.")};
    case InstallStatus::kUnsafeFolder:
        return {Tr("This folder cannot be used"),
                Tr("It contains links or special files. Select a folder that holds the game's own files.")};
    case InstallStatus::kUnknownExecutable:
        return {Tr("Executable not recognized"),
                Tr("The folder is a supported version, but its eboot.bin is not one this port knows, so nothing was "
                   "installed. If it is a translation, install it on the Mods page. A technical report was made and "
                   "written to the latest log. Please share the latest log, or just that report, when reporting it.")};
    case InstallStatus::kMixedFiles:
        return {Tr("Files of different versions"), Tr("The package mixes files of different versions of the game. Use another copy of it.")};
    case InstallStatus::kBusy:
        return {Tr("Another installation is running"), Tr("Wait for it to finish, then try again.")};
    case InstallStatus::kGameRunning:
        return {Tr("The game is running"), Tr("Close the game before changing its files. Nothing was installed.")};
    case InstallStatus::kPathTooLong:
        return {Tr("The port's folder path is too long"),
                Tr("The game's files could not be opened there. Move the port to a folder with a shorter path, then install "
                   "again.")};
    case InstallStatus::kUnprovenBase:
        return {Tr("Base game not recognized"),
                Tr("The game data of the selected base game is not the one this port knows, so the update cannot complete it. "
                   "Nothing was installed.")};
    case InstallStatus::kUnprovenModule:
        return {Tr("This update cannot complete the base game"),
                Tr("A file of sce_module would stay from the base game, and it is not one this port knows. Nothing was installed. "
                   "An update that brings its own sce_module files can be used. A technical report was made.")};
    case InstallStatus::kUnexpected: break;
    }
    return {Tr("Could not install the game"), Tr("An unexpected error occurred. The log has the details.")};
}

// The messages that name the source, for an extracted folder.
static InstallMessage DescribeFolderInstall(const InstallResult& result) {
    switch (result.status) {
    case InstallStatus::kInstalled:
        return {Tr("Game installed"), Tr("The game files are in place. The folder you selected is no longer needed.")};
    case InstallStatus::kIncomplete:
        return {Tr("Game files missing"),
                (result.file.empty() ? std::string(Tr("A required file")) : result.file) +
                    Tr(" is missing or empty in this folder. Extract or copy the game again.")};
    case InstallStatus::kReadFailed:
        return {Tr("Could not read the game files"),
                result.file.empty() ? std::string(Tr("Some files of this folder could not be read. Check the folder, then try again."))
                                    : result.file + Tr(" is damaged or incomplete. Extract or copy the game again.")};
    case InstallStatus::kOverlapping:
        return {Tr("Choose another folder"),
                Tr("Select your own extracted game folder, not one that holds, or is inside, the port's game folder.")};
    case InstallStatus::kNoSpace:
        return {Tr("Not enough free space"),
                Tr("Free up disk space and try again.")};
    case InstallStatus::kMixedFiles:
        return {Tr("Files of different versions"), Tr("Extract the game again, or copy the whole update over it.")};
    case InstallStatus::kUpdateNeedsBase:
        return {Tr("Base game required"),
                Tr("This folder holds only an update. Install the base game of the same title ID (CUSA number) first, then "
                   "install the update.")};
    case InstallStatus::kExpectedBasePackage:
        return {Tr("This folder holds only an update"),
                Tr("Install game needs the base game, or a complete folder with the update already applied. Use Install "
                   "update for this folder.")};
    case InstallStatus::kExpectedUpdatePackage:
        return {Tr("This folder holds the base game"),
                Tr("Install update needs an update. Use Install game for the base game.")};
    default:
        return DescribeInstall(result.status);
    }
}

// The end of a message about files that could not be read or written.
static std::string WhereItStopped(const InstallResult& result) {
    std::string text;
    if (!result.file.empty() && result.bytes_total) {
        text = Tr(" It stopped at ") + PercentDone(result) + Tr(", with ") + result.file + ".";
    }
    return text + (result.rollback.empty() ? Tr(" What was installed before was not changed.")
                                           : Tr(" The earlier installation is put back the next time the launcher starts."));
}

static InstallMessage DescribePackageFault(const InstallResult& result) {
    const char* const incomplete = Tr("Incomplete package");
    if (result.fault.source_changed || result.fault.kind == PackageFault::kSourceChanged) {
        return {Tr("The package changed during the installation"),
                Tr("Another program was still writing it. Wait until the file is complete, then try again.")};
    }
    switch (result.fault.kind) {
    case PackageFault::kUnexpectedEnd:
        return {incomplete, Tr("The package ends before all of its data. Copy the whole package again, then retry.")};
    case PackageFault::kNeverWritten:
        return {incomplete, Tr("The package has its full size, but a part of it is empty, as an unfinished copy leaves it. Copy the "
                               "whole package again, then retry.")};
    default:
        return {Tr("The package's data is not valid"),
                Tr("The package was read, but a part of it could not be unpacked. Copy the package again, then retry.")};
    }
}

// Something the system refused in the port's own folders.
static InstallMessage DescribeOwnFolder(const InstallResult& result) {
    const std::string folder = Tr("the port's folder ") + result.folder;
    if (result.status == InstallStatus::kReadFailed) {
        return {Tr("Could not read the installed game"),
                Tr("The base game in ") + folder + Tr(" could not be read (") + result.cause.System() +
                    Tr("). Install the base game again, then the update.")};
    }
    std::string text = Tr("The game files could not be written to ") + folder;
    switch (result.cause.problem()) {
    case installfs::FsProblem::kInUse:
        text += Tr(": another program is using it. Close the game and that program, then try again.");
        break;
    case installfs::FsProblem::kAccessDenied:
        text += Tr(": the system gives no access to it, or a program has files of it open. Close other programs and check the "
                   "folder's permissions, then try again.");
        break;
    default:
        text += " (" + result.cause.System() + Tr("). Check that its drive is connected and working, then try again.");
    }
    return {Tr("Could not install the game"), text};
}

static std::string DescribeReplaced(const InstallResult& result) {
    std::string text = result.repaired ? Tr(" It replaced an incomplete installation.") : "";
    for (size_t i = 0; i < result.kept.size(); ++i) {
        text += (i == 0 ? Tr(" Files that are not part of the game were kept in ") : Tr(" and ")) + result.kept[i];
    }
    return text + (result.kept.empty() ? "" : ".");
}

static InstallMessage DescribeAccess(const InstallResult& result) {
    const bool folder = result.source == InstallSource::kFolder;
    switch (result.access.problem()) {
    case installfs::FsProblem::kNotFound:
        return {folder ? Tr("Folder or file not found") : Tr("File not found"),
                Tr("It was moved or deleted, or its drive is no longer connected. Select it again.")};
    case installfs::FsProblem::kAccessDenied:
        return {folder ? Tr("No permission to read this folder") : Tr("No permission to read this file"),
                Tr("The game files could not be read: the system gives this program no access. Check the permissions of the files "
                   "and of their folder, or copy them to a folder of your own, then try again.")};
    case installfs::FsProblem::kInUse:
        return {Tr("The game files are in use"), Tr("Another program is using them. Close it, then try again.")};
    case installfs::FsProblem::kPathTooLong:
        return {Tr("The path is too long"), Tr("Move the game files to a folder with a shorter path, then try again.")};
    default:
        return {Tr("Could not read the game files"),
                Tr("The system reported an error while reading them (") + result.access.System() +
                    Tr("). Check that the drive is connected and working, then try again.")};
    }
}

// Why a supported version's unknown eboot.bin was refused, and what else can be done with that game.
static std::string DescribeUnknownExecutable(const InstallResult& result) {
    std::string text;
    if (result.diagnosed.variant) {
        text += Tr("This is a variant of this version that other players have reported too. It has not been verified yet, so nothing "
                   "was installed. ");
    } else {
        text += result.source == InstallSource::kFolder ? Tr("The folder") : Tr("The package");
        text += Tr(" is a supported version, but its eboot.bin is not one this port knows, so nothing was installed. If it is a "
                   "translation, install it on the Mods page. ");
    }
    if (const GameBuild* update = result.completing_update) {
        text += std::string(Tr("Its game data is the expected one: with your own update ")) + update->version +
                Tr(", which replaces eboot.bin, it can be installed now. ");
        if (result.needs_modules) {
            text += Tr("The update also has to bring its own sce_module files. ");
        }
    }
    return text + Tr("A technical report was made and written to the latest log. Please share the latest log, or just that report, when "
                     "reporting it.");
}

InstallMessage DescribeInstall(const InstallResult& result) {
    if (result.access.failed() || result.fault.kind != PackageFault::kNone ||
        (result.cause.failed() && (result.status == InstallStatus::kReadFailed || result.status == InstallStatus::kWriteFailed))) {
        InstallMessage failed = result.access.failed()                          ? DescribeAccess(result)
                                : result.fault.kind != PackageFault::kNone      ? DescribePackageFault(result)
                                                                                : DescribeOwnFolder(result);
        failed.text += WhereItStopped(result);
        return failed;
    }
    InstallMessage message =
        result.source == InstallSource::kFolder ? DescribeFolderInstall(result) : DescribeInstall(result.status);
    if (result.status == InstallStatus::kUpdateForOtherTitle) {
        message.title = Tr("This update is for ") + result.update_title_id +
                        (result.installed_title_id.empty() ? std::string(Tr(", not for the selected base game"))
                                                           : Tr(", but the installed game is ") + result.installed_title_id);
        if (result.installed_title_id.empty()) {
            message.text = Tr("Select an update with the title ID (CUSA number) of the base game.");
        }
    }
    if (result.status == InstallStatus::kUnsupportedBuild && result.source == InstallSource::kPackage && result.file == "eboot.bin") {
        message = {Tr("Executable not recognized"), DescribeUnknownExecutable(result)};
    }
    if (result.status == InstallStatus::kInstalled) {
        message.text += DescribeReplaced(result);
    }
    if (result.status == InstallStatus::kNoSpace && result.space_needed) {
        message.text = Tr("The installation needs ") + FormatSize(result.space_needed) + Tr(" and ") + FormatSize(result.space_available) +
                       Tr(" is free. Free up disk space and try again.");
    }
    if (result.status == InstallStatus::kUpdateNeedsBase && !result.folder.empty()) {
        message.text = Tr("The base game in the port's folder ") + result.folder +
                       Tr(" is incomplete. Use Install game with the base game to repair it, then install the update.");
    }
    if (result.status == InstallStatus::kUnknownExecutable) {
        message.text = DescribeUnknownExecutable(result);
    }
    if (result.bytes_expected) {
        message = {Tr("Incomplete package"),
                   Tr("The package is incomplete: it has ") + FormatSize(result.bytes_present) + Tr(" of ") +
                       FormatSize(result.bytes_expected) + Tr(". Copy the whole package again, then retry.")};
    }
    if (result.status == InstallStatus::kUnsupportedBuild && result.diagnosed.edition) {
        message.title = Tr("Known edition, not supported yet: ") + std::string(result.diagnosed.edition->label);
        message.text = std::string(Tr("The selected game is the ")) + result.diagnosed.edition->region + Tr(" release (") +
                       result.diagnosed.edition->title_id +
                       Tr("), whatever its file name says. The port recognizes this edition, but its executable, game features and languages were never "
                          "validated, so nothing was installed. A technical report was made and written to the latest log. "
                          "Sharing it, here or on GitHub, is what is needed to validate it; no game files are.");
    }
    if (!result.mixed.empty()) {
        message.text = result.mixed + " " + message.text;
    }
    return message;
}

} // namespace tsr
