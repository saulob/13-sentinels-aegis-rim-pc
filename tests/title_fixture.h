// The title's layout as the game has it in memory, made here: the painting's own grid (where each tile lies and which part of
// the atlas it shows, no art) with made-up layers around it, and the frame drawn from what a graphics card is given of it.
#pragma once

#include "guest_card.h"
#include "title_art.h"
#include "ultrawide_scene_rules.h"

#include "host_memory.h"

#include <functional>

namespace title {

using namespace scene;

inline constexpr size_t kSpriteBytes = 20, kQuadBytes = 48, kColourBytes = 24, kElementBytes = 28;
enum Element : size_t { kVeil, kPainting, kLeftRubble, kRightRubble, kClouds, kLettering, kParticles, kSlope, kPole, kGlow, kElements };
inline constexpr uint8_t kTextured = 1, kPlain = 4, kBlended = 0, kAdditive = 1, kSolid = 3;
inline constexpr size_t kTablesAt = 0xb0;
inline constexpr size_t kTransformBytes = 36, kKeyBytes = 32, kLayerBytes = 24;

struct Sprite {
    float x0, y0, x1, y1; // layout units
    float u0, v0, u1, v1; // the texture area; u0 belongs to x0
    uint8_t texture = 0, kind = kTextured;
    std::array<uint8_t, 4> colour{0xff, 0xff, 0xff, 0xff};
    bool light = false; // added to what is behind it
};
using Sprites = std::vector<std::vector<Sprite>>;

// Positions in half units, areas in 1/4096 of the atlas: x0 x1 y0 y1 u0 u1 v0 v1.
inline constexpr int kTiles[15][8] = {
    {-1100, -592, -619, -111, 4, 1020, 4, 1020},        {-592, -84, -619, -111, 1028, 2044, 4, 1020},
    {-84, 424, -619, -111, 4, 1020, 1028, 2044},        {424, 932, -619, -111, 1028, 2044, 1028, 2044},
    {931, 1099, -619, -111, 3388, 3724, 2052, 3068},    {-1100, -592, -111, 397, 2052, 3068, 4, 1020},
    {-592, -84, -111, 397, 2052, 3068, 1028, 2044},     {-84, 424, -111, 397, 3076, 4092, 4, 1020},
    {424, 932, -111, 397, 3076, 4092, 1028, 2044},      {931, 1099, -111, 397, 3732, 4068, 2052, 3068},
    {-1100, -592, 396, 618, 4, 1020, 3044, 3488},       {-592, -84, 396, 618, 1028, 2044, 2692, 3136},
    {-84, 424, 396, 618, 2052, 3068, 2400, 2844},       {423, 931, 396, 618, 4, 1020, 3496, 3940},
    {931, 1099, 396, 618, 3388, 3724, 3076, 3520}};

inline std::vector<Sprite> Painting() {
    std::vector<Sprite> sprites;
    for (const auto& t : kTiles) {
        sprites.push_back({t[0] / 2.f, t[2] / 2.f, t[1] / 2.f, t[3] / 2.f, t[4] / 4096.f, t[6] / 4096.f, t[5] / 4096.f, t[7] / 4096.f});
    }
    return sprites;
}
// A sprite of the rubble by its texels, as the game's files name it.
inline Sprite Rubble(std::array<float, 4> at, std::array<float, 4> texels, uint8_t texture) {
    const float size = texture == 3 ? 2048 : 4096;
    return {at[0], at[1], at[2], at[3], texels[0] / size, texels[1] / size, texels[2] / size, texels[3] / size, texture};
}
inline Sprites Layers() {
    Sprites layers(kElements);
    layers[kVeil] = {{-480, -270, 480, 270, 0, 0, 0, 0, 0, kPlain, {0, 0, 0, 0xff}}};
    layers[kPainting] = Painting();
    layers[kLeftRubble] = {Rubble({-660, 151.5f, -459, 309.5f}, {1028, 2052, 1832, 2684}, 0),
                           {-500, 200, -440, 300, 0.5f, 0.5f, 0.55f, 0.6f, 2},      // not at the cut
                           {-661, 100, -620, 140, 0, 0, 0.04f, 0.04f, 2, kPlain}};    // flat
    layers[kRightRubble] = {Rubble({460.5f, 63.5f, 660.5f, 309.5f}, {4, 2052, 804, 3036}, 0),
                            Rubble({613.5f, 224, 661.5f, 311}, {412, 3128, 604, 3476}, 2),
                            Rubble({510.2f, -152.8f, 664.2f, -139.8f}, {800, 2680, 1416, 2732}, 2)};
    layers[kSlope] = {Rubble({-660, 195, -563, 310}, {2616, 3144, 3004, 3604}, 0)};
    layers[kPole] = {Rubble({-661, 152, -628, 241}, {564, 932, 696, 1288}, 3)};
    layers[kGlow] = {{-554, 40, 554, 158, 0, 620 / 2048.f, 1108 / 2048.f, 1092 / 2048.f, 1, kTextured, {0xff, 128, 64, 48}, true}};
    layers[kClouds] = {{-661, -300, 662, -200, 0, 0, 1, 0.1f, 1, kTextured, {0xff, 0xff, 0xff, 48}}};
    layers[kLettering] = {{-100, -230, 100, -180, 0, 0, 0.2f, 0.05f, 4},       // the logo
                     {-80, 200, 80, 220, 0.3f, 0, 0.5f, 0.05f, 4},        // Press Any Button
                     {-661, 0, -640, 20, 0.6f, 0, 0.62f, 0.02f, 4}};      // text that happens to reach the cut
    layers[kParticles] = {{-60, -45, 60, 45, 0, 0, 0.01f, 0.01f, 5}};          // 75 from its middle to a corner
    return layers;
}

// The way of a petal: a keyframe every few frames, each with its own transform unless `transform` names a shared one.
struct Key {
    size_t element;
    float x, y, scale;
    uint8_t opacity;
    int transform = -1;
};
using Paths = std::vector<std::vector<Key>>;
inline std::vector<Key> Petal(float from, float to, int keys, uint8_t opacity = 0x96, float scale = 0.2f) {
    std::vector<Key> path;
    for (int k = 0; k < keys; ++k) path.push_back({kParticles, from + (to - from) * k / (keys - 1), 40, scale, opacity});
    return path;
}
inline Paths Petals() { return {Petal(-560, 540, 45), Petal(-40, 540, 45, 0xff)}; }

inline int Readable(const void* start, uint64_t size) {
    const uintptr_t at = reinterpret_cast<uintptr_t>(start);
    return start && host_memory_readable(at, at + size);
}

inline TitleArtResult ShowWith(uint8_t* file, const uint8_t* element, int canvas, TitleArtReadable readable, uint64_t (*reads)(void) = nullptr) {
    const TitleArtMemory memory{readable, card::Drawable, card::Take, reads};
    return title_art_show(file, element, canvas, &memory);
}

// A sprite file in the guest's memory with its tables in the order the game's files have them.
class Layout {
public:
    explicit Layout(const Sprites& elements = Layers(), uint8_t version = 7, const char* name = "title.mbs", const Paths& paths = Petals())
        : version_(version) {
        size_t sprites = 0;
        for (const auto& element : elements) sprites += element.size();
        size_t keys = 0;
        for (const auto& path : paths) keys += path.size();
        const size_t sizes[11] = {sprites * kColourBytes, sprites * kQuadBytes, sprites * kQuadBytes, 16, sprites * kSpriteBytes,
                                  16, elements.size() * kElementBytes, (keys + 1) * kTransformBytes, (keys + 1) * kKeyBytes, 48,
                                  (paths.size() + 1) * kLayerBytes};
        std::array<size_t, 11> offsets{};
        size_t size = (kTablesAt + sizeof(offsets) + 15) & ~size_t(15); // past the last table's address, at 0x100
        for (size_t k = 0; k < 11; ++k) {
            offsets[k] = size;
            size += (sizes[k] + 15) & ~size_t(15);
        }
        bytes_.assign((size + 7) / 8, 0);
        uint8_t* const file = this->file();
        std::memcpy(file, "FMBS", 4);
        file[0x12] = version;
        std::memcpy(file + 0x80, name, std::strlen(name) + 1);
        for (size_t k = 0; k < 11; ++k) Put<uint64_t>(0xb0 + 8 * k, reinterpret_cast<uint64_t>(file + offsets[k]));
        Put<uint32_t>(0x50, uint32_t(sprites));
        for (const size_t place : {size_t(0x54), size_t(version == 8 ? 0x58 : 0x56), size_t(version == 8 ? 0x5c : 0x58)}) {
            if (version == 8) Put<uint32_t>(place, uint32_t(sprites));
            else Put<uint16_t>(place, uint16_t(sprites));
        }
        Put<uint16_t>(version == 8 ? 0x6a : 0x62, uint16_t(elements.size()));
        uint32_t index = 0;
        for (size_t e = 0; e < elements.size(); ++e) {
            std::array<float, 4> bounds{0, 0, 0, 0};
            uint8_t* const element = Table(6) + e * kElementBytes;
            const uint32_t first = index;
            for (const Sprite& sprite : elements[e]) {
                bounds = {std::min(bounds[0], sprite.x0), std::min(bounds[1], sprite.y0), std::max(bounds[2], sprite.x1),
                          std::max(bounds[3], sprite.y1)};
                Add(sprite, index++);
            }
            const uint16_t count = uint16_t(index - first);
            const uint32_t flags = 0x40001;
            std::memcpy(element, bounds.data(), 16);
            std::memcpy(element + 16, &first, 4);
            std::memcpy(element + 22, &count, 2);
            std::memcpy(element + 24, &flags, 4);
        }
        originals_ = index;
        AddPaths(paths, keys);
    }
    Layout(const Layout&) = delete;
    Layout& operator=(const Layout&) = delete;

