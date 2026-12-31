// F10's cheat panel through the program's own overlay: from the window's event to what reaches the renderer, compared with
// Dragon's Crown Pro's panel. No window and no GPU.
#include "cheats_menu_parity/rules.h"

#include "announced.h"

using namespace menus;

namespace {

void Rule(Problems (*rule)()) {
    const Problems problems = rule();
    const About wrong("wrong: " + Shown(problems));
    CHECK(problems.empty());
}

void Compare(std::initializer_list<Screen> screens) {
    const fs::path pictures = PathFromUtf8(TSR_PROOF_DIR);
    for (const Screen& screen : screens) {
        const Problems problems = LikeDragon(screen, &pictures);
        const About wrong(std::string(screen.name) + ", wrong: " + Shown(problems));
        CHECK(problems.empty());
    }
}

void AspectRatios() {
    Compare({{"16x9-1280x720", {1280, 720}},
             {"16x9-1920x1080", {1920, 1080}},
             {"16x9-2560x1440", {2560, 1440}},
             {"21x9-3414x1440", {3414, 1440}},
             {"21x9-3440x1440", {3440, 1440}},
             {"24x10-3456x1440", {3456, 1440}},
             {"32x9-5120x1440", {5120, 1440}}});
}
void Scales() {
    Compare({{"dpi-100", {1920, 1080}, 1.0f},
             {"dpi-150", {2560, 1440}, 1.5f},
             {"dpi-225", {2560, 1440}, 2.25f},
             {"dpi-225-narrow", {1280, 720}, 2.25f}});
}
void SmallAndScrolled() {
    Compare({{"small-640x360", {640, 360}},
             {"small-640x360-last-row", {640, 360}, 1.0f, -1, false, CHEAT_COUNT - 1},
             {"small-800x600-row-4", {800, 600}, 1.0f, -1, false, 4}});
}
void CounterAndPortuguese() {
    Compare({{"fps-top-right", {1920, 1080}, 1.0f, 1},
             {"fps-top-left", {1920, 1080}, 1.0f, 0},
             {"portuguese", {1920, 1080}, 1.0f, -1, true},
             {"portuguese-fps-640x360", {640, 360}, 1.0f, 1, true}});
}

void ElevenCheats() {
    const Folder folder;
    Game game(folder.ini);
    game.Tap(kF10);
    std::string letters = game.Read(kPanel);
    size_t at = letters.find("CHEATS");
    CHECK(at == 0);
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        const About about(kCheatNames[id]);
        CHECK(std::string_view(cheat_info(CheatId(id))->name) == kCheatNames[id]);
        const size_t row = letters.find(WithoutSpaces(std::string(kCheatNames[id]) + (id == CHEAT_MAX_META_CHIPS ? "Give" : "Off")));
        CHECK(row != std::string::npos && row >= at);
        at = row;
    }
    CHECK(Tells(letters, "F10 Close") && Tells(letters, "Not saved to the launcher"));
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        const About about(kCheatNames[id]);
        game.GoTo(CheatId(id));
        CHECK(game.OnRow(kCheatNames[id]));
        if (cheat_info(CheatId(id))->kind == CHEAT_ACTION) {
            continue;
        }
        Stored expected = InEffect();
        expected[size_t(id)] = cheat_info(CheatId(id))->values[1];
        game.Tap(kEnter);
        CHECK(InEffect() == expected); // this one, and no other
        CHECK(game.Selected() == WithoutSpaces(std::string(kCheatNames[id]) + cheat_value_name(CheatId(id), expected[size_t(id)])));
    }
    // A multiplier takes every value in turn and comes back to Off.
    cheat_choose(CHEAT_DAMAGE_MULTIPLIER, 0);
    game.GoTo(CHEAT_DAMAGE_MULTIPLIER);
    for (const int value : {2, 4, 10, 25, 50, 100, 0}) {
        game.Tap(kEnter);
        CHECK(cheat_value(CHEAT_DAMAGE_MULTIPLIER) == value);
    }
    cheat_set_unavailable(CHEAT_ONE_HIT_KILL, "not in this build");
    game.GoTo(CHEAT_ONE_HIT_KILL);
    CHECK(game.Selected() == WithoutSpaces("One Hit KillUnavailable"));
    const Stored before = InEffect();
    game.Tap(kEnter);
    CHECK(InEffect() == before);
}

