// The PTBR_ lines of the log: what the Portuguese (Brazil) translation prepared, refused and fell back on, and which of the
// game's text files were read. Kept on this computer; texts, personal paths and saves never appear. An event is printed the
// first time and then only counted. tools/localization/ptbr.py telemetry reads these lines.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "localization/text_requests.h"

namespace tsr::localization {

enum class PtbrEvent {
    kInit, kDisabled, kBuild, kSource, kArchive, kCorpus, kCorpusInvalid, kOverlayReady, kOverlayFailed, kArchiveRead, kResourceRead,
    kTextHit, kTextMissing, kTextRejected, kSourceMismatch, kRecordMismatch, kInvalidEncoding, kInvalidToken, kInvalidArgument,
    kUnknownFormat, kMissingGlyph, kFontFailed, kAtlasFull, kTextOverflow, kTextClipped, kVisualHit, kVisualApplied, kVisualMissing,
    kVisualRejected, kModConflict, kFontOfMod, kFontLeftOut, kRegionMismatch, kFallback, kTextRequested,
    kTextObserved, kTextUnknown, kRequestUnknown, kPresented, kSummary, kCount
};
const char* EventName(PtbrEvent event); // PTBR_TEXT_MISSING

using LogFields = std::vector<std::pair<std::string_view, std::string>>;

struct SessionFacts {
    std::string build = "unknown", platform = "unknown", renderer = "unknown", requested = "unknown", effective = "unknown", native_slot = "unknown";
};

struct TranslationCounts {
    uint64_t archives = 0, sources = 0, source_records = 0, translated_records = 0, reviewed_records = 0, prepared_records = 0;
    // Why a text has no translation: decided to stay, its batch is not translated, no English text is known for it, held back.
    uint64_t kept_records = 0, pending_records = 0, unlinked_records = 0, held_records = 0;
    uint64_t missing_records = 0, rejected_records = 0, other_version_records = 0, invalid_tokens = 0, invalid_arguments = 0, missing_glyphs = 0;
    uint64_t visual_replacements = 0, visual_misses = 0, fallbacks = 0, conflicts = 0, preparation_ms = 0, memory_bytes = 0;
};

// A range of an archive that holds one of the game's files.
struct WatchedFile {
    std::string archive, path;
    uint64_t offset = 0, size = 0;
    uint64_t records = 0;    // texts of it that are translated
    bool replaced = false;   // the translation's own file
};

class TranslationLog {
public:
    using Sink = std::function<void(const std::string& line)>;
    // `detail` prints every event instead of the first of each kind and group.
    explicit TranslationLog(Sink sink, bool detail = false) : sink_(std::move(sink)), detail_(detail) {}
    ~TranslationLog() {
        if (texts_watched_) (void)requests_.release(); // the game's threads may still set bits in it
    }

    void Start(SessionFacts facts);
    void SetEffectiveLanguage(std::string language) { facts_.effective = std::move(language); } // before Watch
    // `group` is what repeats are counted under: a table, a reason. `count` more of the same are counted with it.
    void Add(PtbrEvent event, std::string_view group, const LogFields& fields = {}, uint64_t count = 1);
    bool detail() const { return detail_; }
    TranslationCounts& counts() { return counts_; } // while the translation is prepared, on one thread
    uint64_t Count(PtbrEvent event) const;

    // From here on OnRead tells which of the files are read. Once, before the game starts.
    void Watch(std::vector<WatchedFile> files);
    // On the game's own threads: a search without a lock, and a line the first time a file is read.
    void OnRead(std::string_view guest_path, uint64_t offset, uint64_t size);
    bool watching() const { return !watched_.empty(); }
    // Before the game starts too. The game's code sets bits in them once `TextsAreWatched` was told so.
    // `translating` says whether Portuguese was to be shown: without it no text is a problem.
    void WatchTexts(std::vector<RequestedTable> tables, bool translating);
    const TextRequests* requests() const { return requests_.get(); }
    void TextsAreWatched(bool watched) { texts_watched_ = watched; }

    // The repeats and "PTBR SUMMARY"; `partial` says the session goes on.
    void Summarize(bool partial = false);

    static constexpr std::chrono::seconds kCheckpoint{60};

private:
    struct Archive {
        std::string name; // lower case
        std::vector<WatchedFile> files; // by offset
        std::unique_ptr<std::atomic<bool>[]> read;
        std::vector<uint32_t> scenes; // of the files, 0 for one that is no scene
        std::atomic<bool> any{false};
    };
    void Print(PtbrEvent event, const LogFields& fields, uint64_t count) const;
    void Checkpoint();
    std::string SceneName(uint32_t scene) const;
    void TellPresented(const TextRequests::Presented& seen, bool partial) const;
    void TellTexts(const TextRequests::Presented& seen, bool partial);

    const Sink sink_;
    const bool detail_;
    SessionFacts facts_;
    TranslationCounts counts_;
    mutable std::mutex mutex_;
    std::map<std::pair<PtbrEvent, std::string>, uint64_t> seen_;
    std::vector<std::unique_ptr<Archive>> watched_;
    std::unique_ptr<TextRequests> requests_;
    bool texts_watched_ = false, translating_ = false;
    std::set<uint64_t> told_; // problems that a summary before the end has told
    std::vector<std::string> scenes_; // of the files watched, by the number the texts are noted with
    std::atomic<uint64_t> read_records_{0}, files_read_{0}, summarized_{0};
    std::atomic<int64_t> next_checkpoint_{0};
};

// For a value in a line: spaces, quotes and controls leave no way to break it.
std::string LogValue(std::string_view value);

} // namespace tsr::localization
