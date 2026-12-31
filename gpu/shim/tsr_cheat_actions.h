// SPDX-License-Identifier: GPL-2.0-or-later
// What a press on a cheat does in the game. The F10 panel and the Options menu's Cheats page both act through this.
#pragma once

#include "cheats.h"

namespace TsrCheatActions {

inline constexpr char kUnavailable[] = "Unavailable";
inline constexpr char kCancel[] = "Cancel";
extern const char kGiveMaxChips[];
extern const char kMaxChipsQuestion[];

// direction 0: a press, which flips a switch or takes the next multiplier; -1 and 1 go one value down or up.
// True when the player has to confirm first: nothing was done.
bool Activate(CheatId id, int direction);
// What came of a confirmed Max Meta-Chips request `waited` seconds ago, once; nullptr while there is nothing to tell.
const char* TakeMaxChipsOutcome(double waited);

} // namespace TsrCheatActions
