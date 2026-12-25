// The launcher's own chooser window: a modal list of folders and .pkg files, or of folders to choose one from, usable
// with the mouse, the keyboard and a controller. It stands in for the desktop's chooser where there is none.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>

#include "file_browser.h"
#include "game_install.h"
#include "trg/launcher.h"

namespace tsr {

class PackageBrowser {
public:
    // Starts where the player last was. The first time, a package starts at the folder that holds a .pkg (the program's
    // folder, Downloads, a drive...), else the program's folder; an extracted folder starts at the home folder.
    void Open(const std::filesystem::path& program_folder, InstallSource source, PackageKind kind);
    bool active() const { return active_; }
    InstallSource source() const { return source_; }
    PackageKind kind() const { return kind_; }

    // Draws the window while it is open; returns the file, or the folder, once the player chose one. `font` is nullptr
    // for the current font.
    std::optional<std::filesystem::path> Draw(ImFont* font, float font_size, const trg::Theme& theme);

private:
    void Go(const std::filesystem::path& folder);

    bool active_ = false;
    bool popup_open_ = false;
    bool focus_list_ = false;
    bool show_all_ = false;
    InstallSource source_ = InstallSource::kPackage;
    PackageKind kind_ = PackageKind::kBase;
    std::filesystem::path folder_;
    std::vector<Place> places_;
    FolderListing listing_;
};

} // namespace tsr
