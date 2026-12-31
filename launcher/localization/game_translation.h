// The Portuguese (Brazil) corpus made into files of the installed game: its own text tables with the translated records in
// place, its fonts with the letters they lack, and its textures with translated pictures. Everything is made in memory from
// the player's own files, which are only read.
#pragma once

#include <array>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "embedded_file.h"
#include "localization/font_choice.h"
#include "localization/text_corpus.h"
#include "localization/translation_log.h"
#include "mods/mod_game.h"

namespace tsr::localization {

struct TranslationSource {
    const TextCorpus& corpus;
    std::span<const EmbeddedFile> visuals;
    const GameBuild& build;
    const TextLanguage& language; // the game's own, whose place the translation takes
    const mods::LanguageArchives& game;
    std::span<const mods::InstalledMod* const> mods; // in use together with the translation
    std::span<const uint8_t> image;                  // the boot image, for the letter tables
};

struct PreparedFile {
    std::string path; // lower case, in the game's archives
    std::vector<uint8_t> data;                              // empty for one made when it is read
    std::shared_ptr<const mods::GeneratedFile> generated;
    uint64_t records = 0; // translated ones, of a text table
};

struct PreparedLetter {
    uint64_t address = 0; // of its record in the boot image
    std::array<uint8_t, mods::kGlyphRecordSize> record{};
};

// What each record of one of the game's tables is with the translation in use, and its id for the log.
struct TableRecords {
    std::vector<TextClass> classes;
    std::vector<std::string> ids;
    std::vector<uint8_t> batches;
};

struct PreparedTranslation {
    std::vector<PreparedFile> files;
    std::map<std::string, TableRecords> tables; // by path, those the corpus has
    std::vector<PreparedLetter> letters; // over the letter records of the mods
    std::vector<std::string> left_out;   // the fonts whose files and letter records of a mod are not used
    std::string refused; // why nothing of it is used, empty when it is

    bool usable() const { return refused.empty() && !files.empty(); }
};

// A text or a picture that does not fit is left as the game has it and logged. Letters the fonts cannot be given refuse the
// whole translation, since every table needs them.
PreparedTranslation PrepareTranslation(const TranslationSource& source, TranslationLog& log);

} // namespace tsr::localization
