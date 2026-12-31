// The title's animations at a moment: every quad a layout in memory draws, for measuring it and for the picture checks.
#pragma once

#include "title_lab.h"

#include <cmath>
#include <fstream>

namespace title {

// A layer as the game shows it at a moment: its keyframes last a number of frames each, and some go over into the next.
struct Pose {
    uint32_t element = 0;
    std::array<float, 8> moved{}; // place, -, -, turn, size
    std::array<float, 4> colour{};
    uint32_t next = 0; // the element whose sprites these ones turn into, each into the one with its number
    float turned = 0;  // how far
    int group = 0;     // how the layer is laid on the picture after it was drawn on black: 0 straight on it, 1 added
};
inline Pose PoseAt(RealLayout& title, uint32_t layer, uint32_t frame) {
    const uint8_t* const at = title.Table(10) + kLayerBytes * size_t(layer);
    const uint32_t first = Layout::Read<uint16_t>(at), count = Layout::Read<uint16_t>(at + 2), length = Layout::Read<uint32_t>(at + 4);
    if (!count) return {};
    if (length) frame = std::min(frame, length - 1);
    const auto key = [&](uint32_t k) { return title.Table(8) + kKeyBytes * size_t(k); };
    const auto pose = [&](uint32_t k) {
        const uint8_t* const transform = title.Table(7) + kTransformBytes * size_t(Layout::Read<uint16_t>(key(k) + 4));
        Pose found{Layout::Read<uint32_t>(key(k)), {}, {}, Layout::Read<uint32_t>(key(k)), 0, key(k)[0x12]};
        std::memcpy(found.moved.data(), transform, sizeof(found.moved));
        for (size_t c = 0; c < 4; ++c) found.colour[c] = transform[32 + c] / 255.f;
        return found;
    };
    uint32_t k = first, start = 0;
    const auto lasts = [&](uint32_t which) { return std::max<uint32_t>(Layout::Read<uint16_t>(key(which) + 6), 1); };
    while (k + 1 < first + count && frame >= start + lasts(k)) start += lasts(k++);
    Pose now = pose(k);
    if (k + 1 >= first + count) return now;
    const Pose next = pose(k + 1);
    const float gone = std::min(1.f, float(frame - start) / float(lasts(k)));
    if (key(k)[0x11]) now.next = next.element, now.turned = gone;
    if (!(Layout::Read<uint32_t>(key(k) + 8) & 0x20)) return now;
    for (size_t i = 0; i < 8; ++i) now.moved[i] += (next.moved[i] - now.moved[i]) * gone;
    for (size_t i = 0; i < 4; ++i) now.colour[i] += (next.colour[i] - now.colour[i]) * gone;
    return now;
}
// One quad on the canvas: four corners from the top left down, right and up, as the game's hooks see it.
struct FrameQuad {
    bool textured = false;
    int texture = 0, blend = 0, layer = 0, group = 0; // the layer of its part and how it is laid on the picture
    uint32_t position = 0;
    std::array<float, 8> at{}, uv{};
    std::array<long, 16> colour{};
};
// `turning`: with what the sprites turn into until the next keyframe. The game does not compare the elements' lengths either.
inline std::vector<FrameQuad> QuadsOf(RealLayout& title, std::string_view name, uint32_t frame, bool turning = false) {
    std::vector<FrameQuad> quads;
    for (const uint8_t* at = title.Table(9); at + 48 <= title.Table(10); at += 48) {
        const char* const part = reinterpret_cast<const char*>(at + 16);
        if (std::string_view(part, strnlen(part, 24)) != name) continue;
        const uint32_t first = Layout::Read<uint16_t>(at + 40);
        for (uint32_t layer = first; layer < first + at[42]; ++layer) {
            const Pose pose = PoseAt(title, layer, frame);
            if (pose.colour[3] <= 0) continue;
            const uint8_t* const element = title.Table(6) + kElementBytes * size_t(pose.element);
            const uint32_t from = Layout::Read<uint32_t>(element + 16);
            const uint32_t to = Layout::Read<uint32_t>(title.Table(6) + kElementBytes * size_t(pose.next) + 16);
            const float c = std::cos(pose.moved[5]), s = std::sin(pose.moved[5]);
            for (uint32_t i = from; i < from + Layout::Read<uint16_t>(element + 22); ++i) {
                const uint8_t* const sprite = title.Table(4) + kSpriteBytes * size_t(i);
                Vertices given = ByAddress(title.file(), sprite);
                if (turning && pose.turned > 0) {
                    REQUIRE(to + (i - from) < title.Count(4));
                    const Vertices next = ByAddress(title.file(), title.Table(4) + kSpriteBytes * size_t(to + (i - from)));
                    for (size_t k = 0; k < given.points.size(); ++k) given.points[k] += (next.points[k] - given.points[k]) * pose.turned;
                    for (size_t k = 0; k < given.colours.size(); ++k)
                        given.colours[k] = uint8_t(std::lround(float(given.colours[k]) + float(next.colours[k] - given.colours[k]) * pose.turned));
                }
                FrameQuad quad{sprite[5] == kTextured, sprite[7], sprite[6], int(layer - first), pose.group, Layout::Read<uint32_t>(sprite + 16), {}, {}, {}};
                for (size_t corner = 0; corner < 4; ++corner) {
                    const float x = given.points[2 * corner + 2] * pose.moved[6], y = given.points[2 * corner + 3] * pose.moved[7];
                    quad.at[2 * corner] = 2 * (x * c - y * s + pose.moved[0]);
                    quad.at[2 * corner + 1] = 2 * (x * s + y * c + pose.moved[1]);
                    quad.uv[2 * corner] = given.areas[2 * corner + 2];
                    quad.uv[2 * corner + 1] = given.areas[2 * corner + 3];
                    for (size_t k = 0; k < 4; ++k) quad.colour[4 * corner + k] = std::lround(float(given.colours[4 * corner + 4 + k]) * pose.colour[k]);
                }
                quads.push_back(quad);
            }
        }
    }
    return quads;
}
// A line a quad: when, added or not, texture (-1: one colour), blending, four corners, four texture corners, four colours.
inline void WriteQuad(std::ofstream& out, const FrameQuad& quad, const char* when, bool added) {
    out << when << ' ' << added << ' ' << (quad.textured ? quad.texture : -1) << ' ' << quad.blend;
    for (const float value : quad.at) out << ' ' << value;
    for (const float value : quad.uv) out << ' ' << value;
    for (const long value : quad.colour) out << ' ' << value;
    out << '\n';
}

} // namespace title
