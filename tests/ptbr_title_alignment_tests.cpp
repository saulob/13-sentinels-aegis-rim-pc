// The three rows of the title menu in Brazilian Portuguese as each of the nine builds draws them: their letters measured on the
// real title files with the port's own picture and layout edits in place, in every state and frame, and what has to be noticed
// when it is damaged. TSR_PTBR_TITLE_PROOF or --proof <folder> says where the frames go that tests/ptbr_title_alignment_proof.py
// makes pictures of.
#include "announced.h"
#include "bc7_alpha.h"
#include "title_frames.h"

#include <iterator>
#include <optional>

#include "localization/picture_pack.h"
#include "localization/text_corpus.h"

using namespace title;

namespace menu {

using fixture::Skip;

constexpr int kAtlasTexture = 4, kTile = 4;
constexpr double kUnitsPerTexel = 0.4, kRowHeight = 64;
constexpr double kMostOff = 1; // canvas units, which are pixels of 1920x1080
constexpr uint32_t kOfficialSize = 621336, kOfficialCrc = 0xdf1bd416; // the entries of the game's own languages

struct Phrase {
    std::string_view letters;
    std::vector<size_t> words; // where each word after the first starts
};
const std::array<Phrase, 3> kPhrases{{{"NOVOJOGO", {4}}, {"CARREGARJOGO", {8}}, {"SAIRDOJOGO", {4, 6}}}};

struct State {
    const char* part;
    int selected, rows;
    bool confirmed;
};
constexpr State kStates[] = {{"NEW_GAME_00", 0, 2, false},  {"NEW_GAME_01", 0, 2, true},   {"LOAD_GAME_00", 1, 2, false},  {"LOAD_GAME_01", 1, 2, true},
                             {"NEW_GAME_P00", 0, 3, false}, {"LOAD_GAME_P00", 1, 3, false}, {"EXTRA_GAME_P00", 2, 3, false}, {"NEW_GAME_P01", 0, 3, true},
                             {"LOAD_GAME_P01", 1, 3, true}, {"EXTRA_GAME_P01", 2, 3, true}};

struct Area {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    double Across() const { return (x0 + x1) / 2; }
    double Down() const { return (y0 + y1) / 2; }
    double Width() const { return x1 - x0; }
    double Height() const { return y1 - y0; }
    bool Holds(const Area& other, double slack) const {
        return x0 - slack <= other.x0 && y0 - slack <= other.y0 && other.x1 <= x1 + slack && other.y1 <= y1 + slack;
    }
};
Area Around(const std::vector<Area>& areas) {
    Area all = areas.front();
    for (const Area& each : areas) all = {std::min(all.x0, each.x0), std::min(all.y0, each.y0), std::max(all.x1, each.x1), std::max(all.y1, each.y1)};
    return all;
}

// ------------------------------------------------------------------------------ the letters of the atlas ---

struct Letters {
    std::vector<Area> boxes; // texels of the sprite, left to right
    bool cut = false;        // one reaches the sprite's edge
    bool crowded = false;    // another picture touches it, which filtering would show
};
class Words {
public:
    Words(std::vector<uint8_t> pixels, int width, int height, uint32_t pitch)
        : pixels_(std::move(pixels)), width_(width), height_(height), pitch_(pitch), alpha_(size_t(width) * size_t(height)), known_(alpha_.size() / 16) {}
    int width() const { return width_; }
    int height() const { return height_; }
    uint8_t& Alpha(int x, int y) {
        measured_.clear();
        return Texel(x, y);
    }
    // The letters of a sprite: strokes, or on a plate the holes its edge does not reach.
    const Letters& Of(const std::array<int, 4>& rect, bool plate) {
        const auto [entry, fresh] = measured_.try_emplace({rect, plate});
        if (fresh) entry->second = Measure(rect, plate);
        return entry->second;
    }

private:
    uint8_t& Texel(int x, int y) {
        const size_t block = size_t(y / kTile) * size_t(width_ / kTile) + size_t(x / kTile);
        if (!known_[block]) {
            const std::array<uint8_t, 16> alpha = lab::BlockAlpha(&pixels_.at(exit_game_tiled_offset(uint32_t(x / kTile), uint32_t(y / kTile), pitch_)));
            for (int i = 0; i < 16; ++i) alpha_[size_t(y / kTile * kTile + i / 4) * size_t(width_) + size_t(x / kTile * kTile + i % 4)] = alpha[size_t(i)];
            known_[block] = true;
        }
        return alpha_[size_t(y) * size_t(width_) + size_t(x)];
    }
    Letters Measure(const std::array<int, 4>& rect, bool plate) {
        const auto [left, top, right, bottom] = rect;
        REQUIRE(left >= 0 && top >= 0 && left < right && top < bottom && right <= width_ && bottom <= height_);
        const int width = right - left, height = bottom - top;
        std::vector<bool> ink(size_t(width) * size_t(height));
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const uint8_t alpha = Texel(left + x, top + y);
                ink[size_t(y * width + x)] = plate ? alpha < 191 : alpha > 64;
            }
        }
        Letters found;
        std::vector<int> open;
        for (int start = 0; start < width * height; ++start) {
            if (!ink[size_t(start)]) continue;
            int x0 = width, y0 = height, x1 = 0, y1 = 0;
            open.assign(1, start);
            ink[size_t(start)] = false;
            while (!open.empty()) {
                const int x = open.back() % width, y = open.back() / width;
                open.pop_back();
                x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x + 1), y1 = std::max(y1, y + 1);
                for (const auto& [nx, ny] : {std::pair{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}}) {
                    if (nx < 0 || ny < 0 || nx >= width || ny >= height || !ink[size_t(ny * width + nx)]) continue;
                    ink[size_t(ny * width + nx)] = false;
                    open.push_back(ny * width + nx);
                }
            }
            const bool edge = !x0 || !y0 || x1 == width || y1 == height;
            if (plate && edge) continue;
            found.cut = found.cut || edge;
            if (y1 - y0 > height * 0.4) found.boxes.push_back({double(x0), double(y0), double(x1), double(y1)});
        }
        std::ranges::sort(found.boxes, {}, &Area::x0);
        const auto beside = [&](int x, int y) { return x >= 0 && y >= 0 && x < width_ && y < height_ && Texel(x, y) > 64; };
        for (int x = left - 1; x <= right; ++x) found.crowded = found.crowded || beside(x, top - 1) || beside(x, bottom);
        for (int y = top; y < bottom; ++y) found.crowded = found.crowded || beside(left - 1, y) || beside(right, y);
        return found;
    }

    std::vector<uint8_t> pixels_;
    int width_, height_;
    uint32_t pitch_;
    std::vector<uint8_t> alpha_;
    std::vector<bool> known_;
    std::map<std::pair<std::array<int, 4>, bool>, Letters> measured_;
};

// ------------------------------------------------------------------------------ a frame of the menu ---

