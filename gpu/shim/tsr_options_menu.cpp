// SPDX-License-Identifier: GPL-2.0-or-later
#include "tsr_options_ui.h"

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <SDL3/SDL.h>
#include "cheats.h"
#include "tsr_accent.h"
#include "tsr_options_menu.h"
#include "localization/ui_text.h"
#include "imgui.h"

namespace TsrOptionsUi {

namespace {

using TsrOptions::Page;

constexpr uint32_t kChordButtons = (1u << SDL_GAMEPAD_BUTTON_LEFT_STICK) | (1u << SDL_GAMEPAD_BUTTON_RIGHT_STICK);

// The menu's text height as a share of the window height, so it reads the same from the couch at any size.
constexpr float kFontShareOfHeight = 1.0f / 46.0f;
constexpr float kWidthEm = 40.0f;
constexpr int kMinVisibleRows = 4;
// The footer reserves a line each for the restart banner and the status message, plus the hints line.
constexpr float kFooterOptionalLines = 2.0f;
constexpr char kArrowLeft[] = "\xE2\x80\xB9";
constexpr char kArrowRight[] = "\xE2\x80\xBA";

constexpr double kMaxChipsWaitSeconds = 2.0;
constexpr char kUnavailable[] = "Unavailable";
constexpr char kMaxChipsQuestion[] =
    "Your Meta-Chips become 999,999,999. This cannot be undone, and it stays in your save when you save the game.";
constexpr char kMaxChipsDone[] = "You have 999,999,999 Meta-Chips now.";
constexpr char kMaxChipsAlready[] = "You already have the most Meta-Chips.";
constexpr char kMaxChipsRefused[] = "Nothing changed: your Meta-Chips could not be read.";
constexpr char kMaxChipsNowhere[] = "Nothing changed: go where the game shows your Meta-Chips first.";

const ImVec4 kPanel(0.03f, 0.04f, 0.09f, 0.94f);
const ImVec4 kDim(0.64f, 0.66f, 0.76f, 1.0f);
const ImVec4 kShade(0.0f, 0.0f, 0.0f, 0.55f);
const ImVec4 kWarn(0.95f, 0.72f, 0.30f, 1.0f);

struct PadChord {
    uint32_t buttons = 0;
    tsr::menu::Chord chord{kChordButtons};
};
std::map<uint32_t, PadChord> pad_chords;

enum class Kind { Setting, Cheat, Answer, Info };
enum MaxChipsAnswer : size_t { kKeepChips, kTakeMaxChips };

struct RowRef {
    Kind kind;
    size_t index;
};

struct Info {
    std::string label;
    std::string value;
};

// Which rows are on screen.
struct View {
    Page page = Page::Display;
    bool asking = false;
    bool operator==(const View&) const = default;
};

struct State {
    Page page = Page::Display;
    int row = 0;
    int first = 0;
    bool focused = false;
    bool asking = false; ///< the rows are the answers to the Max Meta-Chips question
    double requested_at = 0.0;
    View drawn;
    std::optional<View> clicked; ///< what was on screen when the click, or the first of a double click, began
    std::string status;
};
State state;

TsrOptions::Options& Model() {
    static TsrOptions::Options model{TsrSettings::Get()};
    return model;
}

std::string KeyName(int scancode) {
    const char* name = SDL_GetScancodeName(SDL_Scancode(scancode));
    return name && *name ? name : "-";
}

std::vector<Info> Hotkeys() {
    const auto& settings = TsrSettings::Get();
    return {{tsr::Tr("Options menu"), KeyName(TsrOptions::kKey) + "  /  L3 + R3"},
            {tsr::Tr("Cheats menu"), KeyName(settings.cheats_key)},
            {tsr::Tr("Display mode"), KeyName(settings.window_mode_key)},
            {tsr::Tr("Frame counter"), KeyName(TsrSettings::kFrameCounterKey)}};
}

bool Offered(const TsrOptions::Setting& setting) {
    return TsrOptions::Available(setting, TsrSettings::Get()) && Model().Listed(setting.id);
}

std::vector<RowRef> RowsOf(Page page) {
    std::vector<RowRef> rows;
    if (page == Page::Cheats) {
        if (state.asking) {
            return {{Kind::Answer, kKeepChips}, {Kind::Answer, kTakeMaxChips}};
        }
        for (size_t id = 0; id < CHEAT_COUNT; ++id) {
            rows.push_back({Kind::Cheat, id});
        }
    } else if (page == Page::Controls) {
        for (const TsrOptions::Setting& setting : TsrOptions::kSettings) {
            if (setting.page == page && Offered(setting)) {
                rows.push_back({Kind::Setting, size_t(setting.id)});
            }
        }
        const size_t hotkeys = Hotkeys().size();
        for (size_t i = 0; i < hotkeys; ++i) {
            rows.push_back({Kind::Info, i});
        }
    } else {
        for (const TsrOptions::Setting& setting : TsrOptions::kSettings) {
            if (setting.page == page && Offered(setting)) {
                rows.push_back({Kind::Setting, size_t(setting.id)});
            }
        }
    }
    return rows;
}

std::string Label(const RowRef& row) {
    switch (row.kind) {
    case Kind::Setting: return tsr::Tr(TsrOptions::kSettings[row.index].label);
    case Kind::Cheat: return tsr::Tr(cheat_info(CheatId(row.index))->name);
    case Kind::Answer: return tsr::Tr(row.index == kTakeMaxChips ? "Give me the most Meta-Chips" : "Cancel");
    case Kind::Info: return Hotkeys()[row.index].label;
    }
    return {};
}

std::string Help(const RowRef& row) {
    switch (row.kind) {
    case Kind::Setting: {
        const TsrOptions::Setting& setting = TsrOptions::kSettings[row.index];
        return setting.apply == TsrOptions::Apply::Restart
                   ? std::string(tsr::Tr(setting.help)) + " " + tsr::Tr("Applies after a restart.")
                   : std::string(tsr::Tr(setting.help));
    }
    case Kind::Cheat: {
        const CheatInfo& cheat = *cheat_info(CheatId(row.index));
        if (const char* reason = cheat_unavailable(cheat.id)) {
            return tsr::Tr(reason);
        }
        return std::string(tsr::Tr(cheat.description)) +
               (cheat.kind == CHEAT_ACTION ? std::string(" ") + tsr::Tr("Works in a battle or in a menu that shows your Meta-Chips.") : "") +
               (cheat.permanent ? std::string(" ") + tsr::Tr("What you gain stays in your save.") : "");
    }
    case Kind::Answer: return tsr::Tr(kMaxChipsQuestion);
    case Kind::Info: return {};
    }
    return {};
}

std::string NoteOf(Page page) {
    const std::string note = tsr::Tr(TsrOptions::PageNote(page));
    const int cheats_key = TsrSettings::Get().cheats_key;
    return page == Page::Cheats && cheats_key != 0 ? note + " " + KeyName(cheats_key) + tsr::Tr(" opens and closes this page.") : note;
}

float RowHeight(float em) {
    return ImGui::GetFrameHeight() + em * 0.3f;
}

float WrappedHeight(const std::string& text, float wrap_width) {
    return text.empty() ? 0.0f : ImGui::CalcTextSize(text.c_str(), nullptr, false, wrap_width).y;
}

void CloseQuestion() {
    state.asking = false;
    state.row = CHEAT_MAX_META_CHIPS;
}

void ChangeCheat(CheatId id, int direction) {
    const CheatInfo& cheat = *cheat_info(id);
    if (cheat_unavailable(id)) {
        return;
    }
    if (cheat.kind == CHEAT_ACTION) {
        if (direction == 0 && max_chips_state() == MAX_CHIPS_IDLE) {
            state.asking = true;
            state.row = kKeepChips;
        }
        return;
    }
    const int* const end = cheat.values + cheat.value_count;
    const int current = int(std::find(cheat.values, end, cheat_value(id)) - cheat.values);
    const int next = direction == 0 ? tsr::menu::NextChoiceWrapping(current, cheat.value_count)
                                    : tsr::menu::StepChoice(current, cheat.value_count, direction);
    cheat_choose(id, cheat.values[next]);
}

void AnswerQuestion(size_t answer) {
    CloseQuestion();
    if (answer == kTakeMaxChips && max_chips_request()) {
        state.requested_at = ImGui::GetTime();
    }
}

// Turns the outcome of a request into the status line, and takes back one the game did not get to.
void WatchMaxChips() {
    const char* outcome = nullptr;
    switch (max_chips_state()) {
    case MAX_CHIPS_IDLE:
    case MAX_CHIPS_RUNNING: return;
    case MAX_CHIPS_WAITING:
        if (ImGui::GetTime() - state.requested_at < kMaxChipsWaitSeconds) {
            return;
        }
        outcome = kMaxChipsNowhere;
        break;
    case MAX_CHIPS_DONE: outcome = kMaxChipsDone; break;
    case MAX_CHIPS_ALREADY: outcome = kMaxChipsAlready; break;
    case MAX_CHIPS_REFUSED: outcome = kMaxChipsRefused; break;
    }
    max_chips_dismiss();
    if (max_chips_state() == MAX_CHIPS_IDLE) {
        state.status = outcome;
    }
}

void Change(const RowRef& row, int direction) {
    state.status.clear();
    switch (row.kind) {
    case Kind::Setting: {
        const TsrOptions::Id id = TsrOptions::Id(row.index);
        const TsrOptions::Outcome outcome = direction == 0 ? Model().Cycle(id) : Model().Step(id, direction);
        state.status = outcome.changed && !outcome.saved ? "Could not save the settings." : std::string();
        break;
    }
    case Kind::Cheat: ChangeCheat(CheatId(row.index), direction); break;
    case Kind::Answer:
        if (direction == 0) {
            AnswerQuestion(row.index);
        }
        break;
    case Kind::Info: break;
    }
}

View Shown() {
    return {state.page, state.asking};
}

void WatchClicks() {
    const int count = ImGui::GetMouseClickedCount(ImGuiMouseButton_Left);
    if (count == 1 || (count > 1 && !state.clicked)) {
        state.clicked = state.drawn;
    }
}

// The rest of a double click is not for what its first click brought up.
bool ClickIsForShown() {
    return state.clicked == Shown();
}

void SelectPage(Page page) {
    state.page = page;
    state.asking = false;
    state.row = 0;
    state.first = 0;
}

// Returns true when the menu should close.
bool HandleInput(const TsrOptions::PageList& pages, int page_index, int row_count) {
    const auto pressed = [](ImGuiKey key, bool repeat = false) { return ImGui::IsKeyPressed(key, repeat); };
    const bool circle_confirms = TsrSettings::Get().circle_confirms;
    const ImGuiKey confirm = circle_confirms ? ImGuiKey_GamepadFaceRight : ImGuiKey_GamepadFaceDown;
    const ImGuiKey back = circle_confirms ? ImGuiKey_GamepadFaceDown : ImGuiKey_GamepadFaceRight;
    if (pressed(back)) {
        return !CancelQuestion();
    }
    if (pressed(ImGuiKey_GamepadL1) || pressed(ImGuiKey_Q)) {
        SelectPage(pages.pages[size_t(tsr::menu::WrapIndex(page_index, int(pages.count), -1))]);
        return false;
    }
    if (pressed(ImGuiKey_GamepadR1) || pressed(ImGuiKey_E) || pressed(ImGuiKey_Tab)) {
        SelectPage(pages.pages[size_t(tsr::menu::WrapIndex(page_index, int(pages.count), 1))]);
        return false;
    }
    if (pressed(ImGuiKey_GamepadDpadUp, true) || pressed(ImGuiKey_GamepadLStickUp, true) || pressed(ImGuiKey_UpArrow, true)) {
        state.row = tsr::menu::WrapIndex(state.row, row_count, -1);
    }
    if (pressed(ImGuiKey_GamepadDpadDown, true) || pressed(ImGuiKey_GamepadLStickDown, true) ||
        pressed(ImGuiKey_DownArrow, true)) {
        state.row = tsr::menu::WrapIndex(state.row, row_count, 1);
    }
    const std::vector<RowRef> rows = RowsOf(state.page);
    if (rows.empty()) {
        return false;
    }
    const RowRef& row = rows[size_t(std::clamp(state.row, 0, int(rows.size()) - 1))];
    if (pressed(ImGuiKey_GamepadDpadLeft, true) || pressed(ImGuiKey_GamepadLStickLeft, true) ||
        pressed(ImGuiKey_LeftArrow, true)) {
        Change(row, -1);
    }
    if (pressed(ImGuiKey_GamepadDpadRight, true) || pressed(ImGuiKey_GamepadLStickRight, true) ||
        pressed(ImGuiKey_RightArrow, true)) {
        Change(row, 1);
    }
    if (pressed(confirm) || pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter) ||
        pressed(ImGuiKey_Space)) {
        Change(row, 0);
    }
    return false;
}

// The page whose name was clicked.
std::optional<Page> DrawTabs(const TsrOptions::PageList& pages, int page_index, const ImVec4& accent, float em) {
    std::optional<Page> clicked;
    ImGui::TextColored(kDim, "%s[LB]", kArrowLeft);
    for (size_t i = 0; i < pages.count; ++i) {
        ImGui::SameLine(0.0f, em * 0.9f);
        const bool selected = int(i) == page_index;
        const char* name = tsr::Tr(TsrOptions::PageName(pages.pages[i]));
        ImGui::PushStyleColor(ImGuiCol_Text, selected ? accent : kDim);
        ImGui::PushID(int(i));
        if (ImGui::Selectable(name, false, ImGuiSelectableFlags_None, ImGui::CalcTextSize(name)) && !selected && ClickIsForShown()) {
            clicked = pages.pages[i];
        }
        if (selected) {
            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddLine(ImVec2(min.x, max.y + 2.0f), ImVec2(max.x, max.y + 2.0f),
                                                ImGui::GetColorU32(accent), 2.0f);
        }
        ImGui::PopID();
        ImGui::PopStyleColor();
    }
    ImGui::SameLine(0.0f, em * 0.9f);
    ImGui::TextColored(kDim, "[RB]%s", kArrowRight);
    return clicked;
}

struct RowClick {
    int row;
    int direction;
};

std::optional<RowClick> DrawRows(const std::vector<RowRef>& rows, int visible, const ImVec4& accent,
                                 const ImVec4& focus, float em) {
    std::optional<RowClick> result;
    const float height = RowHeight(em);
    const float pad = em * 0.5f;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImGuiIO& io = ImGui::GetIO();
    const int last = std::min(state.first + visible, int(rows.size()));
    bool pointed = false;
    for (int i = state.first; i < last; ++i) {
        const RowRef& row = rows[size_t(i)];
        ImGui::PushID(i);
        const bool clicked = ImGui::Selectable("##row", false, ImGuiSelectableFlags_None, ImVec2(0.0f, height));
        if (!pointed && ImGui::IsItemHovered()) { // rows can share a pixel, and a click there is the first one's
            pointed = true;
            if (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f) {
                state.row = i;
            }
        }
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        const bool selected = i == state.row;
        if (selected) {
            draw->AddRectFilled(min, max, ImGui::GetColorU32(focus), 3.0f);
        }
        const float y = min.y + (height - ImGui::GetFontSize()) * 0.5f;
        std::string value;
        bool lit = selected;
        bool warn = false;
        bool steppable = false;
        const bool disabled = row.kind == Kind::Setting && !Model().Applies(TsrOptions::Id(row.index));
        const std::string label = Label(row);
        draw->AddText(ImVec2(min.x + pad, y), disabled ? ImGui::GetColorU32(kDim) : ImGui::GetColorU32(ImGuiCol_Text), label.c_str());
        switch (row.kind) {
        case Kind::Setting: {
            const TsrOptions::Setting& setting = TsrOptions::kSettings[row.index];
            const std::string shown = Model().Shown(TsrOptions::Id(row.index));
            const int index = TsrOptions::ChoiceIndex(setting, shown);
            value = index >= 0 ? std::string(tsr::Tr(std::string(setting.choices[size_t(index)].label))) : shown;
            if (index >= 0 && !disabled) {
                value = std::string(kArrowLeft) + "  " + value + "  " + kArrowRight;
            }
            steppable = !disabled;
            lit = selected && !disabled;
            if (setting.apply == TsrOptions::Apply::Restart) {
                const float label_w = ImGui::CalcTextSize(label.c_str()).x;
                draw->AddText(ImVec2(min.x + pad + label_w + em * 0.5f, y), ImGui::GetColorU32(kDim), tsr::Tr("(restart)"));
            }
            break;
        }
        case Kind::Cheat: {
            const CheatInfo& cheat = *cheat_info(CheatId(row.index));
            if (cheat_unavailable(cheat.id)) {
                value = tsr::Tr(kUnavailable);
                lit = false;
            } else if (cheat.kind == CHEAT_ACTION) {
                value = max_chips_state() == MAX_CHIPS_IDLE ? kArrowRight : "...";
            } else {
                const int current = cheat_value(cheat.id);
                value = std::string(kArrowLeft) + "  " + tsr::Tr(cheat_value_name(cheat.id, current)) + "  " + kArrowRight;
                steppable = true;
                lit = selected || current != 0;
            }
            break;
        }
        case Kind::Answer: break;
        case Kind::Info: value = Hotkeys()[row.index].value; break;
        }
        const float value_w = ImGui::CalcTextSize(value.c_str()).x;
        draw->AddText(ImVec2(max.x - pad - value_w, y), ImGui::GetColorU32(warn ? kWarn : lit ? accent : kDim),
                      value.c_str());
        ImGui::PopID();
        if (clicked && ClickIsForShown()) {
            const float x = io.MousePos.x;
            const int direction = !steppable ? 0
                                  : x >= max.x - pad - value_w && x < max.x - pad - value_w * 0.5f ? -1
                                  : x >= max.x - pad - value_w * 0.5f                                ? 1
                                                                                                     : 0;
            result = RowClick{i, direction};
        }
    }
    if (int(rows.size()) > visible) {
        const float spacing = ImGui::GetStyle().ItemSpacing.y;
        const float total = float(visible) * height + float(visible - 1) * spacing;
        const float x = origin.x + width + em * 0.3f;
        const float thumb = total * float(visible) / float(rows.size());
        const float offset = (total - thumb) * float(state.first) / float(int(rows.size()) - visible);
        draw->AddRectFilled(ImVec2(x, origin.y), ImVec2(x + 3.0f, origin.y + total), ImGui::GetColorU32(ImVec4(1, 1, 1, 0.12f)));
        draw->AddRectFilled(ImVec2(x, origin.y + offset), ImVec2(x + 3.0f, origin.y + offset + thumb),
                            ImGui::GetColorU32(accent));
    }
    return result;
}

// Draws into the space reserved for `capacity` and pads out the rest, so what follows starts at the same Y whatever
// the page or the row is.
void ReserveSpace(float capacity, float used) {
    if (capacity > used) {
        ImGui::Dummy(ImVec2(0.0f, capacity - used));
    }
}

void DrawWrapped(const std::string& text, float capacity) {
    const float start_y = ImGui::GetCursorPosY();
    if (!text.empty()) {
        ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX());
        ImGui::TextColored(kDim, "%s", text.c_str());
        ImGui::PopTextWrapPos();
    }
    ReserveSpace(capacity, ImGui::GetCursorPosY() - start_y);
}

