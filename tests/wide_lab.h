// The game's picture in other shapes: its own camera, projection and world-to-interface code, run by themselves. The code
// comes from a real boot image where the player has one, and otherwise from an image made up of the places the port changes.
// What a picture should look like is worked out here, apart from the port's code.
#pragma once

#include "feature_lab.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "cheat_guest.h"
#include "test_pages.h"
#include "tsr_aspect.h"
#include "wide_code_lab.h"
#include "wide_view.h"

namespace lab {

inline constexpr double kOriginal = 16.0 / 9.0;
inline constexpr TsrSize kFullHd{1920, 1080};
inline double Shape(TsrSize size) { return double(size.width) / size.height; }
inline std::string Named(TsrSize size) { return std::to_string(size.width) + "x" + std::to_string(size.height); }
template <typename... Values> std::string Text(const char* format, Values... values) {
    char text[320];
    std::snprintf(text, sizeof(text), format, values...);
    return text;
}
inline std::string HexOf(const uint8_t* bytes, size_t count) {
    constexpr size_t kMost = 16;
    return Hex(bytes, std::min(count, kMost)) + (count > kMost ? "..." : "");
}

inline bool Near(double value, double wanted, double tolerance) {
    const bool same = std::abs(value - wanted) <= tolerance;
    if (!same) {
        fixture::compared = {value, wanted, tolerance, true};
    }
    return same;
}

// ------------------------------------------------------------------- projections ---

using Matrix = std::array<float, 16>; // points are rows
struct Point {
    double x = 0, y = 0, z = 0;
};
struct Pixel {
    double x = 0, y = 0;
    bool visible = false;
};

inline Pixel PixelOf(const Matrix& matrix, Point point, TsrSize target) {
    const double row[4] = {point.x, point.y, point.z, 1};
    double clip[4] = {};
    for (int column = 0; column < 4; ++column) {
        for (int i = 0; i < 4; ++i) {
            clip[column] += row[i] * matrix[size_t(4 * i + column)];
        }
    }
    const double x = clip[0] / clip[3], y = clip[1] / clip[3];
    return {(x + 1) / 2 * target.width, (1 - y) / 2 * target.height, clip[3] > 0 && std::abs(x) <= 1 && std::abs(y) <= 1};
}

// As the game makes one: the height of the view is fixed, its width follows the shape.
inline Matrix CameraOf(double shape, double degrees = 40) {
    constexpr double kNear = 100, kFar = 20000;
    const double f = 1 / std::tan(degrees * std::acos(-1.0) / 360);
    Matrix matrix{};
    matrix[0] = float(f / shape);
    matrix[5] = float(f);
    matrix[10] = float(kFar / (kNear - kFar));
    matrix[11] = -1;
    matrix[14] = float(kNear * kFar / (kNear - kFar));
    return matrix;
}
// The interface: 1920 x 1080 units around the centre.
inline Matrix InterfaceOf() {
    Matrix matrix{};
    matrix[0] = 2.0f / 1920;
    matrix[5] = 2.0f / 1080;
    matrix[10] = -1e-4f;
    matrix[15] = 1;
    return matrix;
}
inline Matrix Scaled(Matrix matrix, double x, double y) {
    for (size_t row = 0; row < 4; ++row) {
        matrix[4 * row] = float(matrix[4 * row] * x);
        matrix[4 * row + 1] = float(matrix[4 * row + 1] * y);
    }
    return matrix;
}

// ------------------------------------------------------------ what is wrong with a picture ---

struct Shot {
    TsrSize target;
    Matrix world, hud;
    double drawn_across = 1e9; // half the width of the scene the game has something to show in, 2500 away
};
using Problems = std::set<std::string>;

inline std::string Shown(const Problems& problems) {
    std::string text;
    for (const std::string& problem : problems) {
        text += (text.empty() ? "" : ", ") + problem;
    }
    return text.empty() ? "nothing" : text;
}

// How many pixels of the new picture one of the original has.
inline double SizeOf(TsrSize target, TsrSize original) {
    return Shape(target) >= kOriginal ? double(target.height) / original.height : double(target.width) / original.width;
}

// The original picture has to be in the middle of the new one with nothing moved, bent or cut, and more around it.
inline Problems Compare(const Shot& original, const Shot& shot) {
    Problems problems;
    const double size = SizeOf(shot.target, original.target);
    const auto from_centre = [](Pixel pixel, TsrSize target) { return Pixel{pixel.x - target.width / 2.0, pixel.y - target.height / 2.0, pixel.visible}; };
    int more_across = 0, more_down = 0, lost = 0, undrawn = 0;
    for (const double depth : {900.0, 2500.0, 9000.0}) {
        for (int column = -40; column <= 40; ++column) {
            for (int row = -20; row <= 20; ++row) {
                const Point point{column * 0.05 * depth, row * 0.05 * depth, -depth};
                const Pixel before = from_centre(PixelOf(original.world, point, original.target), original.target);
                const Pixel after = from_centre(PixelOf(shot.world, point, shot.target), shot.target);
                if (std::abs(before.x) > 1 && !Near(after.x / before.x, size, size * 0.004)) {
                    problems.insert("width of things");
                }
                if (std::abs(before.y) > 1 && !Near(after.y / before.y, size, size * 0.004)) {
                    problems.insert("height of things");
                }
                if (!column && !Near(after.x, before.x * size, 4)) {
                    problems.insert("centre");
                }
                lost += before.visible && !after.visible;
                const bool drawn = std::abs(point.x) * 2500 / depth <= shot.drawn_across;
                undrawn += after.visible && !drawn;
                more_across += after.visible && drawn && std::abs(before.x) > original.target.width / 2.0;
                more_down += after.visible && drawn && std::abs(before.y) > original.target.height / 2.0;
            }
        }
    }
    if (lost) problems.insert("cut off");
    if (undrawn) problems.insert("empty edges");
    if (Shape(shot.target) > kOriginal * 1.01 && !more_across) problems.insert("nothing more at the sides");
    if (Shape(shot.target) < kOriginal * 0.99 && !more_down) problems.insert("nothing more above and below");

    const Pixel zero = PixelOf(shot.hud, {0, 0, 0}, shot.target), corner = PixelOf(shot.hud, {960, 540, 0}, shot.target);
    const double unit = SizeOf(shot.target, kFullHd);
    if (!Near(zero.x, shot.target.width / 2.0, 0.6) || !Near(zero.y, shot.target.height / 2.0, 0.6)) problems.insert("interface centre");
    if (!Near(corner.x - zero.x, 960 * unit, 1.5) || !Near(zero.y - corner.y, 540 * unit, 1.5)) problems.insert("interface size");
    return problems;
}

// ------------------------------------------------------------------------ the game ---

// What each executable has where, written down apart from the port's own table. Two functions put a point of one render pass
// into another: the engine's, and the one the interface calls.
inline constexpr int kConversions = 2;
struct WideForm {
    const char *build, *region;
    bool later;
    uint32_t camera, viewport, textured, marker, first_world_pass;
    std::array<uint32_t, kConversions> conversions;
};
inline constexpr WideForm kWideForms[] = {
    {"CUSA19610-1.00", "USA and Europe", false, 0x1a780, 0x67c0f0, 0x65ad00, 0x17b00, 0x0b, {0x85710, 0x625e20}},
    {"CUSA19610-1.01", "USA and Europe", false, 0x1a780, 0x67e330, 0x65cf40, 0x17b00, 0x0b, {0x860b0, 0x627410}},
    {"CUSA19610-1.02", "USA", true, 0x1c7e0, 0x5b7c00, 0x5927a0, 0x19c20, 0x0b, {0x855f0, 0x55c3c0}},
    {"CUSA10602-1.00", "Japan", false, 0x1a5e0, 0x60eca0, 0x5ee7d0, 0x17930, 0x0a, {0x82dd0, 0x5baa00}},
    {"CUSA10602-1.03", "Japan", false, 0x1a740, 0x67c7d0, 0x65b310, 0x17ac0, 0x0b, {0x854a0, 0x625650}},
    {"CUSA10602-1.04", "Japan", true, 0x1c7e0, 0x5b5e90, 0x590a30, 0x19c20, 0x0b, {0x85030, 0x55a650}},
    {"CUSA18093-1.00", "Asia", false, 0x1a9d0, 0x681590, 0x660b90, 0x17d20, 0x0b, {0x87c80, 0x62cdd0}}};
struct PassLayout {
    uint32_t size, viewport, list, frame, frame_size, frame_index, queue;
};
inline constexpr PassLayout kLaterPass{0xb90, 0x280, 0x20, 0x3c0, 0x3e0, 0xb80, 0x3c0}, kEarlierPass{0x950, 0x1c0, 0x18, 0x300, 0x320, 0x940, 0x308};

inline const WideForm& WideFormOf(std::string_view build) {
    for (const WideForm& form : kWideForms) {
        if (build == form.build) {
            return form;
        }
    }
    throw std::runtime_error("no form of " + std::string(build));
}

inline uint32_t RelativeTarget(const uint8_t* image, uint32_t end) {
    int32_t displacement;
    std::memcpy(&displacement, image + end - 4, 4);
    return uint32_t(int64_t(end) + displacement);
}

// The conversions begin alike, so the code alone does not tell which one it is: every place it is at has to be known.
struct Conversion {
    std::string problem; // empty: this is the function
    std::vector<uint32_t> found;
    uint32_t engine = 0, passes = 0; // the functions that find the engine and a render pass
};
inline Conversion FindConversion(const uint8_t* image, uint64_t size, const WideForm& form, int which) {
    static const WideSnippet kUsual = ReadSnippet("554889e5415741565350c5f8100189d34189f74989fec5f81107e8????????488b784089dee8????????4889c3e8????????488b78404489fe"
                                                  "e8????????"),
                             kLater = ReadSnippet("554889e541574156415453c5f810014189d64189f74989fcc5f81107e8????????488b78404489f6e8????????4889c3e8????????"
                                                  "488b78404489fee8????????");
    const bool other_code = form.later && which == 1;
    const WideSnippet& code = other_code ? kLater : kUsual;
    const size_t length = code.bytes.size();
    const auto first_difference = [&](uint64_t at) {
        size_t i = 0;
        while (i < length && (!code.exact[i] || image[at + i] == code.bytes[i])) {
            ++i;
        }
        return i;
    };
    Conversion conversion;
    for (uint64_t at = 0; at + length <= size; ++at) {
        const auto* const next = static_cast<const uint8_t*>(std::memchr(image + at, code.bytes[0], size - length + 1 - at));
        if (!next) {
            break;
        }
        at = uint64_t(next - image);
        if (first_difference(at) == length) {
            conversion.found.push_back(uint32_t(at));
        }
    }
    const uint32_t wanted = form.conversions[size_t(which)];
    const std::vector<uint32_t> all = form.later ? std::vector{wanted} : std::vector(form.conversions.begin(), form.conversions.end());
    const auto list = [](const std::vector<uint32_t>& places) {
        std::string text;
        for (const uint32_t place : places) {
            text += (text.empty() ? "" : ", ") + Text("0x%x", place);
        }
        return text.empty() ? "nowhere" : text;
    };
    std::string problem;
    if (wanted + length > size) {
        problem = "outside the image";
    } else if (const size_t at = first_difference(wanted); at != length) {
        problem = Text("byte +0x%zx at 0x%zx is %02x instead of %02x", at, wanted + at, unsigned(image[wanted + at]), unsigned(code.bytes[at]));
    } else if (conversion.found != all) {
        problem = "the code is at other places";
    } else {
        std::vector<uint32_t> calls;
        for (size_t i = 1; i < length; ++i) {
            if (!code.exact[i] && code.exact[i - 1]) {
                calls.push_back(RelativeTarget(image, uint32_t(wanted + i + 4)));
            }
        }
        // Where the renderer keeps its passes, and how large one is.
        const PassLayout& pass = form.later ? kLaterPass : kEarlierPass;
        constexpr uint32_t kList = 3, kSize = 34;
        uint32_t pass_size = 0;
        if (calls.size() != 4 || calls[0] != calls[2] || calls[1] != calls[3] || calls[0] >= size || calls[1] + 64ull > size) {
            problem = "it calls other functions";
        } else if (std::memcpy(&pass_size, image + calls[1] + kSize, 4); image[calls[1] + kList] != pass.list || pass_size != pass.size) {
            problem = Text("the function at 0x%x finds passes of 0x%x bytes instead of 0x%x", calls[1], pass_size, pass.size);
        }
        if (problem.empty()) {
            conversion.engine = calls[0];
            conversion.passes = calls[1];
        }
    }
    if (!problem.empty()) {
        conversion.problem = Text("conversion %d of %s, expected at 0x%x: ", which + 1, form.build, wanted) + problem + "; its code is there " +
                             std::to_string(conversion.found.size()) + " times (" + list(conversion.found) + "), expected " +
                             std::to_string(all.size()) + " (" + list(all) + ")";
    }
    return conversion;
}

inline float GUEST_HOOK_ABI HostTangent(float angle) { return std::tan(angle); }

struct Corners {
    std::array<std::array<float, 2>, 4> at{};
};
struct Span {
    uint32_t from = 0, to = 0; // the first byte and the one behind the last
    bool operator==(const Span&) const = default;
};

// Where two images of one size differ; differences closer than `together` count as one.
inline std::vector<Span> Differences(const uint8_t* before, const uint8_t* after, uint64_t size, uint32_t together = 1) {
    constexpr uint32_t kBlock = 4096;
    std::vector<Span> spans;
    for (uint32_t block = 0; block < size; block += kBlock) {
        const uint32_t end = uint32_t(std::min<uint64_t>(size, uint64_t(block) + kBlock));
        if (!std::memcmp(before + block, after + block, end - block)) {
            continue;
        }
        for (uint32_t at = block; at < end; ++at) {
            if (before[at] == after[at]) {
                continue;
            }
            if (!spans.empty() && at - spans.back().to < together) {
                spans.back().to = at + 1;
            } else {
                spans.push_back({at, at + 1});
            }
        }
    }
    return spans;
}

class WideGame {
public:
    static constexpr uint32_t kMadeUpSize = 0x710000, kConstants = 0x700000, kWorldPass = 0x0b, kInterfacePass = 0x60, kPasses = 0x80;

