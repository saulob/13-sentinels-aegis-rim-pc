// The alpha of a BC7 block, of every mode.
#pragma once

#include "official_sprites.h"

namespace lab {

// Which texels are of the second of two subsets, a bit each, and the texel whose index is a bit shorter in it.
inline constexpr uint16_t kSecondSubset[64] = {
    0xcccc, 0x8888, 0xeeee, 0xecc8, 0xc880, 0xfeec, 0xfec8, 0xec80, 0xc800, 0xffec, 0xfe80, 0xe800, 0xffe8, 0xff00, 0xfff0, 0xf000,
    0xf710, 0x008e, 0x7100, 0x08ce, 0x008c, 0x7310, 0x3100, 0x8cce, 0x088c, 0x3110, 0x6666, 0x366c, 0x17e8, 0x0ff0, 0x718e, 0x399c,
    0xaaaa, 0xf0f0, 0x5a5a, 0x33cc, 0x3c3c, 0x55aa, 0x9696, 0xa55a, 0x73ce, 0x13c8, 0x324c, 0x3bdc, 0x6996, 0xc33c, 0x9966, 0x0660,
    0x0272, 0x04e4, 0x4e40, 0x2720, 0xc936, 0x936c, 0x39c6, 0x639c, 0x9336, 0x9cc6, 0x817e, 0xe718, 0xccf0, 0x0fcc, 0x7744, 0xee22};
inline constexpr uint8_t kSecondAnchor[64] = {15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 2,  8, 2,  2,  8,
                                              8,  15, 2,  8,  2,  2,  8,  8,  2,  2,  15, 15, 6,  8,  2,  8,  15, 15, 2, 8,  2,  2,
                                              2,  15, 15, 6,  6,  2,  6,  8,  15, 15, 2,  2,  15, 15, 15, 15, 15, 2,  2, 15};

inline std::array<uint8_t, 16> BlockAlpha(const uint8_t* block) {
    static constexpr int kWeights2[] = {0, 21, 43, 64}, kWeights3[] = {0, 9, 18, 27, 37, 46, 55, 64};
    static constexpr int kWeights4[] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
    const auto bits = [block](int from, int count) {
        int value = 0;
        for (int i = 0; i < count; ++i) value |= (block[(from + i) / 8] >> (from + i) % 8 & 1) << i;
        return value;
    };
    int mode = 0;
    while (mode < 8 && !bits(mode, 1)) ++mode;
    std::array<uint8_t, 16> alpha{};
    if (mode < 4) { // colour only
        alpha.fill(255);
        return alpha;
    }
    if (mode == 8) return alpha; // reserved: clear black
    int from = 0, width = 0, low[2] = {}, high[2] = {}, partition = -1;
    if (mode == 7) {
        partition = bits(8, 6);
        const auto full = [&](int corner) {
            const int value = bits(74 + 5 * corner, 5) << 1 | bits(94 + corner, 1);
            return value << 2 | value >> 4;
        };
        for (int subset = 0; subset < 2; ++subset) low[subset] = full(2 * subset), high[subset] = full(2 * subset + 1);
        from = 98, width = 2;
    } else if (mode == 6) {
        low[0] = bits(49, 7) << 1 | bits(63, 1), high[0] = bits(56, 7) << 1 | bits(64, 1);
        from = 65, width = 4;
    } else {
        const bool four = mode == 4;
        const int turned = bits(four ? 5 : 6, 2); // the channel stored in alpha's place, whose own place alpha has
        const bool swapped = four && bits(7, 1);
        const int depth = four ? 5 : 7;
        if (turned) {
            const int at = 8 + 2 * depth * (turned - 1);
            const auto full = [depth](int value) { return value << (8 - depth) | value >> (2 * depth - 8); };
            low[0] = full(bits(at, depth)), high[0] = full(bits(at + depth, depth));
        } else if (four) {
            const auto full = [](int value) { return value << 2 | value >> 4; };
            low[0] = full(bits(38, 6)), high[0] = full(bits(44, 6));
        } else {
            low[0] = bits(50, 8), high[0] = bits(58, 8);
        }
        const bool second = (turned == 0) != swapped;
        from = four ? (second ? 81 : 50) : (second ? 97 : 66);
        width = four && second ? 3 : 2;
    }
    for (int texel = 0; texel < 16; ++texel) {
        const int subset = partition < 0 ? 0 : kSecondSubset[partition] >> texel & 1;
        const bool anchor = !texel || (partition >= 0 && texel == kSecondAnchor[partition]);
        const int count = anchor ? width - 1 : width; // its highest bit is 0
        const int index = bits(from, count), weight = width == 4 ? kWeights4[index] : width == 3 ? kWeights3[index] : kWeights2[index];
        from += count;
        alpha[size_t(texel)] = uint8_t((low[subset] * (64 - weight) + high[subset] * weight + 32) >> 6);
    }
    return alpha;
}

} // namespace lab