struct Row {
    std::vector<Area> text, shadow, plate; // letters, canvas units, left to right
    bool cut = false, crowded = false, stretched = false;
};
struct Look {
    std::vector<double> bands; // the middles of the bands, from the top
    std::map<int, Row> rows;
    std::vector<Area> lights, darks; // the strokes, white and black
    bool astray = false;
};
Area AreaOf(const FrameQuad& quad) {
    const auto [x0, x1] = std::minmax({quad.at[0], quad.at[2], quad.at[4], quad.at[6]});
    const auto [y0, y1] = std::minmax({quad.at[1], quad.at[3], quad.at[5], quad.at[7]});
    return {x0, y0, x1, y1};
}
std::array<int, 4> Texels(const FrameQuad& quad, const Words& words) {
    const auto across = [&](float u) { return int(std::lround(u * float(words.width()))); };
    const auto down = [&](float v) { return int(std::lround(v * float(words.height()))); };
    return {across(quad.uv[0]), down(quad.uv[1]), across(quad.uv[4]), down(quad.uv[5])};
}
Look LookAt(const std::vector<FrameQuad>& quads, Words& words) {
    Look look;
    for (const FrameQuad& quad : quads) {
        const Area area = AreaOf(quad);
        if (quad.textured || area.Width() <= 0) continue;
        if (quad.layer) {
            if (area.Height() > 0) (quad.colour[0] > 0 ? look.lights : look.darks).push_back(area);
        } else if (area.x0 < 0 && area.x1 > 0 && std::abs(area.Height() - kRowHeight) < 1 &&
                   std::ranges::none_of(look.bands, [&](double band) { return std::abs(band - area.Down()) < 1; })) {
            look.bands.push_back(area.Down());
        }
    }
    std::ranges::sort(look.bands);
    for (const FrameQuad& quad : quads) {
        const Area area = AreaOf(quad);
        if (!quad.textured || quad.texture != kAtlasTexture || area.Width() <= 0) continue;
        const std::array<int, 4> rect = Texels(quad, words);
        const Letters& letters = words.Of(rect, quad.layer != 0);
        const double sx = area.Width() / (rect[2] - rect[0]), sy = area.Height() / (rect[3] - rect[1]);
        const auto band = std::ranges::find_if(look.bands, [&](double middle) { return std::abs(middle - area.Down()) < kRowHeight / 2; });
        if (band == look.bands.end()) {
            look.astray = true;
            continue;
        }
        Row& row = look.rows[int(band - look.bands.begin())];
        row.cut = row.cut || letters.cut;
        row.crowded = row.crowded || letters.crowded;
        row.stretched = row.stretched || std::abs(sx - kUnitsPerTexel) > 0.004 || std::abs(sy - kUnitsPerTexel) > 0.004;
        std::vector<Area>& own = quad.layer ? row.plate : quad.colour[0] > 0 ? row.text : row.shadow;
        for (const Area& box : letters.boxes) own.push_back({area.x0 + box.x0 * sx, area.y0 + box.y0 * sy, area.x0 + box.x1 * sx, area.y0 + box.y1 * sy});
    }
    for (auto& [number, row] : look.rows) {
        for (std::vector<Area>* const letters : {&row.text, &row.shadow, &row.plate}) std::ranges::sort(*letters, {}, &Area::x0);
    }
    return look;
}

// ------------------------------------------------------------------------------ the light of a row ---

// Letters whose columns meet are lit as one.
std::vector<Area> Runs(const std::vector<Area>& letters) {
    std::vector<Area> runs;
    for (const Area& letter : letters) {
        if (runs.empty() || letter.x0 > runs.back().x1 + 0.6) runs.push_back(letter);
        else runs.back() = Around({runs.back(), letter});
    }
    return runs;
}
struct Stroke {
    bool textured, white;
    Area area;
};
struct Key {
    int group;
    uint32_t start;
    std::vector<Stroke> strokes;
};
struct LightLayer {
    std::vector<Key> keys;
    uint32_t length = 0, loop = 0;
};
LightLayer LightOf(RealLayout& title, std::string_view name) {
    LightLayer light;
    for (const uint8_t* at = title.Table(9); at + 48 <= title.Table(10); at += 48) {
        const char* const part = reinterpret_cast<const char*>(at + 16);
        if (std::string_view(part, strnlen(part, 24)) != name) continue;
        const uint8_t* const layer = title.Table(10) + kLayerBytes * size_t(Layout::Read<uint16_t>(at + 40) + 1);
        light.length = Layout::Read<uint32_t>(layer + 4), light.loop = Layout::Read<uint32_t>(layer + 8);
        uint32_t start = 0;
        for (uint32_t k = Layout::Read<uint16_t>(layer); k < uint32_t(Layout::Read<uint16_t>(layer) + Layout::Read<uint16_t>(layer + 2)); ++k) {
            const uint8_t* const key = title.Table(8) + kKeyBytes * size_t(k);
            const uint8_t* const element = title.Table(6) + kElementBytes * size_t(Layout::Read<uint32_t>(key));
            Key& own = light.keys.emplace_back(Key{key[0x12], start, {}});
            start += std::max<uint32_t>(Layout::Read<uint16_t>(key + 6), 1);
            const uint32_t first = Layout::Read<uint32_t>(element + 16);
            for (uint32_t i = first; i < first + Layout::Read<uint16_t>(element + 22); ++i) {
                const uint8_t* const sprite = title.Table(4) + kSpriteBytes * size_t(i);
                const Vertices given = ByAddress(title.file(), sprite);
                const auto& at4 = given.points;
                own.strokes.push_back({sprite[5] == kTextured, given.colours[4] > 0, {at4[2], at4[3], at4[6], at4[7]}});
            }
        }
    }
    return light;
}
// What is lit along the row: at each place the last stroke over it.
std::vector<bool> LitAlong(const Key& key) {
    std::vector<bool> lit;
    for (double x = -160; x < 160; x += 0.5) {
        bool now = false;
        for (const Stroke& stroke : key.strokes) {
            if (!stroke.textured && stroke.area.x0 <= x && x < stroke.area.x1) now = stroke.white;
        }
        lit.push_back(now);
    }
    return lit;
}
// Each sprite turns into the one with its number in the next keyframe, so every keyframe has to list the same ones; and they
// are drawn on black, which only adding them to the picture hides. `swept`: every stroke grows from its letter's left side.
void CheckKeys(RealLayout& title, const State& state, bool swept, Problems& problems) {
    const LightLayer light = LightOf(title, state.part);
    const std::string where = std::string(state.part) + ": ";
    if (light.keys.empty()) {
        problems.insert(where + "no light");
        return;
    }
    const Key* before = nullptr;
    for (const Key& key : light.keys) {
        if (key.group != 1) problems.insert(where + "its plates' black is laid on the picture");
        if (before) {
            const auto same = [&](const Stroke& a, const Stroke& b) {
                if (a.textured != b.textured || a.white != b.white) return false;
                if (!swept && !a.textured) return true;
                const bool stays = std::abs(a.area.x0 - b.area.x0) < 0.01 && std::abs(a.area.y0 - b.area.y0) < 0.01 && std::abs(a.area.y1 - b.area.y1) < 0.01;
                return stays && (!a.textured || std::abs(a.area.x1 - b.area.x1) < 0.01);
            };
            if (!std::ranges::equal(before->strokes, key.strokes, same)) problems.insert(where + "a moment lists other strokes");
            for (size_t i = 0; swept && i < std::min(before->strokes.size(), key.strokes.size()); ++i) {
                const double grown = key.strokes[i].area.x1 - before->strokes[i].area.x1;
                if (state.confirmed ? grown > 0.01 : grown < -0.01) problems.insert(where + "a stroke goes back");
            }
        }
        before = &key;
    }
    if (state.confirmed || !swept) return;
    const auto starting = [&](uint32_t frame) { return std::ranges::find(light.keys, frame, &Key::start); };
    const auto end = starting(light.length), again = starting(light.loop);
    if (end == light.keys.end() || again == light.keys.end() || LitAlong(*end) != LitAlong(*again)) problems.insert(where + "the light jumps when it starts again");
}

// ------------------------------------------------------------------------------ what a menu has to be ---

