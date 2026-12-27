// How the player picks what to install, a PKG file or an already extracted folder, and the background task that installs
// it. No window needed.
#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "game_install.h"
#include "trg/platform.h"

namespace tsr {

struct InstallRequest {
    InstallSource source;
    PackageKind kind;
};

const char* InstallSourceLabel(InstallSource source);
const char* InstallSourceTitle(InstallSource source, PackageKind kind);
// The desktop's choosers; the launcher passes the native ones.
struct SourceChoosers {
    std::function<std::string(const std::string& title, const std::vector<trg::FileFilter>& filters)> file;
    std::function<std::string(const std::string& title)> folder;
};

// The UTF-8 path the player chose; empty when the chooser was cancelled. A chooser that changes the program's working
// folder has it put back.
std::string ChooseInstallSource(InstallSource source, PackageKind kind, const SourceChoosers& choosers);

// The launcher's own chooser is used when `preference` (FileChooserPreference) asks for it, or when there is no preference
// and the desktop has no chooser.
bool UseOwnChooser(std::string_view preference, const std::function<bool()>& desktop_has_chooser);
bool DesktopHasChooser(); // zenity or kdialog; Windows always has one

struct InstallActivity {
    bool installing = false;
    bool changing_files = false; // the controller icons are being written into the game's archives
    bool choosing = false;
    bool build_pinned = false;   // TSR_GAME_BUILD
};

// Why no installation can be started now, for the player; nullptr when one can.
const char* InstallBlockedReason(const InstallActivity& activity);

// Installs `path` on `task`'s thread, which shows the phases and the progress and can cancel it. False when an installation
// is already running. A request of kUpdateOfBase needs hooks.base. `outcome` is complete once the task has ended.
bool StartInstallTask(trg::Task& task, const InstallRequest& request, const std::filesystem::path& path, const GameRoots& roots,
                      InstallHooks hooks, std::shared_ptr<InstallResult> outcome,
                      std::span<const GameBuild> builds = SupportedBuilds());

} // namespace tsr
