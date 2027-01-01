// Issue 1: how a picture of another shape reaches the window and the save thumbnails. The places come from the functions both
// presenters and the overlay use; a small painter stands for the graphics card, so every pixel of a window can be looked
// at without one. No GPU, no window: that Vulkan, OpenGL and Direct3D 11 draw it needs the running game.
#include "announced.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

#include "capture_readback.h"
#include "common/logging/log.h"
#include "tsr_aspect.h"
#include "tsr_displays.h"
#include "tsr_graphics.h"
#include "tsr_picture.h"
#include "tsr_window_fit.h"
#include "video_core/surface_capture.h"

namespace Common::Log {
bool ShouldLog(Level) { return true; }
void Write(std::string_view, Level, const char*, int, const char*, std::string&& message) { std::printf("log: %s\n", message.c_str()); }
} // namespace Common::Log

using namespace fixture;

namespace {

using AmdGpu::TileMode;
using TsrPicture::Area;
using VideoCore::CapturedImage;
using VideoCore::CaptureRequest;
using VideoCore::CaptureSurface;

bool operator==(TsrSize a, TsrSize b) { return a.width == b.width && a.height == b.height; }
std::string Named(TsrSize size) { return std::to_string(size.width) + "x" + std::to_string(size.height); }
double Shape(TsrSize size) { return double(size.width) / size.height; }
bool Near(double value, double wanted, double tolerance) { return std::abs(value - wanted) <= tolerance; }

constexpr u32 kBlack = 0xFF000000u, kWhite = 0xFFFFFFFFu, kLeftover = 0xFF0000FFu, kPaper = 0xFF808080u, kInk = 0xFF20C020u;

// What the game renders for a display with both choices on and the Aspect Ratio of its shape (16:9 if none).
TsrSize TargetFor(TsrSize display, const char* resolution = "native") {
    TsrViewChoice choice{TSR_ASPECT_ORIGINAL, 1, 1};
    for (int i = 0; i < TSR_ASPECT_COUNT; ++i) {
        if (Near(Shape(display) * tsr_aspects[i].height / tsr_aspects[i].width, 1, 0.03)) {
            choice.aspect = i;
            break;
        }
    }
    return tsr_view_select(&choice, &tsr_resolutions[tsr_resolution_index(resolution)], display, {}).target;
}

struct Picture {
    TsrSize size;
    std::vector<u32> texels;
    u32 At(int x, int y) const { return texels[size_t(y) * size_t(size.width) + size_t(x)]; }
};
template <typename Color> Picture Paint(TsrSize size, Color&& color) {
    Picture picture{size, std::vector<u32>(size_t(size.width) * size_t(size.height))};
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x) {
            picture.texels[size_t(y) * size_t(size.width) + size_t(x)] = color(x, y);
        }
    }
    return picture;
}
// A 16:9 video or page with a circle in its middle, u and v from 0 to 1.
u32 Video(double u, double v) {
    const double x = (u - 0.5) * 16, y = (v - 0.5) * 9;
    return x * x + y * y < 9 ? kInk : kPaper;
}
// The game's target: the video in the original's place (the interface's projection puts it there, tsr-ultrawide-tests), and
// around it what an earlier frame left.
Picture GameFrame(TsrSize target, bool stretched = false) {
    TsrFrame frame = tsr_original_frame(target.width, target.height);
    if (stretched) {
        frame = {0, 0, target.width, target.height};
    }
    return Paint(target, [&](int x, int y) {
        const double u = (x + 0.5 - frame.x) / frame.width, v = (y + 0.5 - frame.y) / frame.height;
        return u < 0 || u >= 1 || v < 0 || v >= 1 ? kLeftover : Video(u, v);
    });
}

enum class Shown { kFit, kStretch };
// The presenters: a black window, the picture in its area, the overlay's cover over what is outside the original.
Picture Present(const Picture& game, TsrSize window, bool covered, Shown shown = Shown::kFit) {
    const Area area = shown == Shown::kStretch ? Area{0, 0, window.width, window.height}
                                               : TsrPicture::Fit(game.size.width, game.size.height, window.width, window.height);
    Picture screen = Paint(window, [&](int x, int y) {
        if (x < area.x || y < area.y || x >= area.x + area.width || y >= area.y + area.height) {
            return kBlack;
        }
        return game.At(int((x + 0.5 - area.x) / area.width * game.size.width), int((y + 0.5 - area.y) / area.height * game.size.height));
    });
    const TsrPicture::Outside outside = TsrPicture::OutsideOriginal(area, float(game.size.width) / float(game.size.height));
    for (const Area& side : outside.areas) {
        for (int y = side.y; covered && outside.any && y < side.y + side.height; ++y) {
            std::fill_n(screen.texels.begin() + std::ptrdiff_t(y) * window.width + side.x, side.width, kBlack);
        }
    }
    return screen;
}

