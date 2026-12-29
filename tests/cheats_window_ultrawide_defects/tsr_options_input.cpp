#include "cheats.h"
#include "hotkey_defects.h"

#define HandleEvent SoundHandleEvent
#define Open SoundOpen
#include "../../gpu/shim/tsr_options_input.cpp"
#undef HandleEvent
#undef Open

namespace TsrOptionsInput {

bool Open() {
    return SoundOpen() && !(defects::Has(defects::Defect::kNoWait) && closing.requested());
}

bool HandleEvent(const SDL_Event& event, bool busy) {
    using enum defects::Defect;
    const bool down = event.type == SDL_EVENT_KEY_DOWN, up = event.type == SDL_EVENT_KEY_UP;
    if ((!down && !up) || event.key.scancode != TsrSettings::Get().cheats_key) {
        return SoundHandleEvent(event, busy);
    }
    if (defects::Has(kIgnored)) {
        return false;
    }
    static int pressed_in = -1; // the frame of the last press that was taken
    if (!defects::Has(kOncePerFrame)) {
        pressed_in = -1;
    } else if (down) {
        if (ImGui::GetFrameCount() == pressed_in) {
            return true;
        }
        pressed_in = ImGui::GetFrameCount();
    }
    SDL_Event given = event;
    given.key.repeat = event.key.repeat && !defects::Has(kRepeats);
    const bool taken = SoundHandleEvent(given, busy);
    if (defects::Has(kTurnsOn) && down) {
        cheat_choose(CHEAT_INFINITE_HEALTH, 1);
    }
    return taken && !(up && defects::Has(kReleaseLeaks)) && !(down && defects::Has(kPressLeaks));
}

} // namespace TsrOptionsInput