void DrawFooter(const ImVec4& accent, float line) {
    const float start_y = ImGui::GetCursorPosY();
    if (Model().RestartPending()) {
        ImGui::TextColored(accent, "%s", tsr::Tr(TsrOptions::kRestartNote));
    }
    if (!state.status.empty()) {
        ImGui::TextColored(accent, "%s", tsr::Tr(state.status).c_str());
    }
    ReserveSpace(line * kFooterOptionalLines, ImGui::GetCursorPosY() - start_y);
    const bool circle_confirms = TsrSettings::Get().circle_confirms;
    std::string hints;
    if (state.asking) {
        hints = std::string(tsr::Tr(circle_confirms ? "Circle (B)" : "Cross (A)")) + " / Enter  " + tsr::Tr("Choose") + "     " +
                tsr::Tr(circle_confirms ? "Cross (A)" : "Circle (B)") + " / Esc  " + tsr::Tr("Cancel");
    } else {
        hints = std::string(tsr::Tr("D-pad / Arrows  Select")) + "     " + kArrowLeft + " " + kArrowRight +
                (circle_confirms ? " / B  " : " / A  ") + tsr::Tr("Change") + "     [LB] [RB] / Q E  " + tsr::Tr("Page") +
                (circle_confirms ? "     A / Esc  " : "     B / Esc  ") + tsr::Tr("Back");
    }
    ImGui::TextColored(kDim, "%s", hints.c_str());
}

