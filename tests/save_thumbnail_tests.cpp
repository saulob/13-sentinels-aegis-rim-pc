// Save thumbnails (issue 7): the rendered capture has to reach guest memory in the layout the game's CPU encoder reads.
// The production tiler, request matching and detiler hook run here, against SDK addresses and, with the real boot
// images, the game's own detiler. No GPU, no window; the Vulkan and OpenGL downloads themselves need a running game.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include "boot_image.h"
#include "capture_readback.h"
#include "common/logging/log.h"
#include "test_pages.h"
#include "tsr_resolution.h"
#include "video_core/surface_capture.h"

namespace Common::Log {
bool ShouldLog(Level) {
    return true;
}
void Write(std::string_view, Level, const char*, int, const char*, std::string&& message) {
    std::printf("log: %s\n", message.c_str());
}
} // namespace Common::Log

namespace {

using AmdGpu::TileMode;
using VideoCore::CapturedImage;
using VideoCore::CaptureRequest;
using VideoCore::CaptureSurface;

int checks, failures;
#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        ++checks;                                                                                                      \
        if (!(condition)) {                                                                                            \
            ++failures;                                                                                                \
            std::printf("FAIL line %d: %s\n", __LINE__, #condition);                                                   \
        }                                                                                                              \
    } while (0)

constexpr VAddr kAddress = 0x10'0000'0000;

CaptureSurface MakeSurface(TileMode mode, u32 width, u32 height, bool neo) {
    const auto array_mode = AmdGpu::GetArrayMode(mode);
    u32 block_width = 8, block_height = 8;
    if (AmdGpu::IsMacroTiled(array_mode)) {
        const auto layout = AmdGpu::GetMacroTileLayout(mode, 32, 1, neo);
        const u32 pipes = layout.pipe_config == AmdGpu::PipeConfig::P16 ? 16 : 8;
        block_width *= layout.bank_width * pipes * layout.macro_tile_aspect;
        block_height *= layout.bank_height * layout.num_banks / layout.macro_tile_aspect;
    }
    CaptureSurface surface;
    surface.address = kAddress;
    surface.tiling = {mode, array_mode, 32, 1, neo, 0};
    surface.width = width;
    surface.height = height;
    surface.pitch = (width + block_width - 1) / block_width * block_width;
    surface.tiled_height = (height + block_height - 1) / block_height * block_height;
    surface.guest_size = surface.pitch * surface.tiled_height * 4;
    surface.plain_color = true;
    return surface;
}

CaptureRequest RequestFor(const CaptureSurface& surface) {
    return {surface.address, surface.tiling.tile_mode, surface.width, surface.height, surface.pitch, 32};
}

using Pattern = std::function<u32(u32 x, u32 y)>;

CapturedImage Render(const CaptureSurface& surface, const Pattern& pattern, u32 linear_pitch) {
    CapturedImage image{surface, linear_pitch, std::vector<u8>(size_t(linear_pitch) * surface.height * 4)};
    for (u32 y = 0; y < surface.height; ++y) {
        for (u32 x = 0; x < surface.width; ++x) {
            const u32 texel = pattern(x, y);
            std::memcpy(&image.texels[(size_t(y) * linear_pitch + x) * 4], &texel, 4);
        }
    }
    return image;
}

u32 Scene(u32 x, u32 y) {
    return 0xFF000000u | (x * 7 & 0xFF) << 16 | (y * 5 & 0xFF) << 8 | ((x >> 4 ^ y >> 3) & 0xFF);
}

using Texels = std::vector<u32>;

bool Shows(const Texels& picture, const CaptureSurface& surface, const Pattern& pattern) {
    if (picture.size() != size_t(surface.width) * surface.height) return false;
    for (u32 y = 0; y < surface.height; ++y) {
        for (u32 x = 0; x < surface.width; ++x) {
            if (picture[size_t(y) * surface.width + x] != pattern(x, y)) return false;
        }
    }
    return true;
}

bool AllZero(const Texels& picture) {
    return !picture.empty() && std::ranges::all_of(picture, [](u32 texel) { return texel == 0; });
}

struct AddressRow {
    unsigned tile_mode, bpp, alt_tile, x, y, offset;
};
const AddressRow address_rows[] = {
#include "tiling_addresses.inc"
};

void TestSdkAddresses() {
    int used = 0;
    for (const bool neo : {false, true}) {
        for (const TileMode mode : {TileMode::Thin2DThin, TileMode::Display2DThin}) {
            CaptureSurface surface = MakeSurface(mode, 1024, 1024, neo);
            const auto tiled = VideoCore::TileCapturedImage(Render(surface, [](u32 x, u32 y) { return y << 16 | x; }, 1024));
            CHECK(tiled.size() == surface.guest_size);
            for (const AddressRow& row : address_rows) {
                if (row.bpp != 32 || TileMode(row.tile_mode) != mode || (row.alt_tile != 0) != neo) continue;
                u32 texel = 0;
                if (row.offset + 4 <= tiled.size()) std::memcpy(&texel, &tiled[row.offset], 4);
                CHECK(texel == (row.y << 16 | row.x));
                ++used;
            }
        }
    }
    CHECK(used == 96);
}

Texels DetileWithPort(std::span<const u8> tiled, const CaptureSurface& surface) {
    const OpenGL::SurfaceTiler tiler{surface.tiling, surface.pitch, surface.tiled_height};
    std::vector<u8> linear(size_t(surface.pitch) * surface.tiled_height * 4);
    tiler.Detile(tiled.data(), tiled.size(), linear.data(), 1);
    Texels picture(size_t(surface.width) * surface.height);
    for (u32 y = 0; y < surface.height; ++y) {
        std::memcpy(&picture[size_t(y) * surface.width], &linear[size_t(y) * surface.pitch * 4], size_t(surface.width) * 4);
    }
    return picture;
}

void TestEveryResolution() {
    for (const TsrResolution& resolution : tsr_resolutions) {
        for (const TileMode mode : {TileMode::Thin2DThin, TileMode::Display2DThin, TileMode::Thin1DThin}) {
            const auto surface = MakeSurface(mode, resolution.width, resolution.height, resolution.pro_memory != 0);
            const u32 pitches[] = {surface.pitch, surface.width}; // Vulkan and OpenGL downloads
            for (const u32 linear_pitch : pitches) {
                const auto tiled = VideoCore::TileCapturedImage(Render(surface, Scene, linear_pitch));
                CHECK(tiled.size() == surface.guest_size);
                CHECK(Shows(DetileWithPort(tiled, surface), surface, Scene));
            }
        }
    }
}

// The bytes of a texel are never reordered: red first, blue first and any alpha come back as rendered.
void TestTexelBytes() {
    const auto surface = MakeSurface(TileMode::Thin2DThin, 228, 128, false);
    const std::array<std::array<u8, 4>, 6> colors{{{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255},
                                                   {10, 20, 30, 0}, {200, 100, 50, 128}, {1, 2, 3, 4}}};
    for (const bool blue_first : {false, true}) {
        const Pattern pattern = [&](u32 x, u32 y) {
            auto color = colors[(x / 5 + y / 3) % colors.size()];
            if (blue_first) std::swap(color[0], color[2]);
            u32 texel;
            std::memcpy(&texel, color.data(), 4);
            return texel;
        };
        const auto tiled = VideoCore::TileCapturedImage(Render(surface, pattern, surface.pitch));
        CHECK(Shows(DetileWithPort(tiled, surface), surface, pattern));
    }
}

void TestBlackImages() {
    const auto surface = MakeSurface(TileMode::Thin2DThin, 228, 128, false);
    const Pattern black = [](u32, u32) { return 0xFF000000u; };
    const Pattern dark = [](u32 x, u32 y) { return x == 200 && y == 100 ? 0xFF000001u : 0xFF000000u; };
    CHECK(VideoCore::IsBlack(Render(surface, black, surface.pitch)));
    CHECK(!VideoCore::IsBlack(Render(surface, dark, surface.pitch)));
    for (const Pattern& pattern : {black, dark}) {
        const auto tiled = VideoCore::TileCapturedImage(Render(surface, pattern, surface.pitch));
        CHECK(Shows(DetileWithPort(tiled, surface), surface, pattern));
    }
}

void TestRequestMatching() {
    const auto surface = MakeSurface(TileMode::Thin2DThin, 1920, 1080, false);
    const auto request = RequestFor(surface);
    const auto refused = [&](auto&& change) {
        auto other = request;
        auto image = surface;
        change(other, image);
        return !VideoCore::CanServeCapture(other, image);
    };
    CHECK(VideoCore::CanServeCapture(request, surface));
    CHECK(refused([](auto& r, auto&) { r.address += 256; }));
    CHECK(refused([](auto& r, auto&) { r.tile_mode = TileMode::Display2DThin; }));
    CHECK(refused([](auto& r, auto&) { r.num_bits = 64; }));
    CHECK(refused([](auto& r, auto&) { r.pitch += 128; }));
    CHECK(refused([](auto& r, auto&) { r.width = 0; }));
    CHECK(refused([](auto& r, auto&) { r.height = 0; }));
    CHECK(refused([](auto& r, auto&) { r.width = 0xFFFFFFFF; }));
    CHECK(refused([](auto& r, auto&) { r.height = 1081; }));
    CHECK(refused([](auto&, auto& image) { image.width = 1919; }));
    CHECK(refused([](auto&, auto& image) { image.plain_color = false; }));
}

void TestInconsistentSizes() {
    const auto good = Render(MakeSurface(TileMode::Thin2DThin, 228, 128, false), Scene, 256);
    CHECK(!VideoCore::TileCapturedImage(good).empty());
    const auto refused = [&](auto&& change) {
        auto image = good;
        change(image);
        return VideoCore::TileCapturedImage(image).empty();
    };
    CHECK(refused([](auto& i) { i.texels.pop_back(); }));
    CHECK(refused([](auto& i) { i.texels.clear(); }));
    CHECK(refused([](auto& i) { i.surface.guest_size -= 4; }));
    CHECK(refused([](auto& i) { i.surface.guest_size = 0; }));
    CHECK(refused([](auto& i) { i.surface.width = 0; }));
    CHECK(refused([](auto& i) { i.surface.height = 0; }));
    CHECK(refused([](auto& i) { i.linear_pitch = 0; }));
    CHECK(refused([](auto& i) { i.surface.pitch = 0xFFFFFF80; }));
    CHECK(refused([](auto& i) { i.surface.tiling.num_bits = 0; }));
}

template <typename T>
std::span<T> Aligned(std::vector<T>& storage, size_t count) {
    constexpr size_t kAlignment = 256;
    storage.assign(count + kAlignment / sizeof(T), T{});
    const auto address = (reinterpret_cast<uintptr_t>(storage.data()) + kAlignment - 1) / kAlignment * kAlignment;
    return {reinterpret_cast<T*>(address), count};
}

// The renderer's side of the readback: what the game rendered, and the guest memory its encoder reads.
struct Capture {
    CapturedImage rendered;
    std::vector<u8> storage;
    std::span<u8> guest_memory;
    TsrGpuSurface asked{};
    int requests = 0;