    explicit WideGame(const WideForm& form, const std::string* boot = nullptr) : form(form), real(boot != nullptr), pass_(form.later ? kLaterPass : kEarlierPass) {
        passes_.resize(pass_.size * kPasses / 8 + 8);
        boot ? Link(*boot) : MakeUp();
        original_.assign(image(), image() + size_);
        step_ = "prepared";
    }
    ~WideGame() {
        Remove();
        test_pages_free(pages_, room_);
    }
    WideGame(const WideGame&) = delete;
    WideGame& operator=(const WideGame&) = delete;

    uint8_t* image() { return pages_; }
    uint64_t size() const { return size_; }
    uint64_t entry() const { return entry_; }
    uint8_t* stubs() { return pages_ + size_; }
    const std::vector<uint8_t>& original() const { return original_; }
    uint32_t At(WideSite site) const { return sites_[site].offset; }
    const WideSiteFound& Site(WideSite site) const { return sites_[site]; }

    // As the loader does it. One game at a time: the hooks know one picture.
    bool Install(TsrSize target) {
        Remove();
        if (active_) {
            active_->Remove();
        }
        why[0] = 0;
        picture_ = target;
        step_ = "installing the hooks";
        installed_ = wide_view_install(pages_, size_, entry_, form.build, target.width, target.height, stubs(), wide_view_stub_bytes(), why, sizeof(why)) == 1;
        active_ = installed_ ? this : nullptr;
        return installed_;
    }
    void Remove() {
        PutBack(0);
        if (installed_) {
            wide_view_remove(pages_);
            wide_view_set_cover_handler(nullptr);
            installed_ = false;
            active_ = nullptr;
        }
    }
    bool Untouched() const { return !std::memcmp(original_.data(), pages_, original_.size()); }
    // Every byte that is not the original one.
    std::vector<Span> Changed() const { return Differences(original_.data(), pages_, size_, 8); }
    // What a failure needs to be understood without running it again.
    std::string State() const {
        std::string text = Text("build %s (%s), %s image of 0x%llx bytes\n", form.build, form.region, real ? "real" : "synthetic", (unsigned long long)size_);
        const TsrAspectKind kind = tsr_aspect_kind(picture_.width, picture_.height);
        text += "picture " + Named(picture_) + Text(", shape %.4f, ", Shape(picture_)) +
                (!installed_ ? "original mode, hooks not installed" : Text("%s, hooks installed at %d places", kind == TSR_ASPECT_WIDER ? "True Ultrawide" : "True Aspect Ratio", wide_view_site_count(form.build))) +
                (*why ? std::string(", ") + why : "") + "\n";
        text += "last step: " + step_ + "\n";
        constexpr size_t kMost = 6;
        const std::vector<Span> changed = Changed();
        text += changed.empty() ? "the image is as it was prepared\n" : std::to_string(changed.size()) + " places of the image changed\n";
        for (size_t i = 0; i < std::min(changed.size(), kMost); ++i) {
            const auto [from, to] = changed[i];
            text += Text("0x%x, %u bytes of %s, by %s: ", from, to - from, SectionOf(from), ChangedBy(from)) + HexOf(&original_[from], to - from) + " is now " +
                    HexOf(pages_ + from, to - from) + "\n";
        }
        return text;
    }
    const char* SectionOf(uint32_t at) const {
        if (!real) {
            return at < kConstants ? "code" : "data";
        }
        for (const auto& [from, length, access] : segments_) {
            if (at >= from && at - from < length) {
                return access & 1 ? "code" : "data";
            }
        }
        return "no segment";
    }
    const char* ChangedBy(uint32_t at) const {
        for (const auto& [from, bytes] : changes_) {
            if (at >= from && at - from < bytes.size()) {
                return "the test";
            }
        }
        for (const WideSiteFound& site : sites_) {
            if (installed_ && site.offset && at >= site.offset && at - site.offset < site.length) {
                return "the port's hooks";
            }
        }
        return "something unknown";
    }
    // What was written into a real image before it counted as the original: addresses, and what the game sets up when it starts.
    const std::vector<Span>& Prepared() const { return prepared_; }

