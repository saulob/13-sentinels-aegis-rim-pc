// Installs the game from the player's own fake PKG or an already extracted game folder: checks it, unpacks or copies it
// into staging folders next to the prepared game, builds the boot image, checks the result and only then swaps it in.
// Settings, saves, logs and the shader cache live elsewhere and are never touched. An extracted folder is only read: its
// files are copied, never linked.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "build_diagnostics.h"
#include "game_files.h"
#include "install_fs.h"
#include "pkg_extract.h"

namespace tsr {

enum class InstallStatus {
    kInstalled,
    kCancelled,
    kNotPackage,
    kUnsupportedPackage,
    kNotGameFolder,
    kWrongGame,
    kWrongVersion,
    kIncomplete,
    kReadFailed,
    kOverlapping,
    kNoSpace,
    kWriteFailed,
    kPrepareFailed,
    kUpdateNeedsBase,
    kUpToDate,
    kUnsupportedBuild,
    kExpectedBasePackage,
    kExpectedUpdatePackage,
    kUpdateForOtherTitle,
    kUnsafeFolder,
    kUnknownExecutable,
    kMixedFiles,
    kBusy,
    kPathTooLong,
    kUnexpected,
    kUnprovenBase,
    kUnprovenModule,
    kGameRunning,
};

// What the player asked to install. An update and a base package are refused for each other's action.
// kUpdateOfBase: an update installed together with the base game in InstallHooks::base. kMod: for mods/mod_import.h.
enum class PackageKind { kAny, kBase, kUpdate, kUpdateOfBase, kMod };

// Where the game comes from; the messages name it.
enum class InstallSource { kPackage, kFolder };

struct InstallPart {
    InstallSource source = InstallSource::kPackage;
    std::filesystem::path path;
};

struct InstallResult {
    InstallStatus status = InstallStatus::kInstalled;
    InstallSource source = InstallSource::kPackage;
    std::string detail; // for the log, not the UI
    std::vector<std::string> diagnostics; // an unsupported build or an unusable eboot.bin: the block for the log
    DiagnosedGame diagnosed;              // the game the diagnostics describe
    std::string recognition; // what a package or folder was recognized as, for the log
    std::string file;        // the game file the message names
    std::string mixed;       // kMixedFiles: which file is from which build, for the player
    installfs::FsError access; // kReadFailed: the system refused the file, so nothing is known about its contents
    uint64_t bytes_present = 0, bytes_expected = 0; // kIncomplete of a package that is cut off
    // A base game refused only for its executable: the update that can be installed together with it.
    const GameBuild* completing_update = nullptr;
    bool needs_modules = false; // that update has to bring its own sce_module files
    uint64_t space_needed = 0, space_available = 0; // kNoSpace of a folder, when known
    std::string update_title_id, installed_title_id; // kUpdateForOtherTitle
    // How an installation that failed for a technical reason ended. `stage` is empty for every other result.
    std::string stage;
    installfs::FsError cause; // what the system refused in the port's own folders, the first time it did
    PackageFault fault;       // what is wrong with the package's data
    std::string folder;       // the port's folder the failure is about, "game/prepared/..."; empty for the selected game
    std::string rollback;     // why the earlier installation is not back in its place yet
    uint64_t bytes_done = 0, bytes_total = 0;
    bool repaired = false;         // it replaced an incomplete installation
    std::vector<std::string> kept; // folders with files the port did not put into the one that was replaced
    uint64_t bytes = 0;
    size_t files = 0, linked = 0;
    const GameBuild* build = nullptr;  // the build that was installed
    const GameBuild* target = nullptr; // the build that was going to be
    bool ok() const {
        return status == InstallStatus::kInstalled || status == InstallStatus::kUpToDate;
    }
};

struct InstallHooks {
    std::function<void(const char* phase)> phase;
    // Returns false to cancel. Cancelling is possible until the new files are activated.
    std::function<bool(uint64_t done, uint64_t total)> progress;
    bool replace_active = false; // install the package even when its build is the active, ready one
    PackageKind expected = PackageKind::kAny;
    std::optional<InstallPart> base; // the base game `path` is the update of, installed together with it
    // Tests only: stands in for BuildBootImage, which needs the real executable. Returns the error, empty on success.
    std::function<std::string(const std::filesystem::path& app0, const std::filesystem::path& image_dir)> build_image;
};

// The build is the one the source identifies as; it is installed into BuildPaths(roots, build). An update is laid over the
// installed base build of its title (kUpdateNeedsBase when that is not installed). Install update (expected kUpdate)
// refuses an update of another title than the active build's (kUpdateForOtherTitle) before anything is written. On any
// failure or cancellation that build's current installation is left as it was. `path` is the .pkg file or the game folder.
// Files of others in the build's folders do not stop an installation; they are kept beside the new one (installed_files.h).
InstallResult InstallGame(InstallSource source, const std::filesystem::path& path, const GameRoots& roots,
                          const InstallHooks& hooks = {}, std::span<const GameBuild> builds = SupportedBuilds());
InstallResult InstallFromPackage(const std::filesystem::path& package, const GameRoots& roots,
                                 const InstallHooks& hooks = {}, std::span<const GameBuild> builds = SupportedBuilds());
// The folder holds a base game, an update alone, or a base game with an update already applied; the last one is complete
// and suits both actions. A folder with links, special files or an incomplete game is refused.
InstallResult InstallFromFolder(const std::filesystem::path& source, const GameRoots& roots,
                                const InstallHooks& hooks = {}, std::span<const GameBuild> builds = SupportedBuilds());

// Installs a base game and its update as the finished update build, for a base game whose eboot.bin is not known: that
// file is never prepared or run, and the base game itself is not installed. Refused unless the base game's archives are the
// registered ones and the update's executable and every module of the finished game are known (executable_identity.h).
InstallResult InstallBaseWithUpdate(const InstallPart& base, const InstallPart& update, const GameRoots& roots,
                                    const InstallHooks& hooks = {}, std::span<const GameBuild> builds = SupportedBuilds());

// Completes or undoes the installations that were interrupted, and deletes what they left. True when there was one, so
// the installed game has to be checked again.
bool FinishInterruptedInstalls(const GameRoots& roots, std::span<const GameBuild> builds = SupportedBuilds());

// Lays an unpacked update over an installed base game in `staged_app0`, which must not exist yet. The base game is not
// changed: its files are linked, and the update's files replace the links.
InstallResult StageUpdate(const std::filesystem::path& base_app0, const std::filesystem::path& update_dir,
                          const std::filesystem::path& staged_app0, const InstallHooks& hooks = {});

// True when this build's own folder is completely and correctly prepared. There is nothing to "activate": the
// effective active build is always the highest-precedence one LastPreparedBuild finds ready, automatically.
bool ActivateInstalledBuild(const GameRoots& roots, const GameBuild& build, std::span<const GameBuild> builds = SupportedBuilds());

enum class RemoveStatus { kRemoved, kNotUpdate, kNotInstalled, kForeignFolder, kInUse, kBusy, kGameRunning };

struct RemoveResult {
    RemoveStatus status = RemoveStatus::kRemoved;
    std::string detail;            // for the log, not the UI
    bool base_selected = false;    // the base is the effective active build after this removal
    bool ok() const { return status == RemoveStatus::kRemoved; }
};

// Removes an installed update build: its game folder and boot image, nothing else. The base build, the other updates,
// saves, trophies and settings live elsewhere or in other folders and are not touched; the update's files that are links
// into the base only lose that link. Both folders are first renamed aside, so a removal that cannot start changes nothing
// and one that stops halfway leaves no folder that passes as installed. Refused while another launcher changes the game
// files (kBusy) and while a game runs from the update (kGameRunning). The effective active build (LastPreparedBuild)
// is whichever remains highest in precedence; it is never forced.
RemoveResult RemoveInstalledUpdate(const GameRoots& roots, const GameBuild& build,
                                   std::span<const GameBuild> builds = SupportedBuilds());

// The prepared (ready) updates of one title, newest last.
std::vector<const GameBuild*> InstalledUpdatesOf(const GameRoots& roots, std::string_view title_id,
                                                 std::span<const GameBuild> builds = SupportedBuilds());

// True when the title's updates can be removed: there are some, and its base is installed to go back to. A folder with
// the update already applied installs without a base.
bool CanRemoveUpdatesOf(const GameRoots& roots, std::string_view title_id,
                        std::span<const GameBuild> builds = SupportedBuilds());

struct RemoveAllResult {
    size_t removed = 0;
    size_t failed = 0;
    RemoveStatus refused = RemoveStatus::kRemoved; // kBusy: nothing was tried; kGameRunning: one of them is being played
    std::string detail;         // for the log, not the UI
    bool base_selected = false; // the title's base build is the effective active build afterwards
    bool ok() const { return failed == 0 && refused == RemoveStatus::kRemoved; }
};

// Removes every installed update of one title, never the base and never another title. Each update is removed as
// RemoveInstalledUpdate does; a failure on one does not stop the others.
RemoveAllResult RemoveInstalledUpdatesOf(const GameRoots& roots, std::string_view title_id,
                                         std::span<const GameBuild> builds = SupportedBuilds());

// Why the title's base game cannot be gone back to, for the log; empty when it is complete.
std::string RemovalProblem(const GameRoots& roots, std::string_view title_id, std::span<const GameBuild> builds = SupportedBuilds());

// Finishes the removals that were interrupted. True when nothing is left; false also while another launcher changes the
// game files.
bool FinishInterruptedRemovals(const GameRoots& roots, std::span<const GameBuild> builds = SupportedBuilds());

// True when the game was chosen in the wrong action: the update package in Install game, or the reverse.
bool RefusedPackageKind(InstallStatus status);

// How much of the files was in place when an installation stopped; nothing before it started.
std::string PercentDone(const InstallResult& result);

struct InstallMessage {
    std::string title;
    std::string text;
};
InstallMessage DescribeInstall(InstallStatus status);
InstallMessage DescribeInstall(const InstallResult& result);

} // namespace tsr
