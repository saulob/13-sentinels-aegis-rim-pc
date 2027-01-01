// Exit Game and the wider picture on what each of the nine builds really reads: its boot image, and for every text language
// its own title and battle files, with the archive and the package they come from. The files are read in place; nothing is run.
#include "announced.h"
#include "exit_game_layout.h"
#include "official_sprites.h"

#include <cmath>
#include <numeric>

#include "exit_game_assets.h"
#include "localization/picture_pack.h"
#include "localization/text_corpus.h"
#include "wide_lab.h"

using namespace fixture;
using namespace lab;

namespace {

constexpr std::string_view kTitleLayout = "GUI/title.mbs", kTitleTextures = "GUI/title.ftx", kBattle = "GUI/BattleInterface.mbs";

// ------------------------------------------------------------------------------ coverage ---

// A build counts only once all its parts were proved, each by checks that ran and held.
class Coverage {
public:
    explicit Coverage(const char* what) : what_(what) {}
    void Part(const std::string& build, const std::string& part, int checks, int failures) {
        parts_[build][part] = checks > 0 && !failures;
    }
    void Missing(const std::string& build, const std::string& part, const std::string& why) {
        parts_[build][part] = false;
        missing_ += (missing_.empty() ? "" : "; ") + build + " " + part + ": " + why;
    }
    size_t Proved() const {
        return size_t(std::ranges::count_if(SupportedBuilds(), [&](const GameBuild& build) { return Proved(BuildKey(build)); }));
    }
    bool Proved(const std::string& build) const {
        const auto found = parts_.find(build);
        return found != parts_.end() && !found->second.empty() && std::ranges::all_of(found->second, [](const auto& part) { return part.second; });
    }
    const std::string& missing() const { return missing_; }
    void Tell() const {
        std::string builds;
        for (const GameBuild& build : SupportedBuilds()) {
            if (!Proved(BuildKey(build))) continue;
            builds += (builds.empty() ? "" : ", ") + BuildKey(build);
            std::printf("coverage: Exit Game: %s | %s\n", what_, BuildKey(build).c_str());
        }
        std::printf("note: %s %zu/%zu: %s\n", what_, Proved(), SupportedBuilds().size(), builds.empty() ? "none" : builds.c_str());
        if (!missing_.empty()) Skip(std::string(what_) + ": " + missing_);
    }

private:
    const char* what_;
    std::map<std::string, std::map<std::string, bool>> parts_;
    std::string missing_;
};

// Counts what a scope checks towards one part.
class Proof {
public:
    Proof(Coverage& coverage, std::string build, std::string part)
        : coverage_(coverage), build_(std::move(build)), part_(std::move(part)), checks_(checks), failures_(failures) {}
    ~Proof() { coverage_.Part(build_, part_, checks - checks_, failures - failures_ + (std::uncaught_exceptions() > 0)); }

private:
    Coverage& coverage_;
    const std::string build_, part_;
    const int checks_, failures_;
};

// ------------------------------------------------------------------------------ the layout ---

enum Table { kColours = 0, kUvs = 1, kPositions = 2, kSprites = 4, kElements = 6, kTransforms = 7, kKeyframes = 8, kParts = 9, kLayers = 10, kTables = 11 };
constexpr std::array<size_t, kTables> kRecord{24, 48, 48, 0, 20, 0, 28, 36, 32, 48, 24};
constexpr size_t kTableOffsets = 0xb0;
constexpr int kTextured = 1, kAtlas = 4;

struct Box {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool operator==(const Box&) const = default;
    auto operator<=>(const Box&) const = default;
};
bool Inside(const Box& box, const Box& outer) { return outer.x0 <= box.x0 && outer.y0 <= box.y0 && box.x1 <= outer.x1 && box.y1 <= outer.y1; }
bool Overlap(const Box& a, const Box& b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }

struct SpriteRecord {
    size_t index = 0;
    uint32_t info = 0, position = 0;
    int kind = 0, texture = 0, uv = 0, colour = 0;
    bool operator==(const SpriteRecord&) const = default;
};
using Quad = std::array<float, 12>;

// A title or battle layout with its table of offsets as the file has them. Every read is inside the file.
class SpriteLayout {
public:
    static std::string Refusal(const std::vector<uint8_t>& bytes) {
        if (bytes.size() <= 0x200 || std::memcmp(bytes.data(), "FMBS", 4) || bytes[0x12] < 6 || bytes[0x12] > 8) return "a layout of a known form";
        for (size_t i = 0; i < kTables; ++i) {
            uint64_t offset;
            std::memcpy(&offset, &bytes[kTableOffsets + 8 * i], sizeof(offset));
            if (offset < kTableOffsets + 8 * kTables || offset > bytes.size()) return "the tables are in the file";
        }
        return {};
    }
    explicit SpriteLayout(std::vector<uint8_t> bytes) : bytes_(std::move(bytes)) {
        const std::string refusal = Refusal(bytes_);
        Require(refusal.empty(), __LINE__, refusal);
        for (size_t i = 0; i < kTables; ++i) offsets_[i] = size_t(Value<uint64_t>(kTableOffsets + 8 * i));
    }
    const std::vector<uint8_t>& bytes() const { return bytes_; }
    const std::array<size_t, kTables>& offsets() const { return offsets_; }
    size_t Count(Table table) const {
        size_t end = bytes_.size();
        for (const size_t offset : offsets_) end = offset > offsets_[table] ? std::min(end, offset) : end;
        return (end - offsets_[table]) / kRecord[table];
    }
    size_t At(Table table, size_t index) const {
        Require(index < Count(table), __LINE__, "the record is in its table");
        return offsets_[table] + kRecord[table] * index;
    }
    template <typename T> T Value(size_t at) const {
        Require(at + sizeof(T) <= bytes_.size(), __LINE__, "the value is in the file");
        T value;
        std::memcpy(&value, &bytes_[at], sizeof(T));
        return value;
    }
    SpriteRecord Sprite(size_t index) const {
        const size_t at = At(kSprites, index);
        return {index, Value<uint32_t>(at), Value<uint32_t>(at + 16), bytes_[at + 5], bytes_[at + 7], Value<uint16_t>(at + 12), Value<uint16_t>(at + 14)};
    }
    Quad Points(Table table, size_t index) const { return Value<Quad>(At(table, index)); }
    Box Bounds(Table table, size_t index) const { // the four corners, without the centre
        const Quad quad = Points(table, index);
        Box box{quad[2], quad[3], quad[2], quad[3]};
        for (size_t corner = 1; corner < 5; ++corner) {
            box = {std::min(box.x0, double(quad[2 * corner])), std::min(box.y0, double(quad[2 * corner + 1])), std::max(box.x1, double(quad[2 * corner])),
                   std::max(box.y1, double(quad[2 * corner + 1]))};
        }
        return box;
    }
    std::string PartName(size_t part) const {
        const char* const name = reinterpret_cast<const char*>(&bytes_[At(kParts, part) + 16]);
        return {name, strnlen(name, 24)};
    }
    size_t Part(std::string_view name) const {
        for (size_t part = 0; part < Count(kParts); ++part) {
            if (PartName(part) == name) return part;
        }
        throw Unprepared("the layout has the part " + std::string(name));
    }
    std::vector<size_t> LayersOf(size_t part) const {
        const size_t at = At(kParts, part);
        std::vector<size_t> layers(bytes_[at + 42]);
        std::iota(layers.begin(), layers.end(), size_t(Value<uint16_t>(at + 40)));
        return layers;
    }
    struct Moment {
        size_t element, transform;
        int duration;
    };
    std::vector<Moment> Moments(size_t layer) const {
        const size_t at = At(kLayers, layer), first = Value<uint16_t>(at), count = Value<uint16_t>(at + 2);
        std::vector<Moment> moments;
        for (size_t i = first; i < first + count; ++i) {
            const size_t frame = At(kKeyframes, i);
            moments.push_back({Value<uint32_t>(frame), Value<uint16_t>(frame + 4), Value<uint16_t>(frame + 6)});
        }
        return moments;
    }
    std::vector<SpriteRecord> SpritesOf(size_t element) const {
        const size_t at = At(kElements, element), first = Value<uint32_t>(at + 16), count = Value<uint16_t>(at + 22);
        std::vector<SpriteRecord> sprites;
        for (size_t i = first; i < first + count; ++i) sprites.push_back(Sprite(i));
        return sprites;
    }
    std::set<size_t> ElementsOf(size_t layer) const {
        std::set<size_t> elements;
        for (const Moment& moment : Moments(layer)) elements.insert(moment.element);
        return elements;
    }
    bool Visible(const SpriteRecord& sprite) const {
        const Box box = Bounds(kPositions, sprite.position);
        return box.x1 > box.x0 && box.y1 > box.y0;
    }
    // Everything a record leads to is there.
    Problems Sound() const {
        Problems problems;
        try {
            for (size_t part = 0; part < Count(kParts); ++part) {
                for (const size_t layer : LayersOf(part)) {
                    for (const Moment& moment : Moments(layer)) At(kTransforms, moment.transform);
                    for (const size_t element : ElementsOf(layer)) {
                        for (const SpriteRecord& sprite : SpritesOf(element)) {
                            if (sprite.kind == kTextured) At(kUvs, size_t(sprite.uv));
                            At(kColours, size_t(sprite.colour));
                            At(kPositions, sprite.position);
                        }
                    }
                }
            }
        } catch (const std::exception& error) {
            problems.insert(error.what());
        }
        return problems;
    }

private:
    std::vector<uint8_t> bytes_;
    std::array<size_t, kTables> offsets_{};
};

// ------------------------------------------------------------------------------ the atlas ---

// The alpha of a label's blocks, all of them BC7 mode 6: seven bits a corner and a shared one, four a texel.
std::vector<uint8_t> AlphaOf(const ExitGameRegion& region) {
    static constexpr int kWeights[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
    std::vector<uint8_t> alpha(size_t(region.bw) * region.bh * 16);
    size_t block = 0;
    for (uint32_t run = 0; run < region.run_count; ++run) {
        const uint8_t* const pair = region.runs + 4 * run;
        const uint8_t* const bits = region.pool + 16 * size_t(pair[0] | pair[1] << 8);
        const auto read = [&](size_t from, size_t count) {
            uint32_t value = 0;
            for (size_t i = 0; i < count; ++i) value |= uint32_t(bits[(from + i) / 8] >> (from + i) % 8 & 1) << i;
            return int(value);
        };
        Require((bits[0] & 0x7f) == 0x40, __LINE__, "a label block is BC7 mode 6");
        const int ends[2] = {read(49, 7) << 1 | read(63, 1), read(56, 7) << 1 | read(64, 1)};
        for (int count = pair[2] | pair[3] << 8; count; --count, ++block) {
            size_t from = 65;
            for (size_t texel = 0; texel < 16; ++texel) {
                const size_t width = texel ? 4 : 3; // the first one's highest bit is 0
                const int weight = kWeights[read(from, width)];
                from += width;
                const size_t x = block % region.bw * 4 + texel % 4, y = block / region.bw * 4 + texel / 4;
                alpha[y * region.bw * 4 + x] = uint8_t((ends[0] * (64 - weight) + ends[1] * weight + 32) >> 6);
            }
        }
    }
    return alpha;
}
// The texels that are not of a letter: what is reached from the border without crossing one.
std::vector<bool> AroundLetters(const ExitGameRegion& region) {
    const std::vector<uint8_t> alpha = AlphaOf(region);
    const int width = int(region.bw) * 4, height = int(region.bh) * 4;
    std::vector<bool> outside(alpha.size());
    std::vector<int> open;
    const auto reach = [&](int x, int y) {
        const int at = y * width + x;
        if (x < 0 || y < 0 || x >= width || y >= height || outside[size_t(at)] || alpha[size_t(at)] >= 250) return;
        outside[size_t(at)] = true;
        open.push_back(at);
    };
    for (int x = 0; x < width; ++x) reach(x, 0), reach(x, height - 1);
    for (int y = 0; y < height; ++y) reach(0, y), reach(width - 1, y);
    while (!open.empty()) {
        const int x = open.back() % width, y = open.back() / width;
        open.pop_back();
        reach(x - 1, y), reach(x + 1, y), reach(x, y - 1), reach(x, y + 1);
    }
    return outside;
}

// ------------------------------------------------------------------------------ the port's patch ---

// ------------------------------------------------------------------------------ what the menu draws ---

constexpr std::array<const char*, 6> kThreeRows{"NEW_GAME_P00", "LOAD_GAME_P00", "EXTRA_GAME_P00", "NEW_GAME_P01", "LOAD_GAME_P01", "EXTRA_GAME_P01"};

struct Drawn {
    SpriteRecord sprite;
    Box at, uv;
};
std::vector<std::vector<Drawn>> FramesOf(const SpriteLayout& layout, std::string_view part, size_t layer) {
    std::vector<std::vector<Drawn>> frames;
    for (const size_t element : layout.ElementsOf(layout.LayersOf(layout.Part(part)).at(layer))) {
        std::vector<Drawn>& frame = frames.emplace_back();
        for (const SpriteRecord& sprite : layout.SpritesOf(element)) {
            const Box at = layout.Bounds(kPositions, sprite.position);
            if (sprite.kind == kTextured && at.x1 > at.x0) frame.push_back({sprite, at, layout.Bounds(kUvs, size_t(sprite.uv))});
        }
    }
    return frames;
}
using Drawing = std::tuple<SpriteRecord, Quad, std::optional<Quad>>;
Drawing DrawingOf(const SpriteLayout& layout, const SpriteRecord& sprite) {
    return {sprite, layout.Points(kPositions, sprite.position), sprite.kind == kTextured ? std::optional(layout.Points(kUvs, size_t(sprite.uv))) : std::nullopt};
}
std::set<size_t> SpritesOfParts(const SpriteLayout& layout, const std::set<size_t>& parts) {
    std::set<size_t> sprites;
    for (const size_t part : parts) {
        for (const size_t layer : layout.LayersOf(part)) {
            for (const size_t element : layout.ElementsOf(layer)) {
                for (const SpriteRecord& sprite : layout.SpritesOf(element)) sprites.insert(sprite.index);
            }
        }
    }
    return sprites;
}
Box Texels(const SpriteLayout& layout, const SpriteRecord& sprite, const ExitGameLabels& atlas) {
    const Box uv = layout.Bounds(kUvs, size_t(sprite.uv));
    return {std::nearbyint(uv.x0 * atlas.width), std::nearbyint(uv.y0 * atlas.height), std::nearbyint(uv.x1 * atlas.width), std::nearbyint(uv.y1 * atlas.height)};
}
Box LabelBox(const ExitGameRegion& region) {
    return {double(region.bx * 4), double(region.by * 4), double((region.bx + region.bw) * 4), double((region.by + region.bh) * 4)};
}

// The prompt's parts, whose light the translation makes longer, and the menu's, whose words and light it sets anew.
constexpr std::array<const char*, 2> kPrompt{"title_00", "title_02"};
constexpr std::array<const char*, 4> kMenu{"NEW_GAME_00", "NEW_GAME_01", "LOAD_GAME_00", "LOAD_GAME_01"};
constexpr const char* kTableNames[kTables] = {"colour", "uv", "position", "", "sprite", "", "element", "transform", "keyframe", "part", "layer"};

// The first place where two layouts differ, and how many others do.
struct ChangedPlaces {
    std::string first;
    size_t count = 0;
    // `names`: what is drawn there. False when the two are the same.
    template <typename T> bool Compare(const SpriteLayout& before, const SpriteLayout& after, Table table, size_t index, const std::string& names = {}) {
        const size_t at = before.At(table, index);
        if (std::equal(&before.bytes()[at], &before.bytes()[at] + kRecord[table], &after.bytes()[at])) return false;
        for (size_t offset = 0; offset + sizeof(T) <= kRecord[table]; offset += sizeof(T)) {
            const T expected = before.Value<T>(at + offset), found = after.Value<T>(at + offset);
            if (!std::memcmp(&expected, &found, sizeof(T))) continue;
            char text[200];
            std::snprintf(text, sizeof(text), "%s%s %zu, byte %zu at 0x%zx: expected %.9g, found %.9g", names.c_str(), kTableNames[table], index, offset, at + offset,
                          double(expected), double(found));
            if (!count++) first = text;
            return true;
        }
        return false;
    }
    void Tell(Problems& problems, const char* what) const {
        if (count) problems.insert(std::string(what) + ": " + first + (count > 1 ? " and " + std::to_string(count - 1) + " more" : ""));
    }
};
Box BoundsOf(const Quad& quad) {
    Box box{quad[2], quad[3], quad[2], quad[3]};
    for (size_t at = 4; at < 10; at += 2) {
        box = {std::min(box.x0, double(quad[at])), std::min(box.y0, double(quad[at + 1])), std::max(box.x1, double(quad[at])), std::max(box.y1, double(quad[at + 1]))};
    }
    return box;
}
// The same light, only longer.
bool Grown(const Drawing& before, const Drawing& after) {
    const auto& [sprite, place, uv] = before;
    return before == after || (sprite == std::get<0>(after) && uv == std::get<2>(after) && sprite.kind != kTextured && Inside(BoundsOf(place), BoundsOf(std::get<1>(after))));
}
// The light of the redrawn words that stays on a plate of the atlas which its own frame draws, as `plates_of` has it.
std::set<size_t> LightOnPlates(const SpriteLayout& plates_of, const SpriteLayout& after, const std::set<size_t>& parts) {
    constexpr double kRounding = 1e-3;
    std::set<size_t> elements, light;
    for (const size_t part : parts) {
        for (const size_t layer : plates_of.LayersOf(part)) elements.merge(plates_of.ElementsOf(layer));
    }
    for (const size_t element : elements) {
        std::vector<Box> plates;
        const std::vector<SpriteRecord> sprites = plates_of.SpritesOf(element);
        for (const SpriteRecord& sprite : sprites) {
            if (sprite.kind != kTextured || sprite.texture != kAtlas) continue;
            const Box box = plates_of.Bounds(kPositions, sprite.position);
            plates.push_back({box.x0 - kRounding, box.y0 - kRounding, box.x1 + kRounding, box.y1 + kRounding});
        }
        for (const SpriteRecord& sprite : sprites) {
            const Box box = after.Bounds(kPositions, after.Sprite(sprite.index).position);
            if (std::ranges::any_of(plates, [&](const Box& plate) { return Inside(box, plate); })) light.insert(sprite.index);
        }
    }
    return light;
}
// The menu's words may have another place and picture, and its light is made of fewer of the frame's own sprites: whether a
// changed sprite is no more than that.
bool SetAnew(const SpriteLayout& before, const SpriteLayout& after, size_t index, const std::set<size_t>& light) {
    const SpriteRecord own = before.Sprite(index), now = after.Sprite(index);
    if (own.kind == kTextured) return own == now && own.texture == kAtlas;
    return light.contains(index) && own.kind == now.kind && own.info == now.info && own.uv == now.uv && own.texture == now.texture;
}
// A frame of the menu's light: the end of the sprites it had, in the plates' new bounds.
bool FewerSprites(const SpriteLayout& before, const SpriteLayout& after, size_t element) {
    const size_t at = before.At(kElements, element);
    const auto end = [at](const SpriteLayout& layout) { return layout.Value<uint32_t>(at + 16) + layout.Value<uint16_t>(at + 22); };
    return end(before) == end(after) && before.Value<uint32_t>(at + 16) <= after.Value<uint32_t>(at + 16) && after.Value<uint16_t>(at + 22) > 0 &&
           before.Value<uint16_t>(at + 20) == after.Value<uint16_t>(at + 20) && before.Value<uint32_t>(at + 24) == after.Value<uint32_t>(at + 24);
}
// What is another in the parts that are not the three-row menu. `longer_words`: the prompt's light may
// grow, and the menu's words and light are others.
Problems OtherPartsProblems(const SpriteLayout& before, const SpriteLayout& after, bool longer_words) {
    if (before.bytes().size() != after.bytes().size() || before.offsets() != after.offsets()) return {"the tables are in other places"};
    std::set<size_t> others, fixed, prompt, menu;
    for (size_t part = 0; part < before.Count(kParts); ++part) {
        const std::string name = before.PartName(part);
        if (std::ranges::find(kThreeRows, name) != kThreeRows.end()) continue;
        others.insert(part);
        const auto among = [&](const auto& names) { return longer_words && std::ranges::find(names, name) != names.end(); };
        (among(kPrompt) ? prompt : among(kMenu) ? menu : fixed).insert(part);
    }
    Problems problems;
    ChangedPlaces drawn, records;
    for (const Table table : {kColours, kTransforms, kParts}) {
        for (size_t i = 0; i < before.Count(table); ++i) records.Compare<uint8_t>(before, after, table, i);
    }
    std::set<size_t> elements, written;
    for (const size_t part : others) {
        if (menu.contains(part)) written.merge(before.ElementsOf(before.LayersOf(part).at(1)));
        for (const size_t layer : before.LayersOf(part)) {
            records.Compare<uint8_t>(before, after, kLayers, layer);
            const size_t at = before.At(kLayers, layer), first = before.Value<uint16_t>(at), count = before.Value<uint16_t>(at + 2);
            for (size_t frame = first; frame < first + count; ++frame) records.Compare<uint8_t>(before, after, kKeyframes, frame);
            elements.merge(before.ElementsOf(layer));
        }
    }
    for (const size_t element : elements) {
        if (!written.contains(element) || !FewerSprites(before, after, element)) records.Compare<uint8_t>(before, after, kElements, element);
    }
    records.Tell(problems, "a record of the rest of the title changed");
    if (records.count) return problems; // what is drawn follows from them

    const std::set<size_t> light = LightOnPlates(before, after, prompt), unchanging = SpritesOfParts(before, fixed);
    const std::set<size_t> menu_light = LightOnPlates(after, after, menu), menu_sprites = SpritesOfParts(after, menu);
    for (const size_t index : SpritesOfParts(after, others)) {
        const SpriteRecord sprite = before.Sprite(index);
        const Drawing own = DrawingOf(before, sprite), now = DrawingOf(after, after.Sprite(index));
        if (own == now || (light.contains(index) && !unchanging.contains(index) && Grown(own, now))) continue;
        if (menu_sprites.contains(index) && !unchanging.contains(index) && SetAnew(before, after, index, menu_light)) continue;
        const std::string names = "sprite " + std::to_string(index) + ", ";
        if (drawn.Compare<uint8_t>(before, after, kSprites, index)) continue;
        if (!drawn.Compare<float>(before, after, kPositions, sprite.position, names)) drawn.Compare<float>(before, after, kUvs, size_t(sprite.uv), names);
    }
    drawn.Tell(problems, "the two-row menu or the rest of the title changed");
    return problems;
}

// Black or white all over, else nothing.
std::optional<bool> White(const SpriteLayout& layout, const SpriteRecord& sprite) {
    const uint8_t* const colour = &layout.bytes()[layout.At(kColours, size_t(sprite.colour))];
    const int first = colour[0];
    for (size_t i = 0; i < 24; ++i) {
        if (colour[i] != (i % 4 == 3 ? 0xff : first)) return std::nullopt;
    }
    return first == 0xff ? std::optional(true) : first == 0 ? std::optional(false) : std::nullopt;
}
// The light of a Portuguese row: every moment lists a white stroke a letter, then a black one, and so on, the letters in their
// order, and a stroke covers no, one, two, three or four quarters of its own letter from the left.
Problems LightProblems(const SpriteLayout& after) {
    constexpr double kRounding = 1e-2;
    Problems problems;
    std::vector<const char*> parts(kThreeRows.begin(), kThreeRows.end());
    parts.insert(parts.end(), kMenu.begin(), kMenu.end());
    struct Letters {
        std::vector<Box> boxes;
        std::vector<std::vector<Box>> strokes;
    };
    std::map<std::string, Letters> rows; // by the first word of the parts' names: chosen or not, the letters are the same
    const std::string told = "light that is not on its letter in ";
    for (const std::string part : parts) {
        const std::string what = told + part + ": ";
        Letters& row = rows[part.substr(0, part.find('_'))];
        std::vector<Box>& letters = row.boxes;
        size_t moment = 0;
        for (const auto& [element, transform, duration] : after.Moments(after.LayersOf(after.Part(part)).at(1))) {
            const std::string where = what + "moment " + std::to_string(moment++) + ", ";
            std::vector<Box> strokes, plates;
            std::vector<bool> white;
            for (const SpriteRecord& sprite : after.SpritesOf(element)) {
                (sprite.kind == kTextured ? plates : strokes).push_back(after.Bounds(kPositions, sprite.position));
                if (sprite.kind == kTextured) continue;
                const std::optional<bool> colour = White(after, sprite);
                if (!colour || !plates.empty()) problems.insert(where + "a stroke of another colour or over the plates");
                white.push_back(colour.value_or(false));
            }
            if (letters.empty()) letters.assign(strokes.begin(), strokes.begin() + (std::ranges::find(white, false) - white.begin()));
            if (letters.empty() || strokes.size() % letters.size() || strokes.empty()) {
                problems.insert(where + "not a stroke a letter");
                continue;
            }
            for (size_t i = 0; i < strokes.size(); ++i) {
                Box& letter = letters[i % letters.size()];
                const Box& stroke = strokes[i];
                if (white[i] != (i / letters.size() % 2 == 0)) problems.insert(where + "white and black not in turn");
                if (std::abs(stroke.x0 - letter.x0) > kRounding || std::abs(stroke.y0 - letter.y0) > kRounding || std::abs(stroke.y1 - letter.y1) > kRounding) {
                    problems.insert(where + "stroke " + std::to_string(i) + " beside its letter");
                }
                letter.x1 = std::max(letter.x1, stroke.x1);
                const auto holds = [&](const Box& plate) {
                    return Inside(stroke, {plate.x0 - kRounding, plate.y0 - kRounding, plate.x1 + kRounding, plate.y1 + kRounding});
                };
                if (std::ranges::none_of(plates, holds)) problems.insert(where + "stroke " + std::to_string(i) + " past its plate");
            }
            row.strokes.push_back(strokes);
        }
    }
    for (const auto& [name, row] : rows) {
        const std::vector<Box>& letters = row.boxes;
        const std::string what = told + name + ": ";
        for (size_t i = 0; i < letters.size(); ++i) {
            if (letters[i].x1 <= letters[i].x0 || (i && letters[i].x0 < letters[i - 1].x1)) problems.insert(what + "letter " + std::to_string(i) + " unlit or over another");
        }
        if (!letters.empty() && std::abs(letters.front().x0 + letters.back().x1) > 1) problems.insert(what + "off the middle of the screen");
        for (const std::vector<Box>& strokes : row.strokes) {
            for (size_t i = 0; i < strokes.size(); ++i) {
                const Box& letter = letters[i % letters.size()];
                const double quarters = 4 * (strokes[i].x1 - strokes[i].x0) / (letter.x1 - letter.x0);
                if (std::abs(quarters - std::round(quarters)) > 0.02) problems.insert(what + "a stroke of another width");
            }
        }
    }
    return problems;
}

// The menu with three rows: where they are, which the plate marks, and that nothing else of the title is another.
Problems MenuProblems(const SpriteLayout& before, const SpriteLayout& after, const ExitGameLabels& labels, bool longer_words = false) {
    Problems problems = OtherPartsProblems(before, after, longer_words);
    if (longer_words) problems.merge(LightProblems(after));
    const auto middle = [](const Drawn& drawn) { return (drawn.at.y0 + drawn.at.y1) / 2; };
    double top = 1e9, bottom = -1e9;
    for (const auto& frame : FramesOf(before, "NEW_GAME_00", 0)) {
        for (const Drawn& drawn : frame) top = std::min(top, middle(drawn)), bottom = std::max(bottom, middle(drawn));
    }
    const double pitch = bottom - top;
    constexpr double kWithinRow = 2; // a row's two words and its shadow sit up to 1.5 apart
    if (!(pitch > 1)) return {"the two-row menu has no pitch"};
    const auto row_of = [&](const Drawn& drawn) { return int(std::lround((middle(drawn) - top) / pitch)); };
    std::vector<Box> starts;
    for (uint32_t i = 0; i < labels.region_count; ++i) starts.push_back({labels.regions[i].bx * 4.0 / labels.width, labels.regions[i].by * 4.0 / labels.height, 0, 0});
    const auto of_label = [&](const Drawn& drawn) {
        return std::ranges::any_of(starts, [&](const Box& start) { return std::abs(drawn.uv.x0 - start.x0) < 1e-6 && std::abs(drawn.uv.y0 - start.y0) < 1e-6; });
    };
    for (int k = 0; k < int(kThreeRows.size()); ++k) {
        const int selected = k % 3;
        const bool confirmed = k >= 3;
        const std::string part = std::string(kThreeRows[size_t(k)]) + ": ";
        for (const auto& frame : FramesOf(after, kThreeRows[size_t(k)], 0)) {
            std::map<int, std::vector<const Drawn*>> rows;
            for (const Drawn& drawn : frame) {
                const int row = row_of(drawn);
                if (std::abs(middle(drawn) - top - row * pitch) >= kWithinRow) problems.insert(part + "a row off the menu's pitch");
                if (k == 0 && row == 2 && !of_label(drawn)) problems.insert(part + "the third row is not the new label");
                rows[row].push_back(&drawn);
            }
            for (int row = 0; row < 3; ++row) {
                if (rows.contains(row) != !(confirmed && row == selected)) problems.insert(part + "not the rows of its state");
            }
            if (rows.size() > 3 || (!rows.empty() && (rows.begin()->first < 0 || rows.rbegin()->first > 2))) problems.insert(part + "a row that is none of the three");
            for (const auto& [row, sprites] : rows) {
                std::set<int> words;
                std::set<uint32_t> places;
                for (const Drawn* const drawn : sprites) words.insert(drawn->sprite.uv), places.insert(drawn->sprite.position);
                if (places.size() != words.size() * (row == selected && !confirmed ? 2 : 1)) problems.insert(part + "a row drawn too often or without its shadow");
            }
        }
        for (const auto& frame : FramesOf(after, kThreeRows[size_t(k)], 1)) {
            if (frame.empty()) {
                problems.insert(part + "a frame without its plate");
            } else {
                if (row_of(frame.front()) != selected) problems.insert(part + "the plate is on another row");
                if (selected == 2 && !std::ranges::all_of(frame, of_label)) problems.insert(part + "the plate is not the new label");
            }
        }
    }
    return problems;
}

// Every moment of the three-row parts: how long, what each sprite samples, and the light that writes the third row.
// `longer_words`: the first two rows have sprites and light of their own, which tsr-ptbr-title-alignment-tests measures.
Problems AnimationProblems(const SpriteLayout& before, const SpriteLayout& after, const ExitGameLabels& labels, size_t& lit_frames, bool longer_words = false) {
    Problems problems;
    std::vector<Box> label;
    for (uint32_t i = 0; i < labels.region_count; ++i) label.push_back(LabelBox(labels.regions[i]));
    if (label.size() > 1 && Overlap(label[0], label[1])) problems.insert("the label's regions overlap");
    const SpriteLayout& used = longer_words ? after : before;
    for (size_t i = 0; i < used.Count(kSprites); ++i) {
        const SpriteRecord sprite = used.Sprite(i);
        if (sprite.kind != kTextured || sprite.texture != kAtlas) continue;
        const Box texels = Texels(used, sprite, labels);
        const auto taken = [&](const Box& box) { return Overlap(box, texels) && !(longer_words && box.x0 == texels.x0 && box.y0 == texels.y0); };
        if (std::ranges::any_of(label, taken)) problems.insert("the label lies on artwork the title uses");
    }
    const auto durations = [](const SpriteLayout& layout, const char* part) {
        std::vector<std::vector<int>> all;
        for (const size_t layer : layout.LayersOf(layout.Part(part))) {
            auto& own = all.emplace_back();
            for (const auto& moment : layout.Moments(layer)) own.push_back(moment.duration);
        }
        return all;
    };
    const auto timing = [](const SpriteLayout& layout, const char* part, size_t layer) {
        const size_t at = layout.At(kLayers, layout.LayersOf(layout.Part(part)).at(layer));
        return std::vector<uint8_t>(layout.bytes().begin() + std::ptrdiff_t(at + 4), layout.bytes().begin() + std::ptrdiff_t(at + 24));
    };
    for (const auto& [like, own] : {std::pair{"LOAD_GAME_P00", "EXTRA_GAME_P00"}, {"LOAD_GAME_P01", "EXTRA_GAME_P01"}}) {
        if (durations(after, own) != durations(after, like) || timing(after, own, 0) != timing(after, like, 0) || timing(after, own, 1) != timing(after, like, 1)) {
            problems.insert("the third row keeps other time than the second");
        }
        if (durations(before, like) != durations(after, like)) problems.insert("the second row's own time changed");
    }
    std::set<Box> own_rows;
    for (const size_t index : SpritesOfParts(used, {used.Part("NEW_GAME_00"), used.Part("LOAD_GAME_00")})) {
        const SpriteRecord sprite = used.Sprite(index);
        if (sprite.kind == kTextured && sprite.texture == kAtlas) own_rows.insert(Texels(used, sprite, labels));
    }
    for (const char* const part : kThreeRows) {
        for (const size_t layer : after.LayersOf(after.Part(part))) {
            for (const size_t element : after.ElementsOf(layer)) {
                for (const SpriteRecord& sprite : after.SpritesOf(element)) {
                    if (sprite.kind != kTextured || !after.Visible(sprite)) continue;
                    if (sprite.texture == kAtlas) {
                        const Box texels = Texels(after, sprite, labels);
                        if (!own_rows.contains(texels) && std::ranges::none_of(label, [&](const Box& box) { return Inside(texels, box); })) {
                            problems.insert("a frame shows text of another row or language");
                        }
                    } else if (DrawingOf(before, before.Sprite(sprite.index)) != DrawingOf(after, sprite)) {
                        problems.insert("other artwork of the three-row menu changed");
                    }
                }
            }
        }
    }
    for (const char* const part : {"NEW_GAME_P00", "LOAD_GAME_P00", "NEW_GAME_P01", "LOAD_GAME_P01"}) {
        const auto drawings = [part](const SpriteLayout& layout) {
            std::vector<Drawing> all;
            for (const auto& moment : layout.Moments(layout.LayersOf(layout.Part(part)).at(1))) {
                for (const SpriteRecord& sprite : layout.SpritesOf(moment.element)) all.push_back(DrawingOf(layout, sprite));
            }
            return all;
        };
        if (longer_words) {
            if (durations(before, part) != durations(after, part)) problems.insert("the first two rows are written on at another time");
        } else if (drawings(before) != drawings(after)) {
            problems.insert("the first two rows are written on in another way");
        }
    }

    const std::vector<bool> outside = AroundLetters(labels.regions[0]);
    const int width = int(labels.regions[0].bw) * 4, height = int(labels.regions[0].bh) * 4;
    lit_frames = 0;
    for (const char* const part : {"EXTRA_GAME_P00", "EXTRA_GAME_P01"}) {
        for (const size_t element : after.ElementsOf(after.LayersOf(after.Part(part)).at(1))) {
            const std::vector<SpriteRecord> sprites = after.SpritesOf(element);
            if (sprites.empty() || sprites.back().kind != kTextured || !Inside(Texels(after, sprites.back(), labels), label[0])) {
                problems.insert("the label's plate is not drawn last");
                continue;
            }
            const Box plate = after.Bounds(kPositions, sprites.back().position), art = Texels(after, sprites.back(), labels);
            const double across = (art.x1 - art.x0) / (plate.x1 - plate.x0), up = (art.y1 - art.y0) / (plate.y1 - plate.y0);
            size_t lit = 0;
            for (const SpriteRecord& stroke : std::span(sprites).first(sprites.size() - 1)) {
                if (stroke.kind == kTextured) problems.insert("something besides the plate samples a texture");
                if (!after.Visible(stroke)) continue;
                ++lit;
                const Box light = after.Bounds(kPositions, stroke.position);
                const std::optional<bool> white = White(after, stroke);
                if (!Inside(light, plate) || !white || !(*white || longer_words)) {
                    problems.insert("a stroke that is not white or not on the plate");
                    continue;
                }
                const auto column = [&](double x) { return std::clamp(int(art.x0 - label[0].x0) + int(std::nearbyint((x - plate.x0) * across)), 0, width); };
                const auto line = [&](double y) { return std::clamp(int(art.y0 - label[0].y0) + int(std::nearbyint((y - plate.y0) * up)), 0, height); };
                for (int y = line(light.y0); y < line(light.y1); ++y) {
                    for (int x = column(light.x0); x < column(light.x1); ++x) {
                        if (outside[size_t(y * width + x)]) problems.insert("a stroke shows beside the letters");
                    }
                }
            }
            lit_frames += lit > 0;
        }
    }
    if (lit_frames < 10) problems.insert("the third row is not written on");
    return problems;
}
void Expect(const std::string& what, const Problems& problems) {
    const About about(what + ": " + Shown(problems));
    CHECK(problems.empty());
}

// ------------------------------------------------------------------------------ which file is a build's ---

// Written down apart from the archive tables: 1.02 and the Japanese updates bring a title layout of their own; no update
// brings title textures or another battle interface that the older one would show in its place.
bool OwnTitleLayout(const std::string& build) {
    return build == "CUSA19610-1.02" || build == "CUSA10602-1.03" || build == "CUSA10602-1.04";
}
std::string LayoutTag(std::string_view language, const std::string& build) {
    return language != "japanese" ? "" : OwnTitleLayout(build) ? "update" : "base";
}
std::string Origin(const official::Found& found) {
    return found.archive + " of " + found.layer + (found.inherited ? ", inherited from the base game" : found.update ? ", the update's own" : "");
}
Problems TitleProblems(const GameBuild& build, std::string_view language, const official::Found& layout) {
    const std::string key = BuildKey(build);
    Problems problems;
    if (layout.update != OwnTitleLayout(key)) problems.insert(layout.update ? "the layout of an update this build has not" : "the update's own layout is left out");
    const Patched patched = PatchLayout(LabelsOf(language), layout.bytes);
    if (patched.status != EXIT_GAME_PATCHED) problems.insert("Exit Game does not fit the layout");
    else if (LabelsOf(language).layouts[patched.which].tag != LayoutTag(language, key)) problems.insert("the layout of another edition");
    return problems;
}

struct Title {
    official::Found layout, textures;
};
// Read once for each build and language.
const Title& TitleOf(const GameBuild& build, std::string_view language) {
    static std::map<std::pair<std::string, std::string>, std::unique_ptr<Title>> all;
    std::unique_ptr<Title>& title = all[{BuildKey(build), std::string(language)}];
    if (!title) title = std::make_unique<Title>(Title{official::Find(build, kTitleLayout, {language}), official::Find(build, kTitleTextures, {language})});
    return *title;
}

// The report beside an image names the edition and the executable it was made of; Europe 1.01 has the USA's executable.
bool ImageIsOf(const GameBuild& build, const std::string& report) {
    const auto says = [&](const char* field, const char* value) { return report.find(std::string("\"") + field + "\": \"" + value + '"') != std::string::npos; };
    const auto made_of = [&](const char* sha256) { return says("eboot_sha256", sha256); };
    return says("title_id", build.title_id) && says("app_ver", FinishedLayer(build).app_ver) &&
           (made_of(build.eboot_sha256) || std::ranges::any_of(build.alternate_eboots, made_of));
}

void BootImages() {
    Coverage images("Boot images"), hooks("Exit Game hooks");
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string key = BuildKey(build), code = CodeBuildKey(build), boot = BootOf(key);
        const About about(key);
        if (boot.empty()) {
            images.Missing(key, "boot.bin", "not here (cache\\test-images or TSR_TEST_IMAGES)");
            hooks.Missing(key, "boot.bin", "not here");
            continue;
        }
        std::optional<Guest> guest = OpenGuest(boot);
        {
            const Proof proof(images, key, "image");
            REQUIRE(guest.has_value());
            CHECK(guest->entry < guest->size);
            CHECK(ImageIsOf(build, ReadWhole(RealImages() / key / "image.json")));
            for (const GameBuild& other : SupportedBuilds()) CHECK(&other == &build || !ImageIsOf(other, ReadWhole(RealImages() / key / "image.json")));
        }
        const Proof proof(hooks, key, "hooks");
        const std::vector<uint8_t> original = guest->bytes;
        CHECK(InstallExitGame(*guest, code.c_str()) == 1);
        CHECK(!Differences(original.data(), guest->image(), guest->size).empty());
        for (const GameBuild& other : SupportedBuilds()) { // the places of one build are never taken for another's
            if (CodeBuildKey(other) == code) continue;
            Guest wrong = *OpenGuest(boot);
            CHECK(InstallExitGame(wrong, CodeBuildKey(other).c_str()) != 1);
            CHECK(Differences(original.data(), wrong.image(), wrong.size).empty());
        }
    }
    images.Tell();
    hooks.Tell();
    CHECK(images.missing().empty() || !ImagesDemanded());
}

void Titles() {
    Coverage sprites("Title sprites"), textures("Title textures"), layouts("Title layouts");
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string key = BuildKey(build);
        std::map<std::string, std::string> origins; // where from -> the languages
        for (const TextLanguage& language : build.text_languages) {
            const std::string name(language.key);
            const About about(key + ", " + name);
            const Title& title = TitleOf(build, name);
            const ExitGameLabels& labels = LabelsOf(name);
            if (title.layout.bytes.empty()) {
                sprites.Missing(key, name, title.layout.why);
                layouts.Missing(key, name, title.layout.why);
            } else {
                origins[std::string(kTitleLayout) + " from " + Origin(title.layout)] += " " + name;
                const Patched patched = PatchLayout(labels, title.layout.bytes);
                {
                    const Proof proof(sprites, key, name);
                    Expect("the file of this build and language", TitleProblems(build, name, title.layout));
                    Expect("its records", SpriteLayout(title.layout.bytes).Sound());
                    CHECK(patched.status == EXIT_GAME_PATCHED);
                    CHECK(std::equal(patched.bytes.begin(), patched.bytes.begin() + 0x100, title.layout.bytes.begin()));
                    CHECK(PatchLayout(labels, patched.bytes).status == EXIT_GAME_ALREADY);
                    CHECK(PatchLayout(labels, patched.bytes).bytes == patched.bytes);
                }
                const Proof proof(layouts, key, name);
                REQUIRE(patched.status == EXIT_GAME_PATCHED);
                const SpriteLayout before(title.layout.bytes), after(patched.bytes);
                Expect("the menu", MenuProblems(before, after, labels));
                size_t lit = 0;
                Expect("its moments", AnimationProblems(before, after, labels, lit));
                CHECK(lit >= 10);
                for (const char* const waiting : {"title_01", "title_02"}) CHECK(!before.LayersOf(before.Part(waiting)).empty());
            }
            if (title.textures.bytes.empty()) {
                textures.Missing(key, name, title.textures.why);
                continue;
            }
            origins[std::string(kTitleTextures) + " from " + Origin(title.textures)] += " " + name;
            const Proof proof(textures, key, name);
            const Texture atlas = Atlas(TexturesOf(title.textures.bytes));
            REQUIRE(atlas.data + atlas.size <= title.textures.bytes.size());
            const std::vector<uint8_t> pixels(title.textures.bytes.begin() + std::ptrdiff_t(atlas.data), title.textures.bytes.begin() + std::ptrdiff_t(atlas.data + atlas.size));
            std::vector<uint8_t> drawn = pixels;
            CHECK(PatchAtlas(labels, atlas, drawn) == EXIT_GAME_PATCHED);
            CHECK(PatchAtlas(labels, atlas, drawn) == EXIT_GAME_ALREADY);
            std::set<size_t> own;
            for (uint32_t i = 0; i < labels.region_count; ++i) {
                const ExitGameRegion& region = labels.regions[i];
                for (uint32_t block = 0; block < region.bw * region.bh; ++block) {
                    own.insert(exit_game_tiled_offset(region.bx + block % region.bw, region.by + block / region.bw, atlas.pitch));
                }
            }
            size_t elsewhere = 0, changed = 0;
            for (size_t at = 0; at + 16 <= pixels.size(); at += 16) {
                if (!std::memcmp(&pixels[at], &drawn[at], 16)) continue;
                ++changed;
                elsewhere += !own.contains(at);
            }
            CHECK(changed > 0 && elsewhere == 0);
        }
        for (const auto& [origin, languages] : origins) std::printf("note: %s: %s:%s\n", key.c_str(), origin.c_str(), languages.c_str());
    }
    sprites.Tell();
    textures.Tell();
    layouts.Tell();
}

