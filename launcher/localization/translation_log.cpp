#include "localization/translation_log.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "mods/generated_file.h"

namespace tsr::localization {
namespace {

constexpr const char* kNames[] = {"INIT", "DISABLED", "BUILD", "SOURCE", "ARCHIVE", "CORPUS", "CORPUS_INVALID", "OVERLAY_READY", "OVERLAY_FAILED",
    "ARCHIVE_READ", "RESOURCE_READ", "TEXT_HIT", "TEXT_MISSING", "TEXT_REJECTED", "SOURCE_MISMATCH", "RECORD_MISMATCH", "INVALID_ENCODING",
    "INVALID_TOKEN", "INVALID_ARGUMENT", "UNKNOWN_FORMAT", "MISSING_GLYPH", "FONT_FAILED", "ATLAS_FULL", "TEXT_OVERFLOW", "TEXT_CLIPPED",
    "VISUAL_HIT", "VISUAL_APPLIED", "VISUAL_MISSING", "VISUAL_REJECTED", "MOD_CONFLICT", "FONT_OF_MOD", "FONT_LEFT_OUT", "REGION_MISMATCH", "FALLBACK", "TEXT_REQUESTED",
    "TEXT_OBSERVED", "TEXT_UNKNOWN", "REQUEST_UNKNOWN", "PRESENTED", "SUMMARY"};
static_assert(std::size(kNames) == size_t(PtbrEvent::kCount));
constexpr size_t kMostValueBytes = 160;
constexpr size_t kMostTextLines = 400, kMostUnknownLines = 100; // of one session

std::string Lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return out;
}

int64_t Now() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

const char* KindOf(std::string_view path) {
    return path.ends_with(".fms") ? "text-table" : path.ends_with(".rsc") ? "script" : path.ends_with(".ftx") ? "texture" : "file";
}

} // namespace

const char* EventName(PtbrEvent event) {
    static const std::vector<std::string>& names = *new std::vector<std::string>([] {
        std::vector<std::string> all;
        for (const char* name : kNames) all.push_back(std::string("PTBR_") + name);
        return all;
    }());
    return names[size_t(event)].c_str();
}

std::string LogValue(std::string_view value) {
    std::string out;
    bool quoted = value.empty();
    for (const char c : value.substr(0, kMostValueBytes)) {
        const unsigned char byte = static_cast<unsigned char>(c);
        quoted = quoted || c == ' ' || c == '=';
        out += byte < ' ' || byte == 0x7F || c == '"' ? '?' : c;
    }
    while (value.size() > kMostValueBytes && !out.empty() && (static_cast<unsigned char>(out.back()) & 0x80)) out.pop_back(); // no half character
    return quoted ? '"' + out + '"' : out;
}

void TranslationLog::Print(PtbrEvent event, const LogFields& fields, uint64_t count) const {
    std::string line = EventName(event);
    for (const auto& [name, value] : fields) {
        line += ' ';
        line += name;
        line += '=';
        line += LogValue(value);
    }
    if (count != 1) line += " count=" + std::to_string(count);
    sink_(line);
}

void TranslationLog::Start(SessionFacts facts) {
    facts_ = std::move(facts);
    Add(PtbrEvent::kInit, "", {{"version", "1"}, {"detail", detail_ ? "on" : "off"}});
    Add(PtbrEvent::kBuild, "", {{"build", facts_.build}, {"platform", facts_.platform}, {"renderer", facts_.renderer},
                                {"requested", facts_.requested}, {"slot", facts_.native_slot}});
}

void TranslationLog::Add(PtbrEvent event, std::string_view group, const LogFields& fields, uint64_t count) {
    if (!count) return;
    const std::lock_guard<std::mutex> lock(mutex_);
    uint64_t& seen = seen_[{event, std::string(group)}];
    if (!seen || detail_) Print(event, fields, count);
    seen += count;
}

uint64_t TranslationLog::Count(PtbrEvent event) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    uint64_t total = 0;
    for (const auto& [key, count] : seen_) total += key.first == event ? count : 0;
    return total;
}

void TranslationLog::Watch(std::vector<WatchedFile> files) {
    watched_.clear();
    std::stable_sort(files.begin(), files.end(), [](const WatchedFile& a, const WatchedFile& b) { return a.archive != b.archive ? a.archive < b.archive : a.offset < b.offset; });
    for (WatchedFile& file : files) {
        const std::string name = Lower(file.archive);
        if (watched_.empty() || watched_.back()->name != name) {
            watched_.push_back(std::make_unique<Archive>());
            watched_.back()->name = name;
        }
        watched_.back()->files.push_back(std::move(file));
    }
    scenes_.assign(1, "");
    for (const auto& archive : watched_) {
        archive->read = std::make_unique<std::atomic<bool>[]>(archive->files.size());
        for (const WatchedFile& file : archive->files) {
            const bool scene = file.path.ends_with(".rsc") && scenes_.size() < UINT16_MAX;
            archive->scenes.push_back(scene ? uint32_t(scenes_.size()) : 0);
            if (scene) scenes_.push_back(file.path);
        }
    }
    next_checkpoint_ = Now() + std::chrono::milliseconds(kCheckpoint).count();
}