// What the states of a menu have in common, taken from the first that shows it.
struct Common {
    std::map<std::pair<bool, char>, double> widths;
    std::map<std::pair<bool, int>, std::vector<Area>> places; // from the band's middle
    double height[2] = {}, space = 0;
    double off[3] = {}; // the thin rows' middles, for the report
    double width[3] = {};
};
void CheckLetters(const std::vector<Area>& letters, bool plate, int number, double band, const std::string& where, Common& common, Problems& problems) {
    const Phrase& phrase = kPhrases[size_t(number)];
    const std::string row = where + ", row " + std::to_string(number + 1) + ": ";
    if (letters.size() != phrase.letters.size()) {
        problems.insert(row + "not all its letters");
        return;
    }
    const Area ink = Around(letters);
    if (!plate) common.off[number] = ink.Across(), common.width[number] = ink.Width();
    if (std::abs(ink.Across()) > kMostOff) problems.insert(row + "off the middle of the screen");
    if (std::abs(ink.Down() - band) > kMostOff) problems.insert(row + "off the middle of its band");
    if (ink.Height() > kRowHeight || ink.x0 < -960 || ink.x1 > 960) problems.insert(row + "past its band");
    for (size_t i = 0; i < letters.size(); ++i) {
        double& height = common.height[plate];
        if (!height) height = letters[i].Height();
        if (std::abs(letters[i].Height() - height) > 0.9) problems.insert(row + "letters of another height");
        double& width = common.widths.try_emplace({plate, phrase.letters[i]}, letters[i].Width()).first->second;
        if (std::abs(letters[i].Width() - width) > 0.9) problems.insert(row + "letters of another width");
        if (!i) continue;
        const double gap = letters[i].x0 - letters[i - 1].x1;
        if (std::ranges::find(phrase.words, i) == phrase.words.end()) {
            if (gap < -6) problems.insert(row + "letters over each other");
            if (gap > 20) problems.insert(row + "letters apart");
            continue;
        }
        if (!common.space) common.space = gap;
        if (std::abs(gap - common.space) > 6) problems.insert(row + "words at another distance");
    }
    std::vector<Area> place = letters;
    for (Area& each : place) each.y0 -= band, each.y1 -= band;
    const std::vector<Area>& first = common.places.try_emplace({plate, number}, place).first->second;
    for (size_t i = 0; i < place.size(); ++i) {
        if (std::abs(place[i].x0 - first[i].x0) > 0.25 || std::abs(place[i].x1 - first[i].x1) > 0.25 || std::abs(place[i].y0 - first[i].y0) > 0.25)
            problems.insert(row + "in another place than in the other states");
    }
}
void CheckRow(const Look& look, const Row& row, int number, const State& state, Common& common, Problems& problems) {
    const std::string where = state.part, own = where + ", row " + std::to_string(number + 1) + ": ";
    const double band = look.bands[size_t(number)];
    const bool selected = number == state.selected;
    if (row.cut) problems.insert(own + "cut");
    if (row.crowded) problems.insert(own + "another picture at its edge");
    if (row.stretched) problems.insert(own + "stretched");
    if (!(selected && state.confirmed) || !row.text.empty()) CheckLetters(row.text, false, number, band, where, common, problems);
    if (!selected) {
        if (!row.plate.empty() || !row.shadow.empty()) problems.insert(own + "marked without being selected");
        return;
    }
    CheckLetters(row.plate, true, number, band, where, common, problems);
    if (!state.confirmed) {
        bool shadowed = row.shadow.size() == row.text.size();
        for (size_t i = 0; shadowed && i < row.text.size(); ++i)
            shadowed = std::abs(row.shadow[i].x0 - row.text[i].x0 - 2) < 0.1 && std::abs(row.shadow[i].y0 - row.text[i].y0 - 2) < 0.1;
        if (!shadowed) problems.insert(own + "a shadow of its own");
        for (size_t i = 0; i < row.text.size() && row.text.size() == row.plate.size(); ++i) {
            if (std::abs(row.text[i].Across() - row.plate[i].Across()) > 2.5) problems.insert(own + "the plate's letters are not over the thin ones");
        }
    }
    const std::vector<Area> runs = Runs(row.plate);
    for (const std::vector<Area>* const strokes : {&look.lights, &look.darks}) {
        for (const Area& stroke : *strokes) {
            if (std::ranges::none_of(runs, [&](const Area& run) { return run.Holds(stroke, 0.9) && std::abs(stroke.x0 - run.x0) <= 0.9; })) problems.insert(own + "light beside its letters");
        }
    }
}
uint32_t LengthOf(RealLayout& title, std::string_view name) {
    uint32_t length = 0;
    for (const uint8_t* at = title.Table(9); at + 48 <= title.Table(10); at += 48) {
        const char* const part = reinterpret_cast<const char*>(at + 16);
        if (std::string_view(part, strnlen(part, 24)) != name) continue;
        const uint32_t first = Layout::Read<uint16_t>(at + 40);
        for (uint32_t layer = first; layer < first + 2; ++layer) length = std::max(length, Layout::Read<uint32_t>(title.Table(10) + kLayerBytes * size_t(layer) + 4));
    }
    return length;
}
Problems MenuProblems(RealLayout& title, Words& words, Common& common) {
    Problems problems;
    for (const State& state : kStates) {
        const std::string where = state.part;
        const uint32_t length = LengthOf(title, state.part);
        if (!length) problems.insert(where + ": no frames");
        CheckKeys(title, state, true, problems);
        std::vector<bool> lit(kPhrases[size_t(state.selected)].letters.size());
        for (uint32_t frame = 0; frame < length; ++frame) {
            const Look look = LookAt(QuadsOf(title, state.part, frame, true), words);
            if (look.rows.empty() && look.bands.empty() && state.confirmed) continue; // it is over
            if (look.astray || look.bands.size() != size_t(state.rows)) {
                problems.insert(where + ": text without a band");
                continue;
            }
            for (int number = 0; number < state.rows; ++number) {
                const auto row = look.rows.find(number);
                if (row == look.rows.end()) problems.insert(where + ", row " + std::to_string(number + 1) + ": gone");
                else CheckRow(look, row->second, number, state, common, problems);
            }
            const auto marked = look.rows.find(state.selected);
            if (marked == look.rows.end() || marked->second.plate.size() != lit.size()) continue;
            for (size_t i = 0; i < lit.size(); ++i) {
                const bool whole = std::ranges::any_of(look.lights, [&](const Area& light) { return light.Holds(marked->second.plate[i], 0.9); });
                lit[i] = lit[i] || whole;
                if (state.confirmed && !frame && state.selected < 2 && !whole) problems.insert(where + ": chosen without all its light");
            }
        }
        if (!state.confirmed && std::ranges::count(lit, true) != std::ssize(lit)) problems.insert(where + ": a letter never lights up");
    }
    return problems;
}
bool Tells(const Problems& problems, std::string_view what, std::string_view where = {}) {
    return std::ranges::any_of(problems, [&](const std::string& problem) { return problem.find(what) != std::string::npos && problem.find(where) != std::string::npos; });
}

// ------------------------------------------------------------------------------ the nine builds ---

constexpr std::pair<std::string_view, const char*> kPortuguese[] = {{"english", "ptbr-us"}, {"japanese", "ptbr-jp"}, {"schinese", "ptbr-cn"}, {"tchinese", "ptbr-tw"}};