// The entry of the asset for the title of `language` in Brazilian Portuguese, for each language a version can replace with it.
constexpr std::pair<std::string_view, const char*> kPortuguese[] = {{"english", "ptbr-us"}, {"japanese", "ptbr-jp"}, {"schinese", "ptbr-cn"}, {"tchinese", "ptbr-tw"}};

std::vector<uint8_t> InPortuguese(std::vector<uint8_t> textures) {
    static const std::optional<localization::PicturePack> pack = [] {
        std::optional<localization::PicturePack> found;
        for (const EmbeddedFile& file : localization::ActiveVisualFiles()) {
            if (std::string_view(file.name) == "gui-title.pic") found = localization::ParsePicturePack({file.data, file.size});
        }
        return found;
    }();
    REQUIRE(pack.has_value());
    REQUIRE(localization::RedrawPicture(*pack, localization::PictureIcons::kOwn, textures));
    return textures;
}

// Exit Game on the title the translation redraws, with the layout each build really reads: base or update.
void PortugueseTitles() {
    Coverage titles("Title in Brazilian Portuguese");
    size_t builds = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string key = BuildKey(build);
        size_t here = 0;
        for (const auto& [native, entry] : kPortuguese) {
            if (std::ranges::none_of(build.text_languages, [&](const TextLanguage& language) { return language.key == native; })) continue;
            ++here;
            const About about(key + ", " + entry);
            const Title& title = TitleOf(build, native);
            if (title.layout.bytes.empty() || title.textures.bytes.empty()) {
                titles.Missing(key, entry, title.layout.bytes.empty() ? title.layout.why : title.textures.why);
                continue;
            }
            const Proof proof(titles, key, entry);
            const ExitGameLabels& labels = LabelsOf(entry);
            const Patched patched = PatchLayout(labels, title.layout.bytes);
            REQUIRE(patched.status == EXIT_GAME_PATCHED);
            CHECK(labels.layouts[patched.which].tag == LayoutTag(native, key));
            CHECK(PatchLayout(labels, patched.bytes).status == EXIT_GAME_ALREADY);
            const SpriteLayout before(title.layout.bytes), after(patched.bytes);
            Expect("the menu", MenuProblems(before, after, labels, true));
            size_t lit = 0;
            Expect("its moments", AnimationProblems(before, after, labels, lit, true));

            const Texture atlas = Atlas(TexturesOf(title.textures.bytes));
            const auto pixels = [&](const std::vector<uint8_t>& file) {
                return std::vector<uint8_t>(file.begin() + std::ptrdiff_t(atlas.data), file.begin() + std::ptrdiff_t(atlas.data + atlas.size));
            };
            std::vector<uint8_t> own = pixels(title.textures.bytes), redrawn = pixels(InPortuguese(title.textures.bytes));
            CHECK(PatchAtlas(labels, atlas, own) == EXIT_GAME_OTHER); // the original title keeps its own label
            CHECK(PatchAtlas(labels, atlas, redrawn) == EXIT_GAME_PATCHED);
            CHECK(PatchAtlas(labels, atlas, redrawn) == EXIT_GAME_ALREADY);
        }
        CHECK(here > 0);
        builds += here > 0;
    }
    CHECK(builds == SupportedBuilds().size());
    titles.Tell();
}