    // The camera for a render target: the game's own code in a real image.
    Matrix Camera(TsrSize target, double degrees = 40) {
        step_ = Text("camera at 0x%x for %s", form.camera, Named(target).c_str());
        if (!real) {
            return CameraOf(Shape(target), degrees);
        }
        alignas(64) Matrix matrix{};
        CallWithNumbers(form.camera, matrix.data(), {float(degrees), float(target.width), float(target.height), 100, 20000});
        return matrix;
    }
    // The projection a render pass ends up with.
    Matrix Set(uint32_t pass, const Matrix& projection, TsrSize viewport) {
        step_ = Text("projection of pass 0x%x at 0x%x", pass, At(WIDE_SITE_PROJECTION));
        uint8_t* const at = Pass(pass);
        static constexpr Matrix kIdentity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        const float area[4] = {0, 0, float(viewport.width), float(viewport.height)};
        std::memcpy(at, kIdentity.data(), sizeof(kIdentity));
        std::memset(at + 0x80, 0, sizeof(Matrix));
        if (real) {
            CallWithNumbers(form.viewport, at, {area[0], area[1], area[2], area[3]});
        } else {
            std::memcpy(at + pass_.viewport, area, sizeof(area));
        }
        alignas(64) Matrix given = projection;
        GuestState state = Registers();
        state.rdi = Address(at);
        state.rsi = Address(given.data());
        guest_code_run(&state, pages_ + At(WIDE_SITE_PROJECTION), 0);
        ++runs;
        fixture::Require(given == projection, __LINE__, "the game's own matrix is left alone");
        Matrix stored;
        std::memcpy(stored.data(), at + 0x80, sizeof(stored));
        return stored;
    }
    Shot Take(TsrSize target, double degrees = 40) {
        picture_ = target;
        Shot shot{target, Set(kWorldPass, Camera(target, degrees), target), Set(kInterfacePass, InterfaceOf(), target)};
        shot.drawn_across = LimitAcross(degrees, 2500);
        return shot;
    }

