// SPDX-License-Identifier: GPL-2.0-or-later
#include "tsr_options_input.h"

#include <algorithm>
#include <atomic>
#include <bitset>

#ifdef _WIN32
#include <windows.h>
#endif
#include <SDL3/SDL.h>
#include "tsr_cheat_panel.h"
#include "tsr_menu_input.h"
#include "tsr_options_menu.h"
#include "tsr_options_ui.h"
#include "imgui.h"

namespace TsrOptionsInput {

namespace {

// The F1 Options menu or the F10 cheat panel, never both: open, or closing and still holding the game's input until
// what it received is released.
enum class Menu { None, Options, Cheats };
std::atomic<Menu> shown{Menu::None};
std::atomic<uint32_t> openings{0};
tsr::menu::CloseGate closing;
std::bitset<ImGuiKey_NamedKey_COUNT> held;
bool escape_held = false; // Dear ImGui is not told of Escape, so `held` misses it

ImGuiKey KeyFromSdl(SDL_Keycode key) {
    switch (key) {
    case SDLK_TAB: return ImGuiKey_Tab;
    case SDLK_LEFT: return ImGuiKey_LeftArrow;
    case SDLK_RIGHT: return ImGuiKey_RightArrow;
    case SDLK_UP: return ImGuiKey_UpArrow;
    case SDLK_DOWN: return ImGuiKey_DownArrow;
    case SDLK_PAGEUP: return ImGuiKey_PageUp;
    case SDLK_PAGEDOWN: return ImGuiKey_PageDown;
    case SDLK_HOME: return ImGuiKey_Home;
    case SDLK_END: return ImGuiKey_End;
    case SDLK_DELETE: return ImGuiKey_Delete;
    case SDLK_BACKSPACE: return ImGuiKey_Backspace;
    case SDLK_SPACE: return ImGuiKey_Space;
    case SDLK_Q: return ImGuiKey_Q;
    case SDLK_E: return ImGuiKey_E;
    case SDLK_RETURN: return ImGuiKey_Enter;
    case SDLK_KP_ENTER: return ImGuiKey_KeypadEnter;
    case SDLK_ESCAPE: return ImGuiKey_Escape;
    case SDLK_LCTRL: return ImGuiKey_LeftCtrl;
    case SDLK_RCTRL: return ImGuiKey_RightCtrl;
    case SDLK_LSHIFT: return ImGuiKey_LeftShift;
    case SDLK_RSHIFT: return ImGuiKey_RightShift;
    case SDLK_LALT: return ImGuiKey_LeftAlt;
    case SDLK_RALT: return ImGuiKey_RightAlt;
    default: return ImGuiKey_None;
    }
}

ImGuiKey KeyFromGamepad(int button) {
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return ImGuiKey_GamepadFaceDown;
    case SDL_GAMEPAD_BUTTON_EAST: return ImGuiKey_GamepadFaceRight;
    case SDL_GAMEPAD_BUTTON_WEST: return ImGuiKey_GamepadFaceLeft;
    case SDL_GAMEPAD_BUTTON_NORTH: return ImGuiKey_GamepadFaceUp;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return ImGuiKey_GamepadDpadUp;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return ImGuiKey_GamepadDpadDown;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return ImGuiKey_GamepadDpadLeft;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return ImGuiKey_GamepadDpadRight;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return ImGuiKey_GamepadL1;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return ImGuiKey_GamepadR1;
    case SDL_GAMEPAD_BUTTON_START: return ImGuiKey_GamepadStart;
    case SDL_GAMEPAD_BUTTON_BACK: return ImGuiKey_GamepadBack;
    default: return ImGuiKey_None;
    }
}

float PixelDensity(SDL_WindowID id) {
    SDL_Window* window = SDL_GetWindowFromID(id);
    const float density = window ? SDL_GetWindowPixelDensity(window) : 1.0f;
    return density > 0.0f ? density : 1.0f;
}

void AddMousePosition(SDL_WindowID window, float x, float y) {
    const float density = PixelDensity(window);
    ImGui::GetIO().AddMousePosEvent(x * density, y * density);
}

// The system's own, by which SDL counts clicks too.
float DoubleClickSeconds() {
#ifdef _WIN32
    return float(GetDoubleClickTime()) / 1000.0f;
#else
    return 0.5f;
#endif
}

// The keys and buttons that went down while the menu was open, until they come up again.
void TrackHeld() {
    for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key) {
        if (key == ImGuiKey_MouseWheelX || key == ImGuiKey_MouseWheelY) {
            continue;
        }
        const size_t index = size_t(key - ImGuiKey_NamedKey_BEGIN);
        if (ImGui::IsKeyPressed(ImGuiKey(key), false)) {
            held.set(index);
        } else if (!ImGui::IsKeyDown(ImGuiKey(key))) {
            held.reset(index);
        }
    }
}

void Close() {
    const Menu closed = shown.exchange(Menu::None);
    closing = {};
    held.reset();
    escape_held = false;
    ImGuiIO& io = ImGui::GetIO();
    io.ClearEventsQueue(); // or the next menu to open gets them
    io.ClearInputKeys();
    io.ClearInputMouse();
    io.MouseDrawCursor = false;
    if (closed == Menu::Cheats) {
        TsrCheatPanel::CloseCheatMenu();
    } else {
        TsrOptionsUi::Reset();
    }
}