const localization::PicturePack& Pack() {
    static const std::optional<localization::PicturePack> pack = [] {
        std::optional<localization::PicturePack> found;
        for (const auto& file : localization::ActiveVisualFiles()) {
            if (std::string_view(file.name) == "gui-title.pic") found = localization::ParsePicturePack({file.data, file.size});
        }
        return found;
    }();
    REQUIRE(pack.has_value());
    return *pack;
}
struct Menu {
    std::string build, language, entry;
    FileBytes layout, textures; // the game's layout, and of the first one the redrawn textures with the label
    std::shared_ptr<Words> words;
    std::string why;
};
std::vector<uint8_t> PixelsOf(const FileBytes& textures, const lab::Texture& atlas) {
    return {textures.begin() + std::ptrdiff_t(atlas.data), textures.begin() + std::ptrdiff_t(atlas.data + atlas.size)};
}
std::shared_ptr<Words> WordsOf(const FileBytes& textures) {
    const lab::Texture atlas = lab::Atlas(lab::TexturesOf(textures));
    return std::make_shared<Words>(PixelsOf(textures, atlas), int(atlas.width), int(atlas.height), atlas.pitch);
}
FileBytes Labelled(FileBytes textures, const ExitGameLabels& labels) {
    const lab::Texture atlas = lab::Atlas(lab::TexturesOf(textures));
    std::vector<uint8_t> pixels = PixelsOf(textures, atlas);
    REQUIRE(lab::PatchAtlas(labels, atlas, pixels) == EXIT_GAME_PATCHED);
    std::ranges::copy(pixels, textures.begin() + std::ptrdiff_t(atlas.data));
    return textures;
}
const std::vector<Menu>& Menus() {
    static const std::vector<Menu> menus = [] {
        std::vector<Menu> all;
        for (const char* const key : kBuilds) {
            const GameBuild& build = BuildOf(key);
            for (const std::string& language : Languages(build)) {
                const auto entry = std::ranges::find(kPortuguese, std::string_view(language), &std::pair<std::string_view, const char*>::first);
                if (entry == std::end(kPortuguese)) continue;
                Menu& menu = all.emplace_back(Menu{key, language, entry->second, {}, {}, {}, {}});
                official::Found layout = official::Find(build, "GUI/title.mbs", {language}), textures = official::Find(build, "GUI/title.ftx", {language});
                if (layout.bytes.empty() || textures.bytes.empty()) {
                    menu.why = layout.bytes.empty() ? layout.why : textures.why;
                    continue;
                }
                REQUIRE(localization::RedrawPicture(Pack(), localization::PictureIcons::kOwn, textures.bytes));
                menu.layout = std::move(layout.bytes);
                FileBytes labelled = Labelled(std::move(textures.bytes), lab::LabelsOf(menu.entry));
                menu.words = WordsOf(labelled);
                if (std::ranges::all_of(all, [](const Menu& each) { return each.textures.empty(); })) menu.textures = std::move(labelled);
            }
        }
        return all;
    }();
    return menus;
}
// The menus whose files are here; the others are told as skipped.
void EveryMenu(const std::function<void(const Menu&)>& check) {
    std::string missing;
    for (const Menu& menu : Menus()) {
        const About about(menu.build + ", " + menu.entry);
        if (menu.layout.empty()) missing += menu.build + " " + menu.language + ": " + menu.why + "; ";
        else check(menu);
    }
    if (!missing.empty()) Skip("no official title files for " + missing);
}
const Menu* AnyMenu() {
    for (const Menu& menu : Menus()) {
        if (!menu.layout.empty()) return &menu;
    }
    Skip("no build's official title files are here");
    return nullptr;
}
std::unique_ptr<RealLayout> Loaded(const Menu& menu) {
    auto title = std::make_unique<RealLayout>(menu.layout);
    REQUIRE(PatchLoaded(*title, menu.entry) == EXIT_GAME_PATCHED);
    return title;
}

void NineBuilds() {
    std::set<std::string> builds;
    EveryMenu([&](const Menu& menu) {
        const Fresh fresh;
        const auto title = Loaded(menu);
        Common common;
        Clean(MenuProblems(*title, *menu.words, common));
        CHECK(common.width[1] > common.width[2] && common.width[2] > common.width[0]);
        CHECK(common.widths.at({false, 'O'}) > common.widths.at({false, 'E'}));
        std::printf("note: %s %s: middles %+.2f %+.2f %+.2f, widths %.1f %.1f %.1f\n", menu.build.c_str(), menu.entry.c_str(), common.off[0], common.off[1], common.off[2],
                    common.width[0], common.width[1], common.width[2]);
        std::printf("coverage: Portuguese (Brazil) in place of %s: title menu | %s\n", menu.language.c_str(), menu.build.c_str());
        builds.insert(menu.build);
    });
    std::printf("note: menus measured in %zu/%zu builds\n", builds.size(), std::size(kBuilds));
}

std::vector<FrameQuad> TextOf(RealLayout& title) {
    std::vector<FrameQuad> all;
    for (const State& state : kStates) {
        for (const uint32_t frame : {0u, 30u, 119u}) {
            for (const FrameQuad& quad : QuadsOf(title, state.part, frame, true)) all.push_back(quad);
        }
    }
    return all;
}
bool SamePlace(const FrameQuad& a, const FrameQuad& b) {
    return a.textured == b.textured && a.texture == b.texture && a.blend == b.blend && a.layer == b.layer && a.group == b.group && a.at == b.at && a.uv == b.uv;
}
bool SameQuad(const FrameQuad& a, const FrameQuad& b) { return SamePlace(a, b) && a.colour == b.colour; }
bool SameQuads(const std::vector<FrameQuad>& one, const std::vector<FrameQuad>& other) { return std::ranges::equal(one, other, SameQuad); }
// A petal that crosses the title when a row is chosen, where 16:9 does not show it.
bool PetalOutside(const FrameQuad& quad) {
    const Area area = AreaOf(quad);
    return quad.textured && quad.texture != kAtlasTexture && quad.layer > 1 && area.Width() < 160 && (area.x0 >= 960 || area.x1 <= -960);
}
// The first quad of the menu that True Ultrawide's sides changed, empty when none: they only fade the petals outside 16:9.
std::string ChangedBySides(const std::vector<FrameQuad>& before, const std::vector<FrameQuad>& after, size_t* faded = nullptr) {
    size_t next = 0;
    for (size_t i = 0; i < before.size(); ++i) {
        const FrameQuad& quad = before[i];
        if (next < after.size() && SameQuad(quad, after[next])) {
            ++next;
            continue;
        }
        const Area area = AreaOf(quad);
        if (!PetalOutside(quad)) return "quad " + std::to_string(i) + " of layer " + std::to_string(quad.layer) + " at " + std::to_string(area.x0) + ", " + std::to_string(area.y0);
        if (faded) ++*faded;
        if (next >= after.size() || !SamePlace(quad, after[next])) continue; // faded away
        for (size_t c = 0; c < quad.colour.size(); ++c) {
            const long was = quad.colour[c], is = after[next].colour[c];
            if (c % 4 == 3 ? is > was : is != was) return "petal " + std::to_string(i) + " has another colour";
        }
        ++next;
    }
    return next == after.size() ? std::string() : "a quad more";
}
constexpr TsrSize kSizes[] = {{1280, 720},  {1280, 800},  {1920, 1080}, {2560, 1440}, {2560, 1080},
                              {3414, 1440}, {3440, 1440}, {3840, 1600}, {3840, 2160}, {5120, 1440}};

// True Ultrawide adds to the sides of the title before or after Exit Game's edits; the menu's quads stay in the middle.
void EverySize() {
    size_t faded = 0;
    EveryMenu([&](const Menu& menu) {
        for (const TsrSize& size : kSizes) {
            const About about(Named(size));
            const int canvas = CanvasWidth(size);
            const double scale = double(size.width) / canvas;
            for (const bool wide_first : {false, true}) {
                const Fresh fresh;
                RealLayout title(menu.layout);
                if (wide_first) CHECK((title.Show(canvas) == TITLE_ART_SHOWN) == (canvas > 1920));
                REQUIRE(PatchLoaded(title, menu.entry) == EXIT_GAME_PATCHED);
                const std::vector<FrameQuad> before = TextOf(title);
                if (!wide_first) CHECK((title.Show(canvas) == TITLE_ART_SHOWN) == (canvas > 1920));
                size_t petals = 0;
                const std::string changed = ChangedBySides(before, TextOf(title), &petals);
                const About first("changed by the sides: " + changed);
                CHECK(!before.empty() && changed.empty());
                CHECK((petals > 0) == (!wide_first && canvas > 1920));
                faded += petals;
                for (const char* const part : {"NEW_GAME_P00", "LOAD_GAME_P00", "EXTRA_GAME_P00"}) {
                    for (const auto& [number, row] : LookAt(QuadsOf(title, part, 0), *menu.words).rows) {
                        const double pixel = size.width / 2.0 + Around(row.text).Across() * scale;
                        CHECK(std::abs(pixel - size.width / 2.0) <= 1);
                    }
                }
            }
        }
    });
    std::printf("note: outside 16:9 %zu petals of the chosen rows fade, every other quad stays\n", faded);
}

// The game's own rows keep the rules that the Portuguese light is checked with.
void OriginalLight() {
    EveryMenu([&](const Menu& menu) {
        const Fresh fresh;
        RealLayout game(menu.layout);
        Problems problems;
        for (const State& state : kStates) {
            if (state.selected < 2) CheckKeys(game, state, false, problems);
        }
        Clean(problems);
    });
}