    uint8_t* file() { return reinterpret_cast<uint8_t*>(bytes_.data()); }
    const uint8_t* file() const { return reinterpret_cast<const uint8_t*>(bytes_.data()); }
    uint8_t* Table(int section) const {
        uint64_t at;
        std::memcpy(&at, file() + 0xb0 + 8 * section, 8);
        return reinterpret_cast<uint8_t*>(at);
    }
    void SetTable(int section, const uint8_t* table) { Put<uint64_t>(0xb0 + 8 * section, reinterpret_cast<uint64_t>(table)); }
    uint8_t* Element(size_t e) const { return Table(6) + e * kElementBytes; }
    uint32_t First(size_t e) const { return Read<uint32_t>(Element(e) + 16); }
    uint16_t Count(size_t e) const { return Read<uint16_t>(Element(e) + 22); }
    uint8_t* SpriteAt(uint32_t i) const { return Table(4) + i * kSpriteBytes; }
    uint32_t SpriteCount() const { return Read<uint32_t>(file() + 0x50); }
    uint32_t originals() const { return originals_; }
    uint8_t* Transform(size_t i) const { return Table(7) + i * kTransformBytes; }
    uint8_t* KeyAt(size_t i) const { return Table(8) + i * kKeyBytes; }
    int Opacity(size_t i) const { return Transform(i)[35]; }
    uint8_t version() const { return version_; }
    TitleArtResult Show(int canvas, size_t element = kPainting) { return ShowWith(file(), Element(element), canvas, Readable); }
    // As in the game, where the video core tells what it was given.
    TitleArtResult ShowCounted(int canvas) { return ShowWith(file(), Element(kPainting), canvas, Readable, runtime_memory_port_reads); }
    std::vector<uint8_t> Bytes() const { return {file(), file() + bytes_.size() * 8}; }