size_t Count(const Picture& screen, u32 color) { return size_t(std::ranges::count(screen.texels, color)); }
// Where a color is.
Area Extent(const Picture& screen, std::initializer_list<u32> colors) {
    int left = screen.size.width, right = -1, top = screen.size.height, bottom = -1;
    for (int y = 0; y < screen.size.height; ++y) {
        for (int x = 0; x < screen.size.width; ++x) {
            if (std::ranges::count(colors, screen.At(x, y))) {
                left = std::min(left, x);
                right = std::max(right, x);
                top = std::min(top, y);
                bottom = std::max(bottom, y);
            }
        }
    }
    return {left, top, right - left + 1, bottom - top + 1};
}
bool Close(const Area& area, const Area& wanted, int tolerance = 2) {
    return Near(area.x, wanted.x, tolerance) && Near(area.y, wanted.y, tolerance) && Near(area.width, wanted.width, tolerance) &&
           Near(area.height, wanted.height, tolerance);
}

// --------------------------------------------------------------- videos and pages ---

struct Placed {
    TsrSize screen;
    Area video;
};
void VideoOn(std::initializer_list<Placed> screens) {
    for (const auto& [size, video] : screens) {
        const About about(Named(size));
        const Picture screen = Present(GameFrame(TargetFor(size)), size, true);
        CHECK(Close(Extent(screen, {kPaper, kInk}), video));
        const Area circle = Extent(screen, {kInk});
        CHECK(Near(double(circle.width) / circle.height, 1, 0.01) && Near(circle.width, video.height * 6.0 / 9, 3));
        CHECK(Near(circle.x + circle.width / 2.0, size.width / 2.0, 1.5) && Near(circle.y + circle.height / 2.0, size.height / 2.0, 1.5));
        CHECK(Count(screen, kLeftover) == 0);
        CHECK(Count(screen, kPaper) + Count(screen, kInk) + Count(screen, kBlack) == screen.texels.size());
    }
}
void Video219() { VideoOn({{{2560, 1080}, {320, 0, 1920, 1080}}, {{3440, 1440}, {440, 0, 2560, 1440}}, {{3840, 1600}, {498, 0, 2844, 1600}}, {{5120, 2160}, {640, 0, 3840, 2160}}}); }
void Video329() { VideoOn({{{3840, 1080}, {960, 0, 1920, 1080}}, {{5120, 1440}, {1280, 0, 2560, 1440}}}); }
void Video1610() {
    VideoOn({{{1280, 800}, {0, 40, 1280, 720}}, {{1920, 1200}, {0, 60, 1920, 1080}}, {{2560, 1600}, {0, 80, 2560, 1440}}, {{1280, 960}, {0, 120, 1280, 720}},
             {{1280, 1024}, {0, 152, 1280, 720}}});
}
// A fade fills the target to its edges (tsr-ultrawide-tests, scenario 187); nothing of the window may be left out of it.
void Fade(u32 color) {
    for (const TsrSize size : {TsrSize{2560, 1080}, {3440, 1440}, {3840, 1600}, {5120, 1440}, {1920, 1200}, {1280, 1024}, {1920, 1080}}) {
        const About about(Named(size));
        for (int step = 1; step <= 4; ++step) {
            const u32 level = (color & 0xFF) * u32(step) / 4, faded = kBlack | level << 16 | level << 8 | level;
            const Picture screen = Present(Paint(TargetFor(size), [&](int, int) { return faded; }), size, false);
            CHECK(Count(screen, faded) == screen.texels.size());
        }
    }
}
void BlackFade() {
    for (const TsrSize size : {TsrSize{3440, 1440}, {5120, 1440}, {1280, 800}}) {
        const About about(Named(size));
        const Picture screen = Present(Paint(TargetFor(size), [](int, int) { return kBlack; }), size, false);
        CHECK(Count(screen, kBlack) == screen.texels.size());
    }
    Fade(0x40404040);
}
// Loading and Saving stand at a place of the original picture, here near its lower right corner.
void Notice(double left, double top, double right, double bottom) {
    for (const TsrSize size : {TsrSize{3440, 1440}, {3840, 1080}, {1920, 1200}}) {
        const About about(Named(size));
        const TsrSize target = TargetFor(size);
        const TsrFrame frame = tsr_original_frame(target.width, target.height);
        const Picture game = Paint(target, [&](int x, int y) {
            const double u = (x + 0.5 - frame.x) / frame.width, v = (y + 0.5 - frame.y) / frame.height;
            return u < 0 || u >= 1 || v < 0 || v >= 1 ? kLeftover : u >= left && u < right && v >= top && v < bottom ? kInk : kBlack;
        });
        const Picture screen = Present(game, size, true);
        const double width = std::min(size.width, int(size.height * 16.0 / 9 + 0.5)), height = width * 9 / 16;
        const Area wanted{int((size.width - width) / 2 + left * width), int((size.height - height) / 2 + top * height), int((right - left) * width), int((bottom - top) * height)};
        CHECK(Close(Extent(screen, {kInk}), wanted, 3) && Count(screen, kLeftover) == 0);
    }
}
void NothingLeftOver() {
    for (const TsrSize size : {TsrSize{2560, 1080}, {3440, 1440}, {5120, 1440}, {1280, 800}, {1280, 1024}}) {
        for (const TsrSize window : {size, TsrSize{1920, 1080}, TsrSize{1500, 900}, TsrSize{900, 900}}) {
            const About about(Named(size) + " in " + Named(window));
            for (const Shown shown : {Shown::kFit, Shown::kStretch}) {
                CHECK(Count(Present(GameFrame(TargetFor(size)), window, true, shown), kLeftover) == 0);
            }
        }
    }
}

