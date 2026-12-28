#include "mods/glyph_tables.h"

#include <algorithm>
#include <cstring>

#include "game_files.h"

namespace tsr::mods {
namespace {

constexpr GlyphFont kFonts[] = {
    {"font", "other/font.ftx"},
    {"fontbt", "other/fontbt.ftx"},
    {"fontdigi", "other/fontdigi.ftx"}, // western editions only
};

struct Page {
    uint64_t address = 0; // 0: the build does not have the font
    std::string_view sha256;
};
struct FontTables {
    std::string_view code_build, language; // no language: every language of the build
    std::array<Page, std::size(kFonts)> pages;
};
constexpr std::string_view kWestern[] = {"7946902f658f8bf611eac3022ead4037f004a76dc480eb95ebc09bd45bc8f956",
                                         "0851e5a1e076a8338ab605dd74bfbf1ca804c6e8bb9d4edc694e1cd936933e5e",
                                         "df9b14cddb65bf3ce7a3dbdf75545d5364e243f24c03e141c0d8b72ee4cc62db"};
constexpr std::string_view kJapanese[] = {"d6ea1f3eaaaded352ab579925298d1152ca5f416187cab170bacb53907b52ec4",
                                          "406b80788031c676d4ee53705bee51814d2c73bdcbcf087b9df9f3f2b68903a0"};
constexpr FontTables kTables[] = {
    {"CUSA19610-1.00", "", {{{0x6f6a50, kWestern[0]}, {0x6fe250, kWestern[1]}, {0x705a50, kWestern[2]}}}},
    {"CUSA19610-1.01", "", {{{0x6f8dd0, kWestern[0]}, {0x7005d0, kWestern[1]}, {0x707dd0, kWestern[2]}}}},
    {"CUSA19610-1.02", "", {{{0x6a703e, kWestern[0]}, {0x6ae83e, kWestern[1]}, {0x6b603e, kWestern[2]}}}},
    {"CUSA10602-1.00", "", {{{0x6a5bb0, kJapanese[0]}, {0x6d33b0, kJapanese[1]}}}},
    {"CUSA10602-1.03", "", {{{0x7129d0, kJapanese[0]}, {0x7401d0, kJapanese[1]}}}},
    {"CUSA10602-1.04", "", {{{0x6c0a8e, kJapanese[0]}, {0x6ee28e, kJapanese[1]}}}},
    {"CUSA18093-1.00", "tchinese", {{{0x744480, "ed89ff9c1ce9bec983a73f40dcdb9ad79b9945e2f8ce5d994b0e6a522044a0de"},
                                     {0x7b8c80, "e5bd979b1596b6e2243b500555461c4b65fa2e9fd140f1009d295854ea1717ed"}}}},
    {"CUSA18093-1.00", "schinese", {{{0x711480, "9cd2dfe9c9ef46073a5059b6d7efaf07f527b71947c816a019f5be3f5771a51b"},
                                     {0x785c80, "ba2764bf25f66590b46c4f273b0138d21fe2a8d16705157610552466030cf910"}}}},
};

// `sum` is PageSum of the page, so that only an equal one has to be hashed.
struct KnownForm {
    size_t font;
    const char* name;
    std::string_view sha256;
    uint64_t sum;
};
constexpr KnownForm kForms[] = {
    {0, "font letters, western", kWestern[0], 0xc7f3ddf79143a3a6},
    {1, "fontbt letters, western", kWestern[1], 0xee5c0d3d44079c74},
    {2, "fontdigi letters, western", kWestern[2], 0x6568fea4b4b6c312},
    {0, "font letters, Japanese", kJapanese[0], 0xa434da3af8337303},
    {1, "fontbt letters, Japanese", kJapanese[1], 0xe499a1f6bdf1dfbe},
    {0, "font letters, Traditional Chinese", "ed89ff9c1ce9bec983a73f40dcdb9ad79b9945e2f8ce5d994b0e6a522044a0de", 0xb5f6ff904f57098f},
    {1, "fontbt letters, Traditional Chinese", "e5bd979b1596b6e2243b500555461c4b65fa2e9fd140f1009d295854ea1717ed", 0x832982d6ff38e7f9},
    {0, "font letters, Simplified Chinese", "9cd2dfe9c9ef46073a5059b6d7efaf07f527b71947c816a019f5be3f5771a51b", 0xa8129ecc53e73219},
    {1, "fontbt letters, Simplified Chinese", "ba2764bf25f66590b46c4f273b0138d21fe2a8d16705157610552466030cf910", 0x930212cbcfe2dd9a},
};
constexpr uint64_t kSumFactor = 0x100000001b3;

const Page* FindPage(const GameBuild& build, size_t font, std::string_view language) {
    if (font >= std::size(kFonts) || build.text_languages.empty()) return nullptr;
    if (language.empty()) language = build.text_languages.front().key;
    const std::string key = CodeBuildKey(build);
    for (const FontTables& tables : kTables) {
        if (tables.code_build != key || (!tables.language.empty() && tables.language != language)) continue;
        return tables.pages[font].address ? &tables.pages[font] : nullptr;
    }
    return nullptr;
}

} // namespace

std::span<const GlyphFont> GlyphFonts() {
    return kFonts;
}

std::optional<size_t> GlyphFontNamed(std::string_view name) {
    const auto font = std::find_if(std::begin(kFonts), std::end(kFonts), [&](const GlyphFont& f) { return f.name == name; });
    return font == std::end(kFonts) ? std::nullopt : std::optional(size_t(font - std::begin(kFonts)));
}

std::optional<uint64_t> GlyphPageAddress(const GameBuild& build, size_t font, std::string_view language) {
    const Page* page = FindPage(build, font, language);
    return page ? std::optional(page->address) : std::nullopt;
}

std::string_view GlyphPageSha256(const GameBuild& build, size_t font, std::string_view language) {
    const Page* page = FindPage(build, font, language);
    return page ? page->sha256 : std::string_view();
}

bool IsOriginalGlyphPage(std::span<const uint8_t> page, const GameBuild& build, size_t font, std::string_view language) {
    return page.size() == kGlyphPageSize && Sha256Hex(page) == GlyphPageSha256(build, font, language);
}

std::vector<GlyphPageForm> FindGlyphPages(std::span<const uint8_t> image, std::span<const GameBuild> builds) {
    std::vector<GlyphPageForm> forms;
    std::vector<uint64_t> sums;
    for (const KnownForm& form : kForms) {
        const bool known = std::any_of(builds.begin(), builds.end(), [&](const GameBuild& build) {
            return std::any_of(build.text_languages.begin(), build.text_languages.end(),
                               [&](const TextLanguage& language) { return GlyphPageSha256(build, form.font, language.key) == form.sha256; });
        });
        if (known) {
            forms.push_back({form.font, form.name, form.sha256});
            sums.push_back(form.sum);
        }
    }
    uint64_t sum = 0, leaving = 1;
    for (size_t i = 0; i < kGlyphPageSize; ++i) leaving *= kSumFactor;
    for (size_t end = 0; end < image.size(); ++end) {
        sum = sum * kSumFactor + image[end] - (end >= kGlyphPageSize ? image[end - kGlyphPageSize] * leaving : 0);
        if (end + 1 < kGlyphPageSize) continue;
        const size_t at = end + 1 - kGlyphPageSize;
        for (size_t i = 0; i < forms.size(); ++i) {
            if (sum == sums[i] && Sha256Hex(image.subspan(at, kGlyphPageSize)) == forms[i].sha256 && !forms[i].found++) forms[i].address = at;
        }
    }
    return forms;
}

namespace {

uint32_t CellOf(std::span<const uint8_t> page, size_t letter) { return page[letter * kGlyphRecordSize] | uint32_t(page[letter * kGlyphRecordSize + 1]) << 8; }

bool IsFirstPage(std::span<const uint8_t> page) {
    constexpr size_t kFirst = 0x20, kEnd = 0x7F;
    if (CellOf(page, kEnd - 1) != kEnd - 1 - kFirst) return false; // what almost everything else fails
    for (size_t letter = 0; letter < kEnd; ++letter) {
        if (CellOf(page, letter) != (letter < kFirst ? 0 : letter - kFirst)) return false;
    }
    return true;
}

} // namespace

std::vector<GlyphTable> FindGlyphTables(std::span<const uint8_t> image, std::span<const GameBuild> builds) {
    constexpr size_t kMostPages = 256, kAsciiEnd = 0x80;
    std::vector<GlyphTable> tables;
    const std::vector<GlyphPageForm> forms = image.size() < kGlyphPageSize ? std::vector<GlyphPageForm>() : FindGlyphPages(image, builds);
    for (size_t at = 0; at + kGlyphPageSize <= image.size(); ++at) {
        const std::span<const uint8_t> page = image.subspan(at, kGlyphPageSize);
        if (!IsFirstPage(page)) continue;
        GlyphTable table;
        table.address = at;
        table.sha256 = Sha256Hex(page);
        const auto known = std::find_if(forms.begin(), forms.end(), [&](const GlyphPageForm& form) { return form.sha256 == table.sha256; });
        table.known = known == forms.end() ? nullptr : known->name;
        for (size_t letter = 0x20; letter < 256; ++letter) {
            const uint32_t cell = CellOf(page, letter);
            const bool drawn = letter == 0x20 || cell;
            table.letters += drawn;
            table.letters_beyond_ascii += drawn && letter >= kAsciiEnd;
            table.last_cell = std::max(table.last_cell, cell);
        }
        tables.push_back(std::move(table));
    }
    for (size_t i = 0; i + 1 < tables.size(); ++i) {
        const uint64_t distance = tables[i + 1].address - tables[i].address;
        if (distance % kGlyphPageSize == 0 && distance / kGlyphPageSize <= kMostPages) tables[i].pages = size_t(distance / kGlyphPageSize);
    }
    return tables;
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
