// The texts the running game asked its tables for, gave to an element of the screen and sent to be drawn (src/text_watch.h),
// for the log: which record each one was and in which language. A text is known by its content; none is ever logged.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "text_watch.h"

namespace tsr::localization {

enum class TextClass : uint8_t {
    kTranslated,
    kIntentionalOriginal, // decided to stay: the same words in Portuguese, a legal notice
    kEmpty,
    kUntranslated,        // no translation is known for it
    kFallback,            // it has a translation, and the whole table or language stays the game's
    kUnknown,             // no table explains it
    kDynamic,             // filled in or put together by the game from known texts
    kRenderedOriginal,    // the original of a record that has a translation in use
    kProperName,
    kSymbol,              // numbers, signs and marks
    kTechnical,           // decided to stay: no screen of the game shows it
    kRefused,             // its translation did not pass the checks of this version
    kOtherVersion,        // nobody knows which English text this version's one is
    kPartial,             // put together from Portuguese and from the game's own language
    kForeignScript,       // no table explains it, and it has Japanese or Chinese letters
    kCount
};
const char* ClassName(TextClass text_class); // PT_BR_TRANSLATED
const char* ReasonOf(TextClass text_class);
// Whether the player may have read the game's own language where Portuguese was to be.
bool IsProblem(TextClass text_class);
bool IsKeptClass(TextClass text_class); // decided to stay as the game has it

struct RequestedTable {
    std::string path;
    uint32_t bytes = 0, records = 0;                    // of its head
    std::vector<TextClass> classes = {};                // by record
    std::vector<std::string> ids = {};                  // by record, for the log
    std::vector<std::string> shown = {}, originals = {}; // by record, only read while the list is made
    std::vector<uint8_t> batches = {};                   // by record: the batch that owns its translation, 0 for none
};
// The two numbers of a table's head; false for anything else.
bool ReadTableHead(const std::vector<uint8_t>& table, RequestedTable& out);

class TextRequests {
public:
    explicit TextRequests(std::vector<RequestedTable> tables);
    TextRequests(const TextRequests&) = delete;
    TextRequests& operator=(const TextRequests&) = delete;

    const TextWatchList* list() const { return &list_; }
    // Tables with the same head as another one: they are one table here, and only what they agree on is told.
    size_t alike() const { return alike_; }
    // What is in use now, which grows with the texts that were seen, and the most it can be.
    size_t memory() const { return memory_with(counts_.seen_used); }
    size_t most_memory() const { return memory_with(seen_places_); }
    void SetScene(uint32_t scene) { __atomic_store_n(&scene_, scene, __ATOMIC_RELAXED); }

    struct Counts { // different records
        std::array<uint64_t, size_t(TextClass::kCount)> asked_of{};
        uint64_t asked = 0, given = 0, drawn = 0; // `drawn`: taken by the queue at least once
        uint64_t Asked(TextClass text_class) const { return asked_of[size_t(text_class)]; }
    };

    struct Observed {
        TextClass text_class = TextClass::kUnknown;
        std::string table, id; // empty when no table explains it
        uint32_t index = 0;
        unsigned batch = 0; // 0: none is known
        bool asked = false, filled_in = false;
        uint64_t hash = 0;
        uint32_t letters = 0;  // of a text no table explains
        const char* looks = ""; // like which language it reads, a guess from a few common words
        uint64_t given = 0, drawn = 0, clear = 0, dropped = 0;
        bool presented = false; // a frame was presented after the queue took it
        TextWatchTimes when{};
        bool Queued() const { return drawn > clear + dropped; }
        const char* Stage() const { return Queued() ? presented ? "presented" : "drawn" : drawn ? dropped ? "dropped" : "transparent" : given ? "given" : "asked"; }
    };