// ---------------------------------------------------------------------- windows ---

// How a 16:9 picture was placed before there were others.
Area PlacedBefore(int width, int height, int window_width, int window_height) {
    const float picture = float(width) / float(height), window = float(window_width) / float(window_height);
    const int w = picture > window ? window_width : int(float(window_height) * picture), h = picture > window ? int(float(window_width) / picture) : window_height;
    return {(window_width - w) / 2, (window_height - h) / 2, w, h};
}
void LetterboxKept() {
    for (const TsrResolution& resolution : tsr_resolutions) {
        for (int width = 320; width <= 5120; width += 97) {
            for (int height = 200; height <= 2160; height += 89) {
                if (!(TsrPicture::Fit(resolution.width, resolution.height, width, height) == PlacedBefore(resolution.width, resolution.height, width, height))) {
                    const About about(std::string(resolution.key) + " in " + Named({width, height}));
                    CHECK(!"the original picture has another place");
                    return;
                }
            }
        }
        CHECK(!TsrPicture::OutsideOriginal({0, 0, 3440, 1440}, float(resolution.width) / float(resolution.height)).any); // nothing to cover
    }
    const Picture screen = Present(Paint({1920, 1080}, [](int, int) { return kPaper; }), {3440, 1440}, true); // True Ultrawide off
    CHECK(Close(Extent(screen, {kPaper}), {440, 0, 2560, 1440}, 1) && Count(screen, kBlack) == size_t(880) * 1440);
}
void StretchKept() {
    for (const TsrSize window : {TsrSize{3440, 1440}, {1280, 1024}, {900, 1200}}) {
        const About about(Named(window));
        const Picture original = Present(GameFrame({1920, 1080}), window, false, Shown::kStretch);
        CHECK(Close(Extent(original, {kPaper, kInk}), {0, 0, window.width, window.height}, 0)); // as before: all of the window
        const Area ellipse = Extent(original, {kInk});
        CHECK(Near(double(ellipse.width) / ellipse.height, Shape(window) * 9 / 16, 0.02));
        const Picture page = Present(GameFrame({2580, 1080}), window, true, Shown::kStretch); // a page of a wider picture, covered beside it
        CHECK(Count(page, kLeftover) == 0 && Near(Extent(page, {kPaper, kInk}).width, window.width * (1920.0 / 2580), 3));
    }
}
const TsrSize kScreens[] = {{2560, 1080}, {3440, 1440}, {3840, 1600}, {5120, 2160}, {3840, 1080}, {5120, 1440}, {7680, 2160},
                            {1280, 800},  {1920, 1200}, {2560, 1600}, {1024, 768},  {1280, 960},  {1280, 1024}};
// A picture for the screen it is shown on fills it, and is made larger by the same factor both ways.
void Upscaling() {
    for (const TsrResolution& resolution : tsr_resolutions) {
        for (const TsrSize screen : kScreens) {
            const About about(std::string(resolution.key) + " on " + Named(screen));
            const TsrSize target = TargetFor(screen, resolution.key);
            const Area area = TsrPicture::Fit(target.width, target.height, screen.width, screen.height);
            CHECK(area == (Area{0, 0, screen.width, screen.height}));
            const double across = double(area.width) / target.width, down = double(area.height) / target.height;
            CHECK(Near(across / down, 1, 0.0055));
            CHECK(TsrGraphics::FsrPassRuns(true, false, target.width, target.height, area.width, area.height) == (across > 1 && down > 1));
        }
    }
}
void Sharpening() {
    for (const TsrSize same : {TsrSize{2560, 1080}, {3840, 1080}, {1920, 1200}}) {
        const About about(Named(same));
        const TsrSize target = TargetFor(same);
        const Area area = TsrPicture::Fit(target.width, target.height, same.width, same.height);
        CHECK(target == same && TsrGraphics::FsrPassRuns(false, true, target.width, target.height, area.width, area.height));
    }
    const TsrSize sharp = TargetFor({3440, 1440}, "1440p");
    CHECK(sharp == (TsrSize{3440, 1440}) && TsrGraphics::FsrPassRuns(false, true, 3440, 1440, 3440, 1440));
    const TsrSize native = TargetFor({3440, 1440});
    CHECK(!TsrGraphics::FsrPassRuns(false, true, native.width, native.height, 3440, 1440));
}
void Resizing() {
    for (const TsrSize screen : kScreens) {
        const TsrSize target = TargetFor(screen);
        const double shape = Shape(target);
        for (int width = 320; width <= 5200; width += 173) {
            for (int height = 200; height <= 2200; height += 131) {
                const Area area = TsrPicture::Fit(target.width, target.height, width, height);
                const bool inside = area.x >= 0 && area.y >= 0 && area.x + area.width <= width && area.y + area.height <= height;
                const bool centred = std::abs(2 * area.x + area.width - width) <= 1 && std::abs(2 * area.y + area.height - height) <= 1;
                const bool fills = area.width == width || area.height == height;
                const double slack = 0.0055 + 1.5 / std::min(area.width, area.height);
                const Area original = TsrPicture::Original(area, float(shape));
                const bool original_shape = Near(double(original.width) / original.height / (16.0 / 9), 1, slack + 0.004);
                if (!inside || !centred || !fills || !Near(double(area.width) / area.height / shape, 1, slack) || !original_shape) {
                    const About about(Named(screen) + " in " + Named({width, height}));
                    CHECK(!"the picture has the wrong place or shape");
                    return;
                }
            }
        }
        CHECK(shape > 0);
    }
}
void FullScreenAndBack() {
    const tsr::WindowBorders bars{31, 1, 1, 1};
    for (const TsrSize screen : {TsrSize{3440, 1440}, {5120, 1440}, {1920, 1200}}) {
        const About about(Named(screen));
        const TsrSize target = TargetFor(screen); // chosen at the start; F11 does not change it
        const tsr::WindowFit window = tsr::FitWindowToArea(screen.width, screen.height, bars, 0, 0, screen.width, screen.height - 48);
        CHECK(window.width < screen.width && Near(double(window.width) / window.height / Shape(screen), 1, 0.005));
        for (const TsrSize size : {TsrSize{window.width, window.height}, screen, TsrSize{window.width, window.height}}) {
            const Picture shown = Present(GameFrame(target), size, true);
            const Area circle = Extent(shown, {kInk});
            CHECK(Near(double(circle.width) / circle.height, 1, 0.02) && Count(shown, kLeftover) == 0);
            const Area area = TsrPicture::Fit(target.width, target.height, size.width, size.height);
            CHECK(area.width >= size.width - 2 && area.height >= size.height - 2);
        }
    }
}
void ChosenMonitor() {
    std::vector<tsr::Display> displays(3);
    displays[0].bounds = displays[0].usable = {0, 0, 1920, 1080};
    displays[0].primary = true;
    displays[1].bounds = displays[1].usable = {1920, 0, 3440, 1440};
    displays[2].bounds = displays[2].usable = {-1280, 0, 1280, 800};
    const struct {
        int monitor;
        TsrSize target;
    } cases[] = {{0, {1920, 1080}}, {1, {1920, 1080}}, {2, {2580, 1080}}, {3, {1920, 1200}}, {4, {1920, 1080}}, {-1, {1920, 1080}}};
    for (const auto& [monitor, target] : cases) {
        const About about("monitor " + std::to_string(monitor));
        const tsr::Display* const display = tsr::DisplayForSetting(displays, monitor);
        REQUIRE(display != nullptr);
        CHECK(TargetFor({display->bounds.w, display->bounds.h}) == target);
    }
    CHECK(!tsr::DisplayForSetting({}, 1) && TargetFor({0, 0}) == (TsrSize{1920, 1080}));
}

