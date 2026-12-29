// SPDX-License-Identifier: GPL-2.0-or-later
// The Options menu's window: drawn and read once per overlay frame. tsr_options_input.h owns when it opens and closes.
#pragma once

#include <cstddef>
#include <cstdint>

namespace TsrOptionsUi {

enum class Result { Stay, Close };

// The game starts with the settings just read: none of them waits for a restart.
void SettingsLoaded();
// When it opens and when it has closed.
void Reset();
Result Frame();
bool CheatsShown();
void ShowCheats();
// Whether the menu was asking something, which this answers with Cancel.
bool CancelQuestion();

// Controller events, for the L3 + R3 chord: true when the button completes the chord on that controller.
bool TrackChord(uint32_t pad, int sdl_button, bool down);
void ForgetPad(uint32_t pad);

} // namespace TsrOptionsUi
