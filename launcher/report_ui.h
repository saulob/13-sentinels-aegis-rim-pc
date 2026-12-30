// Small drawing helpers of the Bug Report page and its My Reports section.
#pragma once

#include <ctime>
#include <string>

#include "imgui.h"
#include "incident_report.h"
#include "localization/ui_text.h"
#include "trg/launcher.h"

namespace tsr {

inline constexpr char kMiddleDot[] = " \xC2\xB7 ";

inline void AccentText(trg::Ui& ui, const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().accent);
    ImGui::TextUnformatted(TrValue(text).c_str());
    ImGui::PopStyleColor();
}

inline void WarningText(trg::Ui& ui, const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().warn_dot);
    ImGui::TextWrapped("%s", TrValue(text).c_str());
    ImGui::PopStyleColor();
}

inline void HelpLine(const ImVec4& color, const std::string& text, bool wrap = false) {
    ImGui::PushFont(nullptr, trg::layout::kTextHelp);
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    if (wrap) ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text.c_str());
    if (wrap) ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

// `milliseconds` since the epoch, as the service counts them.
inline std::string DateText(int64_t milliseconds) { return LogDateText(std::time_t(milliseconds / 1000)); }

} // namespace tsr