// ------------------------------------------------------- surfaces and thumbnails ---

constexpr VAddr kAddress = 0x10'0000'0000;

struct Blocks {
    u32 width = 8, height = 8;
};
Blocks BlocksOf(TileMode mode, bool neo) {
    Blocks blocks;
    if (AmdGpu::IsMacroTiled(AmdGpu::GetArrayMode(mode))) {
        const auto layout = AmdGpu::GetMacroTileLayout(mode, 32, 1, neo);
        blocks.width *= layout.bank_width * (layout.pipe_config == AmdGpu::PipeConfig::P16 ? 16 : 8) * layout.macro_tile_aspect;
        blocks.height *= layout.bank_height * layout.num_banks / layout.macro_tile_aspect;
    }
    return blocks;
}
CaptureSurface MakeSurface(TileMode mode, TsrSize size, bool neo) {
    const Blocks blocks = BlocksOf(mode, neo);
    CaptureSurface surface;
    surface.address = kAddress;
    surface.tiling = {mode, AmdGpu::GetArrayMode(mode), 32, 1, neo, 0};
    surface.width = u32(size.width);
    surface.height = u32(size.height);
    surface.pitch = (surface.width + blocks.width - 1) / blocks.width * blocks.width;
    surface.tiled_height = (surface.height + blocks.height - 1) / blocks.height * blocks.height;
    surface.guest_size = surface.pitch * surface.tiled_height * 4;
    surface.plain_color = true;
    return surface;
}
using Pattern = std::function<u32(u32 x, u32 y)>;
CapturedImage Render(const CaptureSurface& surface, const Pattern& pattern) {
    CapturedImage image{surface, surface.pitch, std::vector<u8>(size_t(surface.pitch) * surface.height * 4)};
    for (u32 y = 0; y < surface.height; ++y) {
        for (u32 x = 0; x < surface.width; ++x) {
            const u32 texel = pattern(x, y);
            std::memcpy(&image.texels[(size_t(y) * surface.pitch + x) * 4], &texel, 4);
        }
    }
    return image;
}
u32 Texel(const CapturedImage& image, u32 x, u32 y) {
    u32 texel;
    std::memcpy(&texel, &image.texels[(size_t(y) * image.linear_pitch + x) * 4], 4);
    return texel;
}
u32 Scene(u32 x, u32 y) { return 0xFF000000u | (x * 7 & 0xFF) << 16 | (y * 5 & 0xFF) << 8 | ((x >> 4 ^ y >> 3) & 0xFF); }

