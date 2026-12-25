#include "mods/glyph_tables.h"

#include <algorithm>
#include <cstring>

#include "game_files.h"

namespace tsr::mods {
namespace {

constexpr GlyphFont kFonts[] = {
    {"font", "other/font.ftx", "7946902f658f8bf611eac3022ead4037f004a76dc480eb95ebc09bd45bc8f956"},
    {"fontbt", "other/fontbt.ftx", "0851e5a1e076a8338ab605dd74bfbf1ca804c6e8bb9d4edc694e1cd936933e5e"},
    {"fontdigi", "other/fontdigi.ftx", "df9b14cddb65bf3ce7a3dbdf75545d5364e243f24c03e141c0d8b72ee4cc62db"},
};
constexpr uint64_t kPageStride = 0x7800; // from one font's first page to the next font's

struct PageAddress {
    std::string_view code_build;
    uint64_t address;
};
constexpr PageAddress kPages[] = {
    {"CUSA19610-1.00", 0x6f6a50},
    {"CUSA19610-1.01", 0x6f8dd0},
    {"CUSA19610-1.02", 0x6a703e},
};

} // namespace

std::span<const GlyphFont> GlyphFonts() {
    return kFonts;
}

std::optional<size_t> GlyphFontNamed(std::string_view name) {
    const auto font = std::find_if(std::begin(kFonts), std::end(kFonts), [&](const GlyphFont& f) { return f.name == name; });
    return font == std::end(kFonts) ? std::nullopt : std::optional(size_t(font - std::begin(kFonts)));
}

std::optional<uint64_t> GlyphPageAddress(const GameBuild& build, size_t font) {
    const std::string key = CodeBuildKey(build);
    for (const PageAddress& page : kPages) {
        if (page.code_build == key && font < std::size(kFonts)) return page.address + font * kPageStride;
    }
    return std::nullopt;
}

bool IsOriginalGlyphPage(std::span<const uint8_t> page, size_t font) {
    return font < std::size(kFonts) && page.size() == kGlyphPageSize && Sha256Hex(page) == kFonts[font].page_sha256;
}

std::vector<GlyphRecord> ChangedGlyphs(size_t font, std::span<const uint8_t> original, std::span<const uint8_t> changed) {
    std::vector<GlyphRecord> records;
    for (size_t code = 0; code < 256; ++code) {
        const size_t at = code * kGlyphRecordSize;
        if (std::memcmp(original.data() + at, changed.data() + at, kGlyphRecordSize) == 0) continue;
        GlyphRecord& record = records.emplace_back();
        record.font = uint8_t(font);
        record.code = uint8_t(code);
        std::copy_n(changed.begin() + std::ptrdiff_t(at), kGlyphRecordSize, record.data.begin());
    }
    return records;
}

} // namespace tsr::mods