// The Options menu's Cheats page, reached with its own page keys.
bool OnCheatsPage(Game& game) {
    for (int i = 0; i < 6; ++i) {
        if (Tells(game.Read(kOptions), "Changes here last until you close the game")) {
            return true;
        }
        game.Tap(SDL_SCANCODE_E);
    }
    return false;
}

void SharedState() {
    const Folder folder("cheat_infinite_ep = 1\n");
    const std::string file = Read(folder.ini);
    Game game(folder.ini);
    game.Tap(kF10);
    CHECK(game.Shows("Infinite EPOn") && game.Shows("Infinite HealthOff"));
    game.Tap(kEnter);
    game.Tap(kF10);
    game.Tap(kF1);
    REQUIRE(OnCheatsPage(game));
    CHECK(Tells(game.Read(kOptions), "Infinite Health") && cheat_value(CHEAT_INFINITE_HEALTH) == 1);
    game.Tap(kEnter); // the same row, from the Options menu
    CHECK(cheat_value(CHEAT_INFINITE_HEALTH) == 0);
    game.Tap(SDL_SCANCODE_RIGHT);
    game.Tap(kF1);
    game.Tap(kF10);
    CHECK(game.Shows("Infinite HealthOn") && Read(folder.ini) == file);
}

void Keyboard() {
    const Folder folder;
    Game game(folder.ini);
    game.Tap(kF10);
    CHECK(game.OnRow("Infinite Health"));
    game.Tap(kUp); // the list ends, it does not wrap
    CHECK(game.OnRow("Infinite Health"));
    for (int i = 0; i < CHEAT_COUNT + 3; ++i) {
        game.Tap(kDown);
    }
    CHECK(game.OnRow("Max Meta-Chips"));
    game.GoTo(CHEAT_INFINITE_HEALTH);
    for (const SDL_Scancode key : {kEnter, SDL_SCANCODE_KP_ENTER, SDL_SCANCODE_SPACE}) {
        const About about(SDL_GetScancodeName(key));
        const int before = cheat_value(CHEAT_INFINITE_HEALTH);
        CHECK(!game.Tap(key) && cheat_value(CHEAT_INFINITE_HEALTH) != before);
    }
    const Stored before = InEffect();
    for (const SDL_Scancode key : {SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_E, SDL_SCANCODE_Q}) {
        game.Tap(key); // Dragon's panel has no use for them
    }
    CHECK(InEffect() == before && game.OnRow("Infinite Health"));
    CHECK(!game.Key(kEscape, true)); // as in Dragon's panel, Escape does not wait for its release
    game.Frames(3);
    CHECK(!game.captures() && !game.now().Draws(kPanel));
    game.Key(kEscape, false);
    CHECK(game.Tap(kEscape) && game.Tap(kEnter)); // the game's again
}

void Controller() {
    const Folder folder;
    Game game(folder.ini);
    game.Tap(kF10);
    CHECK(!game.Press({SDL_GAMEPAD_BUTTON_DPAD_DOWN}) && game.OnRow("Infinite EP"));
    game.Stick(1);
    CHECK(game.OnRow("Infinite Terminal Health"));
    game.Stick(-1);
    CHECK(!game.Press({SDL_GAMEPAD_BUTTON_DPAD_UP}) && game.OnRow("Infinite Health"));
    CHECK(!game.Press({kSouth}) && cheat_value(CHEAT_INFINITE_HEALTH) == 1);
    CHECK(!game.Press({kEast}) && !game.captures() && cheat_value(CHEAT_INFINITE_HEALTH) == 1);
    CHECK(game.Press({kEast}));
    // Japanese Menu Buttons
    TsrSettings::Get().circle_confirms = true;
    game.Tap(kF10);
    CHECK(!game.Press({kEast}) && game.captures() && cheat_value(CHEAT_INFINITE_HEALTH) == 0);
    CHECK(!game.Press({kSouth}) && !game.captures());
}