Picture Detiled(std::span<const u8> tiled, const CaptureSurface& surface) {
    const OpenGL::SurfaceTiler tiler{surface.tiling, surface.pitch, surface.tiled_height};
    std::vector<u8> linear(size_t(surface.pitch) * surface.tiled_height * 4);
    tiler.Detile(tiled.data(), tiled.size(), linear.data(), 1);
    return Paint({int(surface.width), int(surface.height)}, [&](int x, int y) {
        u32 texel;
        std::memcpy(&texel, &linear[(size_t(y) * surface.pitch + size_t(x)) * 4], 4);
        return texel;
    });
}

struct Target {
    TsrSize size;
    bool neo; // above 1920 x 1080 texels
};
std::vector<Target> Targets() {
    std::vector<Target> targets;
    for (const TsrResolution& resolution : tsr_resolutions) {
        for (const TsrSize screen : kScreens) {
            const TsrSize size = TargetFor(screen, resolution.key);
            if (std::ranges::none_of(targets, [&](const Target& target) { return target.size == size; })) {
                targets.push_back({size, size.width * size.height > 1920 * 1080});
            }
        }
    }
    return targets;
}
constexpr TileMode kModes[] = {TileMode::Thin2DThin, TileMode::Display2DThin, TileMode::Thin1DThin};

void Pitch() {
    for (const Target& target : Targets()) {
        const About about(Named(target.size));
        for (const TileMode mode : kModes) {
            const CaptureSurface surface = MakeSurface(mode, target.size, target.neo);
            CHECK(surface.pitch >= surface.width && surface.pitch < surface.width + 256 && surface.pitch % BlocksOf(mode, target.neo).width == 0);
            CHECK(surface.pitch <= 4096 + 128);
            const CaptureRequest request{kAddress, mode, surface.width, surface.height, surface.pitch, 32};
            CHECK(VideoCore::CanServeCapture(request, surface));
            for (const int off : {-128, 128}) {
                CHECK(!VideoCore::CanServeCapture({kAddress, mode, surface.width, surface.height, u32(int(surface.pitch) + off), 32}, surface));
            }
        }
    }
}
void Alignment() {
    for (const Target& target : Targets()) {
        const About about(Named(target.size));
        for (const TileMode mode : kModes) {
            const CaptureSurface surface = MakeSurface(mode, target.size, target.neo);
            CHECK(surface.tiled_height >= surface.height && surface.tiled_height % BlocksOf(mode, target.neo).height == 0);
            CHECK(surface.guest_size % 256 == 0);
            CHECK(uint64_t(surface.guest_size) <= uint64_t(3840) * 2176 * 4); // what the game has for its 4K picture
        }
    }
}
void Tiling() {
    for (const Target& target : {Target{{2580, 1080}, true}, {{2592, 1080}, true}, {{1720, 720}, false}, {{4090, 1712}, true}, {{1920, 1536}, true}}) {
        const About about(Named(target.size));
        for (const TileMode mode : kModes) {
            const CaptureSurface surface = MakeSurface(mode, target.size, target.neo);
            const std::vector<u8> tiled = VideoCore::TileCapturedImage(Render(surface, Scene));
            CHECK(tiled.size() == surface.guest_size);
            const Picture back = Detiled(tiled, surface), wanted = Paint(target.size, [](int x, int y) { return Scene(u32(x), u32(y)); });
            CHECK(back.texels == wanted.texels);
        }
    }
}

// A place of the scene in units of the original picture's height, from its centre: what is there never depends on the shape.
u32 SceneAt(double x, double y) {
    const bool ring = std::abs(std::hypot(x - 0.3, y + 0.1) - 0.2) < 0.02;
    return ring ? kInk : 0xFF000000u | u32(std::clamp((x + 2) * 60, 0.0, 255.0)) << 8 | u32(std::clamp((y + 1) * 120, 0.0, 255.0));
}
// The game's 1920 x 1080 capture of its picture, whatever shape that has.
CapturedImage Capture(TsrSize picture) {
    const double wide = std::max(Shape(picture), 16.0 / 9), high = wide / Shape(picture);
    return Render(MakeSurface(TileMode::Thin2DThin, {1920, 1080}, false),
                  [&](u32 x, u32 y) { return SceneAt(((x + 0.5) / 1920 - 0.5) * wide, ((y + 0.5) / 1080 - 0.5) * high); });
}
// Pixels in which two captures differ by more than an edge moved by a texel.
size_t Different(const CapturedImage& a, const CapturedImage& b) {
    size_t different = 0;
    const auto near_color = [](u32 one, u32 other) {
        for (int shift = 0; shift < 24; shift += 8) {
            if (std::abs(int(one >> shift & 0xFF) - int(other >> shift & 0xFF)) > 3) {
                return false;
            }
        }
        return true;
    };
    for (u32 y = 2; y + 2 < a.surface.height; ++y) {
        for (u32 x = 2; x + 2 < a.surface.width; ++x) {
            bool found = false;
            for (int dy = -1; dy <= 1 && !found; ++dy) {
                for (int dx = -1; dx <= 1 && !found; ++dx) {
                    found = near_color(Texel(a, x, y), Texel(b, u32(int(x) + dx), u32(int(y) + dy)));
                }
            }
            different += !found;
        }
    }
    return different;
}
void ThumbnailCapture() {
    const CapturedImage original = Capture({1920, 1080});
    for (const TsrSize size : {TsrSize{2580, 1080}, {3840, 1080}, {1920, 1200}, {1920, 1536}}) {
        const About about(Named(size));
        CapturedImage capture = Capture(size);
        CHECK(Different(capture, original) > 100000); // squeezed
        VideoCore::KeepOriginalFraming(capture, u32(size.width), u32(size.height));
        CHECK(Different(capture, original) < 100 && !VideoCore::IsBlack(capture));
    }
    CapturedImage same = original;
    VideoCore::KeepOriginalFraming(same, 1920, 1080);
    CHECK(same.texels == original.texels); // the original picture's captures stay as they are
    VideoCore::KeepOriginalFraming(same, 0, 0);
    CHECK(same.texels == original.texels);
}

