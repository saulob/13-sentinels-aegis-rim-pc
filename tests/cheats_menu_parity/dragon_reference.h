// SPDX-License-Identifier: GPL-2.0-or-later
// Dragon's Crown Pro's cheat panel, copied from its gpu/shim/dcp_overlay.cpp (DrawCheatRow, CheatMenu), src/dcp_cheat_menu.h
// and src/dcp_accent.h: what the port's panel has to look like. Only what feeds it is replaced, so that both can be drawn
// with the same content. Keep the drawing as it is there.
#pragma once

#include <algorithm>
#include <cfloat>
#include <cstddef>
#include <string>
#include <vector>

#include "imgui.h"

namespace dragon {

inline constexpr float kMenuWidthEm = 21.0f;
inline constexpr float kMenuMaxScale = 3.0f;
inline constexpr float kMenuScaleStep = 0.75f;
inline constexpr float kMenuMinScale = 1.25f;
inline constexpr float kMenuMaxWidthShare = 0.45f;
inline constexpr float kMenuScrollbarTolerance = 1.0f;
inline constexpr int kAccentRed = 224;
inline constexpr int kAccentGreen = 187;
inline constexpr int kAccentBlue = 50;

constexpr float MenuScale(float display_scale, float screen_width, float em_pixels) {
    const float display = display_scale < 1.0f ? 1.0f : (display_scale > kMenuMaxScale ? kMenuMaxScale : display_scale);
    const float stepped = display * kMenuScaleStep;
    const float wanted = stepped < kMenuMinScale ? kMenuMinScale : stepped;
    const float fits = kMenuMaxWidthShare * screen_width / (kMenuWidthEm * em_pixels);
    return wanted < fits ? wanted : (fits > 1.0f ? fits : 1.0f);
}

constexpr float MenuBodyHeight(size_t row_count, float row_height, float item_spacing) {
    return row_count == 0 ? 0.0f : row_count * row_height + (row_count - 1) * item_spacing;
}

constexpr bool MenuNeedsScrollbar(float body_height, float child_height) {
    return body_height > child_height + kMenuScrollbarTolerance;
}

constexpr float MenuScrollToShowRow(float row_top, float row_bottom, float view_top, float view_bottom) {
    if (row_top < view_top) {
        return row_top - view_top;
    }
    if (row_bottom > view_bottom) {
        return row_bottom - view_bottom;
    }
    return 0.0f;
}

constexpr float MenuClampScroll(float scroll, float max_scroll) {
    const float top = max_scroll > 0.0f ? max_scroll : 0.0f;
    return scroll < 0.0f ? 0.0f : (scroll > top ? top : scroll);
}

struct Row {
    std::string label, state;
    bool lit = false;
};

// What the drawing reads.
struct Content {
    std::string title, close_hint, note;
    std::vector<Row> rows;
    int selected = 0;
    float display_scale = 1.0f;
    float counter_bottom = 0.0f; // of the frame counter in the top right corner; 0 without one
};

inline bool DrawCheatRow(const Row& row, size_t index, bool selected, float scale, const ImVec4& accent,
                         const ImVec4& focus, const ImVec4& dim) {
    const float height = ImGui::GetFrameHeight() + 4.0f * scale;
    ImGui::PushID(int(index));
    const bool pressed = ImGui::Selectable("##row", false, ImGuiSelectableFlags_None, ImVec2(0.0f, height));
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (selected) {
        draw->AddRectFilled(min, max, ImGui::GetColorU32(focus), 3.0f * scale);
    }
    const float pad = ImGui::GetFontSize() * 0.4f;
    const float y = min.y + (height - ImGui::GetFontSize()) * 0.5f;
    draw->AddText(ImVec2(min.x + pad, y), ImGui::GetColorU32(ImGuiCol_Text), row.label.c_str());
    if (!row.state.empty()) {
        draw->AddText(ImVec2(max.x - pad - ImGui::CalcTextSize(row.state.c_str()).x, y),
                      ImGui::GetColorU32(row.lit ? accent : dim), row.state.c_str());
    }
    ImGui::PopID();
    return pressed;
}

// One frame of the panel; `opening` for its first one.
inline void CheatMenu(const Content& content, bool opening) {
    ImGuiIO& io = ImGui::GetIO();
    const ImVec4 accent(kAccentRed / 255.0f, kAccentGreen / 255.0f, kAccentBlue / 255.0f, 1.0f);
    const ImVec4 dim(0.64f, 0.66f, 0.76f, 1.0f);
    const ImVec4 focus(accent.x, accent.y, accent.z, 0.42f);
    const float scale = MenuScale(content.display_scale, io.DisplaySize.x, ImGui::GetFontSize());
    const float em = ImGui::GetFontSize() * scale;
    const float margin = em * 0.8f;
    float top = margin;
    if (content.counter_bottom > 0.0f) {
        top = content.counter_bottom + margin * 0.5f;
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    const float spacing = style.ItemSpacing.y * scale;
    const float separator = std::max(style.SeparatorSize, 1.0f);
    const float row_height = em + 2.0f * style.FramePadding.y * scale + 4.0f * scale;
    const float body_height = MenuBodyHeight(content.rows.size(), row_height, spacing);
    const float header_height = em + spacing + separator + spacing;
    const float footer_height = spacing + separator + spacing + em + spacing + em;
    const float window_padding = em * 0.5f;
    const float available_height = std::max(io.DisplaySize.y - top - margin, em);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - margin, top), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(em * kMenuWidthEm, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, available_height));
    if (opening) {
        ImGui::SetNextWindowFocus();
    }
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.04f, 0.05f, 0.11f, 0.92f));
    ImGui::PushStyleColor(ImGuiCol_Border, accent);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, accent);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, focus);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, focus);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 0.7f, window_padding));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(style.FramePadding.x * scale, style.FramePadding.y * scale));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(style.ItemSpacing.x * scale, spacing));
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                       ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoNav;
    if (ImGui::Begin("##dcp_cheat_menu", nullptr, flags)) {
        ImGui::SetWindowFontScale(scale);
        ImGui::TextColored(accent, "%s", content.title.c_str());
        ImGui::Separator();
        const float body_available = available_height - window_padding * 2.0f - header_height - footer_height;
        const float child_height = std::max(std::min(body_height, body_available), 1.0f);
        const bool needs_scrollbar = MenuNeedsScrollbar(body_height, child_height);
        const ImGuiWindowFlags child_flags =
            (needs_scrollbar ? ImGuiWindowFlags_AlwaysVerticalScrollbar : ImGuiWindowFlags_NoScrollbar) |
            ImGuiWindowFlags_NoNav;
        ImGui::BeginChild("##cheat_rows", ImVec2(0.0f, child_height), ImGuiChildFlags_None, child_flags);
        ImGui::SetWindowFontScale(scale);
        const int count = int(content.rows.size());
        ImVec2 selected_min{}, selected_max{};
        for (int i = 0; i < count; ++i) {
            const bool selected = i == content.selected;
            DrawCheatRow(content.rows[size_t(i)], size_t(i), selected, scale, accent, focus, dim);
            if (selected) {
                selected_min = ImGui::GetItemRectMin();
                selected_max = ImGui::GetItemRectMax();
            }
        }
        const ImDrawList* rows = ImGui::GetWindowDrawList();
        const float scroll = ImGui::GetScrollY();
        const float wanted = MenuClampScroll(scroll + MenuScrollToShowRow(selected_min.y, selected_max.y,
                                                                          rows->GetClipRectMin().y,
                                                                          rows->GetClipRectMax().y),
                                             ImGui::GetScrollMaxY());
        if (wanted != scroll) {
            ImGui::SetScrollY(wanted);
        }
        ImGui::EndChild();
        ImGui::Separator();
        ImGui::TextColored(dim, "%s", content.close_hint.c_str());
        ImGui::TextColored(dim, "%s", content.note.c_str());
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(5);
}

} // namespace dragon
