// The launcher's and the in-game menus' text, keyed by the English string that is drawn.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace tsr {

// The active language's text for an English one; English text without a translation is returned as it is.
const char* Tr(const char* english);
std::string Tr(const std::string& english);
// Tr for text built at run time: a row with %s ("Cannot write %s.") matches it with any non-empty value in each %s, and what
// no row has is looked up sentence by sentence. A row is never used as a format string.
std::string TrValue(const std::string& english);

namespace localization {

inline constexpr std::string_view kPortugueseBrazilKey = "portuguese_brazil"; // the text_language setting's value
inline constexpr std::string_view kPortugueseBrazilName = "Português (Brasil)";

// Portuguese (Brazil) for its key, English for any other.
void SetActiveLanguage(std::string_view key);
bool PortugueseBrazilSelected();

// For trg::SetTranslator: Tr, then TrValue. The result lives as long as the program.
const char* TranslateLauncherText(const char* english);

struct UiTextRow {
    std::string english, text;
};
struct UiTextTable {
    std::vector<UiTextRow> rows;
    std::vector<std::string> errors;
};
// Rows are `english<TAB>text`, with \n, \s (space), \t and \\ escapes. A row that is not whole, repeats an English text or
// has other values than it is an error and is left out.
UiTextTable ParseUiTextTable(std::string_view tsv);
const UiTextTable& PortugueseBrazilUiText();
// Uses other rows instead, for tests; nullptr puts the port's own back. Not while another thread reads texts.
void UseUiTextForTests(const UiTextTable* table);

} // namespace localization
} // namespace tsr