// The renderer's side of the read-back, as tsrgpu.cpp does it.
struct Session {
    CapturedImage rendered;
    TsrSize picture;
    std::vector<u8> guest;
    int requests = 0;
};
Session* session;
int ReadBack(const TsrGpuSurface* asked) {
    ++session->requests;
    const CaptureRequest request{asked->address, TileMode(asked->tile_mode), asked->width, asked->height, asked->pitch, asked->bits_per_pixel};
    CapturedImage captured = session->rendered;
    if (!VideoCore::CanServeCapture(request, captured.surface)) {
        return 0;
    }
    VideoCore::KeepOriginalFraming(captured, u32(session->picture.width), u32(session->picture.height));
    const std::vector<u8> tiled = VideoCore::TileCapturedImage(captured);
    if (tiled.size() != session->guest.size()) {
        return 0;
    }
    session->guest = tiled;
    return 1;
}
// Saves with the hook the game's encoder calls, and returns what the encoder then reads.
Picture Saved(Session& save, bool readback = true) {
    session = &save;
    const CaptureSurface& surface = save.rendered.surface;
    const u32 params[16] = {u32(surface.tiling.tile_mode), 0, surface.width, surface.height, 1, 1, surface.pitch, 0, 0, 0, 32, 0};
    const u32 region[6] = {0, 0, 0, surface.width, 72, 1};
    GuestRegs regs{};
    regs.rsi = surface.address;
    regs.rdx = reinterpret_cast<uintptr_t>(params);
    regs.rcx = reinterpret_cast<uintptr_t>(region);
    capture_readback_set_handler(readback ? ReadBack : nullptr);
    capture_readback_hook(&regs);
    capture_readback_set_handler(nullptr);
    return Detiled(save.guest, surface);
}
Session SessionOf(TsrSize picture) {
    CapturedImage rendered = Capture(picture);
    const size_t size = rendered.surface.guest_size;
    return {std::move(rendered), picture, std::vector<u8>(size)};
}
void ThumbnailReadback() {
    for (const TsrSize size : {TsrSize{1920, 1080}, {2580, 1080}, {1920, 1440}}) {
        const About about(Named(size));
        Session save = SessionOf(size);
        const Picture read = Saved(save);
        CHECK(save.requests == 1);
        CapturedImage wanted = save.rendered;
        VideoCore::KeepOriginalFraming(wanted, u32(size.width), u32(size.height));
        CHECK(read.texels == Paint({1920, 1080}, [&](int x, int y) { return Texel(wanted, u32(x), u32(y)); }).texels);
    }
    Session other = SessionOf({2580, 1080}); // a target the renderer does not have as plain colour
    other.rendered.surface.plain_color = false;
    const Picture nothing = Saved(other);
    CHECK(other.requests == 1 && Count(nothing, 0) == nothing.texels.size());
}
void ThumbnailDetiling() {
    CapturedImage capture = Capture({3840, 1080});
    VideoCore::KeepOriginalFraming(capture, 3840, 1080);
    for (const TileMode mode : kModes) {
        CapturedImage image = Render(MakeSurface(mode, {1920, 1080}, false), [&](u32 x, u32 y) { return Texel(capture, x, y); });
        const Picture back = Detiled(VideoCore::TileCapturedImage(image), image.surface);
        CHECK(back.texels == Paint({1920, 1080}, [&](int x, int y) { return Texel(capture, u32(x), u32(y)); }).texels);
    }
}
void ThumbnailFraming() {
    Session original = SessionOf({1920, 1080});
    const Area ring = Extent(Saved(original), {kInk});
    CHECK(Near(double(ring.width) / ring.height, 1, 0.01));
    for (const TsrSize size : {TsrSize{2560, 1080}, {2580, 1080}, {3840, 1080}, {1920, 1200}, {1920, 1440}}) {
        const About about(Named(size));
        Session save = SessionOf(size);
        const Area seen = Extent(Saved(save), {kInk});
        CHECK(Close(seen, ring, 2) && Near(double(seen.width) / seen.height, 1, 0.01));
    }
    for (const TsrSize other : {TsrSize{512, 512}, {640, 960}}) { // pictures of the game's own stay whole
        CapturedImage image = Render(MakeSurface(TileMode::Thin2DThin, other, false), Scene);
        const std::vector<u8> before = image.texels;
        VideoCore::KeepOriginalFraming(image, 2580, 1080);
        CHECK(image.texels == before);
    }
}

// ------------------------------------------------------------------- renderers ---