    explicit Capture(const CaptureSurface& surface, const Pattern& pattern)
        : rendered{Render(surface, pattern, surface.pitch)}, guest_memory{Aligned(storage, surface.guest_size)} {
        rendered.surface.address = reinterpret_cast<uintptr_t>(guest_memory.data());
    }
};
Capture* current;

int ReadBack(const TsrGpuSurface* surface) {
    ++current->requests;
    current->asked = *surface;
    const CaptureRequest request{surface->address, TileMode(surface->tile_mode), surface->width,
                                 surface->height,  surface->pitch,               surface->bits_per_pixel};
    if (!VideoCore::CanServeCapture(request, current->rendered.surface)) return 0;
    const auto tiled = VideoCore::TileCapturedImage(current->rendered);
    if (tiled.size() != current->guest_memory.size()) return 0;
    std::memcpy(current->guest_memory.data(), tiled.data(), tiled.size());
    return 1;
}

struct TilingParameters {
    u32 words[16]{};
};
TilingParameters ParametersFor(const CaptureSurface& surface) {
    const bool neo = surface.tiling.alt_tile;
    return {{u32(surface.tiling.tile_mode), neo, surface.width, surface.height, 1, 1, surface.pitch, 0, 0, neo ? 0x2000u : 0u, 32, 0}};
}
struct Region {
    u32 left, top, front, right, bottom, back;
};

void TestHookRequests() {
    const auto surface = MakeSurface(TileMode::Thin2DThin, 1920, 1080, false);
    Capture capture{surface, Scene};
    current = &capture;
    const auto params = ParametersFor(surface);
    Region region{0, 0, 0, 1920, 72, 1};
    GuestRegs regs{};
    regs.rsi = reinterpret_cast<uintptr_t>(capture.guest_memory.data());
    regs.rdx = reinterpret_cast<uintptr_t>(&params);
    regs.rcx = reinterpret_cast<uintptr_t>(&region);

    capture_readback_set_handler(nullptr);
    capture_readback_hook(&regs);
    CHECK(capture.requests == 0);
    capture_readback_set_handler(ReadBack);
    const GuestRegs before = regs;
    capture_readback_hook(&regs);
    CHECK(capture.requests == 1 && !std::memcmp(&before, &regs, sizeof(regs)));
    CHECK(capture.asked.address == regs.rsi && capture.asked.tile_mode == 14 && capture.asked.width == 1920 &&
          capture.asked.height == 1080 && capture.asked.pitch == 1920 && capture.asked.bits_per_pixel == 32);
    for (region.top = 72; region.top < 1080; region.top += 72) capture_readback_hook(&regs);
    CHECK(capture.requests == 1); // later strips of the same capture
    region.top = 0;
    region.left = 8;
    capture_readback_hook(&regs);
    region.left = 0;
    for (uint64_t GuestRegs::*pointer : {&GuestRegs::rsi, &GuestRegs::rdx, &GuestRegs::rcx}) {
        GuestRegs null = regs;
        null.*pointer = 0;
        capture_readback_hook(&null);
    }
    CHECK(capture.requests == 1);
    capture_readback_set_handler(nullptr);
}

struct Build {
    const char* key;
    const char* folder;
    const char* work;
    uint32_t detiler;
};
const Build builds[] = {
    {"CUSA19610-1.00", "CUSA19610-1.00", "image-1.00", 0x4a7920}, {"CUSA19610-1.01", "CUSA19610-1.01", "image-1.01", 0x4a8e80},
    {"CUSA19610-1.02", "CUSA19610-1.02", "image-1.02", 0x601090}, {"CUSA19610-1.00", "CUSA19620-1.00", "", 0x4a7920},
    {"CUSA19610-1.01", "CUSA19620-1.01", "", 0x4a8e80},           {"CUSA10602-1.00", "CUSA10602-1.00", "", 0x440090},
    {"CUSA10602-1.03", "CUSA10602-1.03", "", 0x4a70a0},           {"CUSA10602-1.04", "CUSA10602-1.04", "", 0x5ff320},
    {"CUSA18093-1.00", "CUSA18093-1.00", "", 0x4b24f0},
};

void TestUnknownBuilds() {
    std::vector<uint8_t> blank(0x700000);
    uint32_t site = 0;
    char why[160];
    std::vector<uint8_t> stubs(capture_readback_stub_bytes());
    for (const Build& build : builds) {
        CHECK(capture_readback_locate(blank.data(), blank.size(), build.key, &site, why, sizeof(why)) == CAPTURE_READBACK_MISMATCH && why[0]);
        CHECK(capture_readback_locate(blank.data(), 0x1000, build.key, &site, why, sizeof(why)) == CAPTURE_READBACK_MISMATCH);
        CHECK(!capture_readback_install(blank.data(), blank.size(), 0, build.key, stubs.data(), stubs.size()));
    }
    CHECK(capture_readback_locate(blank.data(), blank.size(), "CUSA99999-1.00", &site, why, sizeof(why)) == CAPTURE_READBACK_UNKNOWN_BUILD);
    CHECK(capture_readback_locate(blank.data(), blank.size(), nullptr, &site, nullptr, 0) == CAPTURE_READBACK_UNKNOWN_BUILD);
    CHECK(!capture_readback_install(blank.data(), blank.size(), 0, nullptr, stubs.data(), stubs.size()));
    CHECK(std::ranges::all_of(blank, [](uint8_t byte) { return byte == 0; }));
}

// The game's own detileSurfaceRegion, called as its thumbnail encoder does: strip after strip from the top.
class GameDetiler {
public:
    GameDetiler(const BootImage& image, uint32_t detiler) : size_{(image.size + 0xFFFF) & ~size_t{0xFFFF}}, detiler_{detiler} {
        pages_ = test_pages(size_ + kStubs, 1);
        if (!pages_) return;
        std::memcpy(pages_, image.bytes, image.size);
        // Unrelocated: the stack protector's cookie is the one import it reads.
        constexpr uint32_t kCookieLoad = 0x18;
        int32_t displacement;
        std::memcpy(&displacement, pages_ + detiler + kCookieLoad + 3, 4);
        const uint64_t cookie = reinterpret_cast<uintptr_t>(&cookie_);
        std::memcpy(pages_ + detiler + kCookieLoad + 7 + displacement, &cookie, 8);
    }
    ~GameDetiler() {
        if (pages_) test_pages_free(pages_, size_ + kStubs);
    }
    GameDetiler(const GameDetiler&) = delete;
    GameDetiler& operator=(const GameDetiler&) = delete;

