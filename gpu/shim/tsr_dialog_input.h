// SPDX-License-Identifier: GPL-2.0-or-later
// What the player's buttons and keys do in the port's drawings of the game's dialogs: the text entry and the save list.
// Logic only.
#pragma once

#include <cstdint>

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_keycode.h>

namespace TsrDialog {

// PS4 pad button bits.
inline constexpr uint32_t kUp = 0x10, kDown = 0x40, kCircle = 0x2000, kCross = 0x4000;

enum class Answer { None, Accept, Cancel };

// Pressed together, the button that cancels wins.
constexpr Answer AnswerOf(uint32_t pressed, bool circle_confirms) {
    const uint32_t accept = circle_confirms ? kCircle : kCross, cancel = circle_confirms ? kCross : kCircle;
    return pressed & cancel ? Answer::Cancel : pressed & accept ? Answer::Accept : Answer::None;
}

using Bindings = uint32_t (*)(int source);

// The PS4 buttons an SDL gamepad button presses, by the player's mapping when the runtime gave one.
constexpr uint32_t PadBits(int button, Bindings bindings) {
    if (bindings) {
        return bindings(button);
    }
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return kCross;
    case SDL_GAMEPAD_BUTTON_EAST: return kCircle;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return kUp;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return kDown;
    default: return 0;
    }
}

constexpr Answer TextEntryKey(SDL_Keycode key, bool repeat) {
    if (repeat) {
        return Answer::None;
    }
    return key == SDLK_RETURN || key == SDLK_KP_ENTER ? Answer::Accept
           : key == SDLK_ESCAPE                       ? Answer::Cancel
                                                      : Answer::None;
}

struct ListStep {
    int move = 0;
    Answer answer = Answer::None;
};

constexpr ListStep ButtonStep(uint32_t pressed, bool circle_confirms) {
    return {pressed & kUp ? -1 : pressed & kDown ? 1 : 0, AnswerOf(pressed, circle_confirms)};
}

// Space accepts unless it is one of the game's buttons, which answers for it.
constexpr ListStep ListKey(SDL_Keycode key, bool repeat, bool space_bound) {
    ListStep step;
    step.move = key == SDLK_UP || key == SDLK_W ? -1 : key == SDLK_DOWN || key == SDLK_S ? 1 : 0;
    if (!repeat) {
        step.answer = key == SDLK_BACKSPACE               ? Answer::Cancel
                      : key == SDLK_SPACE && !space_bound ? Answer::Accept
                                                          : TextEntryKey(key, false);
    }
    return step;
}

// The save list's buttons, polled: a press counts once, buttons held when the list opens wait for their release, and
// holding up or down repeats.
class ListPoll {
public:
    void Closed() { open_ = false; }

    ListStep Poll(uint32_t buttons, int64_t now_ms, bool circle_confirms) {
        const uint32_t pressed = open_ ? buttons & ~previous_ : 0;
        const bool opened = !open_;
        open_ = true;
        previous_ = buttons;
        if (opened) {
            repeat_at_ = now_ms + kFirstRepeatMs;
            return {};
        }
        ListStep step = ButtonStep(pressed, circle_confirms);
        if (step.move) {
            repeat_at_ = now_ms + kFirstRepeatMs;
        } else if ((buttons & (kUp | kDown)) && now_ms >= repeat_at_) {
            step.move = buttons & kUp ? -1 : 1;
            repeat_at_ = now_ms + kRepeatMs;
        }
        return step;
    }

private:
    static constexpr int64_t kFirstRepeatMs = 400, kRepeatMs = 120;
    bool open_ = false;
    uint32_t previous_ = 0;
    int64_t repeat_at_ = 0;
};

// The list's outcome as tsrgpu_choice_poll reports it: -1 open, -2 cancelled, else the chosen index.
constexpr int ApplyStep(const ListStep& step, int count, int& index) {
    if (step.move && count > 0) {
        index = (index + step.move + count) % count;
    }
    return step.answer == Answer::None ? -1 : step.answer == Answer::Accept && count > 0 ? index : -2;
}

constexpr const char* TextEntryHint(bool circle_confirms) {
    return circle_confirms ? "Controller: Circle (B) = OK, Cross (A) = cancel"
                           : "Controller: Cross (A) = OK, Circle (B) = cancel";
}

constexpr const char* ListHint(bool circle_confirms) {
    return circle_confirms ? "Up/Down or D-pad: choose   Enter or Circle (B): OK   Esc or Cross (A): cancel"
                           : "Up/Down or D-pad: choose   Enter or Cross (A): OK   Esc or Circle (B): cancel";
}

} // namespace TsrDialog
