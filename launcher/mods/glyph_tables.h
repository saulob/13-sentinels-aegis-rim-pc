// The game's own text is drawn from three texture fonts whose glyph records (atlas cell, width, offset) are data of the
// executable. A translation with letters of its own changes records of the first page (U+0000 to U+00FF) in the memory of
// the running game; the executable's code and the files on disk stay the original ones.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "game_profile.h"

namespace tsr::mods {

inline constexpr size_t kGlyphRecordSize = 8;
inline constexpr size_t kGlyphPageSize = 256 * kGlyphRecordSize;

struct GlyphFont {
    std::string_view name;    // in a mod's manifest
    std::string_view texture; // the atlas the records' cells are in
};
std::span<const GlyphFont> GlyphFonts();
// The index of a font by its manifest name.
std::optional<size_t> GlyphFontNamed(std::string_view name);

// Where the font's first page is in the build's executable and boot image; nothing for a font the build does not have.
// The Chinese languages have tables of their own: `language` is a TextLanguage key, empty for the build's default.
std::optional<uint64_t> GlyphPageAddress(const GameBuild& build, size_t font, std::string_view language = {});
std::string_view GlyphPageSha256(const GameBuild& build, size_t font, std::string_view language = {});
// The bytes at that address are the game's own page.
bool IsOriginalGlyphPage(std::span<const uint8_t> page, const GameBuild& build, size_t font, std::string_view language = {});

// A first page as the known builds have it, looked for anywhere in an image.
struct GlyphPageForm {
    size_t font = 0;
    const char* name = ""; // the font and whose letters it has
    std::string_view sha256;
    size_t found = 0;
    uint64_t address = 0; // of the first one
};
std::vector<GlyphPageForm> FindGlyphPages(std::span<const uint8_t> image, std::span<const GameBuild> builds);

// A table of letters found by how it is made, whoever's letters it has: a first page whose printable ASCII letters are the
// atlas cells 0 to 94 in their order. Only how it is made is told, nothing of the letters' pictures.
struct GlyphTable {
    uint64_t address = 0;
    std::string sha256; // of its first page
    const char* known = nullptr; // whose letters they are, when a build compared with has them
    size_t pages = 0; // up to the next table; 0 for the last one, whose end nothing tells
    size_t letters = 0, letters_beyond_ascii = 0; // in the first page
    uint32_t last_cell = 0;
};
std::vector<GlyphTable> FindGlyphTables(std::span<const uint8_t> image, std::span<const GameBuild> builds);

struct GlyphRecord {
    uint8_t font = 0;
    uint8_t code = 0; // the character, U+0000 to U+00FF
    std::array<uint8_t, kGlyphRecordSize> data{};
    bool operator==(const GlyphRecord&) const = default;
};
// The records of `changed` that `original` does not have.
std::vector<GlyphRecord> ChangedGlyphs(size_t font, std::span<const uint8_t> original, std::span<const uint8_t> changed);

} // namespace tsr::mods