void TranslationLog::OnRead(std::string_view guest_path, uint64_t offset, uint64_t size) {
    if (watched_.empty() || !size) return;
    guest_path.remove_prefix(guest_path.rfind('/') + 1); // npos + 1 is 0
    const auto same = [&](const std::unique_ptr<Archive>& archive) {
        return std::equal(guest_path.begin(), guest_path.end(), archive->name.begin(), archive->name.end(),
                          [](unsigned char a, char b) { return std::tolower(a) == static_cast<unsigned char>(b); });
    };
    const auto archive = std::find_if(watched_.begin(), watched_.end(), same);
    if (archive == watched_.end()) return;
    Archive& held = **archive;
    if (!held.any.exchange(true, std::memory_order_relaxed)) Add(PtbrEvent::kArchiveRead, held.name, {{"archive", held.files.front().archive}});
    const auto end = [](const WatchedFile& file) { return file.offset + file.size; };
    auto file = std::partition_point(held.files.begin(), held.files.end(), [&](const WatchedFile& f) { return end(f) <= offset; });
    for (; file != held.files.end() && file->offset < offset + size; ++file) {
        const size_t number = size_t(file - held.files.begin());
        if (requests_ && held.scenes[number]) requests_->SetScene(held.scenes[number]);
        std::atomic<bool>& read = held.read[number];
        if (read.load(std::memory_order_relaxed) || read.exchange(true, std::memory_order_relaxed)) continue;
        read_records_ += file->records;
        ++files_read_;
        const LogFields fields{{"archive", file->archive}, {"path", file->path}, {"kind", KindOf(file->path)}, {"from", file->replaced ? "translation" : "game"},
                               {"records", std::to_string(file->records)}};
        Add(PtbrEvent::kResourceRead, file->archive + "/" + file->path, fields);
        if (file->replaced && file->path.ends_with(".ftx")) Add(PtbrEvent::kVisualHit, file->path, {{"path", file->path}});
    }
    Checkpoint();
}

void TranslationLog::WatchTexts(std::vector<RequestedTable> tables, bool translating) {
    translating_ = translating;
    requests_ = std::make_unique<TextRequests>(std::move(tables));
}

std::string TranslationLog::SceneName(uint32_t scene) const { return scene && scene < scenes_.size() ? scenes_[scene] : "none"; }

// Each text the player may have read in the game's own language, each one that stays on purpose and each one of no table.
// Before the end only new ones of the first kind, so that a crash does not lose them.
void TranslationLog::TellTexts(const TextRequests::Presented& seen, bool partial) {
    const auto number = [](uint64_t value) { return std::to_string(value); };
    size_t told = 0, unknown = 0;
    for (const TextRequests::Observed& line : seen.lines) {
        if (partial && (!IsProblem(line.text_class) || told_.size() >= kMostTextLines || !told_.insert(line.hash).second)) continue;
        const bool explained = !line.table.empty();
        size_t& count = explained ? told : unknown;
        if (++count > (explained ? kMostTextLines : kMostUnknownLines)) continue;
        char hash[20];
        std::snprintf(hash, sizeof(hash), "%016llx", static_cast<unsigned long long>(line.hash));
        LogFields fields{{"class", ClassName(line.text_class)}, {"stage", line.Stage()}, {"reason", ReasonOf(line.text_class)}, {"build", facts_.build}};
        if (explained) {
            fields.insert(fields.end(), {{"id", line.id.empty() ? "unknown" : line.id}, {"table", line.table}, {"index", number(line.index)}, {"batch", line.batch ? "PTBR-T0" + number(line.batch) : "none"}, {"asked", line.asked ? "yes" : "no"}, {"filled_in", line.filled_in ? "yes" : "no"}});
        } else {
            fields.insert(fields.end(), {{"letters", number(line.letters)}, {"looks", line.looks}});
        }
        fields.insert(fields.end(), {{"hash", hash}, {"given", number(line.given)}, {"drawn", number(line.drawn)}, {"transparent", number(line.clear)}, {"dropped", number(line.dropped)}});
        if (line.given || line.drawn) {
            fields.insert(fields.end(), {{"first_frame", number(line.when.first_frame)}, {"last_frame", number(line.when.last_frame)},
                                         {"first_scene", SceneName(line.when.first_scene)}, {"last_scene", SceneName(line.when.last_scene)}});
        }
        Print(explained ? PtbrEvent::kTextObserved : PtbrEvent::kTextUnknown, fields, 1);
    }
    if (partial) return;
    if (told > kMostTextLines) Print(PtbrEvent::kTextObserved, {{"more", number(told - kMostTextLines)}}, 1);
    if (unknown > kMostUnknownLines) Print(PtbrEvent::kTextUnknown, {{"more", number(unknown - kMostUnknownLines)}}, 1);
    for (const TextWatchRequest& request : requests_->UnknownRequests()) {
        char caller[20];
        std::snprintf(caller, sizeof(caller), "+0x%x", unsigned(request.caller));
        Print(PtbrEvent::kRequestUnknown, {{"bytes", number(request.bytes)}, {"records", number(request.records)}, {"caller", request.caller ? caller : "outside"}, {"requests", number(request.count)},
                                           {"empty", number(request.empty)}, {"first", number(request.first_record)}, {"last", number(request.last_record)}, {"reason", "no table of the archives has this head"},
                                           {"first_frame", number(request.when.first_frame)}, {"last_frame", number(request.when.last_frame)}, {"scene", SceneName(request.when.first_scene)}}, 1);
    }
}