// With and without Exit Game, and with Load Game out of reach, the menu draws the same rows: from the two-row parts or the three.
void SameInBothMenus() {
    EveryMenu([&](const Menu& menu) {
        const Fresh fresh;
        const auto title = Loaded(menu);
        for (const auto& [two, three] : {std::pair{"NEW_GAME_00", "NEW_GAME_P00"}, {"LOAD_GAME_00", "LOAD_GAME_P00"}}) {
            const Look own = LookAt(QuadsOf(*title, two, 30), *menu.words), other = LookAt(QuadsOf(*title, three, 30), *menu.words);
            for (int number = 0; number < 2; ++number) {
                const std::vector<Area>&a = own.rows.at(number).text, &b = other.rows.at(number).text;
                REQUIRE(a.size() == b.size() && !a.empty());
                for (size_t i = 0; i < a.size(); ++i) CHECK(std::abs(a[i].x0 - b[i].x0) < 0.01 && std::abs(a[i].Width() - b[i].Width()) < 0.01);
            }
        }
    });
}

// Only what the menu draws is another: the painting, the logo, the prompt's place, the times and the bands stay.
void RestStays() {
    EveryMenu([&](const Menu& menu) {
        const Fresh fresh;
        RealLayout before(menu.layout);
        const auto after = Loaded(menu);
        for (const char* const part : {"title_00", "title_01", "title_02"}) {
            const About about(part);
            for (const uint32_t frame : {0u, 120u, 200u, 359u, 480u, 959u}) {
                std::vector<FrameQuad> a = QuadsOf(before, part, frame), b = QuadsOf(*after, part, frame);
                const auto light = [](const FrameQuad& quad) { return !quad.textured; }; // the light behind the prompt's own words
                std::erase_if(a, light), std::erase_if(b, light);
                CHECK(!a.empty() && SameQuads(a, b));
            }
        }
        for (const State& state : kStates) {
            const About about(state.part);
            CHECK(LengthOf(before, state.part) == LengthOf(*after, state.part) || state.selected == 2);
            for (const uint32_t frame : {0u, 30u, 119u}) {
                std::vector<FrameQuad> a = QuadsOf(before, state.part, frame), b = QuadsOf(*after, state.part, frame);
                const auto other = [](const FrameQuad& quad) { return quad.layer == 1 || (quad.textured && quad.texture == kAtlasTexture); };
                std::erase_if(a, other), std::erase_if(b, other);
                CHECK(SameQuads(a, b));
            }
        }
    });
}

// ------------------------------------------------------------------------------ the game's own languages ---

bool OfficialAsBefore(std::span<const uint8_t> asset) {
    constexpr std::string_view kFirst("english\0\0\0\0\0", 12);
    const auto at = std::ranges::search(asset, kFirst, [](uint8_t a, char b) { return a == uint8_t(b); }).begin();
    const size_t size = size_t(asset.end() - at);
    return size == kOfficialSize + 4 && exit_game_crc32(&*at, kOfficialSize) == kOfficialCrc;
}
void OfficialResources() {
    size_t size = 0;
    const uint8_t* const data = exit_game_embedded_asset(&size);
    CHECK(OfficialAsBefore({data, size}));
    CHECK(Asset().count == std::size(kPortuguese) + 8);
    for (uint32_t i = 0; i < Asset().count; ++i) CHECK(std::string_view(Asset().languages[i].key).starts_with("ptbr-") == (i < std::size(kPortuguese)));
}
// No other language's title is redrawn, and the original title does not take the Portuguese label.
void OtherLanguages() {
    std::string missing;
    for (const char* const language : {"english", "french", "german", "italian", "spanish"}) {
        const About about(language);
        official::Found textures = official::Find(BuildOf("CUSA19610-1.00"), "GUI/title.ftx", {language});
        if (textures.bytes.empty()) {
            missing += std::string(language) + ": " + textures.why + "; ";
            continue;
        }
        const lab::Texture atlas = lab::Atlas(lab::TexturesOf(textures.bytes));
        std::vector<uint8_t> pixels = PixelsOf(textures.bytes, atlas);
        const std::vector<uint8_t> own = pixels;
        for (const auto& [native, entry] : kPortuguese) CHECK(lab::PatchAtlas(lab::LabelsOf(entry), atlas, pixels) == EXIT_GAME_OTHER && pixels == own);
        CHECK(lab::PatchAtlas(lab::LabelsOf(language), atlas, pixels) == EXIT_GAME_PATCHED);
        if (std::string_view(language) == "english") continue;
        const uint32_t before = exit_game_crc32(textures.bytes.data(), textures.bytes.size());
        CHECK(!localization::RedrawPicture(Pack(), localization::PictureIcons::kOwn, textures.bytes));
        CHECK(exit_game_crc32(textures.bytes.data(), textures.bytes.size()) == before);
    }
    if (!missing.empty()) Skip("no official title textures for " + missing);
}

// ------------------------------------------------------------------------------ the menu as it was ---

std::string Defect(const char* name) {
    std::ifstream file(PathFromUtf8(TSR_SOURCE_DIR) / "tests" / "ptbr_title_alignment_defects" / name, std::ios::binary);
    std::string bytes(std::istreambuf_iterator<char>(file), {});
    fixture::Require(!bytes.empty(), __LINE__, std::string("tests/ptbr_title_alignment_defects has ") + name);
    return bytes;
}
std::span<const uint8_t> BytesOf(const std::string& text) { return {reinterpret_cast<const uint8_t*>(text.data()), text.size()}; }
const ExitGameLabels& LabelsBefore() {
    static const std::string bytes = Defect("title-labels.bin");
    static const std::unique_ptr<ExitGameAsset> asset = [] {
        auto parsed = std::make_unique<ExitGameAsset>();
        REQUIRE(exit_game_asset_parse(BytesOf(bytes).data(), bytes.size(), parsed.get()) == 1);
        return parsed;
    }();
    return asset->languages[0];
}
struct Before {
    std::unique_ptr<RealLayout> title;
    FileBytes textures;
    std::shared_ptr<Words> words;
};
// With the picture and the label the version before had.
std::optional<Before> MenuBefore() {
    const auto menu = std::ranges::find_if(Menus(), [](const Menu& each) { return each.entry == "ptbr-us" && !each.layout.empty(); });
    if (menu == Menus().end()) {
        Skip("no USA or European title files are here");
        return std::nullopt;
    }
    official::Found textures = official::Find(BuildOf(menu->build), "GUI/title.ftx", {menu->language});
    const std::string picture = Defect("gui-title.pic");
    const std::optional<localization::PicturePack> pack = localization::ParsePicturePack(BytesOf(picture));
    REQUIRE(pack.has_value() && localization::RedrawPicture(*pack, localization::PictureIcons::kOwn, textures.bytes));
    Before before{std::make_unique<RealLayout>(menu->layout), Labelled(std::move(textures.bytes), LabelsBefore()), {}};
    int which = -1;
    REQUIRE(exit_game_layout_patch(&LabelsBefore(), before.title->file(), &which) == EXIT_GAME_PATCHED);
    before.words = WordsOf(before.textures);
    return before;
}
void OriginalDefect() {
    const Fresh fresh;
    const std::optional<Before> before = MenuBefore();
    if (!before) return;
    Common common;
    const Problems problems = MenuProblems(*before->title, *before->words, common);
    const About about(Shown(problems));
    CHECK(Tells(problems, "letters of another width", "row 2"));
    CHECK(Tells(problems, "off the middle of the screen", "row 2") && Tells(problems, "off the middle of the screen", "row 3"));
    CHECK(Tells(problems, "words at another distance", "row 1"));
    CHECK(std::abs(common.off[2]) > 5 && common.width[1] < common.width[2]);
    std::printf("note: before: middles %+.2f %+.2f %+.2f, widths %.1f %.1f %.1f\n", common.off[0], common.off[1], common.off[2], common.width[0], common.width[1], common.width[2]);
}

// ------------------------------------------------------------------------------ counterproofs ---

struct Damaged {
    const Menu& menu;
    Fresh fresh;
    std::unique_ptr<RealLayout> title = Loaded(menu);
    Words words = *menu.words;

