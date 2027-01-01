// SPDX-License-Identifier: GPL-2.0-or-later
// The input of the Options menu (F1, L3 + R3) and of the cheat panel (F10), from the key or chord that opens one until
// what was pressed in it is let go. The overlay holds its ImGui lock while it calls HandleEvent and Frame.
#pragma once

#include <cstdint>

#include <SDL3/SDL_events.h>

#include "tsr_cheat_panel.h"

namespace TsrOptionsInput {

// Whether one of the two is shown; the game gets no input while it is.
bool Open();
// How many times one has opened.
uint32_t Openings();
// Whether a menu takes the event. `busy`: a game dialog is on screen, which neither ever opens over.
bool HandleEvent(const SDL_Event& event, bool busy);
// Once per overlay frame while one is open.
void Frame(const TsrCheatPanel::Surroundings& around = {});

} // namespace TsrOptionsInput
