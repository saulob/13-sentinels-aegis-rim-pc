// Brings the game window to the front while the game starts, and never again: once when it is shown and, when the system
// kept it back then, once more with the first frame. Logic only.
#pragma once

#include <cstdint>

namespace tsr {

struct WindowSight {
    bool minimized = false;
    bool focused = false;
    std::uintptr_t front = 0; // the window in front, whoever's it is; 0 where the system does not tell
};

enum class WindowStep { None, Raise, Restore };

constexpr const char* WindowStepName(WindowStep step) {
    switch (step) {
    case WindowStep::None: return "nothing to do";
    case WindowStep::Raise: return "asked to come to the front";
    case WindowStep::Restore: return "restored";
    }
    return "";
}

class StartupWindow {
public:
    WindowStep Shown(const WindowSight& sight) {
        front_ = sight.front;
        had_focus_ = sight.focused;
        waiting_ = true;
        return StepFor(sight);
    }

    void FocusGained() { had_focus_ = true; }

    bool waiting() const { return waiting_; }

    // A window that already had the focus was left by the player, and another one that came to the front was chosen.
    WindowStep FirstFrame(const WindowSight& sight) {
        if (!waiting_) {
            return WindowStep::None;
        }
        waiting_ = false;
        const bool chosen = sight.front != 0 && sight.front != front_;
        return had_focus_ || chosen ? WindowStep::None : StepFor(sight);
    }

private:
    static WindowStep StepFor(const WindowSight& sight) {
        return sight.minimized ? WindowStep::Restore : sight.focused ? WindowStep::None : WindowStep::Raise;
    }

    std::uintptr_t front_ = 0;
    bool had_focus_ = false;
    bool waiting_ = false;
};

} // namespace tsr
