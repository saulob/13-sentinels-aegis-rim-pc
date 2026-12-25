// The Cheats page: what each cheat of src/cheats.h is set to when the game starts.
#pragma once

#include "game_profile.h"
#include "trg/launcher.h"

namespace tsr {

// Why the installed game cannot have cheats, empty when it can. `build` is null while no supported game is ready.
const char* CheatsProblem(const GameBuild* build);

// True when the player changed a cheat.
bool CheatsPage(trg::Ui& ui, const GameBuild* build);

} // namespace tsr
