// localization/pt-BR as the program holds it: language.json, texts/<table>.json and sources-<language>.json, embedded at build
// time. It has translations and hashes only, never a text of the game. docs/LOCALIZATION-PTBR.md describes the files.
#pragma once

#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "embedded_file.h"

namespace tsr::localization {

struct CorpusText {
    std::string text;
    std::string state;                                        // translated, reviewed, validated...
    std::vector<std::pair<std::string, std::string>> builds;  // another text for a build, by BuildKey
    std::string kept = {};                                    // why it stays as the game has it: name, symbol...
    uint8_t batch = 0;                                        // that owns it, 1 to 5
    const std::string& For(std::string_view build) const;
};
bool IsShownState(std::string_view state);
bool IsReviewedState(std::string_view state); // read again by someone after it was translated
bool IsKeptState(std::string_view state); // decided to stay as the game has it

using CorpusTable = std::unordered_map<std::string, CorpusText>; // by record id

// A table of `sources` for one version of the game only, the one whose table has this many records.
std::string TableOfVersion(std::string_view table, size_t records);

struct TextCorpus {
    bool released = false; // offered to the player
    std::string letters;   // what the language needs its fonts to draw
    std::map<std::string, CorpusTable> texts;                                                        // by table path
    std::map<std::string, std::map<std::string, std::unordered_map<std::string, std::string>>> sources; // language, table, its id -> the English id
    std::map<std::string, std::map<std::string, CorpusTable>> own; // language, table, its id -> the translation of a text English does not have
    std::map<std::string, std::set<std::string>> unlinked; // language -> its ids whose English text nobody knows; what has no link otherwise waits for its batch
    std::vector<std::string> errors;

    size_t size() const;
};
TextCorpus LoadTextCorpus(std::span<const EmbeddedFile> files);
std::span<const EmbeddedFile> EmbeddedCorpusFiles(); // the large ones as gzip
// The bytes of a corpus file, compressed or not; empty for a damaged one.
std::vector<uint8_t> CorpusFileBytes(const EmbeddedFile& file);
// "<list> <SHA-256>" of the texts and of the pictures in the program (launcher/embed_files.cmake).
std::pair<std::string_view, std::string_view> EmbeddedStamps();
const TextCorpus& ActiveTextCorpus();              // the embedded one, read when first asked for, unless a test put another in its place
void ReleaseTextCorpus();                          // the game's process needs it only while the translation is prepared
bool TextCorpusIsLoaded();
const std::string& ActiveCorpusLetters();          // TextCorpus::letters without reading the texts
std::span<const EmbeddedFile> ActiveVisualFiles(); // visual/*.pic
// For tests, before anything reads them; nullptr puts the embedded ones back.
void UseCorpusForTests(const TextCorpus* corpus, std::span<const EmbeddedFile> visuals = {});

// The ids of a table's records: <table>-<10 hex digits of the text's SHA-256>-<which of the equal texts>, as
// tools/localization/catalog.py makes them.
std::vector<std::string> RecordIds(std::string_view table, std::span<const std::string> records);

// The shown translation of one of the game's own texts for use outside the game, empty when there is none.
std::string CorpusTranslation(const TextCorpus& corpus, std::string_view table, const std::string& source);

// The same for a text of the trophy set, from its own table alone: the launcher does not read the others for it. A pack
// without English, as the Asian edition's, is known by the set and the trophy's number, which every edition shares.
enum class TrophyPart { kName, kDetail };
std::string TrophyTranslation(std::string_view set, int number, TrophyPart part, const std::string& text);

// Whether the player can choose Portuguese (Brazil): the corpus is whole, not empty and released. The program's own is only
// asked whether it is released, so that no other language pays for its texts.
bool PortugueseBrazilOffered(const TextCorpus& corpus);
bool PortugueseBrazilOffered();

} // namespace tsr::localization
