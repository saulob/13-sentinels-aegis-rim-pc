#include "package_browser.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>

#include "install_fs.h"
#include "install_source.h"
#include "localization/ui_text.h"
#include "utf8.h"

namespace fs = std::filesystem;

namespace tsr {
namespace {

constexpr char kPackageTitle[] = "Select your 13 Sentinels: Aegis Rim package (.pkg)";
constexpr char kExtension[] = ".pkg";

fs::path HomePlace(const std::vector<Place>& places) {
    for (const Place& place : places) {
        if (place.label == "Home") {
            return place.path;
        }
    }
    return places.empty() ? fs::current_path() : places.front().path;
}

} // namespace

void PackageBrowser::Open(const fs::path& program_folder, InstallSource source, PackageKind kind) {
    source_ = source;
    kind_ = kind;
    places_ = StandardPlaces(program_folder);
    if (source == InstallSource::kFolder) {
        const std::vector<Place> drives = DrivePlaces();
        places_.insert(places_.end(), drives.begin(), drives.end());
    }
    std::error_code ec;
    show_all_ = false;
    active_ = true;
    popup_open_ = false;
    Go(!folder_.empty() && fs::is_directory(installfs::Extended(folder_), ec) ? folder_
       : source == InstallSource::kFolder                ? HomePlace(places_)
                                                         : StartingFolder(places_, kExtension));
}

void PackageBrowser::Go(const fs::path& folder) {
    std::error_code ec;
    const fs::path resolved = fs::weakly_canonical(folder, ec);
    folder_ = ec ? folder : resolved;
    const bool every_file = show_all_ || source_ == InstallSource::kFolder;
    listing_ = ListFolder(folder_, every_file ? std::string_view() : std::string_view(kExtension), false);
    focus_list_ = true;
}

std::optional<fs::path> PackageBrowser::Draw(ImFont* font, float font_size, const trg::Theme& theme) {
    if (!active_) {
        return std::nullopt;
    }
    const bool folders = source_ == InstallSource::kFolder;
    const bool mod = kind_ == PackageKind::kMod;
    const char* title = folders || mod ? InstallSourceTitle(source_, kind_) : Tr(kPackageTitle);
    if (!popup_open_) {
        ImGui::OpenPopup(title);
        popup_open_ = true;
    }
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(viewport->Size.x * 0.88f, viewport->Size.y * 0.86f), ImGuiCond_Always);
    bool keep = true;
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
    ImGui::PushFont(font, font_size);
    const std::pair<ImGuiCol, ImVec4> colors[] = {
        {ImGuiCol_WindowBg, theme.popup},          {ImGuiCol_PopupBg, theme.popup},
        {ImGuiCol_TitleBg, theme.panel},           {ImGuiCol_TitleBgActive, theme.panel},
        {ImGuiCol_ChildBg, theme.panel},           {ImGuiCol_FrameBg, theme.frame},
        {ImGuiCol_FrameBgHovered, theme.frame_hot}, {ImGuiCol_FrameBgActive, theme.frame_active},
        {ImGuiCol_Button, theme.frame},            {ImGuiCol_ButtonHovered, theme.frame_hot},
        {ImGuiCol_ButtonActive, theme.frame_active}, {ImGuiCol_Header, ImVec4(theme.accent.x, theme.accent.y, theme.accent.z, 0.35f)},
        {ImGuiCol_HeaderHovered, theme.frame_hot}, {ImGuiCol_HeaderActive, theme.frame_active},
        {ImGuiCol_CheckMark, theme.accent},        {ImGuiCol_NavCursor, theme.accent},
        {ImGuiCol_Text, theme.text},               {ImGuiCol_TextDisabled, theme.dim}};
    for (const auto& [slot, color] : colors) {
        ImGui::PushStyleColor(slot, color);
    }
    const int pushed = static_cast<int>(std::size(colors));
    std::optional<fs::path> picked;
    if (!ImGui::BeginPopupModal(title, &keep, kFlags)) {
        active_ = false;
        ImGui::PopStyleColor(pushed);
        ImGui::PopFont();
        return std::nullopt;
    }