    template <typename T> static T Read(const uint8_t* at) {
        T value;
        std::memcpy(&value, at, sizeof(T));
        return value;
    }
    template <typename T> void Put(size_t at, T value) { std::memcpy(file() + at, &value, sizeof(T)); }

private:
    void AddPaths(const Paths& paths, size_t keys) {
        Put<uint16_t>(version_ == 8 ? 0x66 : 0x5e, uint16_t(keys));
        Put<uint16_t>(version_ == 8 ? 0x68 : 0x60, uint16_t(keys));
        Put<uint16_t>(version_ == 8 ? 0x6e : 0x66, uint16_t(paths.size()));
        size_t next = 0;
        for (size_t p = 0; p < paths.size(); ++p) {
            const uint16_t range[2] = {uint16_t(next), uint16_t(paths[p].size())};
            std::memcpy(Table(10) + p * kLayerBytes, range, sizeof(range));
            for (const Key& key : paths[p]) {
                const uint32_t element = uint32_t(key.element);
                const uint16_t transform = uint16_t(key.transform < 0 ? int(next) : key.transform);
                const float moved[8] = {key.x, key.y, 0, 0, 0, 0, key.scale, key.scale};
                std::memcpy(Transform(next), moved, sizeof(moved));
                std::memset(Transform(next) + 32, 0xff, 3);
                Transform(next)[35] = key.opacity;
                std::memcpy(KeyAt(next), &element, 4);
                std::memcpy(KeyAt(next) + 4, &transform, 2);
                ++next;
            }
        }
    }
    void Add(const Sprite& sprite, uint32_t index) {
        uint8_t* const record = Table(4) + index * kSpriteBytes;
        const uint16_t own = uint16_t(index);
        record[5] = sprite.kind;
        record[6] = sprite.light ? kAdditive : sprite.kind == kTextured && sprite.texture == 0 ? kSolid : kBlended;
        record[7] = sprite.texture;
        std::memcpy(record + 12, &own, 2);
        std::memcpy(record + 14, &own, 2);
        std::memcpy(record + 16, &index, 4);
        for (const auto& [table, box] : {std::pair<int, std::array<float, 4>>{2, {sprite.x0, sprite.y0, sprite.x1, sprite.y1}},
                                         std::pair<int, std::array<float, 4>>{1, {sprite.u0, sprite.v0, sprite.u1, sprite.v1}}}) {
            const auto& [a, b, c, d] = box;
            const std::array<float, 12> points{(a + c) / 2, (b + d) / 2, a, b, a, d, c, d, c, b, a, b};
            std::memcpy(Table(table) + index * kQuadBytes, points.data(), kQuadBytes);
        }
        for (size_t point = 0; point < 6; ++point) std::memcpy(Table(0) + index * kColourBytes + 4 * point, sprite.colour.data(), 4);
    }
    card::Words bytes_;
    uint8_t version_;
    uint32_t originals_ = 0;
};

// The copies a test made are freed when it ends, with every layout that pointed at them.
struct Fresh {
    Fresh() { Forget(); }
    ~Fresh() { Forget(); }
    static void Forget() {
        title_art_reset();
        card::Recycle();
        card::Connect();
    }
};

// The canvas units across a picture of this size, as the hooks take it.
inline int CanvasWidth(TsrSize target) {
    return IsWide(target) ? int(std::lround(1080.0 * target.width / target.height)) : 1920;
}

// ---------------------------------------------------------------- the frame, drawn without a GPU ---

// Where a layer of the waiting title stands: canvas = layout * scale + place.
struct Placed {
    size_t element;
    float sx, sy, tx, ty;
};
inline constexpr float kScale = 1.76f; // the later title layouts draw the painting at 0.88 of the canvas's two units
inline constexpr float kRubbleAt = 194; // which puts the left cut 8 units outside 16:9, and the right one far outside
inline std::vector<Placed> WaitingTitle() {
    std::vector<Placed> placed{{kPainting, kScale, kScale, 2, 0}};
    for (const size_t rubble : {size_t(kLeftRubble), size_t(kRightRubble), size_t(kSlope), size_t(kPole)})
        placed.push_back({rubble, kScale, kScale, kRubbleAt, 0});
    placed.insert(placed.end(), {{kClouds, kScale, kScale, 0, 0}, {kParticles, 0.4f, 0.4f, 300, -400}, {kLettering, kScale, kScale, 0, 0}});
    return placed;
}
// The opening pans the painting by little and the rubble by much; `gone` is how far of it is over, 0 to 1.
inline std::vector<Placed> OpeningTitle(float gone) {
    std::vector<Placed> placed{{kPainting, 2, 2, -18 + 78 * gone, -78}};
    const std::pair<size_t, float> rubble[] = {{kLeftRubble, -180.f}, {kRightRubble, 0.f}, {kSlope, -240.f}, {kPole, -360.f}};
    for (const auto& [element, from] : rubble) placed.push_back({element, 2, 2, from + (360 - from) * gone, -78});
    return placed;
}

struct Quad {
    std::array<std::array<float, 2>, 4> at, uv; // top left, bottom left, bottom right, top right
    std::array<std::array<uint8_t, 4>, 4> colour;
    uint8_t texture;
    size_t element;
    bool added;
    bool solid; // drawn without looking at its alpha
    bool light; // added to what is behind it
};
// The six vertices of a sprite, as the card has them.
struct Vertices {
    std::array<float, 12> points{}, areas{};
    std::array<uint8_t, 24> colours{};
};
using Fetch = std::function<Vertices(const uint8_t* file, const uint8_t* sprite)>;
// By the addresses the game makes: 16-bit numbers of records of the tables the file points at.
inline Vertices ByAddress(const uint8_t* file, const uint8_t* sprite) {
    const auto record = [&](int section, size_t field, size_t size) {
        uint64_t table;
        uint16_t number;
        std::memcpy(&table, file + 0xb0 + 8 * section, 8);
        std::memcpy(&number, sprite + field, 2);
        return table + number * size;
    };
    Vertices given;
    card::Given(record(2, 16, kQuadBytes), given.points.data(), kQuadBytes);
    card::Given(record(1, 12, kQuadBytes), given.areas.data(), kQuadBytes);
    card::Given(record(0, 14, kColourBytes), given.colours.data(), kColourBytes);
    return given;
}
// What the layout in memory draws: the element's range, then each sprite's vertices.
inline std::vector<Quad> Frame(const Layout& layout, const std::vector<Placed>& placed = WaitingTitle(), const Fetch& fetch = ByAddress) {
    std::vector<Quad> quads;
    for (const Placed& layer : placed) {
        const uint32_t first = layout.First(layer.element);
        for (uint32_t i = first; i < first + layout.Count(layer.element); ++i) {
            const uint8_t* const sprite = layout.SpriteAt(i);
            if (sprite[5] != kTextured) continue;
            const uint32_t position = Layout::Read<uint32_t>(sprite + 16);
            const Vertices given = fetch(layout.file(), sprite);
            Quad quad{{}, {}, {}, sprite[7], layer.element, position >= layout.originals(), sprite[6] == kSolid,
                      sprite[6] == kAdditive};
            for (int corner = 0; corner < 4; ++corner) {
                const float* const point = given.points.data() + 2 * (corner + 1);
                quad.at[corner] = {point[0] * layer.sx + layer.tx, point[1] * layer.sy + layer.ty};
                std::memcpy(quad.uv[corner].data(), given.areas.data() + 2 * (corner + 1), 8);
                std::memcpy(quad.colour[corner].data(), given.colours.data() + 4 * (corner + 1), 4);
            }
            quads.push_back(quad);
        }
    }
    return quads;
}

// The painting's colours vary slowly, with a robot and a figure in its middle that no rubble or sky colour comes near.
inline std::array<float, 4> PaintingAt(float x, float y) {
    if (x * x + (y + 40) * (y + 40) < 70 * 70) return {1, 0, 1, 1};            // the robot
    if (x >= -150 && x <= -120 && y >= 60 && y <= 190) return {0, 1, 0, 1};    // the figure
    return {0.45f + 0.2f * std::sin(x / 90), 0.40f + 0.2f * std::cos(y / 60), 0.45f + 0.2f * std::sin((x + y) / 130), 1};
}
inline std::array<float, 4> Sample(uint8_t texture, float u, float v) {
    constexpr float kTexel = 1.f / 4096;
    if (texture == 0) {
        for (const auto& t : kTiles) {
            if (u < t[4] * kTexel - 1e-6f || u > t[5] * kTexel + 1e-6f || v < t[6] * kTexel - 1e-6f || v > t[7] * kTexel + 1e-6f) continue;
            const float x = t[0] / 2.f + (u - t[4] * kTexel) / ((t[5] - t[4]) * kTexel) * (t[1] - t[0]) / 2.f;
            const float y = t[2] / 2.f + (v - t[6] * kTexel) / ((t[7] - t[6]) * kTexel) * (t[3] - t[2]) / 2.f;
            return PaintingAt(x, y);
        }
    }
    // The band of light is empty at its two ends.
    if (texture == 1) return {0.9f, 0.9f, 0.9f, v > 0.3f && (u * 2048 < 4 || u * 2048 > 1103.75f) ? 0.f : 1.f};
    if (texture == 4) {
        if (u < 0.25f) return {1, 1, 0, 1};    // the logo
        if (u < 0.55f) return {1, 0.5f, 0, 1}; // Press Any Button
        return {0, 0, 1, 1};
    }
    if (texture == 5) return {0.8f, 0.8f, 0.8f, 1};
    return {0.30f + 0.08f * std::sin(u * 200), 0.22f + 0.06f * std::cos(v * 300), 0.18f, 1}; // rubble
}

struct Canvas {
    int width = 0, height = 0;
    double left = 0, top = 0, scale = 1; // image pixels per canvas unit
    std::vector<std::array<float, 4>> pixels;
    std::array<float, 4>& At(int x, int y) { return pixels[size_t(y) * width + x]; }
    const std::array<float, 4>& At(int x, int y) const { return pixels[size_t(y) * width + x]; }
    double X(int x) const { return left + (x + 0.5) / scale; }
    double Y(int y) const { return top + (y + 0.5) / scale; }
};
inline Canvas Paint(const std::vector<Quad>& quads, double left, double right, double top = -540, double bottom = 540, double scale = 0.25) {
    Canvas canvas{int(std::lround((right - left) * scale)), int(std::lround((bottom - top) * scale)), left, top, scale, {}};
    canvas.pixels.assign(size_t(canvas.width) * canvas.height, {0, 0, 0, 0});
    for (const Quad& quad : quads) {
        const auto& [tl, bl, br, tr] = quad.at;
        const double ax = tr[0] - tl[0], ay = tr[1] - tl[1], bx = bl[0] - tl[0], by = bl[1] - tl[1], det = ax * by - ay * bx;
        if (std::abs(det) < 1e-9) continue;
        const double min_x = std::min({tl[0], bl[0], br[0], tr[0]}), max_x = std::max({tl[0], bl[0], br[0], tr[0]});
        const double min_y = std::min({tl[1], bl[1], br[1], tr[1]}), max_y = std::max({tl[1], bl[1], br[1], tr[1]});
        const int from_x = std::max(0, int((min_x - left) * scale) - 1), to_x = std::min(canvas.width, int((max_x - left) * scale) + 2);
        const int from_y = std::max(0, int((min_y - top) * scale) - 1), to_y = std::min(canvas.height, int((max_y - top) * scale) + 2);
        for (int y = from_y; y < to_y; ++y) {
            for (int x = from_x; x < to_x; ++x) {
                const double dx = canvas.X(x) - tl[0], dy = canvas.Y(y) - tl[1];
                const double s = (dx * by - dy * bx) / det, t = (dy * ax - dx * ay) / det;
                if (s < -1e-9 || s > 1 + 1e-9 || t < -1e-9 || t > 1 + 1e-9) continue;
                const float u = float(quad.uv[0][0] + s * (quad.uv[3][0] - quad.uv[0][0]));
                const float v = float(quad.uv[0][1] + t * (quad.uv[1][1] - quad.uv[0][1]));
                std::array<float, 4> colour = Sample(quad.texture, u, v);
                for (int c = 0; c < 4; ++c) {
                    const double upper = quad.colour[0][c] + s * (quad.colour[3][c] - quad.colour[0][c]);
                    const double lower = quad.colour[1][c] + s * (quad.colour[2][c] - quad.colour[1][c]);
                    colour[c] *= float((upper + t * (lower - upper)) / 255);
                }
                if (quad.solid) colour[3] = 1;
                std::array<float, 4>& under = canvas.At(x, y);
                if (quad.light) {
                    for (int c = 0; c < 3; ++c) under[c] = std::min(1.f, under[c] + colour[c] * colour[3]);
                    continue;
                }
                for (int c = 0; c < 3; ++c) under[c] = colour[c] * colour[3] + under[c] * (1 - colour[3]);
                under[3] = colour[3] + under[3] * (1 - colour[3]);
            }
        }
    }
    return canvas;
}

// ------------------------------------------------------------------------------------ the rules ---

inline float Difference(const std::array<float, 4>& one, const std::array<float, 4>& other) {
    float most = 0;
    for (int c = 0; c < 4; ++c) most = std::max(most, std::abs(one[c] - other[c]));
    return most;
}
// Every pixel of the 16:9 part is the original's.
inline void AskCentre(Problems& problems, const Canvas& original, const Canvas& made) {
    for (int y = 0; y < made.height; ++y) {
        for (int x = 0; x < made.width; ++x) {
            if (std::abs(made.X(x)) >= 960) continue;
            if (Difference(made.At(x, y), original.At(x, y)) > 1.5f / 255) {
                problems.insert("central changed");
                return;
            }
        }
    }
}
inline void AskSides(Problems& problems, const Canvas& made) {
    for (int y = 0; y < made.height; ++y) {
        if (std::abs(made.Y(y)) > 536) continue;
        for (int x = 0; x < made.width; ++x) {
            if (std::abs(made.X(x)) >= 960 && made.At(x, y)[3] < 0.999f) {
                problems.insert("side uncovered");
                return;
            }
        }
    }
}
struct Marker {
    const char* name;
    std::array<float, 3> colour;
};
inline constexpr Marker kMarkers[] = {{"robot", {1, 0, 1}}, {"figure", {0, 1, 0}}, {"logo", {1, 1, 0}}, {"prompt", {1, 0.5f, 0}}};
struct Found {
    size_t pixels = 0;
    double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
};
inline Found Find(const Canvas& canvas, const Marker& marker) {
    Found found;
    for (int y = 0; y < canvas.height; ++y) {
        for (int x = 0; x < canvas.width; ++x) {
            const std::array<float, 4>& at = canvas.At(x, y);
            if (std::abs(at[0] - marker.colour[0]) > 0.02f || std::abs(at[1] - marker.colour[1]) > 0.02f ||
                std::abs(at[2] - marker.colour[2]) > 0.02f)
                continue;
            ++found.pixels;
            found.x0 = std::min(found.x0, canvas.X(x));
            found.y0 = std::min(found.y0, canvas.Y(y));
            found.x1 = std::max(found.x1, canvas.X(x));
            found.y1 = std::max(found.y1, canvas.Y(y));
        }
    }
    return found;
}
// The robot, the figure, the logo and the prompt are there once, at their size and place.
inline void AskMarkers(Problems& problems, const Canvas& original, const Canvas& made) {
    const double pixel = 1 / made.scale + 1e-6;
    for (const Marker& marker : kMarkers) {
        const Found was = Find(original, marker), now = Find(made, marker);
        const std::string name = marker.name;
        if (!was.pixels) problems.insert(name + " not drawn");
        if (now.pixels > was.pixels + was.pixels / 50) problems.insert(name + " duplicated");
        if (now.pixels < was.pixels - was.pixels / 50) problems.insert(name + " lost");
        if (std::abs((now.x1 - now.x0) - (was.x1 - was.x0)) > pixel || std::abs((now.y1 - now.y0) - (was.y1 - was.y0)) > pixel)
            problems.insert(name + " resized");
        if (std::abs(now.x0 - was.x0) > pixel || std::abs(now.y0 - was.y0) > pixel) problems.insert(name + " moved");
    }
}
inline std::vector<Quad> Of(std::vector<Quad> quads, size_t element) {
    std::erase_if(quads, [&](const Quad& quad) { return quad.element != element; });
    return quads;
}
// No column step at an edge of the painting stands out: a canvas unit changes the made-up art by far less than this.
inline void AskSeam(Problems& problems, const std::vector<Quad>& quads, double junction) {
    const Canvas strip = Paint(Of(quads, kPainting), junction - 8, junction + 8, -520, 520, 1);
    for (int y = 0; y < strip.height; y += 3) {
        for (int x = 1; x < strip.width; ++x) {
            if (Difference(strip.At(x, y), strip.At(x - 1, y)) > 0.06f) {
                problems.insert("seam");
                return;
            }
        }
    }
}
inline const double kEdges[] = {-550 * 1.76 + 2, 549.5 * 1.76 + 2}; // of the painting
inline const double kCuts[] = {-660 * 1.76 + 194, 660 * 1.76 + 194}; // of the rubble

// The painting alone beside 16:9: neither a line across nor one down, in no place of the sides. The painting's own art turns
// up at most by 0.012 from one pixel to the next here, a mirrored robot or a patch without its fade by 0.3 and more.
inline void AskSmooth(Problems& problems, const std::vector<Quad>& quads, double half) {
    const Canvas canvas = Paint(Of(quads, kPainting), -half, half, -536, 536, 0.5);
    for (int y = 1; y < canvas.height; ++y) {
        for (int x = 1; x < canvas.width; ++x) {
            if (std::abs(canvas.X(x)) < 964) continue;
            if (Difference(canvas.At(x, y), canvas.At(x - 1, y)) > 0.05f) problems.insert("vertical line");
            if (Difference(canvas.At(x, y), canvas.At(x, y - 1)) > 0.05f) problems.insert("horizontal line");
        }
    }
}
// How much of a rectangle of columns looks like the same rows at other columns.
inline double Alike(const Canvas& canvas, int from, int to, const std::function<int(int)>& other) {
    size_t same = 0, all = 0;
    for (int y = 0; y < canvas.height; y += 2) {
        for (int x = from; x < to; ++x) {
            same += Difference(canvas.At(x, y), canvas.At(other(x), y)) < 0.02f;
            ++all;
        }
    }
    return all ? double(same) / double(all) : 0;
}
// Measured on this art: the product's sides are alike in 0.10 of their pixels at most, mirrored or repeated ones in 1.00.
inline constexpr double kMostAlike = 0.4;
// What lies beside the painting's edge must not be what lies inside it, turned round, but for the join's own 72 units.
inline void AskNotReflected(Problems& problems, const Canvas& painting, double half) {
    for (const double edge : kEdges) {
        const int side = edge < 0 ? -1 : 1, middle = int((edge + half) * painting.scale);
        const int inner = int(140 * painting.scale), outer = int(std::min(620.0, half - 970) * painting.scale);
        if (outer - inner < 8) continue;
        const int from = side < 0 ? middle - outer : middle + inner, to = side < 0 ? middle - inner : middle + outer;
        if (Alike(painting, from, to, [&](int x) { return std::clamp(2 * middle - x, 0, painting.width - 1); }) > kMostAlike)
            problems.insert("reflected");
    }
}
inline void AskSidesDiffer(Problems& problems, const Canvas& painting, double half) {
    const int width = int((half - 990) * painting.scale);
    if (width >= 8 && Alike(painting, 0, width, [&](int x) { return painting.width - 1 - x; }) > kMostAlike)
        problems.insert("sides symmetric");
}
inline void AskUnrepeated(Problems& problems, const Canvas& painting, double half) {
    const int width = int((half - 990) * painting.scale);
    for (const int start : {0, painting.width - width}) {
        for (int shift = 25; shift < width - 25; ++shift) {
            if (Alike(painting, start, start + width - shift, [&](int x) { return x + shift; }) > kMostAlike) {
                problems.insert("repeated");
                return;
            }
        }
    }
}
// Added art keeps its shape: as many texels across a unit as down one, but for the slant of a sheared piece.
inline void AskShapes(Problems& problems, const std::vector<Quad>& quads) {
    for (const Quad& quad : quads) {
        if (!quad.added) continue;
        const auto length = [](const std::array<float, 2>& a, const std::array<float, 2>& b) { return std::hypot(a[0] - b[0], a[1] - b[1]); };
        // The texel left out at a tile's border weighs too much in a sliver.
        if (length(quad.at[3], quad.at[0]) < 12 || length(quad.at[1], quad.at[0]) < 12) continue;
        const double across = length(quad.uv[3], quad.uv[0]) / length(quad.at[3], quad.at[0]);
        const double down = length(quad.uv[1], quad.uv[0]) / length(quad.at[1], quad.at[0]);
        if (across < 0.78 * down || across > 1.28 * down) problems.insert("stretched");
    }
}
// Where a piece of rubble is cut, what is added goes on without a gap and without a step of colour.
inline void AskJoin(Problems& problems, const std::vector<Quad>& quads, size_t element, double cut, double top, double bottom) {
    const Canvas strip = Paint(Of(quads, element), cut - 5, cut + 5, top, bottom, 1);
    for (int y = 0; y < strip.height; ++y) {
        for (int x = 0; x < strip.width; ++x) {
            if (strip.At(x, y)[3] < 0.99f) problems.insert("gap");
            else if (x && strip.At(x - 1, y)[3] >= 0.99f && Difference(strip.At(x, y), strip.At(x - 1, y)) > 0.05f) problems.insert("step");
        }
    }
}
inline void AskJoins(Problems& problems, const std::vector<Quad>& quads) {
    AskJoin(problems, quads, kLeftRubble, kCuts[0], 160 * 1.76, 300 * 1.76);
    AskJoin(problems, quads, kSlope, kCuts[0], 202 * 1.76, 303 * 1.76);
    AskJoin(problems, quads, kRightRubble, kCuts[1], 72 * 1.76, 215 * 1.76);
}

// The frame of the waiting title before and after the layout is continued, for a picture of this size.
struct Frames {
    std::vector<Quad> before, after;
    Canvas original, made; // both over the whole picture, pixel for pixel
    double half = 960;
};
inline Frames FramesAt(Layout& layout, TsrSize target, const Fetch& fetch = ByAddress) {
    Frames frames;
    frames.before = Frame(layout, WaitingTitle(), fetch);
    const int canvas = CanvasWidth(target);
    layout.Show(canvas);
    frames.after = Frame(layout, WaitingTitle(), fetch);
    frames.half = canvas / 2.0;
    frames.original = Paint(frames.before, -frames.half, frames.half);
    frames.made = Paint(frames.after, -frames.half, frames.half);
    return frames;
}
// Everything the composed picture must hold to.
inline Problems PictureRule(const Frames& frames) {
    Problems problems;
    AskCentre(problems, frames.original, frames.made);
    AskSides(problems, frames.made);
    AskMarkers(problems, frames.original, frames.made);
    for (const double edge : kEdges) {
        if (std::abs(edge) < frames.half - 10) AskSeam(problems, frames.after, edge);
    }
    return problems;
}
// What the sides have to be besides: natural, not only covered.
inline Problems QualityRule(const Frames& frames) {
    Problems problems;
    AskSmooth(problems, frames.after, frames.half);
    const Canvas painting = Paint(Of(frames.after, kPainting), -frames.half, frames.half, -536, 536, 0.25);
    AskNotReflected(problems, painting, frames.half);
    AskSidesDiffer(problems, painting, frames.half);
    AskUnrepeated(problems, painting, frames.half);
    AskShapes(problems, frames.after);
    AskJoins(problems, frames.after);
    return problems;
}
// The petals: seen as before while any of them is inside 16:9, gone where their way ends beside it.
inline void AskPetals(Problems& problems, const Layout& layout, const Paths& paths) {
    size_t next = 0;
    for (const auto& path : paths) {
        for (size_t k = 0; k < path.size(); ++k, ++next) {
            const double inner = std::abs(path[k].x) - 75 * path[k].scale;
            const bool end = k == 0 || k + 1 == path.size();
            if (inner < 480 && layout.Opacity(next) != path[k].opacity) problems.insert("petal changed inside");
            if (inner >= 480 && end && layout.Opacity(next) != 0) problems.insert("petal pops");
        }
    }
}

} // namespace title
