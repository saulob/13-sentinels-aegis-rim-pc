// Which files of the port's own game folders the installer put there, and how a folder it has replaced goes away without
// taking a file of somebody else with it.
#pragma once

#include <filesystem>
#include <span>
#include <string_view>

#include "game_profile.h"
#include "install_fs.h"

namespace tsr {

enum class InstalledFolder { kGame, kImage };

// The installer, the Xbox icons and the preparation tool give files of these names to that folder.
bool IsInstalledName(InstalledFolder kind, std::string_view relative, std::span<const GameBuild> builds = SupportedBuilds());

// The folder has the installer's marker and the param.sfo of that build. Neither says anything about its other files.
bool IsMarkedAs(const std::filesystem::path& app0, const GameBuild& build, std::span<const GameBuild> builds = SupportedBuilds());

struct Retired {
    bool done = false;          // nothing has the folder's name any more
    std::filesystem::path kept; // where the rest is, when there was any
    installfs::FsError error;
};

// Deletes the port's files of `folder`, which `replacement` has taken the place of. Everything else is kept: it is renamed
// to `keep_as`, or to that name with a number. A game file without the marker is only deleted when the replacement has one
// of the same size. Links are kept and never followed. Without a replacement the folder is one the port itself moved aside to
// remove it: its game files, sce_sys and sce_module go.
Retired RetireFolder(const std::filesystem::path& folder, InstalledFolder kind, const std::filesystem::path& replacement,
                     const std::filesystem::path& keep_as, const GameBuild& build, std::span<const GameBuild> builds = SupportedBuilds());

} // namespace tsr
