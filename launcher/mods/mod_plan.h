// Which of the enabled mods are used together: decided from the manifests alone, the same way every time and whatever the
// order they were installed or enabled in. A mod is used whole or not at all.
#pragma once

#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mods/mod_store.h"

namespace tsr::mods {

struct SkippedMod {
    std::string id;
    std::string reason; // for the player and the log
};

struct ModPlan {
    std::vector<const InstalledMod*> applied; // by priority, then by id
    std::vector<SkippedMod> skipped;
    const InstalledMod* translation = nullptr;
};

// What keeps two mods from being used together in a build, empty when nothing does.
std::string ConflictBetween(const ModManifest& a, const ModManifest& b, const GameBuild& build);

// Why a mod cannot be used whatever the others are, empty when it can.
using ModFitCheck = std::function<std::string(const InstalledMod& mod)>;

// Of two mods in conflict the one with the higher priority stays, then the one whose id comes first; the other is skipped
// with the reason. `fits` is asked once for each mod that the manifests allow.
ModPlan PlanMods(std::span<const InstalledMod> installed, std::span<const std::string> enabled, const GameBuild& build,
                 const ModFitCheck& fits = {});

// Why `id` cannot be enabled besides the mods already enabled, empty when it can.
std::string EnableProblem(std::span<const InstalledMod> installed, std::span<const std::string> enabled, std::string_view id,
                          const GameBuild& build);

} // namespace tsr::mods