void Mouse() {
    const Folder folder;
    Game game(folder.ini);
    CHECK(game.Click({900, 500})); // the game's while no menu is shown
    game.Tap(kF10);
    const auto click = [&](std::string_view row) {
        const std::optional<ImVec2> at = game.Where(row);
        REQUIRE(at.has_value());
        CHECK(!game.Click(*at));
    };
    click("Infinite EP");
    CHECK(cheat_value(CHEAT_INFINITE_EP) == 1 && game.OnRow("Infinite EP"));
    click("Infinite EP");
    CHECK(cheat_value(CHEAT_INFINITE_EP) == 0);
    const Stored before = InEffect();
    game.Click({100, 900});
    CHECK(InEffect() == before && game.captures());
    click("Max Meta-Chips");
    CHECK(game.Shows(kQuestion) && max_chips_state() == MAX_CHIPS_IDLE);
    click("Give me the most Meta-Chips");
    CHECK(max_chips_state() == MAX_CHIPS_WAITING);
    game.Tap(kF10);
    CHECK(max_chips_state() == MAX_CHIPS_IDLE && !game.captures());
}

void ScrollingList() {
    const Folder folder;
    Game game(folder.ini, {640, 300});
    game.Tap(kF10);
    CHECK(!game.Where("Max Meta-Chips").has_value()); // below the view
    for (int id = 1; id < CHEAT_COUNT; ++id) {
        const About about(kCheatNames[id]);
        game.Tap(kDown);
        CHECK(game.OnRow(kCheatNames[id]));
    }
    CHECK(!game.Where("Infinite Health").has_value());
    for (int id = CHEAT_COUNT - 2; id >= 0; --id) {
        const About about(kCheatNames[id]);
        game.Tap(kUp);
        CHECK(game.OnRow(kCheatNames[id]));
    }
    // The wheel moves the view and leaves the selection; the next step brings it back.
    const std::optional<ImVec2> over = game.Where("Infinite EP");
    REQUIRE(over.has_value());
    game.Move(*over);
    for (int i = 0; i < 8; ++i) {
        game.Wheel(-2.0f);
    }
    CHECK(game.Where("Max Meta-Chips").has_value());
    game.Move({5, 295});
    game.Tap(kDown);
    CHECK(game.OnRow("Infinite EP"));
    // Back from the question, the row that asked it is in view.
    game.GoTo(CHEAT_MAX_META_CHIPS);
    game.Tap(kEnter);
    CHECK(game.OnRow("Cancel"));
    game.Tap(kEnter);
    CHECK(game.OnRow("Max Meta-Chips"));
}

void RemappedKey() {
    {
        const Folder folder("hotkey_cheats_menu = F8\n");
        Game game(folder.ini);
        CHECK(game.Tap(kF10) && !game.captures());
        CHECK(!game.Tap(SDL_SCANCODE_F8) && game.Settled().Draws(kPanel));
        CHECK(game.Shows("F8 Close") && !game.Shows("F10"));
        CHECK(!game.Tap(SDL_SCANCODE_F8) && !game.captures());
    }
    {
        const Folder folder("hotkey_cheats_menu = F11\n"); // the display mode's
        Game game(folder.ini);
        CHECK(game.Tap(SDL_SCANCODE_F11) && game.Tap(kF10) && !game.captures());
    }
}