std::string Source(const char* file) { return Read(tsr::PathFromUtf8(TSR_SOURCE_DIR) / tsr::PathFromUtf8(file)); }
bool Has(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }
// Each presenter takes the places the scenarios above are about; its commands are carried out in tsr-ultrawide-renderers-tests.
void Renderer(const char* presenter, std::initializer_list<const char*> parts) {
    const std::string text = Source(presenter);
    for (const char* part : parts) {
        const About about(part);
        CHECK(Has(text, part));
    }
    const std::string overlay = Source("gpu/shim/tsr_overlay.cpp"), shim = Source("gpu/shim/tsrgpu.cpp");
    CHECK(Has(overlay, "TsrPicture::Cover(") && Has(overlay, "CoverOutside(width, height);"));
    CHECK(Has(shim, "VideoCore::KeepOriginalFraming(captured"));
    for (const TsrSize screen : kScreens) { // the shape both arrive at
        const TsrSize target = TargetFor(screen);
        CHECK(TsrPicture::Fit(target.width, target.height, screen.width, screen.height) == (Area{0, 0, screen.width, screen.height}));
    }
}
void Vulkan() {
    Renderer("gpu/shadps4/video_core/renderer_vulkan/vk_presenter.cpp", {"TsrPicture::Frame(", "RecordPicture(cmdbuf", "TsrOverlay::Render("});
}
void OpenGl() {
    Renderer("gpu/shadps4/video_core/renderer_opengl/gl_presenter.cpp", {"DrawPicture(state", "TsrOverlay::RenderOpenGL("});
}
void Direct3D11() { // OpenGL ES through ANGLE: the OpenGL presenter, with the texture size OpenGL ES 3 promises
    OpenGl();
    for (const Target& target : Targets()) {
        CHECK(target.size.width <= 4096 && target.size.height <= 4096);
    }
    CHECK(Has(Source("gpu/shim/window.cpp"), "GraphicsApi::Angle"));
}

// ------------------------------------------------------------ the sides when a scene changes ---

struct Uncovered {
    int leftovers = 0;  // pictures shown with what an older one left beside them
    int late = 0;       // the most pictures with something beside them that were shown covered in a row
};
// A run of the game: `needs` is the middle part each picture has something in, 0 for all of it. The game asks while it makes a
// picture, which is shown `behind` pictures later.
template <typename Cover> Uncovered Run(Cover cover, const std::vector<float>& needs, float shape, int behind) {
    Uncovered result;
    int covered = 0;
    for (size_t made = 0; made < needs.size(); ++made) {
        const float asked = needs[made], need = made < size_t(behind) ? needs.front() : needs[made - size_t(behind)];
        const float kept = cover.Kept(asked, shape);
        result.leftovers += need > 0 && (kept <= 0 || std::abs(kept - shape) < std::abs(need - shape) - 1e-4f);
        covered = need <= 0 && kept > 0 ? covered + 1 : 0;
        result.late = std::max(result.late, covered);
        cover.Shown(asked, shape);
    }
    return result;
}
// Scenes, videos, a page of a wider shape and black, for one picture or for many.
std::vector<float> SceneChanges(float shape) {
    const float original = TsrPicture::kOriginalShape, page = shape > original ? original * 1.2f : original / 1.05f;
    std::vector<float> needs(8, original);
    for (const auto& [need, pictures] : {std::pair{0.0f, 12}, {original, 1}, {0.0f, 1}, {original, 6}, {page, 5}, {0.0f, 3}, {page, 4}, {original, 2}, {0.0f, 9}}) {
        needs.insert(needs.end(), size_t(pictures), need);
    }
    return needs;
}
void SidesAtSceneChanges() {
    for (const TsrSize size : {TsrSize{2560, 1600}, {3440, 1440}, {3414, 1440}, {5120, 1440}}) {
        const float shape = float(Shape(TargetFor(size)));
        for (int behind = 0; behind <= TsrPicture::SideCover::kPicturesOnTheirWay; ++behind) {
            const About about(Named(size) + ", " + std::to_string(behind) + " pictures behind");
            const Uncovered result = Run(TsrPicture::SideCover(), SceneChanges(shape), shape, behind);
            CHECK(result.leftovers == 0);
            CHECK(result.late <= TsrPicture::SideCover::kPicturesOnTheirWay + 2);
        }
    }
    TsrPicture::SideCover cover;
    CHECK(cover.Kept(0, 2.4f) == 0);
    CHECK(cover.Kept(TsrPicture::kOriginalShape, 2.4f) == TsrPicture::kOriginalShape); // at once
}
struct AtOnce {
    float Kept(float asked, float) const { return asked; }
    void Shown(float, float) {}
};
void SidesUncoveredAtOnce() {
    const float shape = 3440.0f / 1440;
    CHECK(Run(AtOnce(), SceneChanges(shape), shape, 0).leftovers == 0);
    CHECK(Run(AtOnce(), SceneChanges(shape), shape, 1).leftovers > 0 && Run(AtOnce(), SceneChanges(shape), shape, 2).leftovers > 0);
}
// A window dragged down to almost nothing still has a frame the presenter can make.
void SmallestWindows() {
    for (const float shape : {16.0f / 9, 3440.0f / 1440, 5120.0f / 1440, 1.6f}) {
        for (const auto& [width, height] : {std::pair{1, 1}, {1, 900}, {900, 1}, {2, 3}, {0, 0}}) {
            const About about(std::to_string(width) + "x" + std::to_string(height));
            const Area frame = TsrPicture::Frame(shape, width, std::max(height, 1));
            CHECK(frame.width >= 1 && frame.height >= 1 && frame.width <= std::max(width, 1) && frame.height <= std::max(height, 1));
        }
    }
}