// What reached the drawing of the texts, in one line: each count is of different texts that the queue took, but for the
// repeats (Requests to Dropped). Whether the picture covers a text or cuts it is not known.
constexpr char kOnlyPictures[] = "no text element was given or drawn, as on the title screen, whose words are pictures";
void TranslationLog::TellPresented(const TextRequests::Presented& seen, bool partial) const {
    const auto number = [](uint64_t value) { return std::to_string(value); };
    const auto drawn = [&](TextClass text_class) { return number(seen.Drawn(text_class)); };
    uint64_t given_only = 0;
    for (const uint64_t count : seen.given_only) given_only += count;
    const uint64_t estimates = [&] {
        uint64_t all = 0;
        for (const auto& [key, count] : seen_) all += key.first == PtbrEvent::kTextOverflow || key.first == PtbrEvent::kTextClipped ? count : 0;
        return all;
    }();
    Print(PtbrEvent::kPresented, {{"State", partial ? "running" : "ended"}, {"Stage", "taken-by-the-draw-queue"}, {"Requests", number(seen.times.asked)}, {"Given", number(seen.times.given)},
                                  {"Drawn", number(seen.times.drawn)}, {"DrawnTransparent", number(seen.times.clear)}, {"Dropped", number(seen.times.dropped)}, {"DrawnTexts", number(seen.DrawnTexts())}, {"PresentedTexts", number(seen.presented)},
                                  {"GivenNotDrawn", number(given_only)}, {"NeverQueued", number(seen.never_queued)}, {"OutsideOfThePicture", "not-measured"}, {"Problems", number(seen.DrawnProblems())},
                                  {"Translated", drawn(TextClass::kTranslated)}, {"IntentionalOriginal", drawn(TextClass::kIntentionalOriginal)}, {"ProperName", drawn(TextClass::kProperName)},
                                  {"Symbol", drawn(TextClass::kSymbol)}, {"Technical", drawn(TextClass::kTechnical)}, {"Dynamic", drawn(TextClass::kDynamic)},
                                  {"Untranslated", drawn(TextClass::kUntranslated)}, {"Fallback", drawn(TextClass::kFallback)}, {"RenderedOriginal", drawn(TextClass::kRenderedOriginal)},
                                  {"Refused", drawn(TextClass::kRefused)}, {"OtherVersion", drawn(TextClass::kOtherVersion)}, {"Partial", drawn(TextClass::kPartial)}, {"ForeignScript", drawn(TextClass::kForeignScript)},
                                  {"Unknown", drawn(TextClass::kUnknown)}, {"UnknownLikeOriginal", number(seen.looks_original)}, {"WithoutLetters", number(seen.times.without_letters)}, {"Unreadable", number(seen.times.unreadable)},
                                  {"LostTexts", number(seen.times.strangers_lost + seen.times.seen_lost)}, {"LostRequests", number(seen.times.requests_lost)}, {"PossibleCuts", number(estimates)}, {"ProvenCuts", "not-measured"}, {"WatchBytes", number(requests_->memory())},
                                  {"OriginalLanguage", translating_ ? seen.OriginalLanguage() : "not-translating"},
                                  {"Note", seen.times.given || seen.times.drawn || seen.times.dropped ? "none" : kOnlyPictures}}, 1);
}

void TranslationLog::Checkpoint() {
    int64_t due = next_checkpoint_.load(std::memory_order_relaxed);
    const int64_t now = Now();
    if (now < due || files_read_ == summarized_) return;
    if (next_checkpoint_.compare_exchange_strong(due, now + std::chrono::milliseconds(kCheckpoint).count())) Summarize(true);
}

