// The key of the Cheats menu, F10 unless the player chose another: from the settings file to the menu over the game and the
// text of the launcher's Cheats page. All real code with simulated events; the window that sends the real ones is not here.
#include "cheats_hotkey_rules.h"

#include "announced.h"

using namespace hotkey;

namespace {

void Rule(Problems (*rule)()) {
    const Problems problems = rule();
    const About wrong("wrong: " + Shown(problems));
    CHECK(problems.empty());
}

void FromAnotherPage() {
    const Folder folder;
    Play play(folder.ini);
    play.Tap(SDL_SCANCODE_F1);
    CHECK(play.open() && !play.OnCheats() && play.Menus() == 1);
    CHECK(!play.Tap(SDL_SCANCODE_F10));
    CHECK(play.OnCheats() && play.Menus() == 1);
    CHECK(!play.Tap(SDL_SCANCODE_F10) && !play.open());

    play.Tap(SDL_SCANCODE_F10);
    CHECK(play.OnCheats() && !play.Tap(SDL_SCANCODE_F1) && !play.open()); // F1 closes it as it always did
    play.Tap(SDL_SCANCODE_F1);
    CHECK(play.open() && !play.OnCheats());
}
void OtherKeys() {
    const Folder folder;
    Play play(folder.ini);
    for (const SDL_Scancode key : {SDL_SCANCODE_F2, SDL_SCANCODE_F11, SDL_SCANCODE_F8, SDL_SCANCODE_F9, SDL_SCANCODE_Z, SDL_SCANCODE_RETURN}) {
        const About about(SDL_GetScancodeName(key));
        CHECK(play.Key(key, true) && play.Key(key, false) && !play.open());
    }
}
void Controller() {
    const Folder folder;
    Play play(folder.ini);
    play.Tap({SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK});
    CHECK(play.open() && !play.OnCheats());
    play.Tap({SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK});
    CHECK(!play.open());

    play.Tap(SDL_SCANCODE_F10);
    CHECK(play.Shows(cheat_info(CHEAT_INFINITE_HEALTH)->description));
    CHECK(!play.Tap({SDL_GAMEPAD_BUTTON_DPAD_DOWN}) && play.Shows(cheat_info(CHEAT_INFINITE_EP)->description));
    CHECK(!play.Tap({SDL_GAMEPAD_BUTTON_SOUTH}) && cheat_value(CHEAT_INFINITE_EP) == 1);
    CHECK(!play.Tap({SDL_GAMEPAD_BUTTON_EAST}) && !play.open()); // B, whose press the game does not get
    CHECK(play.Tap({SDL_GAMEPAD_BUTTON_EAST}));
    CHECK(StoredIn(folder.ini) == Stored{}); // for this run only
}
void JapaneseButtons() {
    const Folder folder;
    Play play(folder.ini);
    TsrSettings::Get().circle_confirms = true;
    play.Tap(SDL_SCANCODE_F10);
    CHECK(!play.Tap({SDL_GAMEPAD_BUTTON_EAST}) && play.open() && cheat_value(CHEAT_INFINITE_HEALTH) == 1);
    CHECK(!play.Tap({SDL_GAMEPAD_BUTTON_SOUTH}) && !play.open());
}
void Question() {
    const Folder folder;
    for (const bool by_controller : {false, true}) {
        const About about(by_controller ? "controller" : "keyboard");
        Play play(folder.ini);
        const auto confirm = [&] { by_controller ? play.Tap({SDL_GAMEPAD_BUTTON_SOUTH}) : play.Tap(SDL_SCANCODE_RETURN); };
        play.Tap(SDL_SCANCODE_F10);
        play.GoTo(CHEAT_MAX_META_CHIPS);
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        confirm();
        CHECK(play.Shows(kQuestion) && max_chips_state() == MAX_CHIPS_IDLE);
        CHECK(!play.Tap(SDL_SCANCODE_F10) && !play.open() && max_chips_state() == MAX_CHIPS_IDLE); // the key is no answer
        play.Tap(SDL_SCANCODE_F10);
        CHECK(play.OnCheats() && !play.Shows(kQuestion));
        play.GoTo(CHEAT_MAX_META_CHIPS);
        confirm();
        play.Tap(SDL_SCANCODE_ESCAPE);
        CHECK(play.OnCheats() && !play.Shows(kQuestion) && max_chips_state() == MAX_CHIPS_IDLE);
    }
}
void EveryCheat() {
    const Folder folder;
    Play play(folder.ini);
    play.Tap(SDL_SCANCODE_F10);
    int offered = 0;
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        const About about(cheat_info(CheatId(id))->name);
        play.GoTo(CheatId(id));
        CHECK(play.Shows(cheat_info(CheatId(id))->name));
        ++offered;
        if (cheat_info(CheatId(id))->kind == CHEAT_ACTION) {
            continue;
        }
        Stored expected = InEffect();
        expected[size_t(id)] = cheat_info(CheatId(id))->values[1];
        play.Tap(SDL_SCANCODE_RIGHT);
        CHECK(InEffect() == expected); // this one, and no other
    }
    CHECK(offered == 11);
    const Stored chosen = InEffect();
    play.Tap(SDL_SCANCODE_F10);
    CHECK(!play.open() && InEffect() == chosen);
    play.Tap(SDL_SCANCODE_F10);
    CHECK(play.OnCheats() && InEffect() == chosen && StoredIn(folder.ini) == Stored{});
}
void Dialogs() {
    const Folder folder;
    Play play(folder.ini);
    play.dialog = true; // a message, the text entry of the game or its loading screen
    CHECK(!play.Tap(SDL_SCANCODE_F10) && !play.open());
    play.dialog = false;
    play.Tap(SDL_SCANCODE_F10);
    CHECK(play.OnCheats());
    play.dialog = true; // one that comes while the menu is open does not lock the player in it
    CHECK(!play.Tap(SDL_SCANCODE_F10) && !play.open());
}
void FocusLost() {
    const Folder folder;
    Play play(folder.ini);
    play.Key(SDL_SCANCODE_F10, true); // let go in another window
    play.Frames(2);
    play.Focus(false);
    play.Focus(true);
    CHECK(play.OnCheats());
    CHECK(!play.Tap(SDL_SCANCODE_F10) && !play.open());

    play.Tap(SDL_SCANCODE_F10);
    play.Key(SDL_SCANCODE_DOWN, true); // the same with a key of the menu
    play.Frames(2);
    play.Focus(false);
    play.Focus(true);
    play.Frames(60);
    CHECK(play.Shows(cheat_info(CHEAT_INFINITE_EP)->description)); // one step, not one for every repeat
    play.Tap(SDL_SCANCODE_F10);
    CHECK(!play.open());
}
void AnotherKey() {
    const Folder folder;
    LauncherSettings settings(folder.ini);
    SetKey(settings, TSR_KEY_HOTKEY_CHEATS, SDL_SCANCODE_F8);
    REQUIRE(settings.Save());
    CHECK(SavedKey(LauncherSettings(folder.ini), TSR_KEY_HOTKEY_CHEATS) == SDL_SCANCODE_F8);
    {
        Play play(folder.ini);
        CHECK(play.Key(SDL_SCANCODE_F10, true) && play.Key(SDL_SCANCODE_F10, false) && !play.open());
        play.Tap(SDL_SCANCODE_F8);
        CHECK(play.OnCheats() && play.Shows("F8 opens and closes this page.") && !play.Shows("F10"));
        play.Tap(SDL_SCANCODE_F8);
        CHECK(!play.open());
    }
    ResetKeys(settings);
    REQUIRE(settings.Save());
    Play play(folder.ini);
    CHECK(TsrSettings::Get().cheats_key == SDL_SCANCODE_F10);
    play.Tap(SDL_SCANCODE_F10);
    CHECK(play.OnCheats() && play.Shows("F10 opens and closes this page."));
}
void OlderSettings() {
    // 0.1.0 wrote every key but this one.
    std::string text = "# 13 Sentinels: Aegis Rim user settings\nvsync = 1\n";
    for (int action = 0; action < TSR_KEY_COUNT; ++action) {
        if (action != TSR_KEY_HOTKEY_CHEATS) {
            char name[32];
            text += std::string(tsr_key_actions[action].ini_key) + " = " + tsr_key_name(tsr_key_actions[action].default_scancode, name, sizeof(name)) + "\n";
        }
    }
    for (const std::string& ini : {text, text + "hotkey_cheats_menu = NotAKey\n", text + "hotkey_cheats_menu =\n", std::string()}) {
        const Folder folder(ini);
        Play play(folder.ini);
        CHECK(TsrSettings::Get().cheats_key == SDL_SCANCODE_F10 && TsrSettings::Get().window_mode_key == SDL_SCANCODE_F11);
        play.Tap(SDL_SCANCODE_F10);
        CHECK(play.OnCheats());
        CHECK(ini.empty() ? !Exists(folder.ini) : Read(folder.ini) == ini);
        const LauncherSettings settings(folder.ini);
        CHECK(SavedKey(settings, TSR_KEY_HOTKEY_CHEATS) == SDL_SCANCODE_F10 && KeyTakenBy(settings, TSR_KEY_HOTKEY_CHEATS).empty());
    }
}
void NoDefaultIsShared() {
    TsrKeyMap keys;
    tsr_keys_defaults(&keys);
    for (int action = 0; action < TSR_KEY_COUNT; ++action) {
        const About about(tsr_key_actions[action].label);
        CHECK(tsr_key_taken_by(&keys, TsrKeyAction(action)) == nullptr);
    }
    keys.scancode[TSR_KEY_HOTKEY_CHEATS] = SDL_SCANCODE_F1;
    CHECK(std::string_view(tsr_key_taken_by(&keys, TSR_KEY_HOTKEY_CHEATS)) == "Options menu");
}
void Scales() {
    for (const float scale : {1.0f, 1.5f, 2.25f}) {
        const About about(std::to_string(int(scale * 100)) + "%");
        const Folder folder;
        {
            CheatsInLauncher page(folder.ini, scale);
            CHECK(page.Shows(HowTo("F10")));
        }
        Play play(folder.ini, scale);
        play.Tap(SDL_SCANCODE_F10);
        CHECK(play.OnCheats() && play.Shows("F10 opens and closes this page."));
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            play.GoTo(CheatId(id));
        }
    }
}

