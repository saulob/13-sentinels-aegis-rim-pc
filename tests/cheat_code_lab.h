// The game code the cheats look for, as bytes to write into made-up images.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "cheat_sites.h"

namespace lab {

struct CheatSnippet {
    std::vector<uint8_t> bytes;            // 0 where any byte will do
    std::vector<bool> exact;
    size_t site = 0, site_length = 0;      // the replaced instructions, or the displacement
};

inline CheatSnippet CheatCode(const char* build, CheatSite site) {
    const std::string_view text = cheat_site_code(build, site);
    CheatSnippet code;
    for (size_t at = 0; at < text.size();) {
        if (text[at] == '[') {
            code.site = code.bytes.size();
        } else if (text[at] == ']') {
            code.site_length = code.bytes.size() - code.site;
        } else if (text[at] != ' ') {
            const bool any = text[at] == '?';
            code.exact.push_back(!any);
            code.bytes.push_back(any ? uint8_t(0) : uint8_t(std::stoul(std::string(text.substr(at, 2)), nullptr, 16)));
            ++at;
        }
        ++at;
    }
    return code;
}

} // namespace lab