void Battles() {
    Coverage battles("Battle interface");
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string key = BuildKey(build);
        for (const TextLanguage& language : build.text_languages) {
            const std::string name(language.key);
            const About about(key + ", " + name);
            const official::Found found = official::Find(build, kBattle, {name});
            if (found.bytes.empty()) {
                battles.Missing(key, name, found.why);
                continue;
            }
            const Proof proof(battles, key, name);
            const SpriteLayout layout(found.bytes);
            Expect("its records", layout.Sound());
            // The dark frame around the city: only flat sprites, so it can be drawn wider.
            size_t flat = 0, pictures = 0;
            for (const size_t layer : layout.LayersOf(layout.Part("BLACK_FRAME"))) {
                for (const size_t element : layout.ElementsOf(layer)) {
                    for (const SpriteRecord& sprite : layout.SpritesOf(element)) ++(sprite.kind & 4 ? flat : pictures);
                }
            }
            CHECK(flat > 0 && pictures == 0);
        }
    }
    battles.Tell();
}

// ------------------------------------------------------------------------------ counterproofs ---

const GameBuild* BuildNamed(std::string_view key) {
    const auto found = std::ranges::find_if(SupportedBuilds(), [&](const GameBuild& build) { return BuildKey(build) == key; });
    return found == SupportedBuilds().end() ? nullptr : &*found;
}
// The title of a build, or nothing, told once.
const Title* TitleHere(std::string_view build, std::string_view language) {
    const Title& title = TitleOf(*BuildNamed(build), language);
    if (!title.layout.bytes.empty() && !title.textures.bytes.empty()) return &title;
    Skip(std::string(build) + ": " + (title.layout.why.empty() ? title.textures.why : title.layout.why));
    return nullptr;
}