    const fs::path parent = folder_.parent_path();
    ImGui::BeginDisabled(parent.empty() || parent == folder_);
    if (ImGui::Button(Tr("Up"))) {
        Go(parent);
    }
    ImGui::EndDisabled();
    if (!folders) {
        ImGui::SameLine();
        if (ImGui::Checkbox(Tr("Show all files"), &show_all_)) {
            Go(folder_);
        }
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%s", Utf8(folder_).c_str());

    const char* hint = Tr(folders && mod ? "Open the folder with manifest.json, or with eboot.bin and sce_sys, then select it. "
                                           "Controller: D-pad to move, A to open, B to cancel."
                          : folders ? "Open the folder with eboot.bin, sce_module and sce_sys, then select it. "
                                    "Controller: D-pad to move, A to open, B to cancel."
                                  : "Choose the .pkg file. Controller: D-pad to move, A to choose, B to cancel.");
    const ImGuiStyle& style = ImGui::GetStyle();
    const auto button_width = [&style](const char* label) {
        return ImGui::CalcTextSize(label).x + style.FramePadding.x * 2 + style.ItemSpacing.x;
    };
    const float hint_width = ImGui::GetContentRegionAvail().x - button_width(Tr("Cancel")) -
                             (folders ? button_width(Tr("Select this folder")) : 0.0f);
    const float hint_height = style.FramePadding.y + ImGui::CalcTextSize(hint, nullptr, false, hint_width).y;
    const float footer = std::max(ImGui::GetFrameHeight(), hint_height) + style.ItemSpacing.y * 2;
    const float places_width = ImGui::GetContentRegionAvail().x * 0.24f;
    fs::path enter;
    // Flattened, so that the arrow keys and the D-pad reach the lists and the buttons alike.
    constexpr ImGuiChildFlags kListFlags = ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened;
    if (ImGui::BeginChild("places", ImVec2(places_width, -footer), kListFlags)) {
        for (size_t i = 0; i < places_.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(Tr(places_[i].label.c_str()), places_[i].path == folder_)) {
                enter = places_[i].path;
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    if (ImGui::BeginChild("files", ImVec2(0, -footer), kListFlags)) {
        if (!listing_.readable) {
            ImGui::TextDisabled("%s", Tr("This folder cannot be read."));
        } else if (listing_.entries.empty()) {
            ImGui::TextDisabled("%s", Tr(show_all_ || folders ? "This folder is empty." : "No .pkg files or folders here."));
        }
        const float right_edge = ImGui::GetContentRegionAvail().x;
        if (!parent.empty() && parent != folder_ && ImGui::Selectable(Tr("../  (parent folder)"))) {
            enter = parent;
        }
        for (size_t i = 0; i < listing_.entries.size(); ++i) {
            const FolderEntry& entry = listing_.entries[i];
            if (folders && !entry.directory) {
                ImGui::TextDisabled("%s", entry.name.c_str());
                continue;
            }
            if (focus_list_) {
                ImGui::SetKeyboardFocusHere();
                focus_list_ = false;
            }
            ImGui::PushID(static_cast<int>(i));
            const std::string label = entry.directory ? entry.name + "/" : entry.name;
            if (ImGui::Selectable(label.c_str())) {
                if (entry.directory) {
                    enter = folder_ / PathFromUtf8(entry.name);
                } else {
                    picked = folder_ / PathFromUtf8(entry.name);
                }
            }
            if (!entry.directory) {
                const std::string size = FormatSize(entry.size);
                ImGui::SameLine(right_edge - ImGui::CalcTextSize(size.c_str()).x);
                ImGui::TextDisabled("%s", size.c_str());
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();

    if (ImGui::Button(Tr("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
        ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
        keep = false;
    }
    ImGui::SameLine();
    if (folders) {
        ImGui::BeginDisabled(!listing_.readable);
        if (focus_list_) {
            ImGui::SetKeyboardFocusHere();
        }
        if (ImGui::Button(Tr("Select this folder"))) {
            picked = folder_;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
    }
    focus_list_ = false;
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("%s", hint);
    ImGui::PopTextWrapPos();

    if (!enter.empty()) {
        Go(enter);
    }
    if (!keep) {
        picked.reset();
    }
    if (picked || !keep) {
        ImGui::CloseCurrentPopup();
        active_ = false;
    }
    ImGui::EndPopup();
    ImGui::PopStyleColor(pushed);
    ImGui::PopFont();
    return picked;
}

} // namespace tsr
