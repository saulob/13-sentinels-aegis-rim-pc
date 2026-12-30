// The enabled mods against one installed build: what the game would use if it started now. The loader and the launcher
// decide it here, so the launcher shows what the game does.
#pragma once

#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mods/mod_game.h"
#include "mods/mod_plan.h"

namespace tsr::mods {

struct ModSession {
    std::vector<InstalledMod> installed;
    ModPlan plan;                           // points into `installed`
    const TextLanguage* language = nullptr; // the game language the mods are laid over
    LanguageArchives game;                  // of that language; empty when no mod is enabled, unless `always_open`
    size_t read_again = 0;                  // enabled mods whose files had not been verified as they are now
    bool cancelled = false;
};

struct SessionOptions {
    std::span<const std::string> enabled;
    std::string_view text_language; // the setting's value
    // The letter tables are checked in the boot image in memory, or in the one in `image_dir` when that is empty.
    std::span<const uint8_t> image;
    std::filesystem::path image_dir;
    ModProgress progress;           // of the files read for the first time or changed since
    bool always_open = false;       // also with no mod in use, for the translation
};

// Checks the enabled mods: files, archives and each other. Files verified before are not read again.
std::unique_ptr<ModSession> OpenModSession(const std::filesystem::path& mods, const std::filesystem::path& app0, const GameBuild& build,
                                           const SessionOptions& options);

} // namespace tsr::mods