void Draw(const TsrOptions::PageList& pages, int page_index, float em, float scales) {
    const ImGuiIO& io = ImGui::GetIO();
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec4 accent(tsr::kAccentRed / 255.0f, tsr::kAccentGreen / 255.0f, tsr::kAccentBlue / 255.0f, 1.0f);
    const ImVec4 focus(accent.x, accent.y, accent.z, 0.38f);

    const float width = std::min(em * kWidthEm, io.DisplaySize.x - em * 2.0f);
    const float wrap_width = width - em * 2.0f;
    const Page page = state.page;
    state.drawn = Shown();

    float note_capacity = 0.0f, help_capacity = 0.0f;
    size_t max_rows = 0;
    for (size_t i = 0; i < pages.count; ++i) {
        const Page candidate = pages.pages[i];
        const std::vector<RowRef> rows = RowsOf(candidate);
        max_rows = std::max(max_rows, rows.size());
        note_capacity = std::max(note_capacity, WrappedHeight(NoteOf(candidate), wrap_width));
        for (const RowRef& row : rows) {
            help_capacity = std::max(help_capacity, WrappedHeight(Help(row), wrap_width));
        }
        for (const TsrOptions::Setting& setting : TsrOptions::kSettings) { // unlisted ones too: the panel keeps its size
            if (setting.page == candidate && !Model().Listed(setting.id) && TsrOptions::Available(setting, TsrSettings::Get())) {
                help_capacity = std::max(help_capacity, WrappedHeight(Help({Kind::Setting, size_t(setting.id)}), wrap_width));
            }
        }
    }
    note_capacity += em * 0.2f;
    help_capacity += em * 0.2f;

    ImGui::PushFont(nullptr, em * 1.2f / scales);
    const float title_height = ImGui::GetTextLineHeightWithSpacing();
    ImGui::PopFont();
    const float line = ImGui::GetTextLineHeightWithSpacing();
    const float separator = style.ItemSpacing.y * 2.0f + 1.0f;
    const float row_height = RowHeight(em);
    const float chrome = em * 0.8f * 2.0f + title_height + line + separator + note_capacity + separator +
                         help_capacity + line * (kFooterOptionalLines + 1.0f);
    const int fit = int((io.DisplaySize.y - em * 2.0f - chrome) / (row_height + style.ItemSpacing.y));
    const int visible = std::clamp(fit, kMinVisibleRows, int(max_rows));
    const float height = chrome + float(visible) * row_height + style.ItemSpacing.y * float(visible - 1);

    const std::vector<RowRef> rows = RowsOf(page);
    state.row = std::clamp(state.row, 0, std::max(int(rows.size()) - 1, 0));
    state.first = tsr::menu::ScrollToShow(state.row, state.first, visible, int(rows.size()));

    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), io.DisplaySize, ImGui::GetColorU32(kShade));
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Always);
    if (!state.focused) {
        state.focused = true;
        ImGui::SetNextWindowFocus();
    }
    ImGui::PushStyleColor(ImGuiCol_WindowBg, kPanel);
    ImGui::PushStyleColor(ImGuiCol_Border, accent);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, focus);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, focus);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 1.0f, em * 0.8f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                       ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoNav;
    std::optional<Page> clicked_page;
    std::optional<RowClick> clicked_row;
    if (ImGui::Begin("##tsr_options_menu", nullptr, flags)) {
        ImGui::PushFont(nullptr, em * 1.2f / scales);
        ImGui::TextColored(accent, "%s", tsr::Tr(TsrOptions::kTitle));
        ImGui::PopFont();
        clicked_page = DrawTabs(pages, page_index, accent, em);
        ImGui::Separator();
        ImGui::PushID(state.asking ? -1 : int(page)); // a button held on a row is not let go on another page's
        clicked_row = DrawRows(rows, visible, accent, focus, em);
        ImGui::PopID();
        if (visible > int(rows.size())) {
            ImGui::Dummy(ImVec2(0.0f, float(visible - int(rows.size())) * (row_height + style.ItemSpacing.y)));
        }
        DrawWrapped(NoteOf(page), note_capacity);
        ImGui::Separator();
        const std::string help = rows.empty() ? std::string() : Help(rows[size_t(state.row)]);
        DrawWrapped(help, help_capacity);
        DrawFooter(accent, line);
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(4);

    // Only now: a click can replace the rows this frame was drawn from.
    if (clicked_page) {
        SelectPage(*clicked_page);
    } else if (clicked_row) {
        state.row = clicked_row->row;
        Change(rows[size_t(clicked_row->row)], clicked_row->direction);
    }
}

} // namespace