    // The quads of a table that a part's text or plate draws in a row, left to right.
    std::vector<uint8_t*> Sprites(std::string_view part, int layer, int row, bool shadow = false, uint32_t frame = 30) {
        const Look look = LookAt(QuadsOf(*title, part, frame), words);
        std::vector<std::pair<double, uint8_t*>> found;
        for (const FrameQuad& quad : QuadsOf(*title, part, frame)) {
            const Area area = AreaOf(quad);
            if (!quad.textured || quad.texture != kAtlasTexture || quad.layer != layer || (quad.colour[0] == 0) != (shadow || layer == 1)) continue;
            if (std::abs(area.Down() - look.bands.at(size_t(row))) < kRowHeight / 2) found.emplace_back(area.x0, title->Table(2) + kQuadBytes * size_t(quad.position));
        }
        std::ranges::sort(found);
        std::vector<uint8_t*> quads;
        for (const auto& [x, quad] : found) quads.push_back(quad);
        REQUIRE(!quads.empty());
        return quads;
    }
    static void Move(uint8_t* quad, const std::function<float(float)>& across) {
        for (int point = 0; point < 6; ++point) {
            const float x = across(Layout::Read<float>(quad + 8 * point));
            std::memcpy(quad + 8 * point, &x, 4);
        }
    }
    void MoveRow(int row, const std::function<float(float)>& across) {
        std::set<uint8_t*> quads;
        for (const auto& [part, plates] : {std::pair{"NEW_GAME_P00", 0}, {"LOAD_GAME_P00", 1}, {"EXTRA_GAME_P00", 2}}) {
            for (uint8_t* const quad : Sprites(part, 0, row)) quads.insert(quad);
            if (plates != row) continue;
            for (uint8_t* const quad : Sprites(part, 0, row, true)) quads.insert(quad);
            for (uint8_t* const quad : Sprites(part, 1, row)) quads.insert(quad);
        }
        for (uint8_t* const quad : quads) Move(quad, across);
    }
    void Seen(std::string_view what, std::string_view where) {
        Common common;
        const Problems problems = MenuProblems(*title, words, common);
        const About about(std::string(what) + " in: " + Shown(problems));
        CHECK(Tells(problems, what, where));
    }
};
template <void (*damage)(Damaged&)> void Counterproof() {
    const Menu* const menu = AnyMenu();
    if (!menu) return;
    Damaged damaged{*menu, {}};
    damage(damaged);
}
// Around the word's own right end, as the version before did it.
void SqueezedWord(Damaged& menu) {
    for (const auto& [part, layer, shadow] : {std::tuple{"LOAD_GAME_P00", 0, false}, {"LOAD_GAME_P00", 0, true}, {"LOAD_GAME_P00", 1, false}}) {
        uint8_t* const word = menu.Sprites(part, layer, 1, shadow).front();
        const float right = Layout::Read<float>(word + 24);
        Damaged::Move(word, [right](float x) { return right + (x - right) * 0.48f; });
    }
    menu.Seen("stretched", "row 2");
    menu.Seen("letters of another width", "row 2");
}
void OtherScale(Damaged& menu) {
    for (const auto& [layer, shadow] : {std::pair{0, false}, {0, true}, {1, false}}) {
        uint8_t* const game = menu.Sprites("NEW_GAME_P00", layer, 0, shadow).back();
        const float left = Layout::Read<float>(game + 8), top = Layout::Read<float>(game + 12);
        for (int point = 0; point < 6; ++point) {
            const float x = left + (Layout::Read<float>(game + 8 * point) - left) * 0.85f, y = top + (Layout::Read<float>(game + 8 * point + 4) - top) * 0.85f;
            std::memcpy(game + 8 * point, &x, 4), std::memcpy(game + 8 * point + 4, &y, 4);
        }
    }
    menu.Seen("letters of another height", "row 1");
    menu.Seen("letters of another width", "row 1");
}
void ExitToTheLeft(Damaged& menu) {
    menu.MoveRow(2, [](float x) { return x - 9; });
    menu.Seen("off the middle of the screen", "row 3");
}
void NewToTheRight(Damaged& menu) {
    menu.MoveRow(0, [](float x) { return x + 1; });
    menu.Seen("off the middle of the screen", "row 1");
}
// The letters moved inside their sprite: its rectangle stays centred.
void EmptyMargin(Damaged& menu) {
    constexpr int kTexels = 5;
    const double band = LookAt(QuadsOf(*menu.title, "NEW_GAME_P00", 30), menu.words).bands.at(2);
    size_t moved = 0;
    for (const FrameQuad& quad : QuadsOf(*menu.title, "NEW_GAME_P00", 30)) {
        if (!quad.textured || quad.texture != kAtlasTexture || std::abs(AreaOf(quad).Down() - band) >= kRowHeight / 2) continue;
        CHECK(std::abs(AreaOf(quad).Across()) < kMostOff);
        const std::array<int, 4> rect = Texels(quad, menu.words);
        for (int y = rect[1]; y < rect[3]; ++y) {
            for (int x = rect[2] - 1; x >= rect[0]; --x) menu.words.Alpha(x, y) = x - kTexels >= rect[0] ? uint8_t(menu.words.Alpha(x - kTexels, y)) : uint8_t(0);
        }
        ++moved;
    }
    CHECK(moved == 1);
    menu.Seen("off the middle of the screen", "row 3");
}
// The selected row's thin text drawn from the shadow's place.
void OnlyWhenSelected(Damaged& menu) {
    const auto text = menu.Sprites("LOAD_GAME_P00", 0, 1), shadow = menu.Sprites("LOAD_GAME_P00", 0, 1, true);
    const auto number = [&](const uint8_t* quad) { return uint32_t(size_t(quad - menu.title->Table(2)) / kQuadBytes); };
    const uint32_t from = number(text.back()), to = number(shadow.back());
    size_t moved = 0;
    for (const uint8_t* at = menu.title->Table(9); at + 48 <= menu.title->Table(10); at += 48) {
        if (std::string_view(reinterpret_cast<const char*>(at + 16), 13) != "LOAD_GAME_P00") continue;
        const uint8_t* const layer = menu.title->Table(10) + kLayerBytes * size_t(Layout::Read<uint16_t>(at + 40));
        for (uint32_t k = Layout::Read<uint16_t>(layer); k < uint32_t(Layout::Read<uint16_t>(layer) + Layout::Read<uint16_t>(layer + 2)); ++k) {
            const uint8_t* const element = menu.title->Table(6) + kElementBytes * size_t(Layout::Read<uint32_t>(menu.title->Table(8) + kKeyBytes * size_t(k)));
            const uint32_t first = Layout::Read<uint32_t>(element + 16);
            for (uint32_t i = first; i < first + Layout::Read<uint16_t>(element + 22); ++i) {
                uint8_t* const sprite = menu.title->Table(4) + kSpriteBytes * size_t(i);
                if (sprite[5] != kTextured || Layout::Read<uint32_t>(sprite + 16) != from) continue;
                std::memcpy(sprite + 16, &to, 4);
                ++moved;
            }
        }
    }
    CHECK(moved > 0);
    menu.Seen("in another place than in the other states", "LOAD_GAME_P00, row 2");
}
// One moment of the light loses its last plate.
void CutInAMoment(Damaged& menu) {
    const uint8_t* part = menu.title->Table(9);
    while (std::string_view(reinterpret_cast<const char*>(part + 16), 12) != "NEW_GAME_P00") part += 48;
    const uint8_t* const layer = menu.title->Table(10) + kLayerBytes * size_t(Layout::Read<uint16_t>(part + 40) + 1);
    const uint8_t* const key = menu.title->Table(8) + kKeyBytes * size_t(Layout::Read<uint16_t>(layer) + 4);
    uint8_t* const element = menu.title->Table(6) + kElementBytes * size_t(Layout::Read<uint32_t>(key));
    const uint16_t count = uint16_t(Layout::Read<uint16_t>(element + 22) - 1);
    std::memcpy(element + 22, &count, 2);
    menu.Seen("not all its letters", "NEW_GAME_P00, row 1");
}
// A letter cut by its sprite's edge.
void CutLetter(Damaged& menu) {
    const FrameQuad quad = [&] {
        for (const FrameQuad& each : QuadsOf(*menu.title, "LOAD_GAME_P00", 30)) {
            if (each.textured && each.texture == kAtlasTexture && !each.layer) return each;
        }
        throw fixture::Unprepared("the menu draws text");
    }();
    const float left = quad.uv[0], inner = left + 30.f / float(menu.words.width());
    for (uint8_t* at = menu.title->Table(1); at + kQuadBytes <= menu.title->Table(2); at += kQuadBytes) {
        if (std::memcmp(at + 8, quad.uv.data(), sizeof(quad.uv))) continue;
        for (int point = 0; point < 6; ++point) {
            if (Layout::Read<float>(at + 8 * point) == left) std::memcpy(at + 8 * point, &inner, 4);
        }
    }
    menu.Seen("cut", {});
}
// What was left of the old LOAD above SAIR DO JOGO: a line of texels that shows at 1440p.
void PictureAtTheEdge(Damaged& menu) {
    const std::vector<FrameQuad> quads = QuadsOf(*menu.title, "NEW_GAME_P00", 30);
    const double band = LookAt(quads, menu.words).bands.at(2);
    for (const FrameQuad& quad : quads) {
        if (!quad.textured || quad.texture != kAtlasTexture || std::abs(AreaOf(quad).Down() - band) >= kRowHeight / 2) continue;
        const std::array<int, 4> rect = Texels(quad, menu.words);
        for (int x = rect[0] + 100; x < rect[0] + 110; ++x) menu.words.Alpha(x, rect[1] - 1) = 255;
    }
    menu.Seen("another picture at its edge", "row 3");
}
void OnlyInAWidePicture(Damaged& menu) {
    REQUIRE(menu.title->Show(kCanvas) == TITLE_ART_SHOWN);
    const std::vector<FrameQuad> before = TextOf(*menu.title);
    menu.MoveRow(1, [](float x) { return x + 3; });
    CHECK(!ChangedBySides(before, TextOf(*menu.title)).empty());
    menu.Seen("off the middle of the screen", "row 2");
}
// Of the petals only those outside 16:9 may fade, and nothing may shine more.
void MoreThanPetals(Damaged& menu) {
    const std::vector<FrameQuad> before = TextOf(*menu.title);
    CHECK(ChangedBySides(before, before).empty());
    const auto refused = [&](const auto& which, const auto& change) {
        std::vector<FrameQuad> after = before;
        const auto found = std::ranges::find_if(after, which);
        REQUIRE(found != after.end());
        change(after, found);
        CHECK(!ChangedBySides(before, after).empty());
    };
    using Place = std::vector<FrameQuad>::iterator;
    const auto away = [](std::vector<FrameQuad>& all, Place at) { all.erase(at); };
    const auto brighter = [](std::vector<FrameQuad>&, Place at) { at->colour[3] += 40; };
    refused([](const FrameQuad& quad) { return quad.layer > 1 && !PetalOutside(quad); }, away);
    refused([](const FrameQuad& quad) { return quad.layer == 1 && !quad.textured; }, away);
    refused([](const FrameQuad& quad) { return quad.layer == 0 && quad.textured; }, away);
    refused(PetalOutside, brighter);
    refused([](const FrameQuad& quad) { return quad.layer == 0 && !quad.textured; }, [](std::vector<FrameQuad>&, Place at) { at->at[0] -= 1; });
    std::vector<FrameQuad> after = before;
    std::erase_if(after, PetalOutside);
    CHECK(after.size() < before.size() && ChangedBySides(before, after).empty());
}
// The keyframes of a part's light.
std::vector<uint8_t*> LightKeys(Damaged& menu, std::string_view name) {
    std::vector<uint8_t*> keys;
    for (const uint8_t* at = menu.title->Table(9); at + 48 <= menu.title->Table(10); at += 48) {
        const char* const part = reinterpret_cast<const char*>(at + 16);
        if (std::string_view(part, strnlen(part, 24)) != name) continue;
        const uint8_t* const layer = menu.title->Table(10) + kLayerBytes * size_t(Layout::Read<uint16_t>(at + 40) + 1);
        for (uint32_t k = 0; k < Layout::Read<uint16_t>(layer + 2); ++k) keys.push_back(menu.title->Table(8) + kKeyBytes * size_t(Layout::Read<uint16_t>(layer) + k));
    }
    REQUIRE(!keys.empty());
    return keys;
}
uint8_t* ElementOf(Damaged& menu, const uint8_t* key) { return menu.title->Table(6) + kElementBytes * size_t(Layout::Read<uint32_t>(key)); }
// As the light was before: a frame without the strokes that have nothing to show, so letters slide to where strokes were.
void FewerStrokes(Damaged& menu) {
    uint8_t* const element = ElementOf(menu, LightKeys(menu, "LOAD_GAME_P00").at(2));
    const uint32_t first = Layout::Read<uint32_t>(element + 16) + 20;
    const uint16_t count = uint16_t(Layout::Read<uint16_t>(element + 22) - 20);
    std::memcpy(element + 16, &first, 4), std::memcpy(element + 22, &count, 2);
    menu.Seen("a moment lists other strokes", "LOAD_GAME_P00");
    menu.Seen("light beside its letters", "LOAD_GAME_P00, row 2");
}
// The black rectangle: the plates over the picture instead of added to it.
void PlatesOnThePicture(Damaged& menu) {
    for (const State& state : kStates) {
        for (uint8_t* const key : LightKeys(menu, state.part)) key[0x12] = 0;
        menu.Seen("its plates' black is laid on the picture", state.part);
    }
}
// The white stroke of one letter over another letter of the same plate.
void LightOnAnotherLetter(Damaged& menu) {
    const uint8_t* const element = ElementOf(menu, LightKeys(menu, "LOAD_GAME_P00").at(7));
    const uint8_t* const sprite = menu.title->Table(4) + kSpriteBytes * size_t(Layout::Read<uint32_t>(element + 16));
    Damaged::Move(menu.title->Table(2) + kQuadBytes * size_t(Layout::Read<uint32_t>(sprite + 16)), [](float x) { return x + 100; });
    menu.Seen("light beside its letters", "row 2");
}
void LightThatJumps(Damaged& menu) {
    const std::vector<uint8_t*> keys = LightKeys(menu, "NEW_GAME_P00");
    std::memcpy(keys.at(15), keys.at(12), 4);
    menu.Seen("the light jumps when it starts again", "NEW_GAME_P00");
}
void OfficialChanged() {
    size_t size = 0;
    const uint8_t* const data = exit_game_embedded_asset(&size);
    std::vector<uint8_t> asset(data, data + size);
    CHECK(OfficialAsBefore(asset));
    for (const size_t from_the_end : {size_t(5), size_t(kOfficialSize) / 2, size_t(kOfficialSize) - 20}) {
        asset[size - from_the_end] ^= 1;
        CHECK(!OfficialAsBefore(asset));
        asset[size - from_the_end] ^= 1;
    }
    asset.erase(asset.end() - 8);
    CHECK(!OfficialAsBefore(asset));
}
// The measurement itself, without the game's files.
void LettersMeasured() {
    constexpr int kSide = 64;
    std::vector<uint8_t> pixels(size_t(kSide) * kSide);
    for (size_t block = 0; block < pixels.size(); block += 16) pixels[block] = 0x40; // mode 6, clear
    Words words(pixels, kSide, kSide, kSide);
    const auto fill = [&](int x0, int y0, int x1, int y1, uint8_t alpha) {
        for (int y = y0; y < y1; ++y) {
            for (int x = x0; x < x1; ++x) words.Alpha(x, y) = alpha;
        }
    };
    fill(10, 8, 20, 40, 255), fill(30, 8, 34, 40, 255), fill(50, 8, 52, 12, 255);
    const Letters thin = words.Of({4, 4, 60, 44}, false);
    REQUIRE(thin.boxes.size() == 2 && !thin.cut);
    CHECK(thin.boxes[0].x0 == 6 && thin.boxes[0].x1 == 16 && thin.boxes[1].Width() == 4 && thin.boxes[0].Height() == 32);
    CHECK(words.Of({12, 4, 60, 44}, false).cut);
    fill(2, 2, 62, 46, 255), fill(10, 8, 20, 40, 0), fill(30, 8, 34, 40, 0);
    const Letters plate = words.Of({0, 0, 64, 48}, true);
    REQUIRE(plate.boxes.size() == 2);
    CHECK(plate.boxes[0].x0 == 10 && plate.boxes[1].x1 == 34);
}