    explicit operator bool() const { return pages_ != nullptr; }
    bool InstallReadback(const BootImage& image, const char* build) {
        return capture_readback_install(pages_, image.size, image.entry, build, pages_ + size_, kStubs) == 1;
    }
    Texels Encode(const Capture& capture) const {
        using Detile = int32_t(GUEST_HOOK_ABI*)(void*, const void*, const void*, const Region*, u32, u32);
        const auto detile = reinterpret_cast<Detile>(pages_ + detiler_);
        const CaptureSurface& surface = capture.rendered.surface;
        const auto params = ParametersFor(surface);
        constexpr u32 kStrip = 72;
        Texels picture(size_t(surface.width) * surface.height);
        std::vector<u32> storage;
        const auto strip = Aligned(storage, size_t(surface.width) * kStrip);
        for (u32 top = 0; top < surface.height; top += kStrip) {
            const Region region{0, top, 0, surface.width, std::min(surface.height, top + kStrip), 1};
            if (detile(strip.data(), capture.guest_memory.data(), &params, &region, surface.width, surface.width * kStrip)) return {};
            std::memcpy(&picture[size_t(top) * surface.width], strip.data(), size_t(region.bottom - top) * surface.width * 4);
        }
        return picture;
    }

private:
    static constexpr size_t kStubs = 0x10000;
    size_t size_;
    uint32_t detiler_;
    uint8_t* pages_{};
    uint64_t cookie_[2]{0x1122334455667788, 0};
};

void TestSites(const BootImage& image, const Build& build) {
    uint32_t site = 0;
    char why[160];
    CHECK(capture_readback_locate(image.bytes, image.size, build.key, &site, why, sizeof(why)) == CAPTURE_READBACK_FOUND &&
          site == build.detiler && !why[0]);
    for (const Build& other : builds) {
        if (std::string_view{other.key} == build.key) continue;
        CHECK(capture_readback_locate(image.bytes, image.size, other.key, &site, why, sizeof(why)) == CAPTURE_READBACK_MISMATCH);
    }
    image.bytes[build.detiler] ^= 1;
    CHECK(capture_readback_locate(image.bytes, image.size, build.key, &site, why, sizeof(why)) == CAPTURE_READBACK_MISMATCH &&
          std::strstr(why, "code differs"));
    image.bytes[build.detiler] ^= 1;
}

void TestGameEncoder() {
    size_t verified = 0;
    for (const Build& build : builds) {
        BootImage image{};
        if (!boot_image_load_build(build.folder, build.work, &image)) {
            CHECK(!boot_image_required());
            std::printf("skipped: no %s boot image (TSR_TEST_IMAGES)\n", build.folder);
            continue;
        }
        TestSites(image, build);
        GameDetiler before{image, build.detiler}, after{image, build.detiler};
        CHECK(before && after);
        if (before && after) {
            CHECK(after.InstallReadback(image, build.key));
            capture_readback_set_handler(ReadBack);
            for (const TsrResolution& resolution : tsr_resolutions) {
                const auto surface = MakeSurface(TileMode::Thin2DThin, resolution.width, resolution.height, resolution.pro_memory != 0);
                Capture lost{surface, Scene};
                current = &lost;
                CHECK(AllZero(before.Encode(lost))); // issue 7: without the readback the thumbnail is black
                CHECK(lost.requests == 0);
                Capture kept{surface, Scene};
                current = &kept;
                CHECK(Shows(after.Encode(kept), surface, Scene));
                CHECK(kept.requests == 1);
            }
            capture_readback_set_handler(nullptr);
            ++verified;
            std::printf("coverage: Save thumbnails by the game's own encoder | %s\n", build.folder);
        }
        std::free(image.bytes);
    }
    if (verified == std::size(builds)) std::printf("real boot images: the detiler of all nine builds reads the captured picture\n");
}

// The same without game code: the port's detiler stands for the encoder.
void TestCaptureReachesGuestMemory() {
    const auto surface = MakeSurface(TileMode::Thin2DThin, 1920, 1080, false);
    const auto encode = [&](Capture& capture, bool readback) {
        current = &capture;
        const auto params = ParametersFor(surface);
        const Region region{0, 0, 0, surface.width, 72, 1};
        GuestRegs regs{};
        regs.rsi = capture.rendered.surface.address;
        regs.rdx = reinterpret_cast<uintptr_t>(&params);
        regs.rcx = reinterpret_cast<uintptr_t>(&region);
        capture_readback_set_handler(readback ? ReadBack : nullptr);
        capture_readback_hook(&regs);
        capture_readback_set_handler(nullptr);
        return DetileWithPort(capture.guest_memory, surface);
    };
    Capture capture{surface, Scene};
    CHECK(AllZero(encode(capture, false)));
    CHECK(Shows(encode(capture, true), surface, Scene));

    // Saving again over the same render target shows the new scene, not the previous one.
    const Pattern later = [](u32 x, u32 y) { return Scene(y, x) ^ 0x00FFFFFF; };
    const u64 address = capture.rendered.surface.address;
    capture.rendered = Render(surface, later, surface.pitch);
    capture.rendered.surface.address = address;
    CHECK(Shows(encode(capture, true), surface, later));

    // Slots saved one after another keep their own pictures.
    std::vector<Capture> slots;
    const auto slot_scene = [](u32 slot) { return Pattern{[slot](u32 x, u32 y) { return Scene(x + slot * 31, y + slot * 17); }}; };
    for (u32 slot = 0; slot < 3; ++slot) slots.emplace_back(surface, slot_scene(slot));
    for (u32 slot = 0; slot < 3; ++slot) CHECK(Shows(encode(slots[slot], true), surface, slot_scene(slot)));
    for (u32 slot = 0; slot < 3; ++slot) CHECK(Shows(DetileWithPort(slots[slot].guest_memory, surface), surface, slot_scene(slot)));

    // A target the renderer does not have in this layout leaves guest memory alone.
    Capture other{surface, Scene};
    other.rendered.surface.pitch += 128;
    CHECK(AllZero(encode(other, true)) && other.requests == 1);
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    TestSdkAddresses();
    TestEveryResolution();
    TestTexelBytes();
    TestBlackImages();
    TestRequestMatching();
    TestInconsistentSizes();
    TestHookRequests();
    TestUnknownBuilds();
    TestCaptureReachesGuestMemory();
    TestGameEncoder();
    std::printf("save thumbnails: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