void WrongFiles() {
    struct Pair {
        const char *build, *language, *other;
        std::string_view wrong; // what a build must not take
    };
    for (const Pair& pair : {Pair{"CUSA10602-1.04", "japanese", "CUSA10602-1.00", "the update's own layout is left out"},
                             {"CUSA10602-1.03", "japanese", "CUSA10602-1.00", "the layout of another edition"},
                             {"CUSA10602-1.00", "japanese", "CUSA10602-1.04", "the layout of an update this build has not"},
                             {"CUSA19610-1.02", "english", "CUSA19610-1.00", "the update's own layout is left out"},
                             {"CUSA19620-1.01", "english", "CUSA19610-1.02", "the layout of an update this build has not"}}) {
        const About about(std::string(pair.build) + " with the file of " + pair.other);
        const Title *own = TitleHere(pair.build, pair.language), *other = TitleHere(pair.other, pair.language);
        if (!own || !other) continue;
        CHECK(TitleProblems(*BuildNamed(pair.build), pair.language, own->layout).empty());
        CHECK(TitleProblems(*BuildNamed(pair.build), pair.language, other->layout).contains(std::string(pair.wrong)));
    }
    for (const char* const key : {"CUSA19610-1.02", "CUSA10602-1.03", "CUSA10602-1.04"}) { // a reader that forgets the update
        const About about(std::string(key) + " without its update");
        const GameBuild& build = *BuildNamed(key);
        const std::string_view language = build.text_languages.front().key;
        const official::Found forgotten = official::Find(build, kTitleLayout, {language, true});
        if (forgotten.bytes.empty()) {
            Skip(std::string(key) + ": " + forgotten.why);
            continue;
        }
        CHECK(!forgotten.update && TitleProblems(build, language, forgotten).contains("the update's own layout is left out"));
    }
}

