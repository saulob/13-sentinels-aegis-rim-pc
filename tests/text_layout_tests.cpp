// The game's own code that breaks a text into lines and shrinks it into its box, run in copies of the nine builds' boot
// images, with the letters their fonts get and the box sizes of their own data, over the tables each build shows.
#include "announced.h"
#include "official_sprites.h"

#include <array>
#include <cmath>
#include <cstring>

#include "guest_hook.h"
#include "json_lite.h"
#include "localization/font_choice.h"
#include "localization/latin_letters.h"
#include "localization/text_corpus.h"
#include "mods/text_table.h"
#include "test_pages.h"

using namespace fixture;
using namespace lab;
using namespace tsr;
using namespace tsr::localization;

namespace {

// Where a text element keeps what the code reads and writes.
struct Element {
    uint32_t flags, encoding, font, state, width, breaks, widest, scale;
};
constexpr Element kUsa{0xd8, 0xf8, 0x190, 0x160, 0x1c0, 0x1c4, 0xd0, 0x120};
constexpr Element kUsaLast{0xd8, 0xf8, 0x198, 0x164, 0x1d4, 0x1d8, 0xd0, 0x120};
constexpr Element kJapanThird{0xd8, 0xf8, 0x198, 0x164, 0x1d0, 0x1d4, 0xd0, 0x120};
constexpr Element kJapanFirst{0xe0, 0x100, 0x1a0, 0, 0x1d0, 0, 0xd8, 0x130};
constexpr Element kAsia{0xd8, 0xf8, 0x190, 0, 0x1c0, 0, 0xd0, 0x120};

// Offsets into one build's image, and the entries of its dbreg they read. A zero is something the build does not have.
struct Layout {
    const char* build;
    Element element;
    bool inline_lines;            // lays the letters out and breaks them as it goes
    uint32_t routine;             // breaks a text
    uint32_t cloud, cloud_entry;  // `mov edi, entry` before a cloud is shrunk into that width
    uint32_t shrink;
    uint32_t wrap, wrap_entry;    // width of the lines a cloud is broken into; the next entry is how often
    uint32_t place, place_entry;  // width of the column of the places
    uint32_t never;               // the language test before `place` that always says no
};
constexpr Layout kLayouts[] = {
    {"CUSA19610-1.00", kUsa, false, 0x66fe60, 0x3718cb, 0x850, 0x675df0, 0x37189a, 0x8f5, 0x387370, 0xb54, 0},
    {"CUSA19610-1.01", kUsa, false, 0x6720a0, 0x37225b, 0x850, 0x678030, 0x37222a, 0x8f5, 0x388740, 0xb5b, 0},
    {"CUSA19610-1.02", kUsaLast, false, 0x5a88e0, 0x32cb34, 0x897, 0x5afc00, 0x32cb03, 0x93d, 0x342b50, 0xbab, 0},
    {"CUSA19620-1.00", kUsa, false, 0x66fe60, 0x3718cb, 0x850, 0x675df0, 0x37189a, 0x8f5, 0x387370, 0xb54, 0},
    {"CUSA19620-1.01", kUsa, false, 0x6720a0, 0x37225b, 0x850, 0x678030, 0x37222a, 0x8f5, 0x388740, 0xb5b, 0},
    {"CUSA10602-1.00", kJapanFirst, true, 0x6030a0, 0x30beab, 0x871, 0x608be0, 0, 0, 0, 0, 0},
    {"CUSA10602-1.03", kJapanThird, false, 0x6704c0, 0x371763, 0x85b, 0x6764d0, 0, 0, 0x387a36, 0xb67, 0x3ef70},
    {"CUSA10602-1.04", kUsaLast, false, 0x5a6b70, 0x32c2fc, 0x897, 0x5ade90, 0, 0, 0x34204d, 0xbab, 0x42e50},
    {"CUSA18093-1.00", kAsia, true, 0x675990, 0x37cadb, 0x877, 0x67b4d0, 0, 0, 0, 0, 0},
};
constexpr float kCloudBox = 465, kCloudLine = 500, kColumn = 610;
constexpr size_t kMakersTests = 2600; // of cloudthink from here on, which no code asks for

const GameBuild* BuildOf(std::string_view key) {
    for (const GameBuild& build : SupportedBuilds()) {
        if (BuildKey(build) == key) return &build;
    }
    return nullptr;
}
std::vector<std::string> LanguagesOf(const GameBuild& build) {
    std::vector<std::string> found;
    for (const TextLanguage& language : build.text_languages) {
        const std::string key(language.key);
        if (key == "english" || key == "japanese" || key == "tchinese" || key == "schinese") found.push_back(key);
    }
    return found;
}
std::vector<std::string> LinesIn(const std::string& text) {
    std::vector<std::string> lines;
    for (size_t from = 0; from <= text.size();) {
        const size_t end = std::min(text.find('\n', from), text.size());
        lines.push_back(text.substr(from, end - from));
        from = end + 1;
    }
    return lines;
}

// The pages of the font the game is drawing with, with the letters the port adds to them.
std::vector<uint8_t> letters, punctuation;
int unknown_letters = 0;

const uint8_t* RecordOf(uint32_t code) {
    static constexpr std::array<uint8_t, mods::kGlyphRecordSize> kNone{};
    const std::vector<uint8_t>& page = code < 0x100 ? letters : punctuation;
    if ((code >= 0x100 && (code < 0x2000 || code >= 0x2100)) || page.empty()) {
        ++unknown_letters;
        return kNone.data();
    }
    return page.data() + (code & 0xFF) * mods::kGlyphRecordSize;
}
int WidthOf(std::string_view line) {
    int width = 0;
    for (const uint32_t code : CodePoints(line).value_or(std::vector<uint32_t>())) width += RecordOf(code)[2];
    return width;
}
int WidestOf(const std::string& text) {
    int widest = 0;
    for (const std::string& line : LinesIn(text)) widest = std::max(widest, WidthOf(line));
    return widest;
}

float GUEST_HOOK_ABI One(void*, uint32_t) { return 1; }
float GUEST_HOOK_ABI Zero(void*, uint32_t) { return 0; }
void GUEST_HOOK_ABI Ignore(void*, uint32_t) {}
void GUEST_HOOK_ABI NewLine(void*, void*) {}
const uint8_t* GUEST_HOOK_ABI GlyphOf(void*, uint32_t code) { return RecordOf(code); }

struct Laid {
    std::string text;
    float widest = 0; // as the code measured it; only an inline layout tells it
    size_t lines = 0;
};

class Game {
public:
    explicit Game(const Layout& layout) : layout_(layout), image_(OpenGuest(ReadWhole(RealImages() / layout.build / "boot.bin"))) {}
    ~Game() {
        if (code_) test_pages_free(code_, image_->bytes.size());
    }
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;
    bool found() const { return image_.has_value(); }
    std::span<const uint8_t> image() const { return {image_->bytes.data(), size_t(image_->size)}; }

