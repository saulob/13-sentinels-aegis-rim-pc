// SPDX-License-Identifier: GPL-2.0-or-later
// Ported from Dragon's Crown Pro's dcp_overlay.cpp; look and behaviour are that panel's, so change them together.
#include "tsr_cheat_panel.h"

#include <algorithm>
#include <cfloat>
#include <optional>
#include <string>

#include <SDL3/SDL.h>
#include "localization/ui_text.h"
#include "tsr_cheat_actions.h"
#include "tsr_cheat_menu.h"
#include "tsr_settings.h"
#include "imgui.h"

namespace TsrCheatPanel {

namespace {

using namespace tsr::cheat_menu;

constexpr char kGiveVerb[] = "Give";
// Dragon's Crown Pro's gold, not this port's accent: the panel keeps that panel's colours.
constexpr int kAccentRed = 224, kAccentGreen = 187, kAccentBlue = 50;
enum Answer { kKeepChips, kTakeMaxChips, kAnswerCount };

struct State {
    MenuList list;
    bool focused = false;
    bool asking = false; // the rows are the answers to the Max Meta-Chips question
    bool drawn_asking = false;
    std::optional<bool> clicked; // what was on screen when the click, or the first of a double click, began
    double requested_at = 0.0;
    std::string status;
    int settle = 0; // frames that bring the selection into view again
};
State state;

struct CheatRowText {
    const char* state;
    bool lit;
};

int RowCount() {
    return state.asking ? int(kAnswerCount) : int(CHEAT_COUNT);
}

const char* CheatRowLabel(int row) {
    if (state.asking) {
        return tsr::Tr(row == kTakeMaxChips ? TsrCheatActions::kGiveMaxChips : TsrCheatActions::kCancel);
    }
    return tsr::Tr(cheat_info(CheatId(row))->name);
}

CheatRowText CheatRowState(int row) {
    if (state.asking) {
        return {nullptr, false};
    }
    const CheatInfo& cheat = *cheat_info(CheatId(row));
    if (cheat_unavailable(cheat.id)) {
        return {tsr::Tr(TsrCheatActions::kUnavailable), false};
    }
    if (cheat.kind == CHEAT_ACTION) {
        return {max_chips_state() == MAX_CHIPS_IDLE ? tsr::Tr(kGiveVerb) : "...", true};
    }
    const int value = cheat_value(cheat.id);
    return {tsr::Tr(cheat_value_name(cheat.id, value)), value != 0};
}

void CloseQuestion() {
    state.asking = false;
    state.list.selected = CHEAT_MAX_META_CHIPS;
    // The first frame of the cheat rows still has the answers' window size.
    state.settle = 2;
}

void ActivateCheatRow(int row) {
    state.status.clear();
    if (state.asking) {
        CloseQuestion();
        if (row == kTakeMaxChips && max_chips_request()) {
            state.requested_at = ImGui::GetTime();
        }
    } else if (TsrCheatActions::Activate(CheatId(row), 0)) {
        state.asking = true;
        state.list.Open(); // on Cancel
    }
}

// True when the row was clicked.
bool DrawCheatRow(int row, bool selected, float scale, const ImVec4& accent, const ImVec4& focus, const ImVec4& dim) {
    const float height = ImGui::GetFrameHeight() + 4.0f * scale;
    ImGui::PushID(row);
    const bool pressed = ImGui::Selectable("##row", false, ImGuiSelectableFlags_None, ImVec2(0.0f, height));
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (selected) {
        draw->AddRectFilled(min, max, ImGui::GetColorU32(focus), 3.0f * scale);
    }
    const float pad = ImGui::GetFontSize() * 0.4f;
    const float y = min.y + (height - ImGui::GetFontSize()) * 0.5f;
    const CheatRowText text = CheatRowState(row);
    draw->AddText(ImVec2(min.x + pad, y), ImGui::GetColorU32(ImGuiCol_Text), CheatRowLabel(row));
    if (text.state != nullptr) {
        draw->AddText(ImVec2(max.x - pad - ImGui::CalcTextSize(text.state).x, y),
                      ImGui::GetColorU32(text.lit ? accent : dim), text.state);
    }
    ImGui::PopID();
    return pressed;
}

void CheatMenuInput() {
    const auto pressed = [](ImGuiKey key, bool repeat = false) { return ImGui::IsKeyPressed(key, repeat); };
    const ImGuiKey confirm =
        TsrSettings::Get().circle_confirms ? ImGuiKey_GamepadFaceRight : ImGuiKey_GamepadFaceDown;
    const int count = RowCount();
    state.list.Clamp(count);
    if (pressed(ImGuiKey_GamepadDpadUp, true) || pressed(ImGuiKey_GamepadLStickUp, true) || pressed(ImGuiKey_UpArrow, true)) {
        state.list.Step(-1, count);
    }
    if (pressed(ImGuiKey_GamepadDpadDown, true) || pressed(ImGuiKey_GamepadLStickDown, true) ||
        pressed(ImGuiKey_DownArrow, true)) {
        state.list.Step(1, count);
    }
    if (pressed(confirm) || pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter) || pressed(ImGuiKey_Space)) {
        ActivateCheatRow(state.list.selected);
    }
}

void WatchClicks() {
    const int count = ImGui::GetMouseClickedCount(ImGuiMouseButton_Left);
    if (count == 1 || (count > 1 && !state.clicked)) {
        state.clicked = state.drawn_asking;
    }
}

void Wrapped(const ImVec4& color, const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

std::string CloseHint() {
    return std::string(SDL_GetScancodeName(SDL_Scancode(TsrSettings::Get().cheats_key.load()))) + " " +
           tsr::Tr(kMenuCloseHint);
}

} // namespace

void OpenCheatMenu() {
    state = {};
    state.list.Open();
    max_chips_dismiss(); // what a request of an earlier menu came to
}

void CloseCheatMenu() {
    state = {};
    max_chips_dismiss();
}

bool CancelQuestion() {
    if (!state.asking) {
        return false;
    }
    CloseQuestion();
    return true;
}

bool CheatMenu(const Surroundings& around) {
    ImGuiIO& io = ImGui::GetIO();
    const ImGuiKey back =
        TsrSettings::Get().circle_confirms ? ImGuiKey_GamepadFaceDown : ImGuiKey_GamepadFaceRight;
    if (ImGui::IsKeyPressed(back, false) && !CancelQuestion()) {
        return true;
    }
    if (const char* outcome = TsrCheatActions::TakeMaxChipsOutcome(ImGui::GetTime() - state.requested_at)) {
        state.status = outcome;
    }
    WatchClicks();
    CheatMenuInput();
    state.drawn_asking = state.asking;

    const ImVec4 accent(kAccentRed / 255.0f, kAccentGreen / 255.0f, kAccentBlue / 255.0f, 1.0f);
    const ImVec4 dim(0.64f, 0.66f, 0.76f, 1.0f);
    const ImVec4 focus(accent.x, accent.y, accent.z, 0.42f);
    const float scale = MenuScale(around.display_scale, io.DisplaySize.x, ImGui::GetFontSize());
    const float em = ImGui::GetFontSize() * scale;
    const float margin = em * 0.8f;
    const float top = around.counter_bottom > 0.0f ? around.counter_bottom + margin * 0.5f : margin;
    const ImGuiStyle& style = ImGui::GetStyle();
    const float spacing = style.ItemSpacing.y * scale;
    const float separator = std::max(style.SeparatorSize, 1.0f);
    const float row_height = em + 2.0f * style.FramePadding.y * scale + 4.0f * scale;
    const int count = RowCount();
    const float body_height = MenuBodyHeight(size_t(count), row_height, spacing);
    const float window_padding = em * 0.5f;
    const float wrap_width = em * kMenuWidthEm - 2.0f * em * 0.7f;
    const auto wrapped_height = [&](const char* text) {
        return ImGui::GetFont()->CalcTextSizeA(em, FLT_MAX, wrap_width, text).y + spacing;
    };
    const float question_height = state.asking ? wrapped_height(tsr::Tr(TsrCheatActions::kMaxChipsQuestion)) : 0.0f;
    const float status_height = state.status.empty() ? 0.0f : wrapped_height(tsr::Tr(state.status.c_str()));
    const float header_height = em + spacing + separator + spacing + question_height;
    const float footer_height = spacing + separator + spacing + em + spacing + em + status_height;
    const float available_height = std::max(io.DisplaySize.y - top - margin, em);
    const bool opening = !state.focused;
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - margin, top), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(em * kMenuWidthEm, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, available_height));
    if (opening) {
        state.focused = true;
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
    // No ImGui navigation: it would scroll the list on its own (the left stick scrolls the nav window every frame).
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                       ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoNav;
    int clicked = -1;
    if (ImGui::Begin("##tsr_cheat_menu", nullptr, flags)) {
        ImGui::SetWindowFontScale(scale);
        ImGui::TextColored(accent, "%s", tsr::Tr(kMenuTitle));
        ImGui::Separator();
        if (state.asking) {
            Wrapped(dim, tsr::Tr(TsrCheatActions::kMaxChipsQuestion));
        }
        const float body_available = available_height - window_padding * 2.0f - header_height - footer_height;
        const float child_height = std::max(std::min(body_height, body_available), 1.0f);
        const bool needs_scrollbar = MenuNeedsScrollbar(body_height, child_height);
        const ImGuiWindowFlags child_flags =
            (needs_scrollbar ? ImGuiWindowFlags_AlwaysVerticalScrollbar : ImGuiWindowFlags_NoScrollbar) |
            ImGuiWindowFlags_NoNav;
        ImGui::BeginChild("##cheat_rows", ImVec2(0.0f, child_height), ImGuiChildFlags_None, child_flags);
        // The child does not inherit the outer window's font scale.
        ImGui::SetWindowFontScale(scale);
        ImGui::PushID(state.asking ? 1 : 0); // a button held on a row is not let go on an answer
        ImVec2 selected_min{}, selected_max{};
        for (int i = 0; i < count; ++i) {
            const bool selected = i == state.list.selected;
            if (DrawCheatRow(i, selected, scale, accent, focus, dim)) {
                clicked = i;
            }
            if (selected) {
                selected_min = ImGui::GetItemRectMin();
                selected_max = ImGui::GetItemRectMax();
            }
        }
        ImGui::PopID();
        const ImDrawList* rows = ImGui::GetWindowDrawList();
        const float scroll = ImGui::GetScrollY();
        if (state.settle > 0) {
            --state.settle;
            state.list.reveal = true;
        }
        const float wanted = state.list.Resolve(scroll, ImGui::GetScrollMaxY(), selected_min.y, selected_max.y,
                                                rows->GetClipRectMin().y, rows->GetClipRectMax().y);
        if (wanted != scroll) {
            ImGui::SetScrollY(wanted);
        }
        ImGui::EndChild();
        ImGui::Separator();
        if (!state.status.empty()) {
            Wrapped(accent, tsr::Tr(state.status.c_str()));
        }
        ImGui::TextColored(dim, "%s", CloseHint().c_str());
        ImGui::TextColored(dim, "%s", tsr::Tr(kMenuNote));
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(5);

    // Only now: a click can replace the rows this frame was drawn from.
    if (clicked >= 0 && state.clicked == state.drawn_asking) {
        state.list.Click(clicked, count);
        ActivateCheatRow(clicked);
    }
    return false;
}

} // namespace TsrCheatPanel