void WrongLanguage() {
    for (const auto& [build, language, others] : {std::tuple{"CUSA19610-1.00", "english", std::vector{"french", "german", "italian", "spanish", "japanese"}},
                                                  {"CUSA18093-1.00", "tchinese", std::vector{"schinese", "english", "japanese"}},
                                                  {"CUSA10602-1.00", "japanese", std::vector{"english", "tchinese"}}}) {
        const About about(std::string(build) + ", " + language);
        const Title* const title = TitleHere(build, language);
        if (!title) continue;
        const Texture atlas = Atlas(TexturesOf(title->textures.bytes));
        const std::vector<uint8_t> pixels(title->textures.bytes.begin() + std::ptrdiff_t(atlas.data), title->textures.bytes.begin() + std::ptrdiff_t(atlas.data + atlas.size));
        const std::vector<uint8_t> own = PatchLayout(LabelsOf(language), title->layout.bytes).bytes;
        for (const char* const other : others) {
            const About about_other(other);
            std::vector<uint8_t> touched = pixels;
            CHECK(PatchAtlas(LabelsOf(other), atlas, touched) == EXIT_GAME_OTHER && touched == pixels);
            // Layouts can have the same records in two languages: then the edits are the same ones.
            const Patched patched = PatchLayout(LabelsOf(other), title->layout.bytes);
            CHECK(patched.bytes == title->layout.bytes || patched.bytes == own);
        }
    }
}