// ------------------------------------------------------------------------------ the frames of the pictures ---

// The logo's mark of the trial version, which the game does not show.
bool TrialMark(const FrameQuad& quad) {
    const Area area = AreaOf(quad);
    return quad.textured && quad.texture == kAtlasTexture && quad.layer > 0 && std::abs(area.Width() - 388) < 30 && std::abs(area.Height() - 152) < 34;
}
// `scene`: with the title around the menu. What is drawn on black first and then added is of the kind "group".
void WritePicture(const fs::path& folder, const std::string& name, const char* textures, RealLayout& title, const char* part, TsrSize size, uint32_t frame, bool scene = true) {
    std::ofstream out(folder / (name + ".txt"));
    out << "frame " << size.width << ' ' << size.height << ' ' << CanvasWidth(size) << ' ' << textures << '\n';
    for (const FrameQuad& quad : QuadsOf(title, "title_01", 359)) {
        if (scene && quad.textured && !TrialMark(quad)) WriteQuad(out, quad, "before", false);
    }
    for (const FrameQuad& quad : QuadsOf(title, part, frame, true)) WriteQuad(out, quad, quad.group ? "group" : "after", false);
    REQUIRE(out.good());
}
void WriteTextures(const fs::path& path, const FileBytes& textures) {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(textures.data()), std::streamsize(textures.size()));
    REQUIRE(file.good());
}
bool WriteFrames(const fs::path& folder) {
#ifdef _WIN32
    const fs::path here = folder / "windows";
#else
    const fs::path here = folder / "linux";
#endif
    const Fresh fresh;
    const std::optional<Before> before = MenuBefore();
    if (!before) return false;
    const auto menu = std::ranges::find_if(Menus(), [](const Menu& each) { return each.entry == "ptbr-us" && !each.layout.empty(); });
    const fs::path frames = here / menu->build;
    fs::create_directories(frames);
    REQUIRE(!menu->textures.empty()); // the USA builds are the first
    WriteTextures(here / "after.ftx", menu->textures);
    WriteTextures(here / "before.ftx", before->textures);
    official::Found native = official::Find(BuildOf(menu->build), "GUI/title.ftx", {menu->language});
    WriteTextures(here / "native.ftx", native.bytes);
    const auto after = Loaded(*menu);
    constexpr TsrSize kPicture{1920, 1080};
    constexpr uint32_t kStill = 1, kLit = 44; // the band grey and no letter lit yet, and in the middle of the light's way
    constexpr uint32_t kMoments[] = {1, 12, 24, 36, 44, 60, 76, 92, 108};
    constexpr std::pair<const char*, const char*> kSelected[] = {{"new-game", "NEW_GAME"}, {"load-game", "LOAD_GAME"}, {"exit-game", "EXTRA_GAME"}};
    RealLayout game(menu->layout);
    for (const auto& [name, part] : kSelected) {
        const std::string three = std::string(part) + "_P00", two = std::string(part) + "_00";
        WritePicture(frames, std::string("selected-") + name, "after.ftx", *after, three.c_str(), kPicture, kStill);
        WritePicture(frames, std::string("before-") + name, "before.ftx", *before->title, three.c_str(), kPicture, kStill);
        for (const uint32_t moment : kMoments) {
            const std::string at = std::string(name) + "-" + std::to_string(moment);
            WritePicture(frames, "moment-after-" + at, "after.ftx", *after, three.c_str(), kPicture, moment, false);
            WritePicture(frames, "moment-before-" + at, "before.ftx", *before->title, three.c_str(), kPicture, moment, false);
            if (part != std::string_view("EXTRA_GAME")) WritePicture(frames, "moment-native-" + at, "native.ftx", game, two.c_str(), kPicture, moment, false);
        }
    }
    WritePicture(frames, "before", "before.ftx", *before->title, "LOAD_GAME_P00", kPicture, kStill);
    WritePicture(frames, "after", "after.ftx", *after, "LOAD_GAME_P00", kPicture, kStill);
    WritePicture(frames, "title-screen", "after.ftx", *after, "NEW_GAME_P00", kPicture, kLit);
    WritePicture(frames, "native", "native.ftx", game, "LOAD_GAME_00", kPicture, kStill);
    REQUIRE(after->Show(CanvasWidth(kWide)) == TITLE_ART_SHOWN);
    WritePicture(frames, "ultrawide", "after.ftx", *after, "LOAD_GAME_P00", kWide, kStill);
    std::printf("note: frames for the pictures from %s\n", menu->build.c_str());
    return true;
}
void Pictures() {
    const char* const folder = std::getenv("TSR_PTBR_TITLE_PROOF");
    if (!folder || !*folder) return fixture::NotApplicable("no folder was named for the frames of the pictures (TSR_PTBR_TITLE_PROOF)");
    CHECK(WriteFrames(PathFromUtf8(folder)));
}

