// The one translation log of a run of the game, printed to the game's log.
#pragma once

#include <string>

#include "localization/translation_log.h"
#include "mods/mod_game.h"

namespace tsr::localization {

// TSR_PTBR_LOG: "1" logs which text files the game reads in any language, "detail" every event too.
inline constexpr char kLogVariable[] = "TSR_PTBR_LOG";
bool LogRequested();

// Starts the log of this run in place of an earlier one.
TranslationLog& StartSessionLog(const GameBuild& build, std::string_view renderer, std::string_view requested, std::string_view slot);
TranslationLog* SessionLog(); // nullptr before
void EndSessionLog();

struct TranslatedFile {
    uint64_t records = 0;
    std::vector<bool> translated; // by record
};
// Watches the text tables and scripts of the archives, the translation's own files where `overlay` put them, and with
// `detail` every texture; then which records of the tables the game asks for.
void WatchGameFiles(TranslationLog& log, const mods::LanguageArchives& game, const mods::ModOverlay& overlay, const std::map<std::string, TranslatedFile>& translated);

} // namespace tsr::localization
