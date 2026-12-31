#include "localization/text_rules.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>

#include "localization/latin_letters.h"
#include "mods/text_table.h"

namespace tsr::localization {
namespace {

// The markup at `at`, empty when none starts there: @c(14) @s(0.95) @X(-3) @#(2), @/c, @i and the number ##(POW).
std::string_view MarkupAt(std::string_view text, size_t at) {
    if (text.substr(at).starts_with("##(")) {
        size_t end = at + 3;
        while (end < text.size() && (std::isalnum(static_cast<unsigned char>(text[end])) != 0 || text[end] == '_')) ++end;
        return end > at + 3 && end < text.size() && text[end] == ')' ? text.substr(at, end + 1 - at) : std::string_view();
    }
    if (at + 1 >= text.size() || text[at] != '@') return {};
    const auto letter = [&](size_t i) { return i < text.size() && std::isalpha(static_cast<unsigned char>(text[i])) != 0; };
    if (std::string_view("#csXY").find(text[at + 1]) != std::string_view::npos && at + 2 < text.size() && text[at + 2] == '(') {
        const size_t end = text.find_first_of("()", at + 3);
        if (end != std::string_view::npos && text[end] == ')') return text.substr(at, end + 1 - at);
    }
    if (text[at + 1] == '/' && letter(at + 2)) return text.substr(at, 3);
    return letter(at + 1) ? text.substr(at, 2) : std::string_view();
}

struct Split {
    std::vector<std::string_view> tokens;
    std::string visible;
    size_t stray = 0; // @ that are no markup
};
Split SplitMarkup(std::string_view text) {
    Split split;
    for (size_t at = 0; at < text.size();) {
        const std::string_view token = MarkupAt(text, at);
        if (!token.empty()) {
            split.tokens.push_back(token);
            at += token.size();
            continue;
        }
        split.stray += text[at] == '@';
        split.visible += text[at++];
    }
    return split;
}

bool Balanced(const std::vector<std::string_view>& tokens) {
    std::map<char, int> depth;
    std::map<char, bool> closed;
    for (const std::string_view token : tokens) {
        const bool closes = token[1] == '/';
        const char name = closes ? token[2] : token[1];
        closed[name] = closed[name] || closes;
        if ((depth[name] += closes ? -1 : 1) < 0) return false;
    }
    return std::all_of(depth.begin(), depth.end(), [&](const auto& d) { return d.second == 0 || (d.first != 'i' && !closed[d.first]); });
}

// Italics may come and go; every other token has to stay as often as it is.
std::vector<std::string_view> Kept(std::vector<std::string_view> tokens) {
    std::erase_if(tokens, [](std::string_view token) { return token == "@i" || token == "@/i"; });
    std::sort(tokens.begin(), tokens.end());
    return tokens;
}

std::vector<std::string_view> FilledIn(std::string_view text, const TextRules& rules) {
    std::vector<std::string_view> values = mods::FormatSpecifiers(text);
    if (!rules.translated_from_source) std::erase(values, "%%"); // Asian texts write the full-width sign instead
    return values;
}

} // namespace

std::string VisibleText(std::string_view text) { return SplitMarkup(text).visible; }

std::vector<SizedText> SizedTexts(std::string_view text) {
    std::vector<SizedText> parts(1);
    for (size_t at = 0; at < text.size();) {
        const std::string_view token = MarkupAt(text, at);
        if (token.empty()) {
            parts.back().visible += text[at++];
            continue;
        }
        at += token.size();
        const double size = token == "@/s" ? 1 : token.starts_with("@s(") ? std::strtod(std::string(token.substr(3)).c_str(), nullptr) : 0;
        if (size > 0) parts.push_back({{}, size});
    }
    return parts;
}

std::optional<TextProblem> CheckText(std::string_view source, std::string_view text, const TextRules& rules) {
    const std::optional<std::vector<uint32_t>> codes = CodePoints(text);
    if (!codes) return TextProblem{TextFault::kEncoding, "not UTF-8"};
    if (std::any_of(codes->begin(), codes->end(), [](uint32_t c) { return (c < ' ' && c != '\n') || (c >= 0x7F && c <= 0x9F); })) {
        return TextProblem{TextFault::kToken, "a control character"};
    }
    if (FilledIn(source, rules) != FilledIn(text, rules)) return TextProblem{TextFault::kArgument, "other filled-in values than the game's text"};
    const Split before = SplitMarkup(source), after = SplitMarkup(text);
    if (rules.translated_from_source && Kept(before.tokens) != Kept(after.tokens)) return TextProblem{TextFault::kToken, "other markup than the game's text"};
    if (!Balanced(after.tokens) && (!rules.translated_from_source || Balanced(before.tokens))) return TextProblem{TextFault::kToken, "markup without its partner"};
    if (after.stray > before.stray) return TextProblem{TextFault::kToken, "an @ that is no markup"};
    if (rules.drawable) {
        for (const uint32_t code : CodePoints(after.visible).value_or(std::vector<uint32_t>())) {
            if (code == '\n' || code == ' ' || rules.drawable(code)) continue;
            char name[32];
            std::snprintf(name, sizeof(name), "U+%04X is in no font", unsigned(code));
            return TextProblem{TextFault::kGlyph, name, code};
        }
    }
    return std::nullopt;
}

const char* ScriptOf(std::string_view text) {
    bool ideographs = false;
    for (const uint32_t code : CodePoints(text).value_or(std::vector<uint32_t>())) {
        if ((code >= 0x3041 && code <= 0x3096) || (code >= 0x30A1 && code <= 0x30FA)) return "japanese";
        ideographs |= (code >= 0x3400 && code <= 0x9FFF) || (code >= 0xF900 && code <= 0xFAFF);
    }
    return ideographs ? "japanese-or-chinese" : nullptr;
}

} // namespace tsr::localization