void DamagedFiles() {
    const Title* const title = TitleHere("CUSA19610-1.00", "english");
    if (!title) return;
    const ExitGameLabels& labels = LabelsOf("english");
    const ExitGameLayout& edits = labels.layouts[0];
    const uint32_t record = edits.sections[edits.edits[0]] + uint32_t(edits.edits[4] | edits.edits[5] << 8 | edits.edits[6] << 16 | edits.edits[7] << 24);
    std::vector<uint8_t> layout = title->layout.bytes;
    layout.at(record) ^= 1;
    const Patched refused = PatchLayout(labels, layout);
    CHECK(refused.status == EXIT_GAME_MISMATCH && refused.bytes == layout);
    layout = title->layout.bytes;
    layout[kTableOffsets] ^= 8; // a table somewhere else
    CHECK(PatchLayout(labels, layout).status == EXIT_GAME_OTHER);

    Texture atlas = Atlas(TexturesOf(title->textures.bytes));
    const std::vector<uint8_t> pixels(title->textures.bytes.begin() + std::ptrdiff_t(atlas.data), title->textures.bytes.begin() + std::ptrdiff_t(atlas.data + atlas.size));
    std::vector<uint8_t> damaged = pixels;
    damaged[exit_game_tiled_offset(labels.regions[0].bx + 1, labels.regions[0].by + 1, atlas.pitch)] ^= 1;
    const std::vector<uint8_t> before = damaged;
    CHECK(PatchAtlas(labels, atlas, damaged) == EXIT_GAME_MISMATCH && damaged == before);
    atlas.pitch *= 2;
    CHECK(PatchAtlas(labels, atlas, damaged) == EXIT_GAME_OTHER && damaged == before);

    std::vector<uint8_t> cut(title->layout.bytes.begin(), title->layout.bytes.begin() + 0x1000);
    CHECK(SpriteLayout::Refusal(cut) == "the tables are in the file");
    CHECK(SpriteLayout::Refusal(title->layout.bytes).empty());
}

