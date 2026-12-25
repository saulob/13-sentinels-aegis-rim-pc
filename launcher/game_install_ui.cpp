#include "game_install_ui.h"

#include <algorithm>
#include <cfloat>

#include <imgui.h>

#include "localization/ui_text.h"

namespace tsr {
namespace {

constexpr InstallSource kSources[] = {InstallSource::kPackage, InstallSource::kFolder};

// A menu at the button just drawn, as wide as the button and inside the window. Escape, B and a click elsewhere close it.
std::optional<InstallRequest> SourceMenu(bool open, PackageKind kind) {
    const char* popup = kind == PackageKind::kUpdate ? "update_source" : "install_source";
    const ImVec2 button_min = ImGui::GetItemRectMin(), button_max = ImGui::GetItemRectMax();
    if (open) {
        ImGui::OpenPopup(popup);
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float gap = ImGui::GetFontSize() * 0.25f;
    float width = button_max.x - button_min.x;
    for (const InstallSource source : kSources) {
        width = std::max(width, ImGui::CalcTextSize(InstallSourceLabel(source)).x + style.WindowPadding.x * 2);
    }
    const float height = ImGui::GetTextLineHeight() * 2 + style.ItemSpacing.y + style.WindowPadding.y * 2;
    const float left = std::max(viewport->WorkPos.x, std::min(button_min.x, viewport->WorkPos.x + viewport->WorkSize.x - width));
    const bool above = button_max.y + gap + height > viewport->WorkPos.y + viewport->WorkSize.y;
    ImGui::SetNextWindowPos(ImVec2(left, above ? button_min.y - gap : button_max.y + gap), ImGuiCond_Always,
                            ImVec2(0.0f, above ? 1.0f : 0.0f));
    ImGui::SetNextWindowSize(ImVec2(width, 0.0f), ImGuiCond_Always);
    if (!ImGui::BeginPopup(popup)) {
        return std::nullopt;
    }
    std::optional<InstallRequest> chosen;
    for (const InstallSource source : kSources) {
        if (ImGui::Selectable(InstallSourceLabel(source))) {
            chosen = InstallRequest{source, kind};
        }
        if (source == kSources[0]) {
            ImGui::SetItemDefaultFocus();
        }
    }
    ImGui::EndPopup();
    return chosen;
}

} // namespace

std::optional<InstallRequest> InstallGameButton(trg::Ui& ui, bool reinstall, const std::function<bool()>& allowed) {
    const bool clicked = reinstall ? ImGui::Button(Tr("Reinstall game..."), ImVec2(-FLT_MIN, 0))
                                   : ui.AccentButton("Install game...");
    return SourceMenu(clicked && allowed(), PackageKind::kBase);
}

std::optional<InstallRequest> InstallUpdateButton(bool disabled, const std::function<bool()>& allowed) {
    ImGui::BeginDisabled(disabled);
    const bool clicked = ImGui::Button(Tr("Install update..."), ImVec2(-FLT_MIN, 0));
    ImGui::EndDisabled();
    return SourceMenu(clicked && allowed(), PackageKind::kUpdate);
}

} // namespace tsr
