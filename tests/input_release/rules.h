// What the game reads while the port's menus open, are used and close: the real menus and the real pad service, on made-up
// devices and a clock of their own. A rule returns what is wrong. Nothing is shown.
#pragma once

#include "../cheats_hotkey_rules.h"
#include "../menu_buttons_guest.h"

#include "tsr_dialog_input.h"
#include "tsrgpu.h"

namespace release {

using namespace hotkey;

inline constexpr int kL3 = SDL_GAMEPAD_BUTTON_LEFT_STICK, kR3 = SDL_GAMEPAD_BUTTON_RIGHT_STICK, kA = SDL_GAMEPAD_BUTTON_SOUTH,
                     kB = SDL_GAMEPAD_BUTTON_EAST;
inline constexpr uint32_t kL3Bit = 0x2, kR3Bit = 0x4, kCrossBit = 0x4000, kCircleBit = 0x2000, kSquareBit = 0x8000, kL2Bit = 0x100;
inline constexpr int kLongerThanTheWait = 90; // frames; a menu waits a second at most

// What reached the game since it was last asked.
struct Reached {
    uint32_t buttons = 0;
    bool sticks = false, triggers = false, touches = false;
    bool nothing() const { return !buttons && !sticks && !triggers && !touches; }
};

class Game {
public:
    explicit Game(bool circle_confirms = false) : play_(folder_.ini) {
        TsrSettings::Get().circle_confirms = circle_confirms;
        guest_pad_start(Utf8(folder_.ini).c_str(), nullptr, nullptr);
        guest_pads[0].connected = 1;
        Frames(2);
        Take();
    }

    void Key(SDL_Scancode key, bool down) {
        guest_keys[key] = down;
        play_.Key(key, down);
    }
    void Button(int button, bool down) {
        guest_pads[0].buttons[button] = down;
        play_.Button(button, down);
    }
    void Axis(int axis, int value) {
        guest_pads[0].axes[axis] = int16_t(value);
        SDL_Event event{};
        event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
        event.gaxis.which = kPad;
        event.gaxis.axis = Uint8(axis);
        event.gaxis.value = int16_t(value);
        play_.Send(event);
    }
    void Mouse(bool down) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        event.button.button = SDL_BUTTON_LEFT;
        event.button.down = down;
        event.button.x = event.button.y = 4.0f;
        play_.Send(event);
    }
    void Tap(SDL_Scancode key) {
        Key(key, true);
        Frames(2);
        Key(key, false);
        Frames(2);
    }
    void Tap(int button) {
        Button(button, true);
        Frames(2);
        Button(button, false);
        Frames(2);
    }
    void Unplug() {
        guest_pads[0] = {};
        SDL_Event event{};
        event.type = SDL_EVENT_GAMEPAD_REMOVED;
        event.gdevice.which = kPad;
        play_.Send(event);
    }
    void Plug() { guest_pads[0].connected = 1; }
    // SDL lets every key up as the window loses the focus.
    void LoseFocus() {
        for (int key = 0; key < SDL_SCANCODE_COUNT; ++key) {
            if (guest_keys[key]) {
                Key(SDL_Scancode(key), false);
            }
        }
        play_.Focus(false);
    }
    void GetFocus() { play_.Focus(true); }

    void Frames(int count, bool game_reads = true) {
        for (int i = 0; i < count; ++i) {
            play_.Frames(1);
            if (!game_reads) {
                guest_clock_us += 16000;
                continue;
            }
            const GuestInput input = guest_pad_read_all();
            reached_.buttons |= input.buttons;
            reached_.sticks |= std::ranges::any_of(input.sticks, [](uint8_t at) { return at != 128; });
            reached_.triggers |= input.l2 || input.r2;
            reached_.touches |= input.touches != 0;
        }
    }
    Reached Take() { return std::exchange(reached_, {}); }
    static bool open() { return Play::open(); }
    void Open(bool panel) {
        Tap(panel ? SDL_SCANCODE_F10 : SDL_SCANCODE_F1);
        REQUIRE(open());
        Take();
    }
    Play& play() { return play_; }

private:
    Folder folder_;
    Play play_;
    Reached reached_;
};