    struct Presented {
        Counts records;
        TextWatchCounts times{};
        std::array<uint64_t, size_t(TextClass::kCount)> drawn{}, given_only{}; // different texts
        uint64_t presented = 0, never_queued = 0;                              // of those drawn, and besides them
        uint32_t newest_frame = 0;                                             // that any text was seen in
        uint64_t looks_original = 0;                                           // of the unknown ones drawn
        std::vector<Observed> lines; // everything but translated, dynamic and empty texts
        uint64_t Drawn(TextClass text_class) const { return drawn[size_t(text_class)]; }
        uint64_t DrawnTexts() const;
        uint64_t DrawnProblems() const;
        // "seen", "possible" (an unknown text that reads like it), "none-identified", "none-seen", or "not-observed" when
        // nothing drawn was noticed. It is about the texts that were drawn, never about the others.
        const char* OriginalLanguage() const;
    };
    Presented Look() const;
    std::vector<TextWatchRequest> UnknownRequests() const;

    struct Asked {
        std::string path, asked, drawn; // "0-3,7"
    };
    std::vector<Asked> Ranges() const; // tables that were asked, at most kRanges ranges in one item
    static constexpr size_t kRanges = 12; // a value of the log has room for them

private:
    size_t memory_with(size_t seen) const;
    struct Owner { // a record with some content; those of one content follow each other
        uint32_t record = 0;
        uint16_t table = 0;
        bool original = false; // the text the translation took the place of
        bool last = false;     // of this content
    };
    struct Table {
        std::string path;
        uint32_t records = 0;
        std::vector<TextClass> classes;
        std::vector<uint8_t> batches;
        std::vector<std::string> names; // the ids' beginnings
        std::vector<uint64_t> ids;      // by record: its hash, which of the equal texts, 1 + the place in `names`
    };
    using Contents = std::vector<std::pair<uint64_t, Owner>>;
    struct Pattern { // a text the game fills values into
        std::vector<std::string> pieces;
        Owner owner;
        size_t letters = 0;
    };
    struct Found {
        TextClass text_class = TextClass::kUnknown;
        const Owner* owner = nullptr;
    };
    using Bits = std::vector<std::vector<uint64_t>>;

    void Merge(std::vector<RequestedTable> tables);
    void Keep(RequestedTable table);
    void Own(Contents& found, const std::string& text, Owner owner);
    void Index(Contents found);
    void NumberHeads();
    std::string IdOf(size_t table, uint32_t record) const;
    bool Has(const Bits& bits, size_t table, uint32_t record) const;
    const TextWatchContent* ContentOf(uint64_t hash) const;
    Found Best(uint64_t hash) const;
    TextClass ClassOf(const Owner& owner) const;
    Found Explain(std::string_view text, bool cut) const;
    std::optional<Found> FromPattern(const std::string& text, bool cut) const;
    std::optional<Found> FromLines(std::string_view text) const;
    std::optional<Found> FromParts(std::string_view text, bool cut) const;
    Observed Line(const Found& found, const TextWatchSeen* seen, uint64_t hash, uint32_t newest_frame) const;
    uint32_t NewestFrame() const;
    static void CountText(Presented& seen, const Observed& line);
    void LookAtContents(Presented& seen, Bits& given, Bits& drawn) const;
    void LookAtStrangers(Presented& seen, Bits& given, Bits& drawn) const;
    Bits NoBits() const;

    std::vector<Table> tables_;
    Bits asked_;
    std::vector<uint16_t> heads_;
    std::vector<TextWatchTable> watched_;
    std::vector<Owner> owners_;
    std::vector<Pattern> patterns_;
    std::vector<TextWatchContent> contents_;
    std::unique_ptr<TextWatchSeen[], void (*)(void*)> seen_; // as calloc gives it: only what is used takes memory
    std::vector<TextWatchStranger> strangers_;
    std::vector<TextWatchRequest> requests_;
    TextWatchCounts counts_{};
    uint32_t scene_ = 0;
    size_t alike_ = 0, seen_places_ = 0;
    TextWatchList list_{};
};

} // namespace tsr::localization
