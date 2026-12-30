// A text as the game lays it out, told from its code: a line that passes the room is broken at its last space, at most 32 times,
// lines are added downwards without a limit, and a character without a record in the letter tables is not drawn. What it shows is
// compared with what the text says, so that a lost word, letter or line is told by its place.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "localization/latin_letters.h"
#include "localization/text_rules.h"

namespace game_text {

inline constexpr int kMostBreaks = 32;

struct Shown {
    std::vector<std::u32string> lines{U""};
    int breaks = 0;
    int widest = 0;
};
// The width of a character, below zero when nothing is drawn for it.
using WidthOf = std::function<int(uint32_t code)>;

inline std::u32string Read(std::string_view text) {
    const auto codes = tsr::localization::CodePoints(tsr::localization::VisibleText(text));
    return codes ? std::u32string(codes->begin(), codes->end()) : std::u32string();
}

inline Shown LayOut(std::string_view text, const WidthOf& width, int room) {
    std::u32string held = Read(text);
    Shown shown;
    int pen = 0, since_space = 0;
    size_t space = std::u32string::npos;
    for (size_t i = 0; i < held.size() && room > 0; ++i) {
        if (held[i] == U'\n') {
            pen = 0, space = std::u32string::npos;
            continue;
        }
        const int wide = std::max(0, width(held[i]));
        pen += wide, since_space += wide;
        if (held[i] == U' ') space = i, since_space = 0;
        if (pen > room && space != std::u32string::npos && shown.breaks < kMostBreaks) {
            held[space] = U'\n';
            space = std::u32string::npos, pen = since_space;
            ++shown.breaks;
        }
    }
    int line = 0;
    for (const char32_t letter : held) {
        if (letter == U'\n') {
            shown.lines.emplace_back(), line = 0;
        } else if (const int wide = width(letter); wide >= 0) {
            shown.lines.back() += letter;
            shown.widest = std::max(shown.widest, line += wide);
        }
    }
    return shown;
}

inline std::u32string WithoutBlanks(std::u32string_view text) {
    std::u32string out;
    for (const char32_t letter : text) {
        if (letter > U' ') out += letter;
    }
    return out;
}

// Where what is shown leaves the text, or nothing.
inline std::string WhatIsLost(std::string_view text, const Shown& shown) {
    const std::u32string wanted = WithoutBlanks(Read(text));
    std::u32string seen;
    for (const std::u32string& line : shown.lines) seen += WithoutBlanks(line);
    if (seen == wanted) return {};
    size_t at = 0;
    while (at < seen.size() && at < wanted.size() && seen[at] == wanted[at]) ++at;
    return "character " + std::to_string(at + 1) + " of " + std::to_string(wanted.size()) + (seen.size() < wanted.size() ? " is not shown" : " is another one");
}

} // namespace game_text