// L3 and R3 in every order and as far apart as hands are, to open the menu, to close it and while a dialog refuses it.
inline Problems StickPair() {
    Problems problems;
    for (const bool left_first : {true, false}) {
        for (const bool left_released_first : {true, false}) {
            for (const int apart : {0, 1, 3}) {
                for (const int released_apart : {0, 1, 10, kLongerThanTheWait}) {
                    Game game;
                    const int first = left_first ? kL3 : kR3, second = left_first ? kR3 : kL3;
                    const int up_first = left_released_first ? kL3 : kR3, up_second = left_released_first ? kR3 : kL3;
                    const auto pair = [&] {
                        game.Button(first, true);
                        game.Frames(apart);
                        game.Button(second, true);
                        game.Frames(12);
                        game.Button(up_first, false);
                        game.Frames(released_apart);
                        game.Button(up_second, false);
                        game.Frames(8);
                    };
                    pair();
                    if (!game.open()) problems.insert("the pair does not open the menu");
                    pair();
                    if (game.open()) problems.insert("the pair does not close the menu");
                    game.play().dialog = true;
                    pair();
                    game.play().dialog = false;
                    if (game.open()) problems.insert("the menu opens over a dialog");
                    if (!game.Take().nothing()) problems.insert("the pair reaches the game");

                    for (const auto& [button, bit] : {std::pair{kL3, kL3Bit}, {kR3, kR3Bit}}) {
                        game.Tap(button);
                        game.Frames(4);
                        if (game.Take().buttons != bit) problems.insert("a short press of one alone is lost");
                        game.Button(button, true);
                        game.Frames(12);
                        if (game.Take().buttons != bit) problems.insert("one alone does not reach the game");
                        game.Button(button, false);
                        game.Frames(4);
                        game.Take();
                        game.Frames(4);
                        if (!game.Take().nothing()) problems.insert("one alone stays down");
                    }
                }
            }
        }
    }
    return problems;
}
// The second one pressed long after the first, which the game has by then.
inline Problems LatePair() {
    Game game;
    Problems problems;
    game.Button(kL3, true);
    game.Frames(20);
    if (game.Take().buttons != kL3Bit) problems.insert("one alone does not reach the game");
    game.Button(kR3, true);
    game.Frames(4);
    game.Take();
    game.Button(kL3, false);
    game.Frames(20);
    game.Button(kR3, false);
    game.Frames(8);
    if (!game.open()) problems.insert("the pair does not open the menu");
    if (!game.Take().nothing()) problems.insert("the pair reaches the game");
    return problems;
}

struct Held {
    const char* name;
    void (*set)(Game& game, bool down);
};
template <SDL_Scancode key> void SetKey(Game& game, bool down) { game.Key(key, down); }
template <int button> void SetButton(Game& game, bool down) { game.Button(button, down); }
template <int axis> void SetAxis(Game& game, bool down) { game.Axis(axis, down ? 32000 : 0); }
inline constexpr Held kInputs[] = {
    {"Space", SetKey<SDL_SCANCODE_SPACE>},
    {"Enter", SetKey<SDL_SCANCODE_RETURN>},
    {"W", SetKey<SDL_SCANCODE_W>},
    {"Down", SetKey<SDL_SCANCODE_DOWN>},
    {"Tab", SetKey<SDL_SCANCODE_TAB>},
    {"A", SetButton<kA>},
    {"D-pad down", SetButton<SDL_GAMEPAD_BUTTON_DPAD_DOWN>},
    {"left shoulder", SetButton<SDL_GAMEPAD_BUTTON_LEFT_SHOULDER>},
    {"Back", SetButton<SDL_GAMEPAD_BUTTON_BACK>},
    {"left stick", SetAxis<SDL_GAMEPAD_AXIS_LEFTY>},
    {"right stick", SetAxis<SDL_GAMEPAD_AXIS_RIGHTX>},
    {"left trigger", SetAxis<SDL_GAMEPAD_AXIS_LEFT_TRIGGER>},
    {"touchpad", [](Game&, bool down) { guest_pads[0].fingers = down; }},
};
inline constexpr Held kClosers[] = {
    {"its key", [](Game& game, bool down) { game.Key(game.play().Drawn("##tsr_cheat_menu") || !down ? SDL_SCANCODE_F10 : SDL_SCANCODE_F1, down); if (!down) game.Key(SDL_SCANCODE_F1, false); }},
    {"Escape", SetKey<SDL_SCANCODE_ESCAPE>},
    {"B", SetButton<kB>},
};