void HeldKeys() {
    const Folder folder;
    Game game(folder.ini);
    game.Key(kF10, true);
    for (int i = 0; i < 10; ++i) {
        CHECK(!game.Key(kF10, true, true));
        game.Frames(1);
        CHECK(game.captures());
    }
    game.Key(kF10, false);
    game.Key(kEnter, true);
    for (int i = 0; i < 40; ++i) {
        game.Key(kEnter, true, true);
        game.Frames(1);
    }
    game.Key(kEnter, false);
    game.Frames(3);
    CHECK(cheat_value(CHEAT_INFINITE_HEALTH) == 1); // once
    game.Tap(kF10);
    game.Key(kF10, true, true); // held since before the window had the focus
    game.Frames(3);
    CHECK(!game.captures());
}

void FocusLost() {
    const Folder folder;
    Game game(folder.ini);
    game.Tap(kF10);
    game.Key(kDown, true); // let go in another window
    game.Frames(3);
    game.Focus(false);
    game.Focus(true);
    game.Frames(60);
    CHECK(game.OnRow("Infinite EP") && game.Settled().Draws(kPanel));
    CHECK(!game.Tap(kF10) && !game.captures());
}

void DialogsFramesAndWindow() {
    const Folder folder;
    Game game(folder.ini);
    for (const bool loading : {false, true}) {
        const About about(loading ? "loading" : "text entry");
        loading ? parity::Loading(true) : parity::Dialog(true);
        game.Forget();
        game.Tap(kF10);
        game.Tap(kF1);
        CHECK(!game.panel_seen() && !game.options_seen());
        loading ? parity::Loading(false) : parity::Dialog(false);
    }
    game.Tap(kF10);
    parity::Dialog(true); // one that comes later does not lock the player in the panel
    CHECK(!game.Tap(kF10) && !game.Settled().Draws(kPanel));
    parity::Dialog(false);

    // Before the first frame after the press, and with none at all between two presses.
    game.Key(kF10, true);
    game.Key(kF10, false);
    CHECK(game.captures() && game.Settled().Draws(kPanel));
    for (const ImVec2 size : {ImVec2(3440, 1440), ImVec2(1280, 720), ImVec2(1920, 1080)}) {
        const About about(std::to_string(int(size.x)));
        game.Resize(size);
        const List* const panel = game.Settled().Window(kPanel);
        REQUIRE(panel != nullptr);
        Bounds drawn;
        for (const ImDrawVert& vertex : panel->vertices) {
            drawn.Add(vertex.pos);
        }
        CHECK(drawn.x1 < size.x && drawn.x1 > size.x - 60 && drawn.x0 > size.x * 0.5f && drawn.y1 < size.y);
    }
    game.Key(kF10, true);
    game.Key(kF10, false);
    game.Frames(3);
    CHECK(!game.captures() && !game.now().Draws(kPanel));
}

void CounterAbove() {
    const Folder folder;
    Game game(folder.ini);
    TsrSettings::Get().show_fps = true;
    for (const int corner : {1, 0, 2, 3}) {
        const About about(std::to_string(corner));
        TsrSettings::Get().overlay_corner = corner;
        game.Frames(3);
        game.Tap(kF10);
        const Frame& frame = game.Settled();
        const List* const panel = frame.Window(kPanel);
        const List* const front = frame.Window("##Foreground");
        REQUIRE(panel != nullptr && front != nullptr);
        Bounds drawn;
        for (const ImDrawVert& vertex : panel->vertices) {
            drawn.Add(vertex.pos);
        }
        const Bounds counter = Painted(*front, kCounterPanel);
        REQUIRE(!counter.empty());
        CHECK(corner == 1 ? drawn.y0 > counter.y1 && drawn.y0 - counter.y1 < 20 : drawn.y0 < 20);
        game.Tap(kF10);
        CHECK(!game.captures());
    }
    TsrSettings::Get().show_fps = false;
}

