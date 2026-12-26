// The game code True Ultrawide and True Aspect Ratio look for, as bytes to write into made-up images.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "wide_view.h"

namespace lab {

struct WideSnippet {
    std::vector<uint8_t> bytes;       // 0 where any byte will do
    std::vector<bool> exact;
    size_t site = 0, site_length = 0; // the replaced instructions
};

inline WideSnippet ReadSnippet(std::string_view text) {
    WideSnippet snippet;
    for (size_t at = 0; at < text.size();) {
        if (text[at] == '[' || text[at] == ']') {
            (text[at] == '[' ? snippet.site : snippet.site_length) = snippet.bytes.size() - (text[at] == '[' ? 0 : snippet.site);
            ++at;
        } else {
            snippet.exact.push_back(text[at] != '?');
            snippet.bytes.push_back(text[at] == '?' ? uint8_t(0) : uint8_t(std::stoul(std::string(text.substr(at, 2)), nullptr, 16)));
            at += 2;
        }
    }
    return snippet;
}
inline WideSnippet WideCode(const char* build, WideSite site) {
    const char* const code = wide_site_code(build, site);
    return ReadSnippet(code ? code : "");
}

// The constants the sites read, written down apart from the port's own table.
inline constexpr std::array<std::array<float, 4>, WIDE_SITE_COUNT - WIDE_SITE_FIRST_CONSTANT> kWideConstants{{
    {0.5625f}, {1080}, {-960, -540}, {960, 540}, {1920}, {-540}, {-960}, {1920, 1080},
    {-960}, {960}, {-540}, {540}, {-960}, {960}, {-540}, {540}}};

struct WideBlob {
    std::vector<uint8_t> bytes;
    std::array<uint32_t, WIDE_SITE_COUNT> sites{}; // offsets in it, 0 where the build has none
};

// Some places of the game are recognized by instructions they share with the next one. kApart writes those once for each place,
// as no game has them.
enum class Neighbours { kTogether, kApart };

// All of a build's places with the constants and the functions they lead to. It can lie anywhere: every reference stays in it.
inline WideBlob MakeWideBlob(const char* build, Neighbours neighbours = Neighbours::kTogether) {
    std::array<WideSiteFound, WIDE_SITE_COUNT> real{};
    const uint8_t nothing = 0;
    wide_view_locate(&nothing, 0, build, real.data(), nullptr, 0); // only for the offsets
    WideBlob blob;
    const auto append = [&](const void* data, size_t size) {
        const auto* const from = static_cast<const uint8_t*>(data);
        blob.bytes.insert(blob.bytes.end(), from, from + size);
    };
    append(kWideConstants.data(), sizeof(kWideConstants));
    const uint32_t textured = uint32_t(blob.bytes.size()), marker = textured + 2, tangent = textured + 4;
    append("\xC3\x90\xC3\x90\xC3\x90", 6);
    uint32_t real_start = 0, real_end = 0, start = 0; // of the place before
    std::vector<bool> fixed;
    for (int site = 0; site < WIDE_SITE_COUNT; ++site) {
        const WideSnippet code = WideCode(build, WideSite(site));
        if (code.bytes.empty()) {
            continue;
        }
        const uint32_t real_here = real[site].offset - uint32_t(code.site);
        if (neighbours == Neighbours::kTogether && real_here >= real_start && real_here < real_end) {
            start += real_here - real_start;
        } else {
            blob.bytes.push_back(0xCC);
            start = uint32_t(blob.bytes.size());
        }
        real_start = real_here;
        real_end = real_here + uint32_t(code.bytes.size());
        blob.bytes.resize(std::max(blob.bytes.size(), start + code.bytes.size()));
        fixed.resize(blob.bytes.size());
        for (size_t i = 0; i < code.bytes.size(); ++i) {
            if (!code.exact[i]) {
                continue;
            }
            if (fixed[start + i] && blob.bytes[start + i] != code.bytes[i]) {
                throw std::logic_error(std::string("two places of ") + build + " want different code: " + wide_site_name(WideSite(site)));
            }
            blob.bytes[start + i] = code.bytes[i];
            fixed[start + i] = true;
        }
        blob.sites[site] = start + uint32_t(code.site);
    }
    for (int site = WIDE_SITE_COPY_0; site < WIDE_SITE_COUNT; ++site) {
        if (!blob.sites[site]) {
            continue;
        }
        const uint32_t end = blob.sites[site] + uint32_t(WideCode(build, WideSite(site)).site_length);
        const uint32_t target = site >= WIDE_SITE_FIRST_CONSTANT ? uint32_t(sizeof(kWideConstants[0]) * (site - WIDE_SITE_FIRST_CONSTANT))
                                : site == WIDE_SITE_MARKER       ? marker
                                : site == WIDE_SITE_LIMIT_FOV    ? tangent
                                                                 : textured;
        const int32_t displacement = int32_t(target) - int32_t(end);
        std::memcpy(&blob.bytes[end - 4], &displacement, 4);
    }
    return blob;
}

} // namespace lab
