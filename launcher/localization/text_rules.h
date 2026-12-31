// What a translated text has to keep, as tools/localization/markup.py checks it before a build: the values the game fills
// in, its own markup, and characters that can be drawn.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tsr::localization {

enum class TextFault { kEncoding, kArgument, kToken, kGlyph };

struct TextProblem {
    TextFault fault = TextFault::kEncoding;
    std::string reason;  // never holds the text
    uint32_t code = 0;   // the character, for kGlyph
};

struct TextRules {
    std::function<bool(uint32_t code)> drawable;
    // The source is the text that was translated. Otherwise it is the same record in another language of the game, whose
    // markup may differ: only the filled-in values, but not a percent sign, and the markup's own form are compared.
    bool translated_from_source = true;
};

// The first problem, nothing when the text can take the source's place.
std::optional<TextProblem> CheckText(std::string_view source, std::string_view text, const TextRules& rules);

// The text as it is read: without markup, line breaks kept.
std::string VisibleText(std::string_view text);

// The language that the letters of a text tell, "japanese" or "japanese-or-chinese"; null for one in Latin letters.
const char* ScriptOf(std::string_view text);

// The same in parts, each with the size that @s(..) before it gives its letters.
struct SizedText {
    std::string visible;
    double size = 1;
};
std::vector<SizedText> SizedTexts(std::string_view text);

} // namespace tsr::localization