void SettingsLoaded() {
    Model().Restarted();
}

void Reset() {
    state = {};
    max_chips_dismiss();
}

bool CheatsShown() {
    return state.page == Page::Cheats;
}

void ShowCheats() {
    SelectPage(Page::Cheats);
}

bool CancelQuestion() {
    if (!state.asking) {
        return false;
    }
    CloseQuestion();
    return true;
}

Result Frame() {
    const ImGuiIO& io = ImGui::GetIO();
    const ImGuiStyle& style = ImGui::GetStyle();
    const float scales = std::max(style.FontScaleMain * style.FontScaleDpi, 0.01f);
    const float em = std::max(ImGui::GetFontSize(), io.DisplaySize.y * kFontShareOfHeight);
    const TsrOptions::PageList pages = TsrOptions::VisiblePages();
    const int recovered = TsrOptions::RecoverPage(pages, state.page);
    if (pages.pages[size_t(recovered)] != state.page) {
        SelectPage(pages.pages[size_t(recovered)]);
    }
    WatchMaxChips();
    WatchClicks();
    const int row_count = int(RowsOf(state.page).size());
    if (HandleInput(pages, recovered, row_count)) {
        return Result::Close;
    }
    ImGui::PushFont(nullptr, em / scales);
    Draw(pages, TsrOptions::PageIndex(pages, state.page), em, scales);
    ImGui::PopFont();
    return Result::Stay;
}

bool TrackChord(uint32_t pad, int sdl_button, bool down) {
    if (sdl_button < 0 || sdl_button >= 32) {
        return false;
    }
    PadChord& chord = pad_chords[pad];
    const uint32_t bit = 1u << sdl_button;
    chord.buttons = down ? chord.buttons | bit : chord.buttons & ~bit;
    return chord.chord.Poll(chord.buttons);
}

void ForgetPad(uint32_t pad) {
    pad_chords.erase(pad);
}

} // namespace TsrOptionsUi
