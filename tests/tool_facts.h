// facts.txt of tests/localization_tests.py: what the localization tools know and the launcher has to know as well. UTF-8
// without a byte order mark, one fact a line, LF or CRLF:
//   font NAME TEXTURE
//   page BUILD LANGUAGE FONT ADDRESS SHA256    the language is - when the build has one table for all of its languages
//   id 1|0 TEXT             whether a mod can have it as its id; the text goes on to the end of the line
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

struct ToolFacts {
    struct Font {
        std::string_view name, texture;
    };
    struct Page {
        std::string_view build, language; // no language: every one of the build
        uint64_t font = 0, address = 0;
        std::string_view sha256;
    };
    struct Id {
        bool valid = false;
        std::string_view text;
    };
    std::vector<Font> fonts;
    std::vector<Page> pages;
    std::vector<Id> ids;
    size_t lines = 0;
    std::string_view problem; // of the last line read, which is not a fact; the reading stops there
};

// The next line without its line break.
constexpr std::string_view TakeLine(std::string_view& text) {
    const size_t end = text.find('\n');
    std::string_view line = text.substr(0, end);
    text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    if (end != std::string_view::npos && line.ends_with('\r')) {
        line.remove_suffix(1);
    }
    return line;
}

// Exactly this many words with one space between them.
template <size_t N> constexpr bool Words(std::string_view text, std::array<std::string_view, N>& words) {
    for (size_t i = 0; i < N; ++i) {
        const size_t end = text.find(' ');
        words[i] = text.substr(0, end);
        if (words[i].empty() || (end == std::string_view::npos) != (i + 1 == N)) {
            return false;
        }
        text.remove_prefix(words[i].size() + (i + 1 < N));
    }
    return true;
}

constexpr bool Number(std::string_view text, uint64_t& value) {
    value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') {
            return false;
        }
        value = value * 10 + uint64_t(c - '0');
    }
    return !text.empty() && text.size() < 20;
}

constexpr bool IsSha256(std::string_view text) {
    return text.size() == 64 && std::all_of(text.begin(), text.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

// What is wrong with a line; nothing when it is a fact, which is added.
constexpr std::string_view AddFact(std::string_view line, ToolFacts& facts) {
    if (std::any_of(line.begin(), line.end(), [](char c) { return static_cast<unsigned char>(c) < ' ' || c == '\x7f'; })) {
        return "a control character";
    }
    const size_t space = std::min(line.find(' '), line.size());
    const std::string_view kind = line.substr(0, space), rest = line.substr(std::min(space + 1, line.size()));
    if (kind == "font") {
        std::array<std::string_view, 2> words;
        if (!Words(rest, words)) {
            return "not two words";
        }
        facts.fonts.push_back({words[0], words[1]});
    } else if (kind == "page") {
        std::array<std::string_view, 5> words;
        ToolFacts::Page page;
        if (!Words(rest, words)) {
            return "not five words";
        }
        if (!Number(words[2], page.font) || !Number(words[3], page.address)) {
            return "not a number";
        }
        if (!IsSha256(words[4])) {
            return "not a SHA-256";
        }
        page.build = words[0];
        page.language = words[1] == "-" ? std::string_view() : words[1];
        page.sha256 = words[4];
        facts.pages.push_back(page);
    } else if (kind == "id") {
        if (!rest.starts_with("1 ") && !rest.starts_with("0 ")) {
            return "neither 1 nor 0";
        }
        facts.ids.push_back({rest[0] == '1', rest.substr(2)});
    } else {
        return "an unknown fact";
    }
    return {};
}

constexpr ToolFacts ReadToolFacts(std::string_view text) {
    ToolFacts facts;
    if (text.starts_with("\xEF\xBB\xBF")) {
        facts.lines = 1;
        facts.problem = "a byte order mark";
    }
    while (facts.problem.empty() && !text.empty()) {
        ++facts.lines;
        facts.problem = AddFact(TakeLine(text), facts);
    }
    return facts;
}
