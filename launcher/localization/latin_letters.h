// Accented letters the game's texture fonts lack, drawn into blank cells of a copy of the player's own font: the font's base
// letter with the mark of another of its letters, or with a drawn mark. tools/localization/glyphs.py makes the same bytes.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mods/glyph_tables.h"

namespace tsr::localization {

// How a font's letters lie in its atlas; nothing for a page that is no known font's.
struct LetterGeometry {
    int cell_height = 0, free_row = 0;  // the rows of cells from `free_row` on hold no letter
    uint64_t punctuation = 0;           // from the first page to the one of U+2000 to U+20FF; 0 without one
};
std::optional<LetterGeometry> GeometryOf(std::string_view page_sha256);

// Whether the first page (U+0000 to U+00FF) or the page of U+2000 to U+20FF has the character.
bool HasLetter(std::span<const uint8_t> page, uint32_t code);

// How far a character moves the next one; an accented letter the page lacks is as wide as the letter it stands on.
int LetterWidth(std::span<const uint8_t> page, uint32_t code);

// Whether the bytes are a picture of the kind letters can be added to.
bool IsLetterAtlas(std::span<const uint8_t> texture);
// Those of `codes` whose records lead to cells that are not blank, in the first page or the one of U+2000 to U+20FF.
std::set<uint32_t> LettersDrawn(std::span<const uint8_t> texture, std::span<const uint8_t> page, const std::set<uint32_t>& codes, int cell_height);

struct ComposedLetters {
    std::vector<uint8_t> texture;
    std::map<uint8_t, std::array<uint8_t, mods::kGlyphRecordSize>> records;
};
// Letters the page has are left alone. Nothing when one cannot be drawn: `error` says why and nothing of it may be used.
std::optional<ComposedLetters> ComposeLetters(std::span<const uint8_t> texture, std::span<const uint8_t> page, const std::set<uint32_t>& letters,
                                              const LetterGeometry& geometry, std::string& error);

// The code points of UTF-8; nothing when it is not valid UTF-8.
std::optional<std::vector<uint32_t>> CodePoints(std::string_view text);
// Letters followed by a combining mark become the one letter fonts have (a + U+0303 is ã); everything else stays.
std::string Composed(std::string_view text);

} // namespace tsr::localization
