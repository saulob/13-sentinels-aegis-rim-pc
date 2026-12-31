// What F10 has to do, asked of the program's own overlay. A rule returns what is wrong, so that
// tsr-cheats-menu-parity-counterproofs can ask the same of a defect.
#pragma once

#include <tuple>

#include "compare.h"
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
    float dpi = 1.0f;
    int counter_corner = -1; // -1: no frame counter
    bool portuguese = false;
    int selected = 0;
};

// The panel's text with the cheats as they are now.
inline dragon::Content ContentNow() {
    dragon::Content content;
    content.title = tsr::Tr("CHEATS");
    content.close_hint = std::string("F10 ") + tsr::Tr("Close");
    content.note = tsr::Tr("Not saved to the launcher");
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        const CheatInfo& cheat = *cheat_info(CheatId(id));
        dragon::Row row{tsr::Tr(cheat.name), "", false};
        if (cheat_unavailable(cheat.id)) {
            row.state = tsr::Tr("Unavailable");
        } else if (cheat.kind == CHEAT_ACTION) {
            row.state = tsr::Tr("Give");
            row.lit = true;
        } else {
            row.state = tsr::Tr(cheat_value_name(cheat.id, cheat_value(cheat.id)));
            row.lit = cheat_value(cheat.id) != 0;
        }
        content.rows.push_back(row);
    }
    return content;
}

// Opens the panel on that screen and compares it with Dragon's; `pictures` also gets the two side by side.
inline Problems LikeDragon(const Screen& screen, const fs::path* pictures = nullptr) {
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
    const Frame port = game.Settled();
    const int width = int(screen.size.x), height = int(screen.size.y);
    const float base = 18.0f * std::max(screen.size.y / 1080.0f, 0.75f);
    const float counter_size = base * float(settings.overlay_scale.load()) / 100.0f;
    const bool counter_above = screen.counter_corner == 1;

    dragon::Content content = ContentNow();
    content.selected = screen.selected;
    content.display_scale = screen.dpi;
    content.counter_bottom =
        counter_above ? TsrOverlayBox::Place(1, 0.0f, counter_size, counter_size, {0, 0, screen.size.x, screen.size.y}).rect.y1 : 0.0f;
    const Frame reference = DrawDragon(content, width, height);

    Problems problems;
    const List* const panel = port.Window(kPanel);
    if (!panel) {
        return {"the panel is not drawn"};
    }
    Bounds drawn;
    for (const ImDrawVert& vertex : panel->vertices) {
        drawn.Add(vertex.pos);
    }
    const float em = base * dragon::MenuScale(screen.dpi, screen.size.x, base);
    const float margin = em * 0.8f;
    const float top = counter_above ? content.counter_bottom + margin * 0.5f : margin;
    if (std::abs(drawn.x1 - (screen.size.x - margin)) > 1.5f || std::abs(drawn.y0 - top) > 1.5f) problems.insert("not at the top right");
    if (std::abs((drawn.x1 - drawn.x0) - em * dragon::kMenuWidthEm) > 2.0f) problems.insert("wrong width");
    if (drawn.x1 - drawn.x0 > std::max(dragon::kMenuMaxWidthShare * screen.size.x, dragon::kMenuWidthEm * base) + 2.0f) problems.insert("too wide");
    if (drawn.y1 > screen.size.y - margin + 1.5f) problems.insert("taller than the screen");
    if (Painted(*panel, kGold).empty()) problems.insert("the border is not Dragon's gold");

    for (const auto& [ours, theirs, part] : {std::tuple{panel, reference.Window("##dcp_cheat_menu"), "window"},
                                             std::tuple{port.ChildOf(kPanel), reference.ChildOf("##dcp_cheat_menu"), "rows"}}) {
        if (const std::string difference = Difference(ours, theirs); !difference.empty()) {
            std::printf("    %s, %s: %s\n", screen.name, part, difference.c_str());
            problems.insert("differs from Dragon's panel");
        }
    }
    if (pictures) {
        const List* const counter = screen.counter_corner >= 0 ? port.Window("##Foreground") : nullptr;
        if (!SaveSideBySide(*pictures / (std::string(screen.name) + ".png"), reference, port, counter)) {
            problems.insert("the picture cannot be written");
        }
    }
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
    if (reached) problems.insert("input of the panel reaches the game");
    if (!game.Key(SDL_SCANCODE_Z, true)) problems.insert("the game gets nothing afterwards");
    game.Key(SDL_SCANCODE_Z, false);
    return problems;
}

} // namespace menus
