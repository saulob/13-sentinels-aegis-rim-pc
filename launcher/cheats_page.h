// The Cheats page: what each cheat of src/cheats.h is set to when the game starts.
#pragma once

#include <string>

#include "game_profile.h"
#include "trg/launcher.h"

namespace tsr {

// Why the installed game cannot have cheats, empty when it can. `build` is null while no supported game is ready.
const char* CheatsProblem(const GameBuild* build);

// How to reach the cheats in the game, with the player's own key for them.
std::string CheatsInGame(const trg::SettingsStore& settings);

// True when the player changed a cheat.
bool CheatsPage(trg::Ui& ui, const GameBuild* build);

} // namespace tsr
