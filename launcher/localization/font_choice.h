// The picture and the letter records each font of the game has with the mods in use, and the letters the translation adds to
// them: a mod's font is used as it is when it has every letter, with the missing ones added to a copy when it has not, and
// left out for the game's own when it cannot take them. No file of a mod or of the game is changed.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "localization/latin_letters.h"
#include "mods/mod_game.h"

namespace tsr::mods {
struct ModSession;
}

namespace tsr::localization {

// One of the game's texture fonts: its letter table in the boot image and its atlas.
struct FontPlace {
    std::string texture; // other/font.ftx
    uint64_t address = 0; // of the first page
    std::string page_sha256;
    LetterGeometry geometry;
};
// The fonts a build draws a language with; empty when one of them is not known.
std::vector<FontPlace> FontPlacesOf(const GameBuild& build, std::string_view language);
// For tests, whose made-up games have letters of their own; nullptr puts the known ones back.
void UseFontPlacesForTests(const std::vector<FontPlace>* places);

struct FontPages {
    std::span<const uint8_t> letters, punctuation; // of the game; the second is empty where the font has none
};

struct FontChoice {
    const mods::InstalledMod* mod = nullptr;      // whose font is used, null for the game's own
    const mods::InstalledMod* left_out = nullptr; // whose font is not used, for the reason `why`
    std::string why;
    std::vector<uint8_t> page;            // the letter records before the added ones
    std::optional<ComposedLetters> added; // nothing when no letter lacks
    std::string error;                    // why not even the game's font can take the letters
};
FontChoice ChooseFont(const FontPlace& place, const FontPages& pages, const mods::LanguageArchives& game, std::span<const mods::InstalledMod* const> mods,
                      const GameBuild& build, const std::set<uint32_t>& letters);

struct FontLeftOut {
    std::string texture, mod, why;
};
// The mods' fonts that the translation would not use if the game started now.
std::vector<FontLeftOut> FontsLeftOut(const mods::ModSession& session, const GameBuild& build, const std::filesystem::path& image_dir);

} // namespace tsr::localization
