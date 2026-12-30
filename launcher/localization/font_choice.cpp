#include "localization/font_choice.h"

#include <algorithm>
#include <fstream>

#include "game_files.h"
#include "install_fs.h"
#include "localization/text_corpus.h"
#include "mods/mod_import.h"
#include "mods/mod_runtime.h"

namespace tsr::localization {
namespace {

using mods::InstalledMod;

const std::vector<FontPlace>* places_for_tests = nullptr;

constexpr uint32_t kFirstSign = 0x21, kLastSign = 0x7E;
constexpr uint32_t kPunctuation[] = {0x2013, 0x2014, 0x2015, 0x2018, 0x2019, 0x201C, 0x201D, 0x2026};

struct FontFile {
    const InstalledMod* mod = nullptr;
    std::filesystem::path path;
};
FontFile FileOfMods(const FontPlace& place, std::span<const InstalledMod* const> mods, const GameBuild& build) {
    for (const InstalledMod* mod : mods) {
        for (const mods::ModResource* resource : mod->manifest.ResourcesFor(build)) {
            if (resource->path == place.texture) return {mod, mod->FileOf(*resource)};
        }
    }
    return {};
}

bool IsOf(const mods::GlyphRecord& glyph, const FontPlace& place) { return mods::GlyphFonts()[glyph.font].texture == place.texture; }

const InstalledMod* WithRecords(const FontPlace& place, std::span<const InstalledMod* const> mods) {
    const auto found = std::find_if(mods.begin(), mods.end(), [&](const InstalledMod* mod) {
        return std::any_of(mod->manifest.glyphs.begin(), mod->manifest.glyphs.end(), [&](const mods::GlyphRecord& glyph) { return IsOf(glyph, place); });
    });
    return found == mods.end() ? nullptr : *found;
}

std::vector<uint8_t> PageWithMods(const FontPlace& place, std::span<const uint8_t> own, std::span<const InstalledMod* const> mods) {
    std::vector<uint8_t> page(own.begin(), own.end());
    for (const InstalledMod* mod : mods) {
        for (const mods::GlyphRecord& glyph : mod->manifest.glyphs) {
            if (IsOf(glyph, place)) std::copy(glyph.data.begin(), glyph.data.end(), page.begin() + std::ptrdiff_t(size_t(glyph.code) * mods::kGlyphRecordSize));
        }
    }
    return page;
}

std::vector<uint8_t> WholeFile(const std::filesystem::path& path, size_t size) {
    std::error_code error;
    if (std::filesystem::file_size(installfs::Extended(path), error) != size || error) return {};
    std::vector<uint8_t> bytes(size);
    std::ifstream in(installfs::Extended(path), std::ios::binary);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(size))) return {};
    return bytes;
}

bool HasAll(std::span<const uint8_t> page, const std::set<uint32_t>& letters) {
    return std::all_of(letters.begin(), letters.end(), [&](uint32_t code) { return HasLetter(page, code); });
}

std::set<uint32_t> Signs() {
    std::set<uint32_t> codes;
    for (uint32_t code = kFirstSign; code <= kLastSign; ++code) codes.insert(code);
    return codes;
}

// Whether the mods' font draws everything the game's does; a letter of the translation that it leaves blank is taken from
// `page`, to be added again.
bool DrawsTheGame(const FontPlace& place, const FontPages& pages, std::span<const uint8_t> own, std::span<const uint8_t> theirs, const std::set<uint32_t>& letters,
                  std::vector<uint8_t>& page, std::string& why) {
    const int height = place.geometry.cell_height;
    const std::set<uint32_t> signs = Signs(), marks(std::begin(kPunctuation), std::end(kPunctuation));
    const auto lost = [&](std::span<const uint8_t> before, std::span<const uint8_t> after, const std::set<uint32_t>& codes) {
        std::set<uint32_t> gone = LettersDrawn(own, before, codes, height);
        for (const uint32_t code : LettersDrawn(theirs, after, codes, height)) gone.erase(code);
        return !gone.empty();
    };
    if (lost(pages.letters, page, signs) || (!pages.punctuation.empty() && lost(pages.punctuation, pages.punctuation, marks))) {
        why = "it lacks characters that the game's own font has";
        return false;
    }
    const std::set<uint32_t> drawn = LettersDrawn(theirs, page, letters, height);
    for (const uint32_t code : letters) {
        if (code != ' ' && code <= 0xFF && !drawn.contains(code)) std::fill_n(page.begin() + std::ptrdiff_t(size_t(code) * mods::kGlyphRecordSize), mods::kGlyphRecordSize, uint8_t(0));
    }
    return true;
}