void Portuguese() {
    const Folder folder;
    Game game(folder.ini);
    localization::SetActiveLanguage(localization::kPortugueseBrazilKey);
    game.Tap(kF10);
    for (const char* text : {"TRAPAÇAS", "F10 Fechar", "Não é salvo no launcher", "Desligado", "Dar"}) {
        const About about(text);
        CHECK(game.Shows(text));
    }
    CHECK(!game.Shows("CHEATS") && !game.Shows("Close") && !game.Shows("Not saved"));
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        const About about(kCheatNames[id]);
        CHECK(std::string_view(tsr::Tr(kCheatNames[id])) != kCheatNames[id]);
        game.GoTo(CheatId(id));
        CHECK(game.OnRow(tsr::Tr(kCheatNames[id])));
    }
    game.GoTo(CHEAT_INFINITE_HEALTH);
    game.Tap(kEnter);
    CHECK(game.Shows(std::string(tsr::Tr("Infinite Health")) + "Ligado"));
    cheat_set_unavailable(CHEAT_ONE_HIT_KILL, "not in this build");
    CHECK(game.Shows("Indisponível"));
    game.GoTo(CHEAT_MAX_META_CHIPS);
    game.Tap(kEnter);
    CHECK(std::string_view(tsr::Tr(TsrCheatActions::kMaxChipsQuestion)) != TsrCheatActions::kMaxChipsQuestion);
    CHECK(game.Shows(tsr::Tr(TsrCheatActions::kMaxChipsQuestion)) && game.Shows("Cancelar") && game.Shows("Dar o máximo de Meta-Chips"));
    localization::SetActiveLanguage("english");
    CHECK(game.Shows(kQuestion) && game.Shows("Cancel") && game.Shows("CHEATS"));
}

void SessionAndSettings() {
    // 0.1.0 had no key for the panel; the file is left as it is.
    for (const std::string text : {std::string("vsync = 1\ncheat_infinite_ep = 1\n"), std::string("hotkey_cheats_menu = NotAKey\ncheat_infinite_ep = 1\n")}) {
        const Folder folder(text);
        {
            Game game(folder.ini);
            game.Tap(kF10);
            CHECK(game.Shows("Infinite EPOn"));
            game.Tap(kEnter);
            game.Tap(kF10);
            game.Tap(kF10);
            CHECK(game.Shows("Infinite HealthOn") && Read(folder.ini) == text);
        }
        Game next(folder.ini); // the next run of the game
        next.Tap(kF10);
        CHECK(next.Shows("Infinite HealthOff") && next.Shows("Infinite EPOn") && Read(folder.ini) == text);
    }
}

constexpr Scenario kScenarios[] = {
    {1001, "F10 draws the cheat panel alone, never the Options menu", [] { Rule(Independent); }},
    {1002, "F1 and L3 + R3 keep the Options menu; never two menus", [] { Rule(BothMenus); }},
    {1003, "Dragon's panel at 16:9, 21:9, 24:10 and 32:9", AspectRatios},
    {1004, "Dragon's panel at 100, 150 and 225 percent", Scales},
    {1005, "Dragon's panel on a small screen, scrolled", SmallAndScrolled},
    {1006, "Dragon's panel under the frame counter and in Portuguese", CounterAndPortuguese},
    {1007, "the eleven cheats in order, each on its own", ElevenCheats},
    {1008, "one state for F10 and for the Options menu's page", SharedState},
    {1009, "Max Meta-Chips is never given without its question", [] { Rule(Confirmation); }},
    {1010, "keyboard", Keyboard},
    {1011, "controller and Japanese Menu Buttons", Controller},
    {1012, "mouse", Mouse},
    {1013, "the list scrolls with the selection", ScrollingList},
    {1014, "a key of the player's own", RemappedKey},
    {1015, "a held key counts once", HeldKeys},
    {1016, "what is held when it closes does not reach the game", [] { Rule(Closing); }},
    {1017, "the focus is lost with a key down", FocusLost},
    {1018, "game dialogs, loading, no frames and a window that changes size", DialogsFramesAndWindow},
    {1019, "the frame counter in each corner", CounterAbove},
    {1020, "Portuguese (Brazil)", Portuguese},
    {1021, "changes last for the run; older settings keep working", SessionAndSettings},
};

} // namespace

int main(int argc, char** argv) {
    return RunAnnounced<kScenarios>("cheats menu parity", argc, argv);
}