// ---------------------------------------------------------------- counterproofs ---

void LeftoverSeen() {
    for (const TsrSize size : {TsrSize{3440, 1440}, {5120, 1440}, {1280, 960}}) {
        const About about(Named(size));
        const Picture bare = Present(GameFrame(TargetFor(size)), size, false);
        CHECK(Count(bare, kLeftover) > bare.texels.size() / 10); // without the cover the old frame is there
        CHECK(Count(Present(GameFrame(TargetFor(size)), size, true), kLeftover) == 0);
    }
}
void StretchedVideo() {
    for (const TsrSize size : {TsrSize{3440, 1440}, {5120, 1440}, {1280, 1024}}) {
        const About about(Named(size));
        const Area wrong = Extent(Present(GameFrame(TargetFor(size), true), size, true), {kInk});
        CHECK(!Near(double(wrong.width) / wrong.height, 1, 0.1));
        const Area right = Extent(Present(GameFrame(TargetFor(size)), size, true), {kInk});
        CHECK(Near(double(right.width) / right.height, 1, 0.01));
    }
}
void WrongPitch() {
    const CaptureSurface surface = MakeSurface(TileMode::Thin2DThin, {2580, 1080}, true);
    CHECK(surface.pitch != surface.width);
    CapturedImage image = Render(surface, Scene);
    image.linear_pitch = surface.width; // rows read as if they were not padded
    image.texels.resize(size_t(surface.width) * surface.height * 4);
    const Picture back = Detiled(VideoCore::TileCapturedImage(image), surface);
    const Picture wanted = Paint({2580, 1080}, [](int x, int y) { return Scene(u32(x), u32(y)); });
    CHECK(back.texels != wanted.texels);
    image.texels.pop_back();
    CHECK(VideoCore::TileCapturedImage(image).empty()); // too little for its size
    CaptureSurface unpadded = surface;
    unpadded.pitch = surface.width;
    CHECK(!VideoCore::CanServeCapture({kAddress, TileMode::Thin2DThin, 2580, 1080, unpadded.pitch, 32}, surface));
}
void BlackThumbnail() {
    Session save = SessionOf({2580, 1080});
    const Picture without = Saved(save, false);
    CHECK(Count(without, 0) == without.texels.size() && save.requests == 0); // issue 7
    const Picture with = Saved(save);
    CHECK(Count(with, 0) == 0 && Count(with, kBlack) < with.texels.size() / 10);
    CapturedImage black = Render(MakeSurface(TileMode::Thin2DThin, {1920, 1080}, false), [](u32, u32) { return kBlack; });
    VideoCore::KeepOriginalFraming(black, 2580, 1080);
    CHECK(VideoCore::IsBlack(black) && !VideoCore::IsBlack(save.rendered));
}

constexpr Scenario kScenarios[] = {
    {96, "16:9 video on 21:9 [headless presentation]", Video219},
    {97, "16:9 video on 32:9 [headless presentation]", Video329},
    {98, "16:9 video on 16:10 and squarer [headless presentation]", Video1610},
    {99, "fade to black [headless presentation]", BlackFade},
    {100, "fade to white [headless presentation]", [] { Fade(kWhite); }},
    {101, "Loading [headless presentation]", [] { Notice(0.78, 0.9, 0.97, 0.95); }},
    {102, "Saving [headless presentation]", [] { Notice(0.03, 0.05, 0.2, 0.1); }},
    {103, "nothing left over at the sides [headless presentation]", NothingLeftOver},
    {104, "Letterbox [headless presentation]", LetterboxKept},
    {105, "Stretch [headless presentation]", StretchKept},
    {106, "FSR 1 [mathematics]", Upscaling},
    {107, "RCAS [mathematics]", Sharpening},
    {108, "resizing [headless presentation]", Resizing},
    {109, "F11 [headless presentation]", FullScreenAndBack},
    {110, "monitor", ChosenMonitor},
    {133, "pitch", Pitch},
    {134, "alignment", Alignment},
    {135, "tiling", Tiling},
    {141, "capture for a thumbnail", ThumbnailCapture},
    {142, "read-back", ThumbnailReadback},
    {143, "detiling", ThumbnailDetiling},
    {144, "framing of a thumbnail", ThumbnailFraming},
    {161, "Vulkan [source]", Vulkan},
    {162, "OpenGL [source]", OpenGl},
    {163, "Direct3D 11 [source]", Direct3D11},
    {1101, "the sides when a scene begins or ends, up to two pictures behind [mathematics]", SidesAtSceneChanges},
    {1102, "the smallest windows [mathematics]", SmallestWindows},
    {1103, "counterproof: the sides uncovered at once", SidesUncoveredAtOnce},
    {188, "counterproof: an old frame at the sides", LeftoverSeen},
    {189, "counterproof: stretched video", StretchedVideo},
    {192, "counterproof: wrong pitch", WrongPitch},
    {193, "counterproof: black thumbnail", BlackThumbnail},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("ultrawide presentation", argc, argv); }