bool UseFontOfMods(const FontPlace& place, const FontPages& pages, std::span<const uint8_t> own, std::span<const uint8_t> theirs, const std::set<uint32_t>& letters,
                   FontChoice& choice) {
    if (theirs.empty() || theirs.size() != own.size()) {
        choice.why = "it cannot be read or has another size";
        return false;
    }
    if (!IsLetterAtlas(theirs)) {
        choice.why = "its picture is of another kind";
        return false;
    }
    if (!DrawsTheGame(place, pages, own, theirs, letters, choice.page, choice.why)) return false;
    if (HasAll(choice.page, letters)) return true;
    choice.added = ComposeLetters(theirs, choice.page, letters, place.geometry, choice.why);
    return choice.added.has_value();
}

std::vector<uint8_t> ReadPage(const std::filesystem::path& image_dir, uint64_t address) { return mods::ReadBootImage(image_dir, address, mods::kGlyphPageSize); }

} // namespace

std::vector<FontPlace> FontPlacesOf(const GameBuild& build, std::string_view language) {
    if (places_for_tests) return *places_for_tests;
    std::vector<FontPlace> places;
    for (size_t i = 0; i < mods::GlyphFonts().size(); ++i) {
        const std::optional<uint64_t> address = mods::GlyphPageAddress(build, i, language);
        if (!address) continue;
        const std::string_view sha256 = mods::GlyphPageSha256(build, i, language);
        const std::optional<LetterGeometry> geometry = GeometryOf(sha256);
        if (!geometry) return {};
        places.push_back({std::string(mods::GlyphFonts()[i].texture), *address, std::string(sha256), *geometry});
    }
    return places;
}

void UseFontPlacesForTests(const std::vector<FontPlace>* places) { places_for_tests = places; }

FontChoice ChooseFont(const FontPlace& place, const FontPages& pages, const mods::LanguageArchives& game, std::span<const InstalledMod* const> mods,
                      const GameBuild& build, const std::set<uint32_t>& letters) {
    const auto read_own = [&] {
        const mods::LanguageArchives::Entry own = game.Find(place.texture);
        return own ? own.archive->original.Read(*own.entry) : std::vector<uint8_t>();
    };
    FontChoice choice;
    const FontFile file = FileOfMods(place, mods, build);
    const InstalledMod* const mod = file.mod ? file.mod : WithRecords(place, mods);
    std::vector<uint8_t> own;
    if (mod) {
        own = read_own();
        choice.page = PageWithMods(place, pages.letters, mods);
        if (UseFontOfMods(place, pages, own, file.mod ? WholeFile(file.path, own.size()) : own, letters, choice)) {
            choice.mod = mod;
            return choice;
        }
        choice.left_out = mod;
    }
    choice.page.assign(pages.letters.begin(), pages.letters.end());
    if (HasAll(choice.page, letters)) return choice;
    if (own.empty()) own = read_own();
    choice.added = ComposeLetters(own, choice.page, letters, place.geometry, choice.error);
    return choice;
}

std::vector<FontLeftOut> FontsLeftOut(const mods::ModSession& session, const GameBuild& build, const std::filesystem::path& image_dir) {
    std::vector<FontLeftOut> found;
    if (session.plan.translation || session.game.archives().empty() || !PortugueseBrazilOffered()) return found;
    std::set<uint32_t> letters;
    for (const FontPlace& place : FontPlacesOf(build, session.language->key)) {
        if (!FileOfMods(place, session.plan.applied, build).mod && !WithRecords(place, session.plan.applied)) continue;
        if (letters.empty()) {
            const std::vector<uint32_t> codes = CodePoints(ActiveCorpusLetters()).value_or(std::vector<uint32_t>());
            letters.insert(codes.begin(), codes.end());
        }
        const std::vector<uint8_t> page = ReadPage(image_dir, place.address);
        if (page.empty() || Sha256Hex(std::span<const uint8_t>(page)) != place.page_sha256) continue;
        const std::vector<uint8_t> marks = place.geometry.punctuation ? ReadPage(image_dir, place.address + place.geometry.punctuation) : std::vector<uint8_t>();
        const FontChoice choice = ChooseFont(place, {page, marks}, session.game, session.plan.applied, build, letters);
        if (choice.left_out) found.push_back({place.texture, choice.left_out->manifest.name, choice.why});
    }
    return found;
}

} // namespace tsr::localization