// The checks of the menu see a third row that is not there, on another row, in another place or with old text.
void MenuDefects() {
    const Title* const title = TitleHere("CUSA19610-1.00", "english");
    if (!title) return;
    const ExitGameLabels& labels = LabelsOf("english");
    const SpriteLayout before(title->layout.bytes);
    const std::vector<uint8_t> good = PatchLayout(labels, title->layout.bytes).bytes;
    size_t lit = 0;
    CHECK(MenuProblems(before, SpriteLayout(good), labels).empty() && AnimationProblems(before, SpriteLayout(good), labels, lit).empty());
    CHECK(!MenuProblems(before, before, labels).empty()); // without the port's edits
    CHECK(!AnimationProblems(before, before, labels, lit).empty());

    const SpriteLayout after(good);
    const Drawn third = [&] {
        for (const auto& frame : FramesOf(after, "NEW_GAME_P00", 0)) {
            for (const Drawn& drawn : frame) {
                if (std::abs(drawn.uv.x0 - labels.regions[0].bx * 4.0 / labels.width) < 1e-6 || std::abs(drawn.uv.x0 - labels.regions[1].bx * 4.0 / labels.width) < 1e-6) return drawn;
            }
        }
        throw Unprepared("the third row is drawn");
    }();
    const auto changed = [&](size_t at, float by) {
        std::vector<uint8_t> bytes = good;
        for (size_t point = 0; point < 6; ++point) {
            float value;
            std::memcpy(&value, &bytes[at + 8 * point], 4);
            value += by;
            std::memcpy(&bytes[at + 8 * point], &value, 4);
        }
        return bytes;
    };
    const SpriteLayout lower(changed(after.At(kPositions, third.sprite.position) + 4, 9)), other_text(changed(after.At(kUvs, size_t(third.sprite.uv)), -0.05f));
    CHECK(!MenuProblems(before, lower, labels).empty());
    CHECK(!MenuProblems(before, other_text, labels).empty() && !AnimationProblems(before, other_text, labels, lit).empty());
    std::vector<uint8_t> longer = good;
    ++longer[after.At(kKeyframes, size_t(after.Value<uint16_t>(after.At(kLayers, after.LayersOf(after.Part("EXTRA_GAME_P00")).at(0))))) + 6];
    CHECK(AnimationProblems(before, SpriteLayout(longer), labels, lit).contains("the third row keeps other time than the second"));
}