    // Where the game's own code puts a place of the world in the interface, after Take(). Only a real image has it.
    Point ToInterface(Point place, int conversion = 0) { return Between(kInterfacePass, kWorldPass, place, conversion); }
    // Back from there, with the z it came with. The first conversion does not divide by less than 0.001, so it works only to a
    // depth of 1000, in the original picture too.
    Point ToScene(Point place, int conversion) { return Between(kWorldPass, kInterfacePass, place, conversion); }
    // Which place of the world the game takes a pixel of the target for; its tests of what is in view use the corners.
    Point ToWorld(Pixel pixel, double depth) {
        step_ = Text("pixel %.1f, %.1f to the world", pixel.x, pixel.y);
        std::array<float, 16> inverse;
        std::memcpy(inverse.data(), Pass(kWorldPass) + 0x140, sizeof(inverse));
        double at[4];
        for (size_t column = 0; column < 4; ++column) {
            at[column] = pixel.x * inverse[column] + pixel.y * inverse[4 + column] + 0.5 * inverse[8 + column] + inverse[12 + column];
        }
        const double along = -depth / (at[2] / at[3]);
        return {at[0] / at[3] * along, at[1] / at[3] * along, -depth};
    }

    // The points a function that fills the screen is given, after the hook.
    Corners Fill(WideSite site, Corners corners, int count) {
        GuestState state = Registers();
        uint64_t* const arguments[] = {&state.rsi, &state.rdx, &state.rcx, &state.r8};
        for (int i = 0; i < count; ++i) {
            *arguments[i] = Address(corners.at[size_t(i)].data());
        }
        const Probe probe(*this, site);
        Watch(At(site) + Site(site).length, true);
        guest_code_run(&state, pages_ + At(site), 0);
        return Seen(corners, count);
    }
    // The same at a place that draws a textured rectangle: two corners.
    Corners Draw(WideSite site, Corners corners) {
        GuestState state = Registers();
        state.rsi = Address(corners.at[0].data());
        state.rdx = Address(corners.at[1].data());
        const Probe probe(*this, site);
        RunCall(site, state);
        return Seen(corners, 2);
    }
    // The room the test for "on the screen" leaves around it.
    std::array<float, 2> MarkerRoom(float across, float down) {
        GuestState state = Registers();
        std::memcpy(state.xmm[2], &across, 4);
        std::memcpy(state.xmm[3], &down, 4);
        const Probe probe(*this, WIDE_SITE_MARKER);
        RunCall(WIDE_SITE_MARKER, state);
        std::array<float, 2> room;
        std::memcpy(room.data(), &seen_[4], sizeof(room));
        return room;
    }
    float LimitTangent(double degrees) {
        const Probe probe(*this, WIDE_SITE_LIMIT_FOV);
        const uint32_t site = At(WIDE_SITE_LIMIT_FOV);
        const uint64_t host = reinterpret_cast<uint64_t>(&HostTangent);
        std::vector<uint8_t> jump{0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
        std::memcpy(&jump[2], &host, 8);
        Change(Target(original_.data(), site + 5), jump);
        EndAt(site + 5);
        GuestState state = Registers();
        const float half = float(degrees * std::acos(-1.0) / 360);
        std::memcpy(state.xmm[0], &half, 4);
        guest_code_run(&state, pages_ + site, 1);
        float tangent;
        std::memcpy(&tangent, state.xmm[0], 4);
        return tangent;
    }
    // How far to the side and how far up the camera's limits take the view to reach.
    double LimitAcross(double degrees, double distance) { return distance * LimitTangent(degrees) / Constant(WIDE_SITE_LIMIT_SHAPE)[0]; }
    double LimitUp(double degrees, double distance) { return distance * LimitTangent(degrees); }

    // What the instruction at a place reads.
    std::array<float, 4> Constant(WideSite site) {
        std::array<float, 4> value;
        std::memcpy(value.data(), pages_ + Target(pages_, At(site) + Site(site).length), sizeof(value));
        return value;
    }

    // Records a frame in which these passes draw something, and says whether the sides are to be covered.
    bool Covers(const std::set<uint32_t>& drawing, uint32_t frame = 0) {
        static uint64_t commands[2][4];
        commands[0][1] = commands[0][2] = commands[1][1] = 0x1000;
        commands[1][2] = 0x1040;
        for (uint32_t id = 0; id < kPasses; ++id) {
            uint8_t* const pass = Pass(id);
            const uint32_t recorded = ~frame & 1;
            std::memcpy(pass + pass_.frame_index, &frame, 4);
            for (uint32_t which = 0; which < 2; ++which) { // the other frame always has something
                uint8_t* const queues = pass + pass_.frame + which * pass_.frame_size + pass_.queue;
                const uint64_t begin = Address(commands[which != recorded || drawing.contains(id)]);
                const uint64_t end = begin + 0x20;
                std::memcpy(queues, &begin, 8);
                std::memcpy(queues + 8, &end, 8);
            }
        }
        const uint64_t list[3] = {0, Address(Pass(0)), Address(Pass(kPasses))};
        const Probe probe(*this, WIDE_SITE_PASSES);
        Watch(At(WIDE_SITE_PASSES) + Site(WIDE_SITE_PASSES).length, true);
        covered_ = -1;
        wide_view_set_cover_handler([](int covered) { covered_ = covered; });
        GuestState state = Registers();
        state.rdx = Address(list);
        guest_code_run(&state, pages_ + At(WIDE_SITE_PASSES), 0);
        fixture::Require(covered_ >= 0, __LINE__, "the hook looked at the frame");
        return covered_ != 0;
    }
    void ShowIllustration(WideSite site) {
        GuestState state = Registers();
        const Corners corners;
        state.rsi = Address(corners.at[0].data());
        state.rdx = Address(corners.at[1].data());
        const Probe probe(*this, site);
        RunCall(site, state);
    }

    // Until Remove() or the next Install().
    void Change(uint32_t at, const std::vector<uint8_t>& bytes) {
        changes_.emplace_back(at, std::vector<uint8_t>(pages_ + at, pages_ + at + bytes.size()));
        std::memcpy(pages_ + at, bytes.data(), bytes.size());
    }

    const WideForm& form;
    const bool real;
    char why[200] = "";
    int runs = 0; // how often the game's camera and projection code ran

private:
    // What a measurement writes around a place is gone again when it ends.
    class Probe {
    public:
        Probe(WideGame& game, WideSite site) : game_(game), before_(game.changes_.size()) {
            game.step_ = Text("%s at 0x%x", wide_site_name(site), game.At(site));
        }
        ~Probe() { game_.PutBack(before_); }
        Probe(const Probe&) = delete;
        Probe& operator=(const Probe&) = delete;

    private:
        WideGame& game_;
        const size_t before_;
    };
    void PutBack(size_t count) {
        for (; changes_.size() > count; changes_.pop_back()) {
            std::memcpy(pages_ + changes_.back().first, changes_.back().second.data(), changes_.back().second.size());
        }
    }

    static uint64_t Address(const void* at) { return reinterpret_cast<uint64_t>(at); }
    static GuestState Registers() {
        GuestState state{};
        state.rflags = 0x202;
        return state;
    }
    void CallWithNumbers(uint32_t function, void* object, std::array<float, 5> numbers) {
        GuestState state = Registers();
        state.rdi = Address(object);
        for (size_t i = 0; i < numbers.size(); ++i) {
            std::memcpy(state.xmm[i], &numbers[i], 4);
        }
        guest_code_run(&state, pages_ + function, 0);
        ++runs;
    }
    Point Between(uint32_t to_pass, uint32_t from_pass, Point place, int conversion) {
        const uint32_t function = form.conversions[size_t(conversion)];
        step_ = Text("conversion %d at 0x%x, from pass 0x%x to 0x%x, of %.1f, %.1f, %.1f", conversion + 1, function, from_pass, to_pass, place.x, place.y, place.z);
        fixture::Require(real, __LINE__, "only a real image has the conversion");
        alignas(16) const float from[4] = {float(place.x), float(place.y), float(place.z), 1};
        alignas(16) float to[4] = {};
        GuestState state = Registers();
        state.rdi = Address(to);
        state.rsi = to_pass;
        state.rdx = from_pass;
        state.rcx = Address(from);
        guest_code_run(&state, pages_ + function, 0);
        ++runs;
        return {to[0], to[1], to[2]};
    }
    static uint32_t Target(const uint8_t* image, uint32_t end) { return RelativeTarget(image, end); }
    uint8_t* Pass(uint32_t id) {
        const uint64_t start = (Address(passes_.data()) + 31) / 32 * 32;
        return reinterpret_cast<uint8_t*>(start) + id * pass_.size;
    }
    void Allocate(uint64_t size) {
        size_ = size;
        room_ = size + wide_view_stub_bytes() + 0x100;
        pages_ = test_pages(room_, 1);
        if (!pages_) {
            throw std::runtime_error("no memory for the game's image");
        }
    }
    void Locate(WideViewLocate wanted) {
        const WideViewLocate located = wide_view_locate(pages_, size_, form.build, sites_.data(), why, sizeof(why));
        fixture::Require(located == wanted, __LINE__, std::string("the places of the hooks in the image of ") + form.build + ": " + (*why ? why : "all there"));
        why[0] = 0;
    }

    // Writes the registers a function is given and leaves it, or the function whose first six bytes made a frame.
    void Watch(uint32_t at, bool has_frame) {
        std::vector<uint8_t> code{0x49, 0xba, 0, 0, 0, 0, 0, 0, 0, 0, 0x49, 0x89, 0x32, 0x49, 0x89, 0x52, 0x08, 0x49, 0x89, 0x4a, 0x10, 0x4d, 0x89, 0x42, 0x18,
                                  0xf3, 0x41, 0x0f, 0x11, 0x52, 0x20, 0xf3, 0x41, 0x0f, 0x11, 0x5a, 0x24};
        const uint64_t cell = Address(seen_);
        std::memcpy(&code[2], &cell, 8);
        const std::vector<uint8_t> leave = has_frame ? std::vector<uint8_t>{0x48, 0x89, 0xec, 0x5d, 0xc3} : std::vector<uint8_t>{0xc3};
        code.insert(code.end(), leave.begin(), leave.end());
        Change(at, code);
    }
    void EndAt(uint32_t at) {
        std::vector<uint8_t> code{0xff, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        const uint64_t end = Address(guest_code_end);
        std::memcpy(&code[6], &end, 8);
        Change(at, code);
    }
    void RunCall(WideSite site, GuestState& state) {
        const uint32_t at = At(site);
        Watch(Target(original_.data(), at + 5), false);
        EndAt(at + 5);
        guest_code_run(&state, pages_ + at, 1);
    }
    Corners Seen(const Corners& given, int count) const {
        Corners seen = given;
        for (int i = 0; i < count; ++i) {
            std::memcpy(seen.at[size_t(i)].data(), reinterpret_cast<const void*>(seen_[i]), 8);
        }
        return seen;
    }

    void MakeUp() {
        Allocate(kMadeUpSize);
        std::memset(pages_, 0xcc, size_);
        Locate(WIDE_VIEW_MISMATCH);
        for (int site = 0; site < WIDE_SITE_COUNT; ++site) {
            const WideSnippet code = WideCode(form.build, WideSite(site));
            for (size_t i = 0; i < code.bytes.size(); ++i) {
                if (code.exact[i]) {
                    pages_[At(WideSite(site)) - code.site + i] = code.bytes[i];
                }
            }
        }
        std::memcpy(pages_ + kConstants, kWideConstants.data(), sizeof(kWideConstants));
        const uint32_t tangent = kConstants + 0x1000;
        for (int site = WIDE_SITE_COPY_0; site < WIDE_SITE_COUNT; ++site) {
            if (!At(WideSite(site))) {
                continue;
            }
            const uint32_t end = At(WideSite(site)) + uint32_t(WideCode(form.build, WideSite(site)).site_length);
            const uint32_t target = site >= WIDE_SITE_FIRST_CONSTANT ? kConstants + 16 * uint32_t(site - WIDE_SITE_FIRST_CONSTANT)
                                    : site == WIDE_SITE_MARKER       ? form.marker
                                    : site == WIDE_SITE_LIMIT_FOV    ? tangent
                                                                     : form.textured;
            const uint32_t displacement = target - end;
            std::memcpy(pages_ + end - 4, &displacement, 4);
        }
        // The rest of the function that takes a projection: it keeps the matrix.
        std::vector<uint8_t> keep;
        for (uint8_t row = 0; row < 4; ++row) {
            keep.insert(keep.end(), {0xc5, 0xf8, 0x10, 0x46, uint8_t(16 * row), 0xc5, 0xf8, 0x11, 0x87, uint8_t(0x80 + 16 * row), 0, 0, 0});
        }
        keep.insert(keep.end(), {0x48, 0x83, 0xc4, 0x08, 0x5b, 0x5d, 0xc3});
        std::memcpy(pages_ + At(WIDE_SITE_PROJECTION) + WideCode(form.build, WIDE_SITE_PROJECTION).bytes.size(), keep.data(), keep.size());
        entry_ = 0x10;
        Locate(WIDE_VIEW_FOUND);
    }

    void Link(const std::string& boot) {
        const auto word = [&](size_t at) { return ValueAt<uint64_t>(boot, at); };
        Allocate(word(8));
        entry_ = word(16);
        const uint64_t segments = word(24), relocations = word(32), imports = word(40);
        size_t at = 96;
        at += 8 + word(at) * 56;
        at += 8 + word(at) * 24;
        const size_t table = at + segments * 24 + imports * 128;
        if (table + relocations * 32 + size_ != boot.size()) {
            throw std::runtime_error("the boot image is not whole");
        }
        for (uint64_t i = 0; i < segments; ++i) {
            segments_.push_back({word(at + 24 * i), word(at + 24 * i + 8), word(at + 24 * i + 16)});
        }
        std::memcpy(pages_, boot.data() + (boot.size() - size_), size_);
        uint8_t* const nothing = pages_ + size_ + wide_view_stub_bytes(); // what the game imports: a function that returns, and zeros
        std::memset(nothing, 0, 0x100);
        nothing[0] = 0xc3;
        for (uint64_t i = 0; i < relocations; ++i) {
            const uint64_t target = word(table + i * 32), kind = word(table + i * 32 + 8), value = word(table + i * 32 + 16);
            const uint64_t address = Address(kind == 0 ? pages_ + value : kind == 1 ? nothing : nothing + 0x10);
            Prepare(uint32_t(target), &address, 8);
        }
        Locate(WIDE_VIEW_FOUND);
        const Matrix identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // the game makes it when it starts
        Prepare(Target(pages_, form.camera + 7), identity.data(), sizeof(identity));

        uint32_t engine_at = 0;
        for (int which = 0; which < kConversions; ++which) {
            const Conversion conversion = FindConversion(pages_, size_, form, which);
            fixture::Require(conversion.problem.empty() && (!which || conversion.engine == engine_at), __LINE__,
                             conversion.problem.empty() ? std::string("the conversions of ") + form.build + " ask for the same engine" : conversion.problem);
            engine_at = conversion.engine;
        }
        // The engine it asks for has only a renderer, and that only its passes.
        engine_[8] = Address(renderer_);
        renderer_[pass_.list / 8] = Address(Pass(0));
        renderer_[pass_.list / 8 + 1] = Address(Pass(kPasses));
        std::vector<uint8_t> getter{0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xc3};
        const uint64_t engine = Address(engine_);
        std::memcpy(&getter[2], &engine, 8);
        Prepare(engine_at, getter.data(), getter.size());
    }
    void Prepare(uint32_t at, const void* bytes, size_t size) {
        std::memcpy(pages_ + at, bytes, size);
        prepared_.push_back({at, uint32_t(at + size)});
    }

    static inline WideGame* active_ = nullptr;
    static inline int covered_ = 0;
    const PassLayout pass_;
    uint8_t* pages_ = nullptr;
    uint64_t size_ = 0, entry_ = 0;
    size_t room_ = 0;
    bool installed_ = false;
    TsrSize picture_ = kFullHd;
    std::string step_ = "nothing";
    std::vector<Span> prepared_;
    std::vector<std::array<uint64_t, 3>> segments_;
    std::array<WideSiteFound, WIDE_SITE_COUNT> sites_{};
    std::vector<uint8_t> original_;
    std::vector<uint64_t> passes_;
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> changes_;
    uint64_t engine_[16] = {}, renderer_[16] = {}, seen_[8] = {};
};

// ---------------------------------------------------------------------- all of them ---

inline std::string BootOf(const std::string& build, const fs::path& folder = RealImages()) { return ReadWhole(folder / build / "boot.bin"); }

// A real image that is not here is never taken for one that passed.
inline bool ImagesDemanded() {
    const char* const named = std::getenv("TSR_TEST_IMAGES");
    return named && *named;
}
inline void MissingImages(size_t missing, size_t all) {
    if (!missing) {
        return;
    }
    CHECK(!ImagesDemanded());
    Skip(std::to_string(missing) + " of the " + std::to_string(all) + " real boot images are not here (cache\\test-images or TSR_TEST_IMAGES)");
}

// An executable as a made-up image or the real one, opened once. nullptr: the real one is not here.
inline WideGame* GameOf(const WideForm& form, bool real) {
    static std::map<std::pair<std::string, bool>, std::unique_ptr<WideGame>> games;
    std::unique_ptr<WideGame>& game = games[{form.build, real}];
    if (!game) {
        const std::string boot = real ? BootOf(form.build) : "";
        if (real && boot.empty()) {
            return nullptr;
        }
        game = std::make_unique<WideGame>(form, real ? &boot : nullptr);
    }
    game->Remove(); // a scenario that stopped left it installed
    return game.get();
}

enum class Only { kEvery, kReal };
inline void InEveryGame(const std::function<void(WideGame& game)>& run, Only only = Only::kEvery) {
    size_t missing = 0;
    for (const WideForm& form : kWideForms) {
        for (const bool real : {false, true}) {
            if (!real && only == Only::kReal) {
                continue;
            }
            const About opening(std::string(form.build) + (real ? ", real image" : ", made-up image"));
            if (WideGame* const game = GameOf(form, real)) {
                const About about("this game", [game] { return game->State(); });
                run(*game);
                game->Remove();
            } else {
                ++missing;
            }
        }
    }
    MissingImages(missing, std::size(kWideForms));
}

inline Shot OriginalShot(WideGame& game, double degrees = 40) {
    game.Remove();
    return game.Take(kFullHd, degrees);
}

} // namespace lab