    // False when the routine is not the one described; nothing is run then.
    bool Prepare() {
        constexpr uint8_t kLoadGuard[] = {0x48, 0x8b, 0x05}; // of the stack check, an import
        code_ = test_pages(image_->bytes.size(), 1);
        if (!code_) return false;
        std::memcpy(code_, image_->bytes.data(), image_->bytes.size());
        uint8_t* const start = code_ + layout_.routine;
        uint8_t* const load = std::search(start, start + 0x40, std::begin(kLoadGuard), std::end(kLoadGuard));
        if (load == start + 0x40 || std::memcmp(start, "\x55\x48\x89\xe5", 4) != 0) return false;
        int32_t distance = 0;
        std::memcpy(&distance, load + 3, sizeof(distance));
        const uint64_t* const guard = &guard_;
        std::memcpy(load + 7 + distance, &guard, sizeof(guard));
        const auto slot = [&](size_t at, auto* function) { functions_[at / 8] = reinterpret_cast<const void*>(function); };
        if (layout_.inline_lines) {
            slot(0x78, &Zero), slot(0x80, &Zero), slot(0x88, &One), slot(0x90, &One);
            slot(0xa0, &NewLine), slot(0xb0, &Ignore), slot(0xb8, &GlyphOf);
        } else {
            slot(0x90, &One), slot(0x98, &One), slot(0xc0, &GlyphOf);
        }
        return true;
    }