void TranslationLog::Summarize(bool partial) {
    const uint64_t kept_bytes = mods::GeneratedFile::KeptBytes(); // before the lock: a picture that is being made logs with its own held
    const mods::GeneratedFile::Totals made = mods::GeneratedFile::SinceStart();
    const TextRequests::Presented seen = texts_watched_ && requests_ ? requests_->Look() : TextRequests::Presented();
    const std::lock_guard<std::mutex> lock(mutex_);
    summarized_ = files_read_.load();
    if (!partial) {
        for (const auto& [key, count] : seen_) {
            if (count > 1) sink_(std::string("PTBR_REPEATED event=") + EventName(key.first) + " group=" + LogValue(key.second) + " count=" + std::to_string(count));
        }
        if (texts_watched_ && requests_) {
            for (const TextRequests::Asked& table : requests_->Ranges()) {
                Print(PtbrEvent::kTextRequested, {{"table", table.path}, {"asked", table.asked}, {"drawn", table.drawn}}, 1);
            }
        }
    }
    if (texts_watched_ && requests_ && translating_) TellTexts(seen, partial);
    std::string line = "PTBR SUMMARY";
    const auto text = [&](const char* name, const std::string& value) { line += std::string(" ") + name + "=" + LogValue(value); };
    const auto number = [&](const char* name, uint64_t value) { line += std::string(" ") + name + "=" + std::to_string(value); };
    text("State", partial ? "running" : "ended");
    text("Build", facts_.build);
    text("Platform", facts_.platform);
    text("Renderer", facts_.renderer);
    text("RequestedLanguage", facts_.requested);
    text("EffectiveLanguage", facts_.effective);
    text("NativeSlot", facts_.native_slot);
    number("ArchivesScanned", counts_.archives);
    number("SourcesFound", counts_.sources);
    number("SourceRecords", counts_.source_records);
    number("TranslatedRecords", counts_.translated_records);
    number("ReviewedRecords", counts_.reviewed_records);
    number("PreparedRecords", counts_.prepared_records);
    number("ReadRecords", read_records_);
    const TextRequests::Counts& texts = seen.records;
    const auto observed = [&](const char* name, uint64_t value) { text(name, texts.asked ? std::to_string(value) : "unknown"); };
    text("TextWatch", texts_watched_ ? "on" : "off");
    observed("RequestedRecords", texts.asked);
    observed("RequestedTranslated", texts.Asked(TextClass::kTranslated));
    uint64_t kept = 0, problems = texts.Asked(TextClass::kUnknown);
    for (size_t i = 0; i < size_t(TextClass::kCount); ++i) {
        kept += IsKeptClass(TextClass(i)) ? texts.Asked(TextClass(i)) : 0;
        problems += IsProblem(TextClass(i)) ? texts.Asked(TextClass(i)) : 0;
    }
    observed("RequestedKept", kept);
    observed("RequestedEmpty", texts.Asked(TextClass::kEmpty));
    observed("RequestedUntranslated", problems);
    observed("GivenRecords", texts.given);
    observed("ObservedRecords", texts.drawn);
    number("UnknownRequests", seen.times.unknown_asked);
    number("MissingRecords", counts_.missing_records);
    number("KeptRecords", counts_.kept_records);
    number("PendingRecords", counts_.pending_records);
    number("UnlinkedRecords", counts_.unlinked_records);
    number("HeldRecords", counts_.held_records);
    number("RejectedRecords", counts_.rejected_records);
    number("OtherVersionRecords", counts_.other_version_records);
    number("InvalidTokens", counts_.invalid_tokens);
    number("InvalidArguments", counts_.invalid_arguments);
    number("MissingGlyphs", counts_.missing_glyphs);
    number("VisualReplacements", counts_.visual_replacements);
    number("VisualMisses", counts_.visual_misses);
    const auto pictures = [&](PtbrEvent event) { return uint64_t(std::count_if(seen_.begin(), seen_.end(), [&](const auto& seen) { return seen.first.first == event; })); };
    number("VisualsRead", pictures(PtbrEvent::kVisualHit));
    number("VisualsApplied", pictures(PtbrEvent::kVisualApplied));
    number("VisualsRejected", pictures(PtbrEvent::kVisualRejected));
    number("VisualsMade", made.made); // more than are applied: made again after they left the memory
    number("VisualBytesMade", made.made_bytes);
    number("VisualReads", made.reads);
    number("VisualBytesKept", kept_bytes);
    number("Fallbacks", counts_.fallbacks);
    number("Conflicts", counts_.conflicts);
    number("PreparationTimeMs", counts_.preparation_ms);
    number("MemoryBytes", counts_.memory_bytes);
    number("FilesRead", files_read_);
    if (texts_watched_ && requests_) TellPresented(seen, partial);
    sink_(line);
}

} // namespace tsr::localization