void Show(Menu menu) {
    shown = menu;
    ++openings;
    closing = {};
    held.reset();
    escape_held = false;
    if (menu == Menu::Cheats) {
        TsrCheatPanel::OpenCheatMenu();
    } else {
        TsrOptionsUi::Reset();
    }
    ImGuiIO& io = ImGui::GetIO();
    io.MouseDrawCursor = true;
    io.MouseDoubleClickTime = DoubleClickSeconds();
    io.MouseSingleClickDelay = io.MouseDoubleClickTime + 0.1f; // Dear ImGui asserts that it is longer
}

// A menu's key or chord. It opens nothing over the other menu or a game dialog.
void Press(Menu menu, bool repeat, bool busy) {
    switch (tsr::menu::TogglePress(repeat, shown == menu, busy || shown != Menu::None)) {
    case tsr::menu::ToggleAction::Open: Show(menu); break;
    case tsr::menu::ToggleAction::Close: closing.Request(); break;
    case tsr::menu::ToggleAction::None: break;
    }
}

bool CancelQuestion() {
    return shown == Menu::Cheats ? TsrCheatPanel::CancelQuestion() : TsrOptionsUi::CancelQuestion();
}

} // namespace

bool Open() {
    return shown != Menu::None;
}

uint32_t Openings() {
    return openings;
}

void Frame(const TsrCheatPanel::Surroundings& around) {
    TrackHeld();
    if (closing.requested()) {
        if (closing.Step(held.any() || escape_held, ImGui::GetTime())) {
            Close();
        }
        return;
    }
    const bool close = shown == Menu::Cheats ? TsrCheatPanel::CheatMenu(around)
                                             : TsrOptionsUi::Frame() == TsrOptionsUi::Result::Close;
    if (close) {
        closing.Request();
    }
}

bool HandleEvent(const SDL_Event& event, bool busy) {
    ImGuiIO& io = ImGui::GetIO();
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        const bool down = event.type == SDL_EVENT_KEY_DOWN;
        if (event.key.scancode == TsrOptions::kKey) {
            if (down) {
                Press(Menu::Options, event.key.repeat, busy);
            }
            return true;
        }
        if (const int cheats_key = TsrSettings::Get().cheats_key; cheats_key != 0 && event.key.scancode == cheats_key) {
            if (down) {
                Press(Menu::Cheats, event.key.repeat, busy);
            }
            return true;
        }
        if (!Open()) {
            return false;
        }
        if (event.key.key == SDLK_ESCAPE) {
            escape_held = down;
            if (down && !event.key.repeat && !CancelQuestion()) {
                closing.Request();
            }
            return true;
        }
        io.AddKeyEvent(ImGuiMod_Ctrl, (event.key.mod & SDL_KMOD_CTRL) != 0);
        io.AddKeyEvent(ImGuiMod_Shift, (event.key.mod & SDL_KMOD_SHIFT) != 0);
        io.AddKeyEvent(ImGuiMod_Alt, (event.key.mod & SDL_KMOD_ALT) != 0);
        if (const ImGuiKey key = KeyFromSdl(event.key.key); key != ImGuiKey_None) {
            io.AddKeyEvent(key, down);
        }
        return true;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        const bool down = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        if (TsrOptionsUi::TrackChord(event.gbutton.which, event.gbutton.button, down)) {
            Press(Menu::Options, false, busy);
        }
        if (!Open()) {
            return false;
        }
        if (const ImGuiKey key = KeyFromGamepad(event.gbutton.button); key != ImGuiKey_None) {
            io.AddKeyEvent(key, down);
        }
        return true;
    }
    case SDL_EVENT_GAMEPAD_REMOVED:
        TsrOptionsUi::ForgetPad(event.gdevice.which);
        return false;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        if (Open() && (event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX || event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY)) {
            constexpr float kStickDeadZone = 0.25f;
            const float amount = event.gaxis.value / 32767.0f;
            const bool vertical = event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY;
            const ImGuiKey negative = vertical ? ImGuiKey_GamepadLStickUp : ImGuiKey_GamepadLStickLeft;
            const ImGuiKey positive = vertical ? ImGuiKey_GamepadLStickDown : ImGuiKey_GamepadLStickRight;
            io.AddKeyAnalogEvent(negative, amount < -kStickDeadZone, std::max(-amount, 0.0f));
            io.AddKeyAnalogEvent(positive, amount > kStickDeadZone, std::max(amount, 0.0f));
            return true;
        }
        return false;
    }
    case SDL_EVENT_TEXT_INPUT:
        return Open();
    case SDL_EVENT_MOUSE_MOTION:
        if (!Open()) {
            return false;
        }
        AddMousePosition(event.motion.windowID, event.motion.x, event.motion.y);
        return true;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        if (!Open()) {
            return false;
        }
        const int button = event.button.button == SDL_BUTTON_LEFT    ? 0
                           : event.button.button == SDL_BUTTON_RIGHT  ? 1
                           : event.button.button == SDL_BUTTON_MIDDLE ? 2
                                                                      : -1;
        if (button >= 0) {
            AddMousePosition(event.button.windowID, event.button.x, event.button.y);
            io.AddMouseButtonEvent(button, event.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
        }
        return true;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        if (!Open()) {
            return false;
        }
        io.AddMouseWheelEvent(event.wheel.x, event.wheel.y);
        return true;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        if (Open()) {
            escape_held = false;
            io.AddFocusEvent(false);
        }
        return false;
    default:
        return false;
    }
}

} // namespace TsrOptionsInput