    // The text as the game leaves it in the element. An inline layout has no count of breaks.
    Laid Lay(std::string text, float width, int breaks = 0) const {
        alignas(32) std::array<uint8_t, 0x400> element{};
        std::array<uint16_t, 0x20> font{};
        font[8] = 40, font[9] = font[10] = 16; // line height and the cells of the atlas
        std::vector<uint8_t> vertices((text.size() + 2) * 100);
        std::vector<uint16_t> widths(text.size() + 2);
        text.reserve(32);
        const Element& at = layout_.element;
        const auto put = [&](size_t offset, const auto& value) { std::memcpy(element.data() + offset, &value, sizeof(value)); };
        put(0, functions_.data());
        put(0x10, text.data());
        put(0x20, uint64_t(text.size()));
        put(0x28, uint64_t(text.capacity()));
        put(at.encoding, uint32_t(1)); // UTF-8
        put(at.font, font.data());
        put(at.width, width);
        if (layout_.inline_lines) {
            put(at.flags, uint32_t(1)); // letters of their own widths
            put(at.font - 0x30, 1.0f), put(at.font - 0x2c, 1.0f);
            put(0x58, vertices.data()), put(0x60, vertices.data()), put(0x68, vertices.data() + vertices.size());
            put(0x78, widths.data()), put(0x80, widths.data()), put(0x88, widths.data() + widths.size());
        } else {
            put(at.state, 1.0f);
            put(at.breaks, breaks);
        }
        reinterpret_cast<void (GUEST_HOOK_ABI*)(void*)>(code_ + layout_.routine)(element.data());
        Laid laid{text, 0, LinesIn(text).size()};
        if (layout_.inline_lines) {
            uint16_t* end = nullptr;
            std::memcpy(&end, element.data() + 0x80, sizeof(end));
            std::memcpy(&laid.widest, element.data() + at.widest, sizeof(laid.widest));
            laid.lines = size_t(end - widths.data());
        }
        return laid;
    }

    // The share of its size the game leaves a text of this width in a box.
    float Shrunk(float widest, float box) const {
        alignas(32) std::array<uint8_t, 0x400> element{};
        std::memcpy(element.data() + layout_.element.widest, &widest, sizeof(widest));
        const float scale = reinterpret_cast<float (GUEST_HOOK_ABI*)(void*, float, float)>(code_ + layout_.shrink)(element.data(), box, 1.0f);
        float kept = 0;
        std::memcpy(&kept, element.data() + layout_.element.scale, sizeof(kept));
        return kept == scale ? scale : -1;
    }

