// The one translation log of a run of the game, printed to the game's log.
#pragma once

#include <map>
#include <string>

#include "localization/game_translation.h"
#include "localization/translation_log.h"
#include "mods/mod_game.h"

namespace tsr::localization {

// TSR_PTBR_LOG: "1" keeps the log also where the chosen translation is not offered, "detail" tells every event. Never in another language.
inline constexpr char kLogVariable[] = "TSR_PTBR_LOG";
bool LogRequested();

// Starts the log of this run in place of an earlier one.
TranslationLog& StartSessionLog(const GameBuild& build, std::string_view renderer, std::string_view requested, std::string_view slot);
TranslationLog* SessionLog(); // nullptr before
void EndSessionLog();

struct TranslationInUse {
    std::map<std::string, uint64_t> files;      // the translation's own, by path: the texts of it that are translated
    std::map<std::string, TableRecords> tables; // by path
    bool wanted = false, used = false;          // whether Portuguese was to be shown, and is
};
// Watches the text tables and scripts of the archives, the translation's own files where `overlay` put them, and with
// `detail` every texture; then which texts of the tables the game asks for and draws.
void WatchGameFiles(TranslationLog& log, const mods::LanguageArchives& game, const mods::ModOverlay& overlay, const TranslationInUse& translation);

} // namespace tsr::localization