constexpr Scenario kScenarios[] = {
    {801, "F10 opens the Cheats menu straight away and changes nothing", [] { Rule(Opens); }},
    {802, "F10 closes it, and nothing pressed in it reaches the game", [] { Rule(Closes); }},
    {803, "a held key counts once", [] { Rule(HeldDown); }},
    {804, "from another page, with F1, and never two menus", FromAnotherPage},
    {805, "F2, F11 and the game's keys pass", OtherKeys},
    {806, "L3 + R3 and the controller in the menu", Controller},
    {807, "Japanese Menu Buttons", JapaneseButtons},
    {808, "the question of Max Meta-Chips is never answered by the key", Question},
    {809, "all eleven cheats, one at a time", EveryCheat},
    {810, "the game's own dialogs", Dialogs},
    {811, "the focus is lost with a key down", FocusLost},
    {812, "another key, saved and read again, and the default", AnotherKey},
    {813, "settings of 0.1.0 and damaged ones", OlderSettings},
    {814, "a key that something else has", [] { Rule(Conflict); }},
    {815, "no two defaults share a key", NoDefaultIsShared},
    {816, "the launcher's page tells the key that is set", [] { Rule(Description); }},
    {817, "100, 150 and 225 percent", Scales},
    {818, "F10 while no frame is drawn, as before the first one and in a loading transition", [] { Rule(Stalled); }},
};

} // namespace

int main(int argc, char** argv) {
    return RunAnnounced<kScenarios>("cheats menu key", argc, argv);
}
