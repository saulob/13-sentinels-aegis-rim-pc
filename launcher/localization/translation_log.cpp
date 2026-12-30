#include "localization/translation_log.h"

#include <algorithm>
#include <cctype>

#include "mods/generated_file.h"

namespace tsr::localization {
namespace {

constexpr const char* kNames[] = {"INIT", "DISABLED", "BUILD", "SOURCE", "ARCHIVE", "CORPUS", "CORPUS_INVALID", "OVERLAY_READY", "OVERLAY_FAILED",
    "ARCHIVE_READ", "RESOURCE_READ", "TEXT_HIT", "TEXT_MISSING", "TEXT_REJECTED", "SOURCE_MISMATCH", "RECORD_MISMATCH", "INVALID_ENCODING",
    "INVALID_TOKEN", "INVALID_ARGUMENT", "UNKNOWN_FORMAT", "MISSING_GLYPH", "FONT_FAILED", "ATLAS_FULL", "TEXT_OVERFLOW", "TEXT_CLIPPED",
    "VISUAL_HIT", "VISUAL_APPLIED", "VISUAL_MISSING", "VISUAL_REJECTED", "MOD_CONFLICT", "FONT_OF_MOD", "FONT_LEFT_OUT", "REGION_MISMATCH", "FALLBACK", "TEXT_REQUESTED", "SUMMARY"};
static_assert(std::size(kNames) == size_t(PtbrEvent::kCount));
constexpr size_t kMostValueBytes = 160;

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
    for (const auto& archive : watched_) archive->read = std::make_unique<std::atomic<bool>[]>(archive->files.size());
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
        std::atomic<bool>& read = held.read[size_t(file - held.files.begin())];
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

void TranslationLog::Checkpoint() {
    int64_t due = next_checkpoint_.load(std::memory_order_relaxed);
    const int64_t now = Now();
    if (now < due || files_read_ == summarized_) return;
    if (next_checkpoint_.compare_exchange_strong(due, now + std::chrono::milliseconds(kCheckpoint).count())) Summarize(true);
}

void TranslationLog::Summarize(bool partial) {
    const uint64_t kept_bytes = mods::GeneratedFile::KeptBytes(); // before the lock: a picture that is being made logs with its own held
    const mods::GeneratedFile::Totals made = mods::GeneratedFile::SinceStart();
    const std::lock_guard<std::mutex> lock(mutex_);
    summarized_ = files_read_.load();
    if (!partial) {
        for (const auto& [key, count] : seen_) {
            if (count > 1) sink_(std::string("PTBR_REPEATED event=") + EventName(key.first) + " group=" + LogValue(key.second) + " count=" + std::to_string(count));
        }
        if (texts_watched_ && requests_) {
            for (const TextRequests::Asked& table : requests_->Ranges()) {
                Print(PtbrEvent::kTextRequested, {{"table", table.path}, {"asked", table.asked}, {"given", table.given}}, 1);
            }
        }
    }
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
    number("ValidatedRecords", counts_.validated_records);
    number("PreparedRecords", counts_.prepared_records);
    number("ReadRecords", read_records_);
    // Given to an element of the screen, which is the last step known: it may be hidden, or gone before a frame.
    const TextRequests::Counts texts = texts_watched_ && requests_ ? requests_->Count() : TextRequests::Counts();
    const auto observed = [&](const char* name, uint64_t value) { text(name, texts.asked ? std::to_string(value) : "unknown"); };
    text("TextWatch", texts_watched_ ? "on" : "off");
    observed("RequestedRecords", texts.asked);
    observed("RequestedUntranslated", texts.untranslated);
    observed("ObservedRecords", texts.given);
    number("UnknownRequests", texts.unknown);
    number("MissingRecords", counts_.missing_records);
    number("KeptRecords", counts_.kept_records);
    number("PendingRecords", counts_.pending_records);
    number("UnlinkedRecords", counts_.unlinked_records);
    number("HeldRecords", counts_.held_records);
    number("RejectedRecords", counts_.rejected_records);
    number("UnknownRecords", counts_.unknown_records);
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
    sink_(line);
}

} // namespace tsr::localization