constexpr fixture::Scenario kScenarios[] = {
    {1, "how letters are measured, on a made-up atlas", LettersMeasured},
    {2, "the nine builds: middle, height, proportion, spacing, light and place of the three rows in every state and frame", NineBuilds},
    {3, "ten sizes from 1280x720 to 5120x1440, with True Ultrawide's sides added before and after", EverySize},
    {4, "the same rows with two options and with three", SameInBothMenus},
    {5, "the rest of the title, its bands and its times stay", RestStays},
    {6, "the entries of the game's own languages, byte for byte", OfficialResources},
    {7, "no other language takes the Portuguese picture or label", OtherLanguages},
    {8, "the menu as it was before is refused", OriginalDefect},
    {9, "counterproof: CARREGAR squeezed", Counterproof<SqueezedWord>},
    {10, "counterproof: JOGO at another scale", Counterproof<OtherScale>},
    {11, "counterproof: SAIR DO JOGO moved to the left", Counterproof<ExitToTheLeft>},
    {12, "counterproof: NOVO JOGO moved to the right", Counterproof<NewToTheRight>},
    {13, "counterproof: an empty margin that centres the rectangle and not the letters", Counterproof<EmptyMargin>},
    {14, "counterproof: a text out of place only when selected", Counterproof<OnlyWhenSelected>},
    {15, "counterproof: a word that is gone in one moment of the animation", Counterproof<CutInAMoment>},
    {16, "counterproof: a letter cut by its sprite", Counterproof<CutLetter>},
    {17, "counterproof: a byte of the game's own languages changed", OfficialChanged},
    {18, "counterproof: a row out of place only in a wide picture", Counterproof<OnlyInAWidePicture>},
    {19, "counterproof: another picture at a sprite's edge", Counterproof<PictureAtTheEdge>},
    {21, "the light of the game's own rows: the same strokes in every keyframe, added to the picture", OriginalLight},
    {22, "counterproof: more than petals outside 16:9 changed by the sides", Counterproof<MoreThanPetals>},
    {23, "counterproof: a moment with fewer strokes, whose letters slide", Counterproof<FewerStrokes>},
    {24, "counterproof: the plates' black rectangle over the picture", Counterproof<PlatesOnThePicture>},
    {25, "counterproof: the light of a letter on another letter of its plate", Counterproof<LightOnAnotherLetter>},
    {26, "counterproof: light that jumps when it starts again", Counterproof<LightThatJumps>},
    {20, "the frames of the pictures, when TSR_PTBR_TITLE_PROOF names a folder", Pictures},
};

} // namespace menu

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--proof") {
        try {
            return menu::WriteFrames(PathFromUtf8(argv[2])) ? 0 : 2;
        } catch (const std::exception& error) {
            std::printf("FAIL: %s\n", error.what());
            return 1;
        }
    }
    return fixture::RunAnnounced<menu::kScenarios>("Portuguese title menu", argc, argv);
}
