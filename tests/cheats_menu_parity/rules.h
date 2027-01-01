// What F10 has to do, asked of the program's own overlay. A rule returns what is wrong, so that
// tsr-cheats-menu-parity-counterproofs can ask the same of a defect.
#pragma once

#include "harness.h"
#include "tsr_cheat_actions.h"
#include "tsr_overlay_box.h"

namespace menus {

inline constexpr SDL_Scancode kF1 = SDL_SCANCODE_F1, kF10 = SDL_SCANCODE_F10, kEnter = SDL_SCANCODE_RETURN,
                              kEscape = SDL_SCANCODE_ESCAPE, kUp = SDL_SCANCODE_UP, kDown = SDL_SCANCODE_DOWN;
inline constexpr int kSouth = SDL_GAMEPAD_BUTTON_SOUTH, kEast = SDL_GAMEPAD_BUTTON_EAST;
inline constexpr ImU32 kGold = IM_COL32(224, 187, 50, 255);
inline constexpr ImU32 kCounterPanel = IM_COL32(7, 10, 22, 190);

// F10 in a session in which the Options menu has been shown before: its window exists and would be drawn again at once.
inline Problems Independent() {
    const Folder folder("# mine\ncheat_infinite_ep = 1\n");
    const std::string file = Read(folder.ini);
    Game game(folder.ini);
    game.Tap(kF1);
    game.Tap(kF1);
    REQUIRE(!game.captures());
    const Stored before = InEffect();
    game.Forget();
    Problems problems;
    if (game.Key(kF10, true)) problems.insert("the press reaches the game");
    game.Frames(1);
    if (game.options_seen()) problems.insert("the first frame draws Options");
    game.Frames(3);
    if (game.Key(kF10, false)) problems.insert("the release reaches the game");
    game.Frames(3);
    if (!game.Settled().Draws(kPanel)) problems.insert("the panel is not drawn");
    if (game.options_seen()) problems.insert("an Options window is drawn");
    if (game.now().Windows() > 1) problems.insert("two menus are drawn");
    if (InEffect() != before || max_chips_state() != MAX_CHIPS_IDLE) problems.insert("a cheat changes");
    if (Read(folder.ini) != file) problems.insert("the settings file changes");
    game.Tap(kEnter);
    if (Read(folder.ini) != file) problems.insert("the settings file changes");
    game.Forget();
    game.Tap(kF10);
    if (game.captures() || game.now().Draws(kPanel)) problems.insert("F10 does not close the panel");
    if (game.options_seen()) problems.insert("closing draws Options");
    return problems;
}

// F1 and L3 + R3 keep the Options menu; neither menu opens over the other.
inline Problems BothMenus() {
    const Folder folder;
    Game game(folder.ini);
    Problems problems;
    const auto chord = [&] { game.Press({SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK}); };
    const auto only = [&](const char* window) {
        const Frame& frame = game.Settled();
        return frame.Draws(window) && frame.Windows() == 1;
    };
    game.Tap(kF1);
    if (!only(kOptions)) problems.insert("F1 does not open Options");
    game.Forget();
    if (game.Tap(kF10)) problems.insert("F10 reaches the game");
    if (!only(kOptions) || game.panel_seen()) problems.insert("F10 opens over Options");
    game.Tap(kF1);
    if (game.captures()) problems.insert("F1 does not close Options");
    chord();
    if (!only(kOptions)) problems.insert("L3 + R3 does not open Options");
    chord();
    if (game.captures()) problems.insert("L3 + R3 does not close Options");
    game.Tap(kF10);
    game.Forget();
    if (game.Tap(kF1)) problems.insert("F1 reaches the game");
    if (!only(kPanel) || game.options_seen()) problems.insert("F1 opens over the panel");
    chord();
    if (!only(kPanel) || game.options_seen()) problems.insert("L3 + R3 opens over the panel");
    if (game.both_seen()) problems.insert("two menus are drawn");
    game.Tap(kF10);
    if (game.captures()) problems.insert("F10 does not close the panel");
    return problems;
}

// ------------------------------------------------------------------------ the look ---

struct Screen {
    const char* name;
    ImVec2 size;
    float width; // of the panel: 21 letters' heights, a quarter larger or as the display's scale asks, within 45 % of the screen
    float dpi = 1.0f;
    int counter_corner = -1; // -1: no frame counter
    bool portuguese = false;
    int selected = 0;
};

struct Row {
    std::vector<Letter> letters; // the cheat's name, then its state from `state` on
    size_t state = 0;
    Bounds box;
};

// The rows of the panel's list that are wholly in view, from the top.
inline std::vector<Row> RowsOf(const List& list) {
    std::vector<Row> rows;
    for (const Letter& letter : AllLetters(list)) {
        if (rows.empty() || letter.min.y >= rows.back().box.y1) {
            rows.emplace_back();
        }
        rows.back().letters.push_back(letter);
        rows.back().box.Add(letter.min);
        rows.back().box.Add(letter.max);
    }
    std::erase_if(rows, [](const Row& row) { return !std::ranges::all_of(row.letters, &Letter::whole); });
    for (Row& row : rows) {
        float widest = 0.0f;
        for (size_t i = 1; i < row.letters.size(); ++i) {
            const float gap = row.letters[i].min.x - row.letters[i - 1].max.x;
            if (gap > widest) {
                widest = gap, row.state = i;
            }
        }
    }
    return rows;
}

// Opens the panel on that screen: where it is, how large, and how its rows are laid out and coloured.
inline Problems Layout(const Screen& screen) {
    const Folder folder;
    Game game(folder.ini, screen.size, screen.dpi);
    TsrSettings::Values& settings = TsrSettings::Get();
    settings.show_fps = screen.counter_corner >= 0;
    settings.overlay_corner = screen.counter_corner >= 0 ? screen.counter_corner : 1;
    if (screen.portuguese) {
        localization::SetActiveLanguage(localization::kPortugueseBrazilKey);
    }
    cheat_choose(CHEAT_INFINITE_EP, 1);
    cheat_choose(CHEAT_DAMAGE_MULTIPLIER, 10);
    cheat_set_unavailable(CHEAT_ONE_HIT_KILL, "not in this build");
    game.Frames(3);
    game.Tap(kF10);
    for (int i = 0; i < screen.selected; ++i) {
        game.Tap(kDown);
    }
    Problems problems;
    const Frame frame = game.Settled();
    const List *const panel = frame.Window(kPanel), *const list = frame.ChildOf(kPanel);
    if (!panel || !list) {
        return {"the panel is not drawn"};
    }
    Bounds drawn;
    for (const ImDrawVert& vertex : panel->vertices) {
        drawn.Add(vertex.pos);
    }
    const float em = screen.width / 21.0f, margin = em * 0.8f;
    Bounds counter;
    if (const List* const front = frame.Window("##Foreground"); front && screen.counter_corner == 1) {
        counter = Painted(*front, kCounterPanel);
        if (counter.empty()) problems.insert("the frame counter is not drawn");
    }
    const float top = counter.empty() ? margin : counter.y1 + margin * 0.5f;
    if (std::abs(drawn.x1 - (screen.size.x - margin)) > 2.5f || std::abs(drawn.y0 - top) > 2.5f) problems.insert("not at the top right");
    if (std::abs((drawn.x1 - drawn.x0) - screen.width) > 3.0f) problems.insert("wrong width");
    if (drawn.y1 > screen.size.y - margin + 2.5f) problems.insert("taller than the screen");
    const Bounds gold = Painted(*panel, kGold);
    if (gold.empty() || gold.x1 - gold.x0 < screen.width - 4.0f) problems.insert("the border is not gold");

    const Bounds bar = Painted(*list, Selection());
    if (bar.empty()) {
        problems.insert("nothing is selected");
        return problems;
    }
    const std::vector<Row> rows = RowsOf(*list);
    if (rows.empty() || (screen.size.y >= 720 && rows.size() != CHEAT_COUNT)) problems.insert("rows are missing");
    const float pad = em * 0.4f;
    for (const Row& row : rows) {
        const Letter &first = row.letters.front(), &last = row.letters.back(), &state = row.letters[row.state];
        if (std::abs(first.min.x - (bar.x0 + pad)) > em * 0.25f || std::abs(last.max.x - (bar.x1 - pad)) > em * 0.25f) problems.insert("a row is out of line");
        if (row.state == 0 || state.min.x - row.letters[row.state - 1].max.x < em * 0.6f) problems.insert("a state touches its cheat's name");
    }
    const auto state_is = [&](CheatId cheat, ImU32 color) {
        const std::string name = WithoutSpaces(tsr::Tr(kCheatNames[cheat]));
        return std::ranges::any_of(rows, [&](const Row& row) { return Text(row.letters).starts_with(name) && row.letters[row.state].color == color; });
    };
    if (rows.size() == CHEAT_COUNT && (!state_is(CHEAT_INFINITE_EP, kGold) || !state_is(CHEAT_DAMAGE_MULTIPLIER, kGold))) problems.insert("a cheat that is on is not gold");
    if (rows.size() == CHEAT_COUNT && (state_is(CHEAT_INFINITE_HEALTH, kGold) || state_is(CHEAT_ONE_HIT_KILL, kGold))) problems.insert("a cheat that is off is gold");
    if (!game.OnRow(tsr::Tr(kCheatNames[screen.selected]))) problems.insert("the selected row is out of view");
    return problems;
}

// ------------------------------------------------------------------------ Max Meta-Chips ---

inline Problems Confirmation() {
    const Folder folder;
    Game game(folder.ini);
    Problems problems;
    const auto unasked = [&] {
        if (max_chips_state() != MAX_CHIPS_IDLE) problems.insert("Meta-Chips are requested without a question");
        max_chips_dismiss();
    };
    const auto ask = [&] {
        game.GoTo(CHEAT_MAX_META_CHIPS);
        game.Tap(kEnter);
        unasked();
        if (!game.Shows(kQuestion)) problems.insert("the question is not asked");
    };
    game.Tap(kF10);
    ask();
    if (!game.OnRow("Cancel")) problems.insert("the question starts on the confirm answer");
    game.Tap(kEnter); // Cancel
    unasked();
    if (game.Shows(kQuestion) || !game.OnRow("Max Meta-Chips")) problems.insert("Cancel does not go back");
    ask();
    game.Tap(kEscape);
    unasked();
    if (!game.captures() || game.Shows(kQuestion)) problems.insert("Escape does not cancel the question");
    ask();
    game.Press({kEast});
    unasked();
    if (!game.captures() || game.Shows(kQuestion)) problems.insert("B does not cancel the question");
    ask();
    game.Tap(kF10); // the key is no answer
    unasked();
    game.Tap(kF10);
    if (game.Shows(kQuestion) || !game.OnRow("Infinite Health")) problems.insert("the question outlives the panel");
    game.Tap(kEnter);
    cheat_choose(CHEAT_INFINITE_HEALTH, 0);
    unasked();
    ask();
    game.Tap(kDown);
    game.Tap(kEnter);
    if (max_chips_state() != MAX_CHIPS_WAITING) problems.insert("the confirmation does not ask the game");
    game.Tap(kF10);
    if (max_chips_state() != MAX_CHIPS_IDLE) problems.insert("closing leaves the request waiting");
    return problems;
}

// The game takes the request while the panel closes, so its outcome belongs to nobody any more.
inline Problems LateOutcome() {
    const Folder folder;
    Game game(folder.ini);
    Problems problems;
    game.Tap(kF10);
    max_chips_request();
    if (!max_chips_claim()) problems.insert("the game cannot take the request");
    game.Tap(kF10);
    max_chips_finish(MAX_CHIPS_DONE);
    game.Tap(kF10);
    game.Frames(3);
    if (game.Shows("You have 999,999,999")) problems.insert("the panel tells of an earlier request");
    if (max_chips_state() != MAX_CHIPS_IDLE) problems.insert("Meta-Chips cannot be asked for again");
    return problems;
}

// ------------------------------------------------------------------------ input ---

// What is still held in the panel when it closes is let go there, and only then the game reads its input again.
inline Problems Closing() {
    const Folder folder;
    Game game(folder.ini);
    Problems problems;
    game.Tap(kF10);
    bool reached = game.Key(kDown, true);
    game.Frames(3);
    reached |= game.Tap(kF10);
    if (!game.captures()) problems.insert("the game reads a key still held in the panel");
    if (game.now().Draws(kPanel)) problems.insert("a closing panel is drawn");
    reached |= game.Key(kDown, false);
    game.Frames(3);
    if (game.captures()) problems.insert("F10 does not close the panel");
    game.Tap(kF10);
    reached |= game.Button(kEast, true);
    game.Frames(3);
    if (!game.captures() || game.now().Draws(kPanel)) problems.insert("B does not wait for its release");
    reached |= game.Button(kEast, false);
    game.Frames(3);
    if (game.captures()) problems.insert("B does not close the panel");
    game.Tap(kF10);
    reached |= game.Key(kEscape, true);
    game.Frames(20);
    if (!game.captures() || game.now().Draws(kPanel)) problems.insert("Escape does not wait for its release");
    reached |= game.Key(kEscape, false);
    game.Frames(3);
    if (game.captures()) problems.insert("Escape does not close the panel");
    if (reached) problems.insert("input of the panel reaches the game");
    if (!game.Key(SDL_SCANCODE_Z, true)) problems.insert("the game gets nothing afterwards");
    game.Key(SDL_SCANCODE_Z, false);
    return problems;
}

} // namespace menus
