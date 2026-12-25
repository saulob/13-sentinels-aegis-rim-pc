// SPDX-License-Identifier: GPL-2.0-or-later
// The Options menu's input, from the key or chord that opens it until what was pressed in it is let go. The overlay holds
// its ImGui lock while it calls HandleEvent and Frame.
#pragma once

#include <SDL3/SDL_events.h>

namespace TsrOptionsInput {

// The game gets no input while it is.
bool Open();
// Whether the menu takes the event. `busy`: a game dialog is on screen, which the menu never opens over.
bool HandleEvent(const SDL_Event& event, bool busy);
// Once per overlay frame while it is open.
void Frame();

} // namespace TsrOptionsInput