// The prompt's light may grow on its plate and the menu's has to stay on its own; each other change is told with its place.
void PortugueseTitleDefects() {
    const Title* const title = TitleHere("CUSA19610-1.00", "english");
    if (!title) return;
    const ExitGameLabels& labels = LabelsOf("ptbr-us");
    const SpriteLayout before(title->layout.bytes);
    const Patched patched = PatchLayout(labels, title->layout.bytes);
    REQUIRE(patched.status == EXIT_GAME_PATCHED);
    const std::vector<uint8_t>& good = patched.bytes;
    const SpriteLayout after(good);
    CHECK(MenuProblems(before, after, labels, true).empty());
    CHECK(!MenuProblems(before, after, labels).empty()); // a title in a language of the game has the same light as before

    const auto drawn_by = [&](std::initializer_list<const char*> parts, const auto& wanted) {
        std::set<size_t> numbers;
        for (const char* const part : parts) numbers.insert(before.Part(part));
        for (const size_t index : SpritesOfParts(before, numbers)) {
            if (wanted(before.Sprite(index))) return before.Sprite(index);
        }
        throw Unprepared("the title draws such a sprite");
    };
    const SpriteRecord light = drawn_by({"title_00", "title_02"}, [&](const SpriteRecord& sprite) {
        return sprite.kind != kTextured && before.Visible(sprite) && before.Points(kPositions, sprite.position) != after.Points(kPositions, sprite.position);
    });
    const SpriteRecord menu_light = [&] {
        for (const SpriteRecord& sprite : after.SpritesOf(after.Moments(after.LayersOf(after.Part("LOAD_GAME_01")).at(1)).at(0).element)) {
            if (sprite.kind != kTextured && after.Visible(sprite)) return sprite;
        }
        throw Unprepared("Load Game has light when it is chosen");
    }();
    const size_t written = after.Moments(after.LayersOf(after.Part("NEW_GAME_00")).at(1)).at(4).element;
    const SpriteRecord elsewhere = drawn_by({"title_01"}, [&](const SpriteRecord& sprite) { return sprite.kind != kTextured; });
    const size_t frame = before.Value<uint16_t>(before.At(kLayers, before.LayersOf(before.Part("NEW_GAME_00")).at(0)));

    const auto scaled = [&](const SpriteRecord& sprite, float by) { // around its first corner
        std::vector<uint8_t> bytes = good;
        Quad quad = before.Points(kPositions, sprite.position);
        for (size_t at = 0; at < quad.size(); at += 2) quad[at] = quad[2] + (quad[at] - quad[2]) * by;
        std::memcpy(&bytes[before.At(kPositions, sprite.position)], quad.data(), sizeof(quad));
        return bytes;
    };
    const auto moved = [&](Table table, size_t index, float by) {
        std::vector<uint8_t> bytes = good;
        Quad quad = after.Points(table, index);
        for (size_t at = 0; at < quad.size(); at += 2) quad[at] += by;
        std::memcpy(&bytes[before.At(table, index)], quad.data(), sizeof(quad));
        return bytes;
    };
    const auto raised = [&](Table table, size_t index, size_t offset) {
        std::vector<uint8_t> bytes = good;
        ++bytes[before.At(table, index) + offset];
        return bytes;
    };
    const auto told = [&](const char* what, const std::vector<uint8_t>& bytes, Table table, size_t index) {
        const Problems problems = MenuProblems(before, SpriteLayout(bytes), labels, true);
        const About about(std::string(what) + ": " + Shown(problems));
        const std::string place = std::string(kTableNames[table]) + " " + std::to_string(index) + ", byte ";
        CHECK(std::ranges::any_of(problems, [&](const std::string& problem) { return problem.find(place) != std::string::npos && problem.find(": expected ") != std::string::npos; }));
    };
    told("light that shrank", scaled(light, 0.5f), kPositions, light.position);
    told("light past its plate", scaled(light, 1000), kPositions, light.position);
    const auto light_told = [&](const std::string& what, const std::vector<uint8_t>& bytes) {
        const Problems problems = MenuProblems(before, SpriteLayout(bytes), labels, true);
        const About about(what + ": " + Shown(problems));
        CHECK(std::ranges::any_of(problems, [](const std::string& problem) { return problem.starts_with("light that is not on its letter"); }));
    };
    // By 100 it lies on another letter of the same plate, by 1000 on none.
    for (const float by : {0.1f, 1.f, -7.f, 100.f, -100.f, 1000.f}) light_told("light moved by " + std::to_string(by), moved(kPositions, menu_light.position, by));
    for (const char* const part : {"NEW_GAME_00", "LOAD_GAME_00", "NEW_GAME_P00", "LOAD_GAME_P00", "EXTRA_GAME_P00", "NEW_GAME_01", "LOAD_GAME_P01", "EXTRA_GAME_P01"}) {
        const About about(part);
        const auto moments = after.Moments(after.LayersOf(after.Part(part)).at(1));
        const size_t element = moments.at(moments.size() / 2).element;
        const std::vector<SpriteRecord> sprites = after.SpritesOf(element);
        const auto lit = std::ranges::find_if(sprites, [&](const SpriteRecord& sprite) { return sprite.kind != kTextured && after.Visible(sprite); });
        REQUIRE(lit != sprites.end() && sprites.size() > 4);
        light_told("a stroke moved to another letter", moved(kPositions, lit->position, 100));
        const SpriteRecord& other = sprites[lit == sprites.begin() ? 1 : 0];
        std::vector<uint8_t> bytes = good;
        std::memcpy(&bytes[after.At(kSprites, lit->index) + 16], &other.position, sizeof(other.position));
        light_told("a stroke with the place of another", bytes);
        bytes = good;
        const uint32_t first = uint32_t(sprites[1].index);
        const uint16_t count = uint16_t(sprites.size() - 1);
        std::memcpy(&bytes[after.At(kElements, element) + 16], &first, sizeof(first));
        std::memcpy(&bytes[after.At(kElements, element) + 22], &count, sizeof(count));
        light_told("a moment with a stroke less", bytes);
    }
    told("a frame of the menu with other sprites", raised(kElements, written, 16), kElements, written);
    told("light of another colour", raised(kSprites, light.index, 14), kSprites, light.index);
    told("a colour that changed", raised(kColours, size_t(light.colour), 0), kColours, size_t(light.colour));
    told("a moment with another time", raised(kKeyframes, frame, 6), kKeyframes, frame);
    told("a flat sprite that moved in another part", moved(kPositions, elsewhere.position, 0.5f), kPositions, elsewhere.position);
    if (before.Visible(elsewhere)) told("one that grew in another part", scaled(elsewhere, 1.5f), kPositions, elsewhere.position);
}

void MissingFiles() {
    for (const GameBuild& build : SupportedBuilds()) {
        const official::Found found = official::Find(build, "GUI/not-a-file.mbs");
        CHECK(found.bytes.empty() && !found.why.empty());
    }
    Coverage coverage("missing");
    coverage.Missing(BuildKey(SupportedBuilds().front()), "title", "not here");
    CHECK(coverage.Proved() == 0 && !coverage.missing().empty());
}

// Only builds of the catalog count, each once, and only with checks that ran and held in every part.
void HonestCount() {
    const std::string first = BuildKey(SupportedBuilds()[0]), second = BuildKey(SupportedBuilds()[1]);
    Coverage coverage("made-up");
    for (int i = 0; i < 9; ++i) coverage.Part(first, "english", 5, 0);
    CHECK(coverage.Proved() == 1);
    coverage.Part(second, "english", 0, 0); // the file was there, nothing was checked
    CHECK(coverage.Proved() == 1);
    coverage.Part(second, "english", 5, 0);
    CHECK(coverage.Proved() == 2);
    coverage.Part(second, "french", 5, 1);
    CHECK(coverage.Proved() == 1);
    coverage.Part("CUSA99999-1.00", "english", 5, 0);
    CHECK(coverage.Proved() == 1);
    coverage.Missing(first, "german", "not here");
    CHECK(coverage.Proved() == 0);
    CHECK(SupportedBuilds().size() == 9 && BuildNamed("CUSA19620-1.01") && BuildNamed("CUSA19610-1.01") && BuildNamed("CUSA19620-1.01") != BuildNamed("CUSA19610-1.01"));
}

constexpr Scenario kScenarios[] = {
    {920, "the nine boot images and the places of Exit Game in each, none taken for another's", BootImages},
    {921, "the title of every build in every language: its own files, Exit Game third, nothing else changed", Titles},
    {929, "the title of every build in Brazilian Portuguese: its redrawn words, its layout of base or update, Exit Game third", PortugueseTitles},
    {922, "the battle interface of every build in every language", Battles},
    {923, "counterproof: the file of another build, the wrong base, an update left out", WrongFiles},
    {924, "counterproof: the label of another language", WrongLanguage},
    {925, "counterproof: a layout or an atlas that is not the expected one", DamagedFiles},
    {926, "counterproof: a third row that is missing, misplaced, with old text or another time", MenuDefects},
    {918, "counterproof: the title in Brazilian Portuguese with a change that is not of its words or their light, or light that is not on its letter", PortugueseTitleDefects},
    {927, "counterproof: a file that is not here", MissingFiles},
    {928, "counterproof: builds counted without a proof of their own", HonestCount},
};

} // namespace

int main(int argc, char** argv) {
    return RunAnnounced<kScenarios>("Exit Game editions", argc, argv);
}
