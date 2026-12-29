// The scenes of the game in wider and taller pictures: made-up layers with known places go through the game's own code with
// the port's hooks in it, and the picture they make is drawn here, without a GPU. A rule returns what is wrong, so that
// tsr-ultrawide-scene-counterproofs can ask the same of a defect.
#pragma once

#include "wide_lab.h"

#include "tsr_picture.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace scene {

using namespace lab;

inline constexpr TsrSize kPictures[] = {{1280, 720},  {1920, 1080}, {2560, 1440}, {3840, 2160}, {1280, 800},  {1920, 1200}, {2560, 1600},
                                        {2560, 1080}, {3414, 1440}, {3416, 1440}, {3440, 1440}, {3840, 1600}, {5120, 1440}, {7680, 2160}};
// Exactly this many bytes, with no access before the first one (at_start) or behind the last one.
class Walled {
public:
    static constexpr size_t kPage = 0x1000;
    Walled(size_t size, bool at_start) {
        REQUIRE(size <= kPage);
#ifdef _WIN32
        base_ = static_cast<uint8_t*>(VirtualAlloc(nullptr, 3 * kPage, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS));
        DWORD before = 0;
        REQUIRE(base_ && VirtualProtect(base_ + kPage, kPage, PAGE_READWRITE, &before));
#else
        void* const pages = mmap(nullptr, 3 * kPage, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        REQUIRE(pages != MAP_FAILED);
        base_ = static_cast<uint8_t*>(pages);
        REQUIRE(!mprotect(base_ + kPage, kPage, PROT_READ | PROT_WRITE));
#endif
        data_ = at_start ? base_ + kPage : base_ + 2 * kPage - size;
    }
    ~Walled() {
#ifdef _WIN32
        VirtualFree(base_, 0, MEM_RELEASE);
#else
        munmap(base_, 3 * kPage);
#endif
    }
    Walled(const Walled&) = delete;
    Walled& operator=(const Walled&) = delete;
    uint8_t* data() const { return data_; }
    uint64_t address() const { return reinterpret_cast<uint64_t>(data_); }
    void put(size_t at, uint64_t value) const { std::memcpy(data_ + at, &value, sizeof(value)); }

private:
    uint8_t *base_ = nullptr, *data_ = nullptr;
};

inline bool IsWide(TsrSize target) { return Shape(target) > kOriginal * 1.005; }
inline bool IsTall(TsrSize target) { return Shape(target) < kOriginal * 0.995; }
// Half the picture in units of the interface.
inline double Across(TsrSize target) { return std::max(540 * Shape(target), 960.0); }
inline double Up(TsrSize target) { return std::max(960 / Shape(target), 540.0); }
// ------------------------------------------------------------------- the picture ---

using Color = uint32_t;
inline constexpr Color kNothing = 0, kBlack = 0xff000000, kSky = 0xffc08040, kFace = 0xff4080ff, kText = 0xffffffff, kWorld = 0xff40a040, kPanel = 0xff202060;

struct Layer {
    Matrix matrix{};
    std::array<float, 4> bounds{};
    std::function<Color(double x, double y)> paint; // by its own units
};
struct Screen {
    TsrSize size;
    std::vector<Color> pixels;
    Color At(double across, double down) const { // 0 to 1
        const int x = std::clamp(int(across * size.width), 0, size.width - 1), y = std::clamp(int(down * size.height), 0, size.height - 1);
        return pixels[size_t(y) * size_t(size.width) + size_t(x)];
    }
    Color Edge(bool wide, bool second) const { return wide ? At(second ? 1 : 0, 0.5) : At(0.5, second ? 1 : 0); }
};
struct Extent {
    int left = 1 << 20, top = 1 << 20, right = -1, bottom = -1;
    double width() const { return right - left + 1.0; }
    double height() const { return bottom - top + 1.0; }
};
inline Extent ExtentOf(const Screen& screen, Color color) {
    Extent extent;
    for (int y = 0; y < screen.size.height; ++y) {
        for (int x = 0; x < screen.size.width; ++x) {
            if (screen.pixels[size_t(y) * size_t(screen.size.width) + size_t(x)] == color) {
                extent = {std::min(extent.left, x), std::min(extent.top, y), std::max(extent.right, x), std::max(extent.bottom, y)};
            }
        }
    }
    return extent;
}

// What the target keeps from before, the layers in their order, and the port's cover over what is outside the kept shape.
inline Screen Compose(const Shot& shot, Color behind, const std::vector<Layer>& layers, double kept) {
    constexpr int kHeight = 270;
    const TsrSize size{int(std::lround(kHeight * Shape(shot.target))), kHeight};
    Screen screen{size, std::vector<Color>(size_t(size.width) * size_t(size.height), behind)};
    for (const Layer& layer : layers) {
        const Matrix matrix = Times(layer.matrix, shot.hud);
        const auto& [left, low, right, high] = layer.bounds;
        const Pixel from = PixelOf(matrix, {left, high, 0}, size), to = PixelOf(matrix, {right, low, 0}, size);
        for (int y = std::max(0, int(std::ceil(from.y - 0.5))); y < std::min(double(size.height), to.y - 0.5); ++y) {
            for (int x = std::max(0, int(std::ceil(from.x - 0.5))); x < std::min(double(size.width), to.x - 0.5); ++x) {
                const double u = (x + 0.5 - from.x) / (to.x - from.x), v = (y + 0.5 - from.y) / (to.y - from.y);
                if (const Color color = layer.paint(left + u * (right - left), high + v * (low - high))) {
                    screen.pixels[size_t(y) * size_t(size.width) + size_t(x)] = color;
                }
            }
        }
    }
    if (kept > 0) {
        for (const TsrPicture::Area& side : TsrPicture::OutsideOriginal({0, 0, size.width, size.height}, float(Shape(shot.target)), float(kept)).areas) {
            for (int y = side.y; y < side.y + side.height; ++y) {
                std::fill_n(screen.pixels.begin() + std::ptrdiff_t(y) * size.width + side.x, side.width, kBlack);
            }
        }
    }
    return screen;
}

inline Color Disc(double x, double y, double centre_x, double centre_y, double radius, Color inside, Color outside) {
    return std::hypot(x - centre_x, y - centre_y) < radius ? inside : outside;
}
inline Color Picture(double x, double y) { return Disc(x, y, 0, 0, 200, kFace, kSky); }

inline Matrix At(double x, double y) {
    Matrix matrix = SpriteLayer().matrix;
    matrix[12] = float(x);
    matrix[13] = float(y);
    return matrix;
}

// -------------------------------------------------------------------- the frames ---

inline constexpr uint32_t kHud = WideGame::kInterfacePass;
// The frame that is recorded next begins, after one that showed the world or only the interface.
inline void Begin(WideGame& game, bool world) {
    game.Covers(world ? std::set<uint32_t>{game.form.first_world_pass, kHud} : std::set<uint32_t>{kHud}, 1);
    game.Covers(world ? std::set<uint32_t>{game.form.first_world_pass, kHud} : std::set<uint32_t>{kHud}, 0);
}
// It is shown: the shape that stays uncovered.
inline double End(WideGame& game, bool world) {
    game.Covers(world ? std::set<uint32_t>{game.form.first_world_pass, kHud} : std::set<uint32_t>{kHud}, 1);
    return WideGame::Kept();
}

inline bool Same(const Matrix& one, const Matrix& other) {
    return std::equal(one.begin(), one.end(), other.begin(), [](float a, float b) { return std::abs(a - b) < 1e-4f; });
}
inline double Wanted(TsrSize target) { return std::max(Shape(target) / kOriginal, kOriginal / Shape(target)); }

// A picture stays as the game has it: any change of it moves, bends or cuts off part of it.
inline void AskKept(Problems& problems, const Matrix& queued, const Matrix& given) {
    if (Same(queued, given)) return;
    const double across = given[0] ? double(queued[0]) / given[0] : 1, down = given[5] ? double(queued[5]) / given[5] : 1;
    if (std::abs(across - down) > 0.0005) problems.insert("stretched");
    if (down > 1.001) problems.insert("cut at the top and bottom");
    if (down < 0.999) problems.insert("shrunk");
    problems.insert("a picture changed");
}
// A screen with nothing real beside its picture keeps the 16:9 part alone.
inline void AskCovered(Problems& problems, double kept, TsrSize target) {
    const double shape = IsWide(target) || IsTall(target) ? kOriginal : 0;
    if (std::abs(kept - shape) > 0.001) problems.insert(kept == 0 ? "old picture beside it" : "covered");
}
// A flat piece over the whole canvas reaches the new edges along the longer side and keeps the other one.
inline void AskFlat(Problems& problems, const Matrix& queued, TsrSize target) {
    if (!Near(queued[0] * 960, Across(target), 1) || !Near(queued[5] * 540, Up(target), 1)) problems.insert("veil not at the edges");
}

// ---------------------------------------------------------------------- the rules ---

inline Problems WorldRule(WideGame& game, const Shot& original, TsrSize target) {
    const Shot shot = game.Take(target);
    Problems problems = Compare(original, shot);
    Begin(game, true);
    const double kept = End(game, true);
    if (kept > 0) problems.insert("covered");
    const Screen screen = Compose(shot, kWorld, {}, kept);
    if (screen.Edge(IsWide(target), false) != kWorld || screen.Edge(IsWide(target), true) != kWorld) problems.insert("black sides");
    return problems;
}

inline Problems TitleRule(WideGame& game, const Shot&, TsrSize target) {
    const Shot shot = game.Take(target);
    const SpriteLayer art{.sprites = {{0}, {2}}, .part = "title_01"}, veil{.sprites = {{0, true}}, .part = "title_01", .colour = {0, 0, 0, 0xff}, .opacity = 0x40};
    // The film over the waiting title: white, and nearly clear by the opacity of its keyframe.
    const SpriteLayer film{.sprites = {{0, true}}, .part = "title_01", .colour = {0xff, 0xff, 0xff, 0xdf}, .opacity = 0x30};
    const SpriteLayer logo{.sprites = {{4}}, .part = "title_01", .bounds = {-420, 120, 420, 420}},
        glint{.sprites = {{1}}, .part = "title_01", .bounds = {-300, 150, -200, 250}},
        prompt{.sprites = {{4}, {4}}, .part = "title_01", .bounds = {-240, -430, 240, -380}, .matrix = At(0, 12)};
    // Boxes that reach far past the canvas, which the art in them does not fill.
    const SpriteLayer sparse{.sprites = {{0}, {2}}, .part = "title_01", .bounds = {-1003, -551, 1384, 543}},
        streak{.sprites = {{1}}, .part = "title_01", .bounds = {-3511, -607, 1301, 840}};
    Begin(game, false);
    const Matrix sparse_at = game.Queue(sparse), streak_at = game.Queue(streak), art_at = game.Queue(art), dimmed = game.Queue(veil),
                 filmed = game.Queue(film), logo_at = game.Queue(logo), glint_at = game.Queue(glint), prompt_at = game.Queue(prompt);
    const double kept = End(game, false);
    Problems problems;
    AskKept(problems, sparse_at, sparse.matrix);
    AskKept(problems, streak_at, streak.matrix);
    AskKept(problems, art_at, art.matrix);
    AskCovered(problems, kept, target);
    if (!Same(logo_at, logo.matrix) || !Same(glint_at, glint.matrix)) problems.insert("logo changed");
    if (!Same(prompt_at, prompt.matrix)) problems.insert("text changed");
    AskFlat(problems, dimmed, target);
    AskFlat(problems, filmed, target);
    const Screen screen = Compose(shot, kPanel, {{art_at, art.bounds, Picture},
                                                 {logo_at, logo.bounds, [](double x, double y) { return Disc(x, y, 0, 270, 140, kText, kNothing); }}}, kept);
    const bool wide = IsWide(target);
    if (screen.Edge(wide, false) != kBlack || screen.Edge(wide, true) != kBlack) problems.insert("no black beside the picture");
    const Extent logo_seen = ExtentOf(screen, kText);
    const double unit = SizeOf(screen.size, kFullHd);
    if (!Near(logo_seen.width() / logo_seen.height(), 1, 0.04) || !Near(logo_seen.width(), 280 * unit, 2.5)) problems.insert("logo changed");
    const Extent face = ExtentOf(screen, kFace);
    if (!Near((face.left + face.right + 1) / 2.0, screen.size.width / 2.0, 1.5)) problems.insert("off the centre");
    return problems;
}

// A page with a picture behind it, and small things over that; a page on a flat colour; a filter over the world.
inline Problems BackdropRule(WideGame& game, const Shot&, TsrSize target) {
    const Shot shot = game.Take(target);
    const SpriteLayer picture{.sprites = {{0}, {1}}}, portrait{.sprites = {{3}}, .bounds = {-700, -200, -400, 100}, .matrix = At(40, 30)},
        panel{.sprites = {{0, true}}, .bounds = {-960, -540, -200, 540}, .colour = {0x20, 0x20, 0x60, 0xff}};
    Begin(game, false);
    // The picture's sprites say which part of the texture they show: none of that may be written.
    const auto [file, elements] = game.MakeFile(picture);
    const std::vector<uint8_t> source(file, file + 0x1400);
    const Matrix picture_at = game.Queue(file, elements, picture.matrix);
    Problems problems;
    if (!std::equal(source.begin(), source.end(), file)) problems.insert("the picture's source changed");
    const Matrix portrait_at = game.Queue(portrait), panel_at = game.Queue(panel);
    double kept = End(game, false);
    AskKept(problems, picture_at, picture.matrix);
    AskCovered(problems, kept, target);
    if (!Same(portrait_at, portrait.matrix) || !Same(panel_at, panel.matrix)) problems.insert("something else changed");
    const Screen screen = Compose(shot, kPanel, {{picture_at, picture.bounds, Picture}}, kept);
    const Extent face = ExtentOf(screen, kFace);
    if (!Near(face.width() / face.height(), 1, 0.03)) problems.insert("stretched");

    Begin(game, false); // a page on a flat colour of its own: the colour reaches the edges, the picture on it stays
    const Matrix ground = game.Queue({.sprites = {{0, true}}, .colour = {0x20, 0x20, 0x60, 0xff}}), on_it = game.Queue(picture);
    kept = End(game, false);
    AskFlat(problems, ground, target);
    AskKept(problems, on_it, picture.matrix);
    if (kept > 0) problems.insert("covered");

    Begin(game, true); // a textured filter over the world keeps its size; the world is what reaches the edges
    const SpriteLayer filter{.sprites = {{0}, {0, true, true}}};
    AskKept(problems, game.Queue(filter), filter.matrix);
    if (End(game, true) > 0) problems.insert("covered");

    Begin(game, false); // a page that shows nothing beside its text
    game.Queue({.bounds = {-600, -300, 600, 300}});
    if (std::abs(End(game, false) - kOriginal) > 0.001) problems.insert("old picture beside it");
    Begin(game, false); // and one that is not to be seen yet
    game.Queue({.sprites = {{0, true}}, .opacity = 0});
    if (std::abs(End(game, false) - kOriginal) > 0.001) problems.insert("old picture beside it");
    return problems;
}

// What the game lays over a scene from its sides, as the scene changes and the lights of the Remembrance do: a panel with a
// painted border, a light from one side, a dark band along the bottom.
inline Problems SceneChangeRule(WideGame& game, const Shot&, TsrSize target) {
    game.Take(target);
    Problems problems;
    const auto panel = [](float left) {
        SpriteLayer layer{.sprites = {{1, false, false, {{-326, -581, 2, 613}}}, {1, true, false, {{-9, -581, 2166, 613}}}}, .bounds = {-326, -581, 2166, 614}, .shade = {0, 0, 0}, .matrix = At(left, 0)};
        return layer;
    };
    const auto shown = [&](const SpriteLayer& layer) {
        Begin(game, true);
        AskKept(problems, game.Queue(layer), layer.matrix); // its painted border is a picture
        return End(game, true);
    };
    for (const float left : {-1100.0f, -952.0f}) { // all of the 16:9 part is black: nothing is seen beside it either
        if (IsWide(target) && std::abs(shown(panel(left)) - kOriginal) > 0.001) problems.insert("the scene is seen beside the panel");
    }
    for (const float left : {-940.0f, 0.0f, 1200.0f}) {
        if (shown(panel(left)) > 0) problems.insert("covered before the panel is there");
    }
    SpriteLayer other = panel(-1100);
    other.opacity = 0x60;
    if (shown(other) > 0) problems.insert("covered behind a panel that is seen through");
    other = panel(-1100);
    other.shade = {0xff, 0xff, 0xff};
    if (shown(other) > 0) problems.insert("black beside a white panel");
    other = panel(-1100);
    other.sprites[1].masked = true;
    if (shown(other) > 0) problems.insert("covered behind a mask");

    Begin(game, true);
    if (End(game, true) > 0) problems.insert("still covered after the panel");

    struct Piece {
        const char* name;
        std::array<float, 4> bounds;
        bool across, up; // from edge to edge
        size_t sprites;
        std::array<uint8_t, 4> corners{0xff, 0xff, 0xff, 0xff};
    };
    constexpr Piece kPieces[] = {{"light from the left", {-1005, -589, -505, 598}, false, true, 1, {0xff, 0, 0, 0xff}}, {"light from the right", {505, -589, 1005, 598}, false, true, 1, {0, 0xff, 0xff, 0}},
                                 {"light from above", {-1016, 185, 1013, 584}, true, false, 1, {0, 0, 0xff, 0xff}}, {"dark band", {-1070, -666, 1070, -456}, true, false, 2}};
    for (const Piece& piece : kPieces) {
        const SpriteLayer layer{.sprites = std::vector<SpriteKind>(piece.sprites, SpriteKind{0, true}), .bounds = piece.bounds, .corners = piece.corners};
        Begin(game, true);
        const Matrix queued = game.Queue(layer);
        if (End(game, true) > 0) problems.insert("covered");
        const auto [left, low, right, high] = piece.bounds;
        const double x0 = left * queued[0] + queued[12], x1 = right * queued[0] + queued[12], y0 = low * queued[5] + queued[13], y1 = high * queued[5] + queued[13];
        const bool reaches_left = left < -956, reaches_right = right > 956, reaches_low = low < -536, reaches_high = high > 536;
        const bool grows_across = IsWide(target), grows_up = IsTall(target) && (piece.across ? piece.sprites == 1 : piece.up);
        const auto ends = [&](bool reaches, bool grows, double at, double was, double edge) { return reaches && grows ? at >= edge - 0.5 : Near(at, was, 0.5); };
        if (!ends(reaches_left, grows_across, -x0, -left, Across(target)) || !ends(reaches_right, grows_across, x1, right, Across(target)) ||
            !ends(reaches_low, grows_up, -y0, -low, Up(target)) || !ends(reaches_high, grows_up, y1, high, Up(target))) {
            problems.insert(std::string(piece.name) + ": a hard edge in the scene");
        }
    }
    // An interface part at the side of the picture is not a light: it is not as high, does not fade out, or is more than one piece.
    for (const SpriteLayer& part : {SpriteLayer{.sprites = {{0, true}}, .bounds = {-960, -200, -600, 200}, .corners = {0xff, 0, 0, 0xff}},
                                    SpriteLayer{.sprites = {{0, true}}, .bounds = {-960, -540, -600, 540}},
                                    SpriteLayer{.sprites = {{0, true}, {0, true}}, .bounds = {-960, -540, -600, 540}, .corners = {0xff, 0, 0, 0xff}},
                                    SpriteLayer{.sprites = {{0}}, .bounds = {-960, -540, -600, 540}}, SpriteLayer{.sprites = {{0}, {0, true}}, .bounds = {-1070, -666, 1070, -456}}}) {
        Begin(game, true);
        AskKept(problems, game.Queue(part), part.matrix);
        End(game, true);
    }
    return problems;
}

// A reference picture of its own, marked at its corners, edges and places: where each mark lands says what of it is shown,
// how large and where. Expected places are in units of the interface, not from the port's sizes.
struct Mark {
    const char* name;
    Color colour;
    double left, low, right, high;
};
inline constexpr Mark kMarks[] = {
    {"top left corner", 0xff0000c0, -960, 480, -900, 540},     {"top right corner", 0xff00c000, 900, 480, 960, 540},
    {"bottom left corner", 0xffc00000, -960, -540, -900, -480}, {"bottom right corner", 0xff00c0c0, 900, -540, 960, -480},
    {"top line", 0xffc000c0, -600, 516, 600, 540},              {"bottom line", 0xffc0c000, -600, -540, 600, -516},
    {"character", 0xff808080, -500, -300, -380, 260},           {"central object", 0xff404040, -80, -80, 80, 80},
    {"left object", 0xff2060a0, -900, -60, -780, 60},           {"right object", 0xffa06020, 780, -60, 900, 60},
    {"text", 0xffe0e0e0, -200, 300, 200, 360},                  {"subtitle", 0xff10e0e0, -420, -430, 420, -390},
    {"square of the grid", 0xff602060, 300, 150, 420, 270}};
inline constexpr Color kBeside = 0xff20ff20;
inline Color Reference(double x, double y) {
    for (const Mark& mark : kMarks) {
        if (x >= mark.left && x <= mark.right && y >= mark.low && y <= mark.high) return mark.colour;
    }
    return std::hypot(x - 300, y + 200) < 100 ? kFace : kSky;
}
// What is seen of the reference picture: every mark whole, at its place and size, and the circle round.
inline void AskReference(Problems& problems, const Screen& screen) {
    const double unit = IsTall(screen.size) ? screen.size.width / 1920.0 : screen.size.height / 1080.0;
    const double middle = screen.size.width / 2.0, level = screen.size.height / 2.0;
    for (const Mark& mark : kMarks) {
        const Extent seen = ExtentOf(screen, mark.colour);
        if (seen.right < 0 || !Near(seen.left, middle + mark.left * unit, 2) || !Near(seen.right + 1, middle + mark.right * unit, 2) ||
            !Near(seen.top, level - mark.high * unit, 2) || !Near(seen.bottom + 1, level - mark.low * unit, 2)) {
            problems.insert(std::string("not at its place: ") + mark.name);
        }
    }
    const Extent circle = ExtentOf(screen, kFace);
    if (circle.right < 0 || !Near(circle.width(), 200 * unit, 2.5) || !Near(circle.height(), 200 * unit, 2.5)) problems.insert("the circle is not as large");
}
inline Problems FramingRule(WideGame& game, const Shot&, TsrSize target) {
    const Shot shot = game.Take(target);
    const SpriteLayer art{.sprites = {{0}, {2}}, .part = "title_01"}, beside{.sprites = {{1}}, .bounds = {1050, -50, 1150, 50}};
    const auto painted = [](Color colour) { return [colour](double, double) { return colour; }; };
    Problems problems;
    Begin(game, false);
    const Matrix art_at = game.Queue(art);
    double kept = End(game, false);
    AskKept(problems, art_at, art.matrix);
    AskCovered(problems, kept, target);
    AskReference(problems, Compose(shot, kPanel, {{art_at, art.bounds, Reference}}, kept));
    Begin(game, true); // the same picture over the world: what stands beside it is shown where it is, and nothing moves
    const Matrix over = game.Queue(art), beside_at = game.Queue(beside);
    kept = End(game, true);
    const Screen screen = Compose(shot, kWorld, {{over, art.bounds, Reference}, {beside_at, beside.bounds, painted(kBeside)}}, kept);
    AskReference(problems, screen);
    const Extent extra = ExtentOf(screen, kBeside);
    const bool room = Across(target) >= 1150;
    if (room != (extra.right >= 0 && Near(extra.left, screen.size.width / 2.0 + 1050 * screen.size.height / 1080.0, 2))) {
        problems.insert(room ? "nothing more at the side" : "shown past the edge");
    }
    const Color edge = IsWide(target) ? screen.At(0, 0.3) : screen.At(0.5, 0);
    if ((IsWide(target) || IsTall(target)) && edge != kWorld) problems.insert("the world is not shown beside");
    return problems;
}

// The dark frame with round corners over the city: flat pieces around the picture.
inline Problems VignetteRule(WideGame& game, const Shot&, TsrSize target) {
    const Shot shot = game.Take(target);
    SpriteLayer frame{.part = "BLACK_FRAME", .colour = {0, 0, 0, 0xff}};
    frame.sprites.assign(112, {0, true});
    const SpriteLayer date{.bounds = {-930, 440, -500, 500}};
    Begin(game, true);
    const Matrix grown = game.Queue(frame), date_at = game.Queue(date);
    const double kept = End(game, true);
    Problems problems;
    if (!Near(grown[0] * 960, Across(target), 1) || !Near(grown[5] * 540, Up(target), 1)) problems.insert("not at the edges");
    if (!Same(date_at, date.matrix)) problems.insert("text changed");
    constexpr double kBorder = 36, kRadius = 120;
    const auto rounded = [](double x, double y) {
        const double inner_x = 960 - kBorder - kRadius, inner_y = 540 - kBorder - kRadius;
        return std::hypot(std::max(std::abs(x) - inner_x, 0.0), std::max(std::abs(y) - inner_y, 0.0)) > kRadius ? kBlack : kNothing;
    };
    const Screen screen = Compose(shot, kWorld, {{grown, frame.bounds, rounded}}, kept);
    const bool wide = IsWide(target);
    if (screen.Edge(wide, false) != kBlack || screen.Edge(wide, true) != kBlack) problems.insert("the city shows beside the frame");
    const double old_edge = (1 - 1 / Wanted(target)) / 2 + 0.01; // where the frame of a 16:9 picture was
    if ((wide ? screen.At(old_edge, 0.5) : screen.At(0.5, old_edge)) != kWorld) problems.insert("a dark line in the picture");
    return problems;
}

// Fades, flashes, film bars and copies of the whole picture.
inline Problems FadeRule(WideGame& game, const Shot&, TsrSize target) {
    game.Take(target);
    Problems problems;
    const double across = Across(target), up = Up(target);
    const Corners whole{{{{-960, 540}, {960, -540}}}}, around{{{{-960, 540}, {960, 540}, {960, -540}, {-960, -540}}}};
    const auto covers = [&](const Corners& corners, int count) {
        double low_x = 0, high_x = 0, low_y = 0, high_y = 0;
        for (int i = 0; i < count; ++i) {
            low_x = std::min<double>(low_x, corners.at[size_t(i)][0]);
            high_x = std::max<double>(high_x, corners.at[size_t(i)][0]);
            low_y = std::min<double>(low_y, corners.at[size_t(i)][1]);
            high_y = std::max<double>(high_y, corners.at[size_t(i)][1]);
        }
        return low_x <= -across + 0.2 && high_x >= across - 0.2 && low_y <= -up + 0.2 && high_y >= up - 0.2;
    };
    const std::array<uint8_t, 4> white{0xff, 0xff, 0xff, 0xff}, black{0, 0, 0, 0xff};
    Begin(game, false);
    if (!covers(game.Fill(WIDE_SITE_FILL, whole, 2, &white), 2)) problems.insert("fade ends early");
    if (End(game, false) > 0) problems.insert("white fade covered");
    Begin(game, false);
    if (!covers(game.Fill(WIDE_SITE_FILL, whole, 2, &black), 2)) problems.insert("fade ends early");
    if (End(game, false) == 0) problems.insert("old picture beside it");
    if (!covers(game.Fill(WIDE_SITE_GRADIENT, around, 4), 4)) problems.insert("gradient ends early");
    const Corners bar = game.Fill(WIDE_SITE_FILL, {{{{-960, 540}, {960, 430}}}}, 2);
    if (!Near(bar.at[0][0], -across, 0.2) || !Near(bar.at[1][0], across, 0.2) || bar.at[1][1] != 430) problems.insert("film bar ends early");
    const Corners part{{{{-300, 540}, {960, -540}}}};
    if (game.Fill(WIDE_SITE_FILL, part, 2).at != part.at) problems.insert("a panel changed");
    for (int copy = WIDE_SITE_COPY_0; copy <= WIDE_SITE_COPY_4; ++copy) {
        if (!game.At(WideSite(copy))) continue;
        const Corners drawn = game.Draw(WideSite(copy), whole);
        if (!covers(drawn, 2)) problems.insert("copy of the scene ends early");
        // Larger than the picture would cut what lies at its edges.
        if (!Near(std::abs(drawn.at[0][0]), across, 0.2) || !Near(std::abs(drawn.at[1][0]), across, 0.2) ||
            !Near(std::abs(drawn.at[0][1]), up, 0.2) || !Near(std::abs(drawn.at[1][1]), up, 0.2))
            problems.insert("copy of the scene is cut");
    }
    for (const bool world : {false, true}) {
        Begin(game, world);
        const Matrix flash = game.Queue({.sprites = {{0, true}}});
        if (!Near(flash[0] * 960, across, 1) || !Near(flash[5] * 540, up, 1)) problems.insert("flash ends early");
        if (End(game, world) > 0) problems.insert("white fade covered");
    }
    return problems;
}

// Texts, portraits, round gauges and hit places: where and as large as in the original picture, and never cut.
inline Problems InterfaceRule(WideGame& game, const Shot& original, TsrSize target) {
    const Shot shot = game.Take(target);
    Problems problems;
    const double unit = SizeOf(target, kFullHd);
    struct Part {
        const char* problem;
        std::array<float, 4> bounds;
    };
    Begin(game, true);
    for (const Part& part : {Part{"subtitle changed", {-760, -500, 760, -440}}, {"portrait changed", {-900, -520, -560, -180}}, {"gauge changed", {560, -500, 900, -160}},
                             {"text changed", {-930, 440, -500, 500}}, {"cursor changed", {-32, -32, 32, 32}}}) {
        const Matrix queued = game.Queue({.bounds = part.bounds});
        const Matrix now = Times(queued, shot.hud), before = Times(SpriteLayer().matrix, original.hud);
        for (const auto& [x, y] : {std::pair{0, 1}, {2, 1}, {0, 3}, {2, 3}}) {
            const Point corner{part.bounds[size_t(x)], part.bounds[size_t(y)], 0};
            const Pixel at = PixelOf(now, corner, target), was = PixelOf(before, corner, original.target);
            if (!Near(at.x - target.width / 2.0, (was.x - 960) * unit, 1) || !Near(at.y - target.height / 2.0, (was.y - 540) * unit, 1)) problems.insert(part.problem);
            if (!at.visible) problems.insert("cut off");
        }
    }
    End(game, true);
    // A picture or shadow of its own size is none of this.
    const Matrix canvas = InterfaceOf();
    if (!Same(game.Set(0x40, canvas, {1024, 1024}), canvas)) problems.insert("a picture in the picture changed");
    return problems;
}

// Names, targets and ranges stand where the unit in the scene is, to the new edges.
inline Problems MarkerRule(WideGame& game, const Shot&, TsrSize target) {
    const Shot shot = game.Take(target);
    Problems problems;
    const double unit = SizeOf(target, kFullHd), most = Across(target), high = Up(target);
    Begin(game, true);
    for (const double across : {-0.98, -0.6, 0.0, 0.45, 0.98}) {
        for (const double up : {-0.6, 0.3, 0.95}) {
            const Point person{across * 2500 * target.width / (shot.world[0] * target.width), up * 2500 / shot.world[5], -2500};
            const Pixel body = PixelOf(shot.world, person, target);
            const Point there = game.real ? game.ToInterface(person) : Point{(body.x - target.width / 2.0) / unit, (target.height / 2.0 - body.y) / unit, 0};
            const SpriteLayer marker{.bounds = {-24, -24, 24, 24}, .matrix = At(there.x, there.y)};
            const Pixel middle = PixelOf(Times(game.Queue(marker), shot.hud), {0, 0, 0}, target);
            if (!body.visible || !Near(middle.x, body.x, 1) || !Near(middle.y, body.y, 1)) problems.insert("marker beside its unit");
            const std::array<float, 2> room = game.MarkerRoom(0, 0);
            if (std::abs(there.x) > 960 + room[0] + 1 || std::abs(there.y) > 540 + room[1] + 1) problems.insert("marker hidden");
        }
    }
    End(game, true);
    const std::array<float, 2> room = game.MarkerRoom(50, 40);
    if (!Near(room[0], 50 + most - 960, 0.2) || !Near(room[1], 40 + high - 540, 0.2)) problems.insert("markers end elsewhere");
    return problems;
}

// Text drawn into a 16:9 page: it stays whole, with nothing of the scene beside it.
inline Problems IllustrationRule(WideGame& game, const Shot&, TsrSize target) {
    game.Take(target);
    Problems problems;
    for (const WideSite site : {WIDE_SITE_ART_0, WIDE_SITE_ART_1, WIDE_SITE_ART_2}) {
        if (!game.At(site)) {
            continue;
        }
        Begin(game, true);
        game.ShowIllustration(site);
        for (int frame = 0; frame < 2; ++frame) { // the one it is drawn into, and the one shown before
            if (std::abs(End(game, true) - kOriginal) > 0.001) problems.insert("old picture beside it");
        }
        if (End(game, true) > 0) problems.insert("covered afterwards");
    }
    return problems;
}

// ------------------------------------------------------------- the hooks themselves ---

// The functions of an image and what leads to each, read from its bytes: calls, jumps, addresses taken in code and addresses
// kept in data. A function reached from the entry or from data can run; this does not tell that it does.
class CallGraph {
public:
    CallGraph(const std::vector<uint8_t>& code, uint64_t base, std::vector<Span> spans, uint32_t entry) : spans_(std::move(spans)) {
        constexpr std::array<uint8_t, 4> kFrame{0x55, 0x48, 0x89, 0xe5};
        constexpr std::array<uint8_t, 8> kBefore{0xcc, 0xc3, 0x90, 0x0b, 0x00, 0x1f, 0x66, 0x5d}; // the end of another function
        std::set<uint32_t> named;
        for (const auto& [from, to] : spans_) {
            for (uint32_t at = from; at + 6 <= to; ++at) {
                const bool call = code[at] == 0xe8, taken = code[at] == 0x8d && (code[at + 1] & 0xc7) == 5;
                if (!call && code[at] != 0xe9 && !taken) continue;
                const uint32_t target = RelativeTarget(code.data(), at + (taken ? 6 : 5));
                if (!InCode(target)) continue;
                leads_.push_back({target, at});
                named.insert(target);
                if (call && target && (code[target - 1] == 0xcc || code[target - 1] == 0xc3 || code[target - 1] == 0x90)) starts_.insert(target);
            }
        }
        for (size_t at = 0; at + 8 <= code.size(); at += 8) {
            uint64_t value;
            std::memcpy(&value, &code[at], 8);
            if (value >= base && value - base < code.size() && InCode(uint32_t(value - base))) held_.insert(uint32_t(value - base));
        }
        starts_.insert(held_.begin(), held_.end());
        for (const auto& [from, to] : spans_) {
            for (uint32_t at = from; at + 4 <= to; ++at) {
                if (std::equal(kFrame.begin(), kFrame.end(), code.begin() + at) &&
                    (at == from || std::ranges::count(kBefore, code[at - 1]) || named.contains(at))) starts_.insert(at);
            }
        }
        std::ranges::sort(leads_, {}, &Lead::target);
        entry_ = Function(entry);
    }
    bool Reaches(uint32_t place) const {
        std::vector<uint32_t> open{Function(place)};
        std::set<uint32_t> seen(open.begin(), open.end());
        while (!open.empty()) {
            const uint32_t function = open.back();
            open.pop_back();
            if (function == entry_ || held_.contains(function)) return true;
            for (const Lead& lead : std::ranges::equal_range(leads_, function, {}, &Lead::target)) {
                const uint32_t caller = Function(lead.from);
                if (caller != function && seen.insert(caller).second) open.push_back(caller);
            }
        }
        return false;
    }

private:
    struct Lead {
        uint32_t target, from;
    };
    bool InCode(uint32_t at) const {
        return std::ranges::any_of(spans_, [&](const Span& span) { return at >= span.from && at < span.to; });
    }
    uint32_t Function(uint32_t at) const {
        const auto next = starts_.upper_bound(at);
        return next == starts_.begin() ? at : *std::prev(next);
    }
    std::vector<Span> spans_;
    std::vector<Lead> leads_;
    std::set<uint32_t> starts_, held_;
    uint32_t entry_ = 0;
};
inline CallGraph GraphOf(WideGame& game) {
    return CallGraph(game.original(), reinterpret_cast<uint64_t>(game.image()), game.Code(), uint32_t(game.entry()));
}
inline Problems LiveRule(const CallGraph& graph, uint32_t place) {
    if (graph.Reaches(place)) return {};
    return {"nothing in the game calls it"};
}

// What each place of the port became, read back from the memory the game would run.
inline Problems StubRule(WideGame& game) {
    Problems problems;
    const std::vector<uint8_t>& code = game.original();
    const uint8_t* const image = game.image();
    const size_t size = guest_hook_stub_size();
    constexpr size_t kCalls = 0x61, kReturned = 0x63; // the call of the handler, and where it comes back
    std::set<int64_t> stubs;
    const auto value = [](const uint8_t* at, auto kind) {
        std::memcpy(&kind, at, sizeof(kind));
        return kind;
    };
    for (int site = 0; site < WIDE_SITE_FIRST_CONSTANT; ++site) {
        const auto [offset, length, right] = game.Site(WideSite(site));
        if (!offset) {
            continue;
        }
        const int64_t into = int64_t(offset) + 5 + value(image + offset + 1, int32_t{}) - int64_t(game.size());
        if (image[offset] != 0xe9 || into < 0 || into + int64_t(size) > int64_t(wide_view_stub_bytes())) {
            problems.insert("a jump out of the stubs");
            continue;
        }
        for (const int64_t other : stubs) {
            if (std::abs(other - into) < int64_t(size)) problems.insert("two stubs overlap");
        }
        stubs.insert(into);
        const uint8_t *const stub = game.stubs() + into, *const end = stub + size;
        if (stub[kCalls] != 0xff || stub[kCalls + 1] != 0xd0) problems.insert("the handler is not called");
        GuestHookPlace place;
        if (!guest_hook_place(reinterpret_cast<uintptr_t>(stub) + kReturned, &place) || std::string(place.name) != wide_site_name(WideSite(site)) ||
            place.offset != offset || place.into != kReturned || place.resume != offset + length || place.part != std::string("back from the port's handler")) {
            problems.insert("a crash there would name another hook");
        }
        const uint8_t* last = end; // of what is written
        while (last > stub && last[-1] == 0xcc) --last;
        const uint8_t* const resume = last - 8;
        const uint64_t back = reinterpret_cast<uint64_t>(image) + offset + length;
        if (value(resume, uint64_t{}) != back || resume[-6] != 0xff || resume[-5] != 0x25) problems.insert("it does not go back behind the replaced code");
        const bool call = length == 5 && code[offset] == 0xe8;
        if (call) {
            const uint64_t called = reinterpret_cast<uint64_t>(image) + RelativeTarget(code.data(), offset + 5);
            if (value(resume - 14, uint64_t{}) != called) problems.insert("another function is called");
        } else if (std::memcmp(resume - 6 - length, &code[offset], length)) {
            problems.insert("the replaced instructions are not the game's");
        }
    }
    return problems;
}

// The code around a hook must not notice it: every register the stub keeps, and the flags.
inline Problems TransparentRule(WideGame& game, TsrSize target) {
    Problems problems;
    alignas(16) static std::array<uint64_t, 0x1000 / 8> memory;
    GuestState given{};
    uint64_t* const numbers[] = {&given.rax, &given.rbx, &given.rcx, &given.rdx, &given.rsi, &given.rdi, &given.rbp, &given.r8,
                                 &given.r9, &given.r10, &given.r11, &given.r12, &given.r13, &given.r14, &given.r15};
    for (size_t i = 0; i < std::size(numbers); ++i) *numbers[i] = reinterpret_cast<uint64_t>(memory.data()) + 0x10 * i; // the code may read by any of them
    for (size_t i = 0; i < std::size(given.xmm); ++i) std::memset(given.xmm[i], int(0x11 + i), sizeof(given.xmm[i]));
    for (const uint64_t flags : {uint64_t(0x202), uint64_t(0xad7)}) {
        given.rflags = flags;
        for (const WideSite site : {WIDE_SITE_LAYER, WIDE_SITE_PASSES}) {
            memory.fill(0);
            game.Remove();
            const GuestState before = game.Leaves(site, given);
            if (!game.Install(target)) return {std::string("not installed: ") + game.why};
            for (int times = 0; times < 3; ++times) {
                memory.fill(0);
                const GuestState after = game.Leaves(site, given);
                constexpr size_t kKept = 8; // the game has nothing in the others at any of the places
                if (std::memcmp(&before, &after, offsetof(GuestState, rflags))) problems.insert("a register is lost");
                if (before.rflags != after.rflags) problems.insert("the flags are lost");
                if (std::memcmp(before.xmm, after.xmm, kKept * sizeof(before.xmm[0]))) problems.insert("a vector register is lost");
            }
        }
    }
    game.Remove();
    return problems;
}

// From the first moment on: no canvas yet, no passes yet, nothing to record, an empty frame, then the first that has a scene.
inline Problems FirstFrameRule(WideGame& game, const Shot&, TsrSize target) {
    Problems problems;
    const SpriteLayer art{.sprites = {{0}, {2}}, .part = "title_01"};
    const Corners whole{{{{-960, 540}, {960, -540}}}};
    const std::array<uint8_t, 4> white{0xff, 0xff, 0xff, 0xff};
    const auto fill = [&] {
        if (game.Fill(WIDE_SITE_FILL, whole, 2, &white).at[1][0] < Across(target) - 0.2) problems.insert("fade ends early");
    };
    for (int round = 0; round < 2; ++round) { // the second one after everything was put back
        if (!game.Install(target)) return {std::string("not installed: ") + game.why};
        fill();
        if (game.Record(false) >= 0) problems.insert("a frame made up");
        game.ListPasses(0);
        if (!Near(game.Record(true), kOriginal, 0.001)) problems.insert("not covered before the first picture");
        fill();
        game.ListPasses(WideGame::kPasses);
        game.Set(WideGame::kInterfacePass, InterfaceOf(), {1024, 1024});
        if (!Same(game.Queue(art), art.matrix)) problems.insert("a layer of no canvas changed");
        game.Take(target);
        Begin(game, false);
        if (std::abs(End(game, false) - kOriginal) > 0.001) problems.insert("an empty frame is not covered");
        for (int times = 0; times < 3; ++times) {
            Begin(game, false);
            const Matrix grown = game.Queue(art);
            AskKept(problems, grown, art.matrix);
            AskCovered(problems, End(game, false), target);
        }
        Begin(game, true);
        if (End(game, true) > 0) problems.insert("covered");
        game.Remove();
        if (!game.Untouched()) problems.insert("not put back");
    }
    game.Install(target);
    game.Take(target);
    return problems;
}

// One run of the game: the start, then pictures wider, taller, 16:9 and wider again, with layers coming and going.
inline Problems SessionRule(WideGame& game) {
    Problems problems;
    const SpriteLayer art{.sprites = {{0}, {2}}, .part = "title_01"};
    const Corners whole{{{{-960, 540}, {960, -540}}}};
    const std::array<uint8_t, 4> white{0xff, 0xff, 0xff, 0xff};
    for (const TsrSize target : {TsrSize{3414, 1440}, {5120, 1440}, {1920, 1200}, kFullHd, {3416, 1440}}) {
        if (!IsWide(target) && !IsTall(target)) {
            game.Remove();
            if (!game.Untouched()) problems.insert("16:9 is not the game's own code");
            continue;
        }
        if (!game.Install(target)) return {std::string("not installed: ") + game.why};
        if (game.Fill(WIDE_SITE_FILL, whole, 2, &white).at[1][0] < Across(target) - 0.2) problems.insert("the first fade ends early");
        game.Take(target);
        const auto shown = [&] {
            Begin(game, false);
            const Matrix grown = game.Queue(art);
            AskKept(problems, grown, art.matrix);
            AskCovered(problems, End(game, false), target);
        };
        shown(); // the first picture at this size
        Begin(game, false);
        if (std::abs(End(game, false) - kOriginal) > 0.001) problems.insert("an empty frame is not covered");
        shown(); // and the layer back after it was gone
        Begin(game, true);
        if (End(game, true) > 0) problems.insert("covered");
    }
    game.Remove();
    return problems;
}

// Where a renderer shows the picture in a window, against what the overlay covers: all that is beside the 16:9 middle of the
// picture, and nothing of that middle.
inline Problems PlacementRule(float shape, const TsrPicture::Area& shown, const TsrPicture::Outside& cover) {
    const TsrPicture::Area middle = TsrPicture::Original(shown, shape);
    const bool wide = shape > TsrPicture::kOriginalShape;
    // Along the side that was added, then across it.
    const auto spans = [wide](const TsrPicture::Area& area) {
        return wide ? std::array{area.x, area.x + area.width, area.y, area.y + area.height}
                    : std::array{area.y, area.y + area.height, area.x, area.x + area.width};
    };
    const auto picture = spans(shown), kept = spans(middle);
    if (!cover.any) {
        if (std::abs(kept[0] - picture[0]) > 2 || std::abs(kept[1] - picture[1]) > 2) return {"the old picture shows"};
        return {};
    }
    const auto first = spans(cover.areas[0]), second = spans(cover.areas[1]);
    Problems problems;
    if (first[0] > picture[0] + 1 || second[1] < picture[1] - 1 || first[2] > picture[2] + 1 || first[3] < picture[3] - 1 ||
        first[1] < kept[0] - 2 || second[0] > kept[1] + 2) {
        problems.insert("the old picture shows");
    }
    if (first[1] > kept[0] + 2 || second[0] < kept[1] - 2) problems.insert("the middle is covered");
    return problems;
}

struct Rule {
    const char* name;
    Problems (*check)(WideGame& game, const Shot& original, TsrSize target);
};
inline constexpr Rule kRules[] = {{"world", WorldRule},         {"title", TitleRule},   {"backdrop", BackdropRule},         {"vignette", VignetteRule}, {"fades", FadeRule},
                                  {"interface", InterfaceRule}, {"markers", MarkerRule}, {"illustrations", IllustrationRule}, {"first frame", FirstFrameRule},
                                  {"framing", FramingRule}, {"scene changes", SceneChangeRule}};

// What the port writes into the code: whole places of its own, and nothing of it once they are taken out again.
inline Problems PlacesRule(WideGame& game, TsrSize target) {
    Problems problems;
    if (!game.Install(target)) {
        return {std::string("not installed: ") + game.why};
    }
    std::set<uint32_t> own;
    for (int site = 0; site < WIDE_SITE_COUNT; ++site) {
        const WideSiteFound& found = game.Site(WideSite(site));
        for (uint32_t at = found.offset; found.offset && at < found.offset + found.length; ++at) {
            if (!own.insert(at).second) problems.insert("two places overlap");
        }
    }
    for (const Span& span : Differences(game.original().data(), game.image(), game.size())) {
        for (uint32_t at = span.from; at < span.to; ++at) {
            if (!own.contains(at)) problems.insert("other code changed");
        }
    }
    game.Remove();
    if (!game.Untouched()) problems.insert("not put back");
    return problems;
}

// 16:9 Original: without the hooks nothing is changed, and with them there would be nothing to change.
inline Problems OriginalRule(WideGame& game) {
    Problems problems;
    const Matrix canvas = InterfaceOf();
    for (const TsrSize target : {kFullHd, TsrSize{1280, 720}, TsrSize{2560, 1440}, TsrSize{3840, 2160}}) {
        game.Remove();
        if (!game.Untouched()) problems.insert("the code is changed");
        const Shot before = game.Take(target);
        if (!Same(before.hud, canvas)) problems.insert("the interface is changed");
        if (!game.Install(target)) return {"not installed"};
        const Shot shot = game.Take(target);
        if (!Same(shot.hud, canvas) || !Same(shot.world, before.world)) problems.insert("the view is changed");
        Begin(game, false);
        for (const SpriteLayer& layer : {SpriteLayer{.part = "title_01"}, SpriteLayer{}, SpriteLayer{.sprites = {{0, true}}}, SpriteLayer{.sprites = {{4}}, .bounds = {-420, 120, 420, 420}}}) {
            const Matrix queued = game.Queue(layer);
            if (std::abs(queued[0] - 1) > 0.0015 || std::abs(queued[5] - 1) > 0.0015) problems.insert("a layer is changed");
        }
        if (End(game, false) > 0) problems.insert("covered");
        const Corners whole{{{{-960, 540}, {960, -540}}}};
        const Corners filled = game.Fill(WIDE_SITE_FILL, whole, 2);
        if (!Near(filled.at[1][0], 960, 0.6) || !Near(filled.at[0][1], 540, 0.6)) problems.insert("a fade is changed");
    }
    game.Remove();
    return problems;
}

} // namespace scene