// One input held in the menu, or since before it, and far longer than the menu waits: the game gets everything else and
// not that one, until it is pressed again.
inline Problems LongHeld() {
    Problems problems;
    for (const bool panel : {true, false}) {
        for (const Held& closer : kClosers) {
            for (const Held& input : kInputs) {
                for (const bool since_before : {false, true}) {
                    const auto wrong = [&](const char* what) {
                        problems.insert(what);
                        std::printf("%s with %s held%s, closed by %s: %s\n", panel ? "panel" : "Options", input.name, since_before ? " since before" : "", closer.name, what);
                    };
                    Game game;
                    if (since_before) input.set(game, true);
                    game.Open(panel);
                    if (!since_before) input.set(game, true);
                    game.Frames(2);
                    closer.set(game, true);
                    game.Frames(2);
                    closer.set(game, false);
                    game.Frames(kLongerThanTheWait);
                    if (game.open()) wrong("the menu never closes");
                    if (!game.Take().nothing()) wrong("a held input reaches the game");
                    game.Key(SDL_SCANCODE_E, true);
                    game.Frames(2);
                    if (game.Take().buttons != kSquareBit) wrong("another press is blocked");
                    game.Key(SDL_SCANCODE_E, false);
                    game.Frames(600);
                    if (!game.Take().nothing()) wrong("a held input reaches the game");
                    input.set(game, false);
                    game.Frames(2);
                    if (!game.Take().nothing()) wrong("a release reaches the game");
                    input.set(game, true);
                    game.Frames(2);
                    if (game.Take().nothing()) wrong("a new press is lost");
                }
            }
        }
    }
    return problems;
}
// Several at once, let go one by one.
inline Problems OneByOne() {
    Problems problems;
    Game game;
    game.Open(true);
    for (const Held& input : kInputs) {
        input.set(game, true);
    }
    game.Key(SDL_SCANCODE_ESCAPE, true);
    game.Frames(kLongerThanTheWait);
    game.Key(SDL_SCANCODE_ESCAPE, false);
    for (const Held& input : kInputs) {
        input.set(game, false);
        game.Frames(2);
        if (!game.Take().nothing()) problems.insert("a held input reaches the game");
        input.set(game, true);
        game.Frames(2);
        if (game.Take().nothing()) problems.insert("another press is blocked");
        input.set(game, false);
        game.Frames(2);
        game.Take();
    }
    if (game.open()) problems.insert("the menu never closes");
    return problems;
}
// The game reads no input during some screens: the menu came and went between two of its reads.
inline Problems UnreadMenu() {
    Problems problems;
    for (const Held& closer : {kClosers[1], kClosers[2]}) {
        Game game;
        game.Key(SDL_SCANCODE_F10, true);
        game.Frames(2, false);
        game.Key(SDL_SCANCODE_F10, false);
        game.Button(kA, true);
        game.Key(SDL_SCANCODE_SPACE, true);
        game.Frames(2, false);
        closer.set(game, true);
        game.Frames(kLongerThanTheWait, false);
        game.Frames(4);
        if (!game.Take().nothing()) problems.insert("a held input reaches the game");
        closer.set(game, false);
        game.Button(kA, false);
        game.Key(SDL_SCANCODE_SPACE, false);
        game.Frames(2);
        game.Tap(kA);
        if (game.Take().buttons != kCrossBit) problems.insert("a new press is lost");
    }
    return problems;
}
inline Problems Unplugged() {
    Problems problems;
    for (const bool closing_first : {false, true}) {
        Game game;
        game.Open(true);
        game.Button(kA, true);
        game.Button(kL3, true);
        game.Frames(2);
        if (closing_first) game.Key(SDL_SCANCODE_ESCAPE, true);
        game.Unplug();
        game.Key(SDL_SCANCODE_ESCAPE, true);
        game.Frames(2);
        game.Key(SDL_SCANCODE_ESCAPE, false);
        game.Frames(kLongerThanTheWait);
        if (game.open()) problems.insert("the menu never closes");
        if (!game.Take().nothing()) problems.insert("a held input reaches the game");
        game.Tap(SDL_SCANCODE_E);
        if (game.Take().buttons != kSquareBit) problems.insert("another press is blocked");
        game.Plug();
        game.Frames(20);
        if (!game.Take().nothing()) problems.insert("a held input reaches the game");
        game.Tap(kA);
        if (game.Take().buttons != kCrossBit) problems.insert("a new press is lost");
        game.Button(kL3, true); // the half of a pair the lost controller had down is forgotten
        game.Frames(12);
        if (game.open() || game.Take().buttons != kL3Bit) problems.insert("one alone does not reach the game");
    }
    return problems;
}
inline Problems LostFocus() {
    Problems problems;
    for (const bool closing_first : {false, true}) {
        Game game;
        game.Open(true);
        game.Key(SDL_SCANCODE_W, true);
        game.Key(SDL_SCANCODE_SPACE, true);
        game.Frames(2);
        if (closing_first) {
            game.Key(SDL_SCANCODE_ESCAPE, true);
            game.Frames(2);
        }
        game.LoseFocus();
        game.Frames(4);
        game.GetFocus();
        if (!closing_first) game.Tap(SDL_SCANCODE_ESCAPE);
        game.Frames(4);
        if (game.open()) problems.insert("the menu never closes");
        if (!game.Take().nothing()) problems.insert("a held input reaches the game");
        game.Tap(SDL_SCANCODE_SPACE);
        if (game.Take().buttons != kCrossBit) problems.insert("a new press is lost");
    }
    return problems;
}
// The answer to the Max Meta-Chips question held on, in both button layouts, by keyboard and controller.
inline Problems MetaChips() {
    Problems problems;
    for (const bool circle_confirms : {false, true}) {
        for (const bool keyboard : {true, false}) {
            for (const bool confirm : {true, false}) {
                Game game(circle_confirms);
                const int accept = circle_confirms ? kB : kA, cancel = circle_confirms ? kA : kB;
                const auto answer = [&](bool yes, bool down) {
                    keyboard ? game.Key(yes ? SDL_SCANCODE_RETURN : SDL_SCANCODE_ESCAPE, down) : game.Button(yes ? accept : cancel, down);
                };
                const auto press = [&](bool yes) {
                    answer(yes, true);
                    game.Frames(2);
                    answer(yes, false);
                    game.Frames(2);
                };
                game.Open(true);
                game.play().GoTo(CHEAT_MAX_META_CHIPS);
                press(true);
                if (confirm) {
                    game.Tap(SDL_SCANCODE_DOWN);
                }
                answer(confirm, true);
                game.Frames(2);
                if ((max_chips_state() != MAX_CHIPS_IDLE) != confirm) problems.insert(confirm ? "the confirmation is lost" : "Meta-Chips are requested on Cancel");
                game.Key(SDL_SCANCODE_F10, true);
                game.Key(SDL_SCANCODE_F10, false);
                game.Frames(kLongerThanTheWait);
                if (game.open()) problems.insert("the menu never closes");
                if (!game.Take().nothing()) problems.insert("a held input reaches the game");
                answer(confirm, false);
                game.Frames(2);
                if (!game.Take().nothing()) problems.insert("a release reaches the game");
                game.Tap(kA);
                if (game.Take().buttons != kCrossBit) problems.insert("a new press is lost");
                max_chips_dismiss();
            }
        }
    }
    return problems;
}
inline Problems HeldMouse() {
    Problems problems;
    for (const bool panel : {true, false}) {
        Game game;
        game.Open(panel);
        game.Mouse(true);
        game.Frames(2);
        game.Tap(SDL_SCANCODE_ESCAPE);
        game.Frames(kLongerThanTheWait);
        if (game.open()) problems.insert("the menu never closes");
        game.Tap(SDL_SCANCODE_E);
        const Reached reached = game.Take();
        if (reached.buttons != kSquareBit || reached.sticks) problems.insert("another press is blocked");
        game.Mouse(false);
        game.Frames(2);
        if (!game.Take().nothing()) problems.insert("a release reaches the game");
    }
    return problems;
}
// A stick at rest off its centre, within the menus' dead zone, is not a held one.
inline Problems WornStick() {
    Problems problems;
    Game game;
    game.Axis(SDL_GAMEPAD_AXIS_LEFTX, 6000);
    game.Open(true);
    game.Tap(SDL_SCANCODE_ESCAPE);
    game.Take();
    game.Axis(SDL_GAMEPAD_AXIS_LEFTX, 32000);
    game.Frames(2);
    if (!game.Take().sticks) problems.insert("another press is blocked");
    return problems;
}

} // namespace release