    // Whether no line of the text is wider than the box, by the game's own measure.
    bool Within(const std::string& text, float box) const {
        if (layout_.inline_lines) {
            const Laid laid = Lay(text, 0);
            return laid.widest <= box && Shrunk(laid.widest, box) == 1;
        }
        for (const std::string& line : LinesIn(text)) {
            if (Lay(line, box, 1).text != line) return false;
        }
        return float(WidestOf(text)) <= box && Shrunk(float(WidestOf(text)), box) == 1;
    }

private:
    const Layout& layout_;
    const std::optional<Guest> image_;
    uint8_t* code_ = nullptr;
    uint64_t guard_ = 0x5a5a5a5a5a5a5a5a;
    std::array<const void*, 32> functions_{};
};

// ----------------------------------------------------- what the code reads ---

uint32_t Word(std::span<const uint8_t> image, size_t at) {
    uint32_t value = 0;
    if (at + 4 <= image.size()) std::memcpy(&value, image.data() + at, 4);
    return value;
}
uint32_t TargetOf(std::span<const uint8_t> image, size_t call) { return uint32_t(call + 5) + Word(image, call + 1); }
bool Calls(std::span<const uint8_t> image, size_t from, size_t to, uint32_t target) {
    for (size_t at = from; at + 5 <= std::min(to, image.size()); ++at) {
        if (image[at] == 0xe8 && TargetOf(image, at) == target) return true;
    }
    return false;
}
bool Loads(std::span<const uint8_t> image, uint32_t site, uint32_t entry) {
    return site + 10 <= image.size() && image[site] == 0xbf && Word(image, site + 1) == entry;
}

// Every place the description names must hold what it says, before any of it is run or believed.
void TheCodeIsThere(const Layout& layout, std::span<const uint8_t> image) {
    const About about("the sites");
    REQUIRE(Loads(image, layout.cloud, layout.cloud_entry) && image[layout.cloud + 5] == 0xe8);
    const uint32_t getter = TargetOf(image, layout.cloud + 5);
    CHECK(Calls(image, layout.cloud + 10, layout.cloud + 0x30, layout.shrink));
    if (layout.wrap) CHECK(Loads(image, layout.wrap, layout.wrap_entry) && Calls(image, layout.wrap + 5, layout.wrap + 0x18, getter));
    if (layout.place) CHECK(Loads(image, layout.place, layout.place_entry) && Calls(image, layout.place + 5, layout.place + 0x18, getter));
    if (layout.never) {
        constexpr uint8_t kNo[] = {0x31, 0xc0, 0xc3}; // xor eax,eax; ret
        CHECK(std::memcmp(image.data() + layout.never, kNo, sizeof(kNo)) == 0 && Calls(image, layout.place - 0x40, layout.place, layout.never));
    }
}

// The sizes of the boxes, out of the build's own data.
void TheBoxesAreTheDatas(const Layout& layout, const GameBuild& build) {
    const About about("dbreg");
    std::string why;
    const std::vector<uint8_t> bytes = official::File(build, "dbreg/dbreg.drg", why);
    if (bytes.size() < 8) return Skip(std::string(layout.build) + " dbreg: " + why);
    std::vector<float> values((bytes.size() - 4) / 4);
    std::memcpy(values.data(), bytes.data() + 4, values.size() * 4);
    const auto is = [&](uint32_t entry, float expected) {
        const float held = entry < values.size() ? values[entry] : -1;
        if (held != expected) std::printf("  entry %u holds %g\n", entry, held);
        return held == expected;
    };
    CHECK(is(layout.cloud_entry, kCloudBox));
    if (layout.wrap) CHECK(is(layout.wrap_entry, kCloudLine) && is(layout.wrap_entry + 1, 1));
    if (layout.place) CHECK(is(layout.place_entry, kColumn));
    if (layout.inline_lines) {
        // These two have neither size: there the column and the added line are not the game's.
        CHECK(std::ranges::count(values, kColumn) == 0);
        const float line_and_once[] = {kCloudLine, 1};
        CHECK(std::ranges::search(values, line_and_once).empty());
    }
}

// ------------------------------------------------------ what the code does ---

void TheRoutineBreaksAsItDoes(const Layout& layout, const Game& game) {
    const About about("breaks and shrinking");
    const std::string four = "ação ação ação ação", two_lines = "ação\nação ação";
    const float one = float(WidthOf("ação")), both = float(WidthOf("ação ação")), whole = float(WidthOf(four));
    REQUIRE(one > 0 && both > one * 2 && whole > both);
    CHECK(game.Lay(four, whole + 2, 1).text == four);
    const Laid own = game.Lay(two_lines, whole + 2, 1);
    CHECK(own.text == two_lines && own.lines == 2);
    if (layout.inline_lines) {
        CHECK(std::abs(game.Lay(four, 0).widest - whole) <= 3 && game.Lay(four, 0).lines == 1);
        // It breaks at the first space after the width is passed, so a line may hold one word too many.
        CHECK(game.Lay(four, one - 3).text == "ação\nação\nação\nação");
        CHECK(game.Lay(four, one + 6).text == "ação ação\nação ação");
    } else {
        CHECK(game.Lay(four, whole - 2, 1).text == "ação ação ação\nação");
        CHECK(game.Lay(four, both, 1).text == "ação ação\nação ação" && game.Lay(four, both, 0).text == "ação ação\nação ação");
        CHECK(game.Lay(four, 1, 1).text == "ação\nação ação ação");
    }
    CHECK(game.Lay("Palavracompridasemespaço", 10).text == "Palavracompridasemespaço");
    CHECK(game.Shrunk(kCloudBox, kCloudBox) == 1 && game.Shrunk(kCloudBox * 2, kCloudBox) == 0.5f && game.Shrunk(0, kCloudBox) == 1);
    // Counterproof: what does not fit is seen not to.
    std::string endless = "Palavra";
    for (int i = 0; i < 12; ++i) endless += " palavra";
    CHECK(!game.Within(endless, kCloudBox) && game.Within("Palavra", kCloudBox));
}

// ------------------------------------------------------------------ letters ---

// The pages of one of the build's fonts for a language, with the Portuguese letters composed as the port does.
bool UseFont(const GameBuild& build, const std::string& language, const FontPlace& place, std::span<const uint8_t> image,
             const std::set<uint32_t>& portuguese) {
    const About about(place.texture);
    if (place.address + mods::kGlyphPageSize > image.size()) return Check(false, __LINE__, "the page is outside the image"), false;
    const std::span<const uint8_t> page = image.subspan(size_t(place.address), mods::kGlyphPageSize);
    CHECK(Sha256Hex(page) == place.page_sha256);
    letters.assign(page.begin(), page.end());
    punctuation.clear();
    if (const uint64_t marks = place.address + place.geometry.punctuation; place.geometry.punctuation && marks + mods::kGlyphPageSize <= image.size()) {
        punctuation.assign(image.begin() + std::ptrdiff_t(marks), image.begin() + std::ptrdiff_t(marks + mods::kGlyphPageSize));
    }
    if (std::ranges::all_of(portuguese, [&](uint32_t code) { return code > 0xFF || HasLetter(letters, code); })) return true;
    const official::Found texture = official::Find(build, place.texture, {language});
    if (texture.bytes.empty()) return Skip(BuildKey(build) + " " + language + " " + place.texture + ": " + texture.why), false;
    std::string why;
    const auto made = ComposeLetters(texture.bytes, letters, portuguese, place.geometry, why);
    if (!made) return Check(false, __LINE__, why), false;
    for (const auto& [code, record] : made->records) std::ranges::copy(record, letters.begin() + code * mods::kGlyphRecordSize);
    for (const uint32_t code : portuguese) {
        if (code > 0xA0 && code <= 0xFF) CHECK(HasLetter(letters, code) && letters[code * mods::kGlyphRecordSize + 2] > 0);
    }
    return true;
}

// ------------------------------------------------------------------- tables ---

const TextCorpus& Corpus() {
    static const TextCorpus corpus = LoadTextCorpus(EmbeddedCorpusFiles());
    return corpus;
}

// The port's decision for one record, found as it finds it.
const CorpusText* DecisionFor(const std::string& language, const std::string& table, size_t records, const std::string& id) {
    const TextCorpus& corpus = Corpus();
    std::string english = id;
    if (language != "english") {
        if (const auto own = corpus.own.find(language); own != corpus.own.end()) {
            if (const auto held = own->second.find(table); held != own->second.end()) {
                if (const auto entry = held->second.find(id); entry != held->second.end()) return &entry->second;
            }
        }
        english.clear();
        const auto links = corpus.sources.find(language);
        if (links == corpus.sources.end()) return nullptr;
        for (const std::string& name : {TableOfVersion(table, records), table}) {
            const auto held = links->second.find(name);
            if (!english.empty() || held == links->second.end()) continue;
            if (const auto link = held->second.find(id); link != held->second.end()) english = link->second;
        }
    }
    const auto home = corpus.texts.find(table);
    if (home != corpus.texts.end()) {
        const auto entry = home->second.find(english);
        return entry == home->second.end() ? nullptr : &entry->second;
    }
    for (const auto& [path, texts] : corpus.texts) {
        if (const auto entry = texts.find(english); entry != texts.end()) return &entry->second;
    }
    return nullptr;
}

// Whether a build's code gives the column to any language: where the test before it always says no, or there is none, 610 is
// only what other editions use.
bool HasColumn(const Layout& layout) { return layout.place && !layout.never; }

enum class Fit { kFits, kBeyondReference, kBroken };
Fit FitOfPlace(const Layout& layout, const Game& game, const std::string& name) {
    if (name.find('\n') != std::string::npos) return Fit::kBroken;
    if (layout.inline_lines) {
        const Laid laid = game.Lay(name, 0); // as these editions show it: with no width to break at
        if (laid.text != name || laid.lines != 1) return Fit::kBroken;
    }
    if (game.Within(name, kColumn)) return Fit::kFits;
    return HasColumn(layout) ? Fit::kBroken : Fit::kBeyondReference;
}

void PlacesAreHeldAsTheEditionDoes(const Layout& layout, const Game& game) {
    const About about("the rule for the places");
    std::string wide = "Palavra";
    while (WidthOf(wide) <= kColumn) wide += " palavra";
    CHECK(FitOfPlace(layout, game, "Palavra") == Fit::kFits && FitOfPlace(layout, game, "Palavra\npalavra") == Fit::kBroken);
    CHECK(FitOfPlace(layout, game, wide) == (HasColumn(layout) ? Fit::kBroken : Fit::kBeyondReference));
    CHECK(HasColumn(layout) == std::string_view(layout.build).starts_with("CUSA196"));
}

// How one record of a table is shown, and whether it keeps its size and its lines there.
void HoldsItsPlace(const Layout& layout, const Game& game, const std::string& id, const std::string& text, bool cloud) {
    bool fits = false;
    if (cloud) {
        const bool breaks = layout.wrap && text.find('\n') == std::string::npos;
        const std::string shown = breaks ? game.Lay(text, kCloudLine, 1).text : text;
        fits = (!breaks || LinesIn(shown).size() <= 2) && game.Within(shown, kCloudBox);
    } else {
        const Fit fit = FitOfPlace(layout, game, text);
        fits = fit != Fit::kBroken;
        if (fit == Fit::kBeyondReference) std::printf("estimate: %s takes %d, beyond the %g of other editions; this one has no such limit\n", id.c_str(), WidestOf(text), kColumn);
    }
    Check(fits, __LINE__, id + (cloud ? " is shrunk or cut in its cloud: " : " does not keep its place: ") + text);
}

void TheTablesHold(const Layout& layout, const Game& game, const GameBuild& build, const std::string& language) {
    struct Shown {
        const char* table;
        bool cloud;
        size_t first, step; // the records of the table that have this place
    };
    std::vector<Shown> tables{{"fms/stagename.fms", false, 0, 1}, {"fms/historylist.fms", false, 1, 3}, {"fms/cloudfixname.fms", true, 0, 1}};
    if (language == "japanese") tables.push_back({"fms/cloudthink.fms", true, 0, 1});
    for (const Shown& shown : tables) {
        const About about(shown.table);
        const official::Found found = official::Find(build, shown.table, {language});
        const std::optional<std::vector<std::string>> records = mods::ParseTextTable(found.bytes);
        if (!records) {
            Skip(std::string(layout.build) + " " + language + " " + shown.table + ": " + found.why);
            continue;
        }
        const std::vector<std::string> ids = RecordIds(shown.table, *records);
        size_t decided = 0, translated = 0, never_asked = 0;
        for (size_t i = shown.first; i < records->size(); i += shown.step) {
            const std::string& own = (*records)[i];
            if (own.empty()) continue;
            const CorpusText* const entry = DecisionFor(language, shown.table, records->size(), ids[i]);
            if (!entry) {
                // Japan's thought table parts its thoughts with a lone asterisk and ends with tests of its makers.
                const bool of_no_screen = std::string_view(shown.table) == "fms/cloudthink.fms" && (own == "＊" || i >= kMakersTests);
                never_asked += of_no_screen;
                if (!of_no_screen) Check(false, __LINE__, ids[i] + " has no decision");
                continue;
            }
            ++decided;
            if (!IsShownState(entry->state)) continue;
            ++translated;
            HoldsItsPlace(layout, game, ids[i], Composed(entry->For(layout.build)), shown.cloud);
        }
        if (std::string_view(shown.table) == "fms/cloudthink.fms") CHECK(decided == 306 && never_asked == 144);
        CHECK(decided > 0 && translated > 0);
        std::printf("note: %s %s %s: %zu decided, %zu in Portuguese measured, %zu that no screen shows\n", layout.build, language.c_str(), shown.table, decided, translated, never_asked);
    }
}

// ---------------------------------------------------------------- shortened ---

struct Former {
    std::string table, id, text;
};
// The texts the last review of the widths made shorter, as they were before.
const std::vector<Former>& Shortened() {
    static const std::vector<Former> found = [] {
        std::vector<Former> all;
        for (const fs::directory_entry& file : fs::directory_iterator(SourceFolder() / "localization" / "pt-BR" / "history")) {
            const std::optional<json::Value> history = json::Parse(ReadWhole(file.path()));
            const json::Value* const entries = history ? history->Find("entries") : nullptr;
            if (!entries) continue;
            const std::string table = "fms/" + Utf8(file.path().stem()) + ".fms";
            for (const json::Member& entry : entries->object) {
                std::string last;
                for (const json::Value& past : entry.second.array) {
                    if (past.StringOr("why_changed").starts_with("B7E4C9")) last = past.StringOr("text");
                }
                if (!last.empty()) all.push_back({table, entry.first, last});
            }
        }
        return all;
    }();
    return found;
}

void ShortenedTextsAreNarrower(const Layout& layout, const Game& game) {
    const About about("the shortened texts");
    CHECK(Shortened().size() == 61);
    size_t stage_names_that_broke = 0;
    for (const Former& former : Shortened()) {
        const auto table = Corpus().texts.find(former.table);
        if (table == Corpus().texts.end() || !table->second.contains(former.id)) {
            Check(false, __LINE__, former.id + " is not in the corpus");
            continue;
        }
        const std::string now = Composed(table->second.at(former.id).For(layout.build));
        // A mark of the game's choices is in a page this test does not have: both texts have as many, so it tells them not apart.
        const int others = unknown_letters, width = WidestOf(now), of_now = unknown_letters - others;
        Check(width < WidestOf(Composed(former.text)), __LINE__, former.id + " is not narrower than before");
        CHECK(unknown_letters - others == 2 * of_now);
        unknown_letters = others;
        if (former.table == "fms/stagename.fms") stage_names_that_broke += !game.Within(Composed(former.text), kColumn);
    }
    // Counterproof: the names as they were are refused.
    if (std::string_view(layout.build).starts_with("CUSA196")) CHECK(stage_names_that_broke >= 9);
}

// --------------------------------------------------------------- scenarios ---

void OneBuild(const Layout& layout) {
    const GameBuild* const build = BuildOf(layout.build);
    REQUIRE(build != nullptr);
    TheBoxesAreTheDatas(layout, *build);
    Game game(layout);
    if (!game.found()) {
        const char* const named = std::getenv("TSR_TEST_IMAGES");
        CHECK(!named || !*named);
        return Skip(std::string("no boot image of ") + layout.build + " (cache\\test-images or TSR_TEST_IMAGES)");
    }
    TheCodeIsThere(layout, game.image());
    REQUIRE(game.Prepare());
    REQUIRE(Corpus().errors.empty());
    const std::vector<uint32_t> needed = CodePoints(Corpus().letters).value_or(std::vector<uint32_t>());
    const std::set<uint32_t> portuguese(needed.begin(), needed.end());
    REQUIRE(portuguese.size() > 10);
    std::printf("places: %s %s\n", layout.build, HasColumn(layout) ? "has a column of 610 for its French, German, Italian and Spanish; this translation is held to it" : "applies no column; 610 is a reference of other editions and refuses nothing");
    for (const std::string& language : LanguagesOf(*build)) {
        const About about(language);
        const std::vector<FontPlace> fonts = FontPlacesOf(*build, language);
        REQUIRE(!fonts.empty());
        bool drawn = true;
        for (auto place = fonts.rbegin(); place != fonts.rend(); ++place) { // the first one last: it is the one measured with
            drawn = UseFont(*build, language, *place, game.image(), portuguese);
        }
        if (!drawn) continue;
        unknown_letters = 0;
        const int skipped = fixture::skips;
        TheRoutineBreaksAsItDoes(layout, game);
        PlacesAreHeldAsTheEditionDoes(layout, game);
        ShortenedTextsAreNarrower(layout, game);
        TheTablesHold(layout, game, *build, language);
        CHECK(unknown_letters == 0);
        if (fixture::skips == skipped) std::printf("coverage: Portuguese (Brazil) in place of %s: lines and widths by the game's own code | %s\n", language.c_str(), layout.build);
    }
}
template <size_t which> void Build() { OneBuild(kLayouts[which]); }

// The European builds run the American code: the same bytes wherever this test looks.
void EuropeRunsAmericasCode() {
    for (const auto& [america, europe] : {std::pair(0, 3), std::pair(1, 4)}) {
        const Layout& a = kLayouts[america];
        const Game one(a), other(kLayouts[europe]);
        if (!one.found() || !other.found()) {
            Skip(std::string("no boot images to compare ") + a.build + " with " + kLayouts[europe].build);
            continue;
        }
        const About about(kLayouts[europe].build);
        const uint32_t measure = a.routine - 0x1b0; // the measure lies right before the routine that breaks
        for (const auto& [from, size] : {std::pair(measure, 0x560u), std::pair(a.cloud - 0x40, 0x80u), std::pair(a.place - 0x20, 0x50u), std::pair(a.shrink, 0x50u)}) {
            CHECK(from + size <= one.image().size() && from + size <= other.image().size() &&
                  std::memcmp(one.image().data() + from, other.image().data() + from, size) == 0);
        }
    }
}

// Every regional text the translation keeps of its own is decided, and belongs to a record some build has.
void RegionalEntriesReachABuild() {
    REQUIRE(Corpus().errors.empty());
    for (const auto& [language, tables] : Corpus().own) {
        const About about(language);
        std::map<std::string, std::set<std::string>> missing;
        for (const auto& [table, entries] : tables) {
            for (const auto& [id, entry] : entries) {
                Check(IsKeptState(entry.state) || (IsShownState(entry.state) && !entry.text.empty()), __LINE__, id + " is not decided");
                CHECK(entry.batch >= 1 && entry.batch <= 5);
                missing[table].insert(id);
            }
        }
        std::set<std::string> unread;
        for (const GameBuild& build : SupportedBuilds()) {
            if (!std::ranges::count(LanguagesOf(build), language)) continue;
            for (auto& [table, ids] : missing) {
                if (ids.empty()) continue;
                const official::Found found = official::Find(build, table, {language});
                if (const std::optional<std::vector<std::string>> records = mods::ParseTextTable(found.bytes)) {
                    for (const std::string& id : RecordIds(table, *records)) ids.erase(id);
                } else {
                    unread.insert(BuildKey(build) + " " + table + ": " + found.why);
                }
            }
        }
        for (const auto& [table, ids] : missing) {
            if (ids.empty()) continue;
            if (!unread.empty()) Skip(language + " " + table + ": " + *unread.begin());
            else Check(false, __LINE__, table + " of no build has " + *ids.begin() + " and " + std::to_string(ids.size() - 1) + " more");
        }
    }
    const auto japanese = Corpus().own.find("japanese");
    REQUIRE(japanese != Corpus().own.end() && japanese->second.contains("roundscript/miura00_15.fms"));
    const CorpusTable& radio = japanese->second.at("roundscript/miura00_15.fms");
    CHECK(radio.contains("miura00_15-e07f78683a-0") && radio.at("miura00_15-e07f78683a-0").text == "...Krr... kr...");
}

constexpr Scenario kScenarios[] = {
    {1, "USA 1.00: its code, boxes, letters and tables", Build<0>},
    {2, "USA 1.01: its code, boxes, letters and tables", Build<1>},
    {3, "USA 1.02: its code, boxes, letters and tables", Build<2>},
    {4, "Europe 1.00: its code, boxes, letters and tables", Build<3>},
    {5, "Europe 1.01: its code, boxes, letters and tables", Build<4>},
    {6, "Japan 1.00: its code, boxes, letters and tables", Build<5>},
    {7, "Japan 1.03: its code, boxes, letters and tables", Build<6>},
    {8, "Japan 1.04: its code, boxes, letters and tables", Build<7>},
    {9, "Asia 1.00: its code, boxes, letters and tables", Build<8>},
    {10, "Europe runs America's code", EuropeRunsAmericasCode},
    {11, "the regional texts are decided and reach a build", RegionalEntriesReachABuild},
};

} // namespace

int main(int argc, char** argv) {
    return RunAnnounced<kScenarios>("text layout", argc, argv);
}
