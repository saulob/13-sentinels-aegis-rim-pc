#include "report_log.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

#include "build_diagnostics.h"
#include "install_report.h"

namespace tsr {
namespace fs = std::filesystem;
namespace {

constexpr size_t kBlockBytes = 64 * 1024;
constexpr size_t kLineStartBytes = 256; // what is kept of a line to recognize it
constexpr size_t kWholeLogBytes = 1024 * 1024; // up to here a log is filtered whole, because it may fit afterwards
constexpr size_t kHeadBytes = 16 * 1024, kStartBytes = 48 * 1024, kCrashBytes = 32 * 1024, kModBytes = 4 * 1024;
constexpr size_t kMostModPieces = 32;
constexpr size_t kShareOfEndBytes = 64 * 1024; // of the rest of a log, before its other parts get any
constexpr size_t kMostEssentialLineBytes = 4 * 1024;
constexpr size_t kMostDiagnosisBytes = 4 * 1024 * 1024;
constexpr size_t kMostLineBytes = 64 * 1024, kMostRawLineBytes = 256 * 1024;
constexpr size_t kUnsureBytes = 1024; // beside a cut in unfiltered text, where half a private name could stand
constexpr size_t kRepeatNoticeBytes = 48;

// src/loader.c and launcher/launcher.cpp write these.
constexpr std::string_view kGameStartMarks[] = {"Launcher: closed, starting the game", "TSR: game build"};
constexpr std::string_view kCrashMark = "FATAL ";
constexpr std::string_view kModLines[] = {"Mods: ", "PTBR"}, kReadFileLine = "PTBR_RESOURCE_READ";
constexpr std::string_view kReasonLine = "Launcher: game install failed";
constexpr size_t kMostDiagnoses = 1024;
constexpr std::string_view kComplete = "  evidence: complete", kIncomplete = "  evidence: incomplete"; // launcher/build_map.cpp

// Which of kModLines the line is, each with room of its own in the report; -1 for any other.
int ModLineKind(std::string_view line) {
    if (line.starts_with(kReadFileLine)) return -1;
    const auto kind = std::find_if(std::begin(kModLines), std::end(kModLines), [&](std::string_view start) { return line.starts_with(start); });
    return kind == std::end(kModLines) ? -1 : int(kind - std::begin(kModLines));
}

bool InsideCharacter(std::string_view text, size_t at) {
    return at < text.size() && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80;
}

std::string_view FrontOf(std::string_view text, size_t most) {
    if (text.size() <= most) return text;
    while (most && InsideCharacter(text, most)) --most;
    return text.substr(0, most);
}

std::string_view BackOf(std::string_view text, size_t most) {
    size_t at = text.size() - std::min(most, text.size());
    while (at && InsideCharacter(text, at)) ++at;
    return text.substr(at);
}

std::string_view WholeLines(std::string_view text, size_t most) {
    if (text.size() <= most) return text;
    const size_t line = most ? text.rfind('\n', most - 1) : std::string_view::npos;
    return text.substr(0, line == std::string_view::npos ? 0 : line + 1);
}

std::string Bytes(uint64_t count) { return std::to_string(count) + (count == 1 ? " byte" : " bytes"); }
std::string GapNotice(uint64_t bytes) { return "... " + Bytes(bytes) + " of the log left out here\n"; }
std::string RepeatNotice(uint64_t bytes) { return ", " + Bytes(bytes) + " of repeated lines counted instead"; }

// Recognizes a log's lines while it is read; only the start of the current line is held.
class LogScanner {
public:
    void Feed(std::string_view block) {
        while (!block.empty()) {
            const size_t end = block.find('\n');
            const std::string_view part = block.substr(0, end);
            start_.append(part.substr(0, kLineStartBytes - std::min(kLineStartBytes, start_.size())));
            length_ += part.size();
            if (end == std::string_view::npos) return;
            EndLine(1);
            block.remove_prefix(end + 1);
        }
    }

    LogOutline Finish() {
        if (length_) EndLine(0);
        outline_.unfinished += open_.has_value();
        outline_.bytes = line_;
        return std::move(outline_);
    }

private:
    void EndLine(size_t newline) {
        std::string_view line = start_;
        if (line.ends_with('\r')) line.remove_suffix(1);
        const LogRange range{line_, line_ + length_ + newline};
        Recognize(line, range);
        previous_ = line.starts_with(kAttemptLine) ? std::optional(range.begin) : std::nullopt;
        line_ = range.end;
        length_ = 0;
        start_.clear();
    }

    void Recognize(std::string_view line, const LogRange& range) {
        if (reason_next_ && line.starts_with(kReasonLine)) outline_.diagnoses.back().end = range.end;
        reason_next_ = false;
        if (line == kDiagnosticsBegin) {
            outline_.unfinished += open_.has_value();
            open_ = previous_.value_or(range.begin);
            if (!outline_.first_attempt) outline_.first_attempt = open_;
        } else if (line == kDiagnosticsEnd && open_) {
            if (outline_.diagnoses.size() == kMostDiagnoses) outline_.diagnoses.erase(outline_.diagnoses.begin());
            outline_.diagnoses.push_back({*std::exchange(open_, std::nullopt), range.end});
            reason_next_ = true;
        } else if (const int kind = ModLineKind(line); kind >= 0) {
            AddModLine(range, mod_bytes_[kind]);
        } else if (!outline_.crash && line.starts_with(kCrashMark)) {
            outline_.crash = range.begin;
        } else if (std::any_of(std::begin(kGameStartMarks), std::end(kGameStartMarks), [&](std::string_view mark) { return line.find(mark) != std::string_view::npos; })) {
            outline_.last_start = range.begin;
            if (!outline_.first_start) outline_.first_start = range.begin;
        }
    }

    void AddModLine(const LogRange& range, uint64_t& used) {
        used += range.end - range.begin;
        if (used > kModBytes) return;
        if (!outline_.mods.empty() && outline_.mods.back().end == range.begin) outline_.mods.back().end = range.end;
        else if (outline_.mods.size() < kMostModPieces) outline_.mods.push_back(range);
    }

    LogOutline outline_;
    std::string start_;
    uint64_t line_ = 0, length_ = 0, mod_bytes_[std::size(kModLines)] = {};
    std::optional<uint64_t> previous_, open_; // where the attempt's line before this one, and a diagnosis, began
    bool reason_next_ = false;
};

struct Piece {
    LogRange range;
    std::string text; // whole lines
};

// A line and how often it stands there in a row.
struct Repeated {
    LogRange range;
    std::string line;
    size_t count = 1;

    size_t Plain() const { return count * (line.size() + 1); }
    size_t Size() const { return std::min(Plain(), line.size() + 1 + kRepeatNoticeBytes); }
};

class Excerpt {
public:
    Excerpt(const fs::path& file, const LogOutline& outline, const PrivateFacts& facts) : file_(file), outline_(outline), facts_(facts) {}

    ReportLog Compose() {
        TakeDiagnosis();
        MeasureRoom();
        if (outline_.crash) Take({*outline_.crash, *outline_.crash + kCrashBytes}, RoomBeforeEnd());
        if (outline_.first_start) Take({*outline_.first_start, *outline_.first_start + kStartBytes}, RoomBeforeEnd());
        Take({0, std::min<uint64_t>(kHeadBytes, outline_.first_attempt.value_or(kHeadBytes))}, RoomBeforeEnd());
        for (const LogRange& mods : outline_.mods) Take(mods, RoomBeforeEnd());
        TakeEnd();
        DropPartOfDiagnosis();
        for (auto run = lines_.rbegin(); run != lines_.rend(); ++run) pieces_.push_back({run->range, TextOf(*run)});
        lines_.clear();
        const bool shortened = !Whole();
        return {Joined(), shortened, std::move(whole_diagnosis_)};
    }

private:
    // What the pieces leave of the report, with every notice they need and those one more piece can bring.
    void MeasureRoom() {
        const size_t used = Joined().size() + GapNotice(outline_.bytes).size() + RepeatNotice(outline_.bytes).size();
        room_ = kMostLogBytes - std::min(kMostLogBytes, used);
    }

    uint64_t NotTaken() const {
        uint64_t left = outline_.bytes;
        for (const Piece& piece : pieces_) left -= std::min(left, piece.range.end - piece.range.begin);
        return left;
    }
    size_t RoomBeforeEnd() const { return room_ - size_t(std::min<uint64_t>({kShareOfEndBytes, room_ / 2, NotTaken()})); }

    void Keep(LogRange range, std::string text) {
        const auto after = std::upper_bound(pieces_.begin(), pieces_.end(), range.begin, [](uint64_t at, const Piece& piece) { return at < piece.range.begin; });
        pieces_.insert(after, {range, std::move(text)});
        MeasureRoom();
    }

    std::optional<LogRange> LineAt(uint64_t begin) const {
        const std::string start = ReadLogPart(file_, begin, size_t(std::min<uint64_t>(kMostEssentialLineBytes, outline_.bytes - begin)));
        const size_t end = start.find('\n');
        if (end != std::string::npos) return LogRange{begin, begin + end + 1};
        return begin + start.size() == outline_.bytes && !start.empty() ? std::optional(LogRange{begin, outline_.bytes}) : std::nullopt;
    }
    std::optional<LogRange> LastLine() const {
        const uint64_t from = outline_.bytes - std::min<uint64_t>(outline_.bytes, kMostEssentialLineBytes);
        const std::string end = ReadLogPart(file_, from, size_t(outline_.bytes - from));
        const size_t line = end.size() > 1 ? end.rfind('\n', end.size() - 2) : std::string::npos;
        return line == std::string::npos ? std::nullopt : std::optional(LogRange{from + line + 1, outline_.bytes});
    }

    // The session beside a diagnosis: where the game was started last, what crashed and how the log ends.
    void TakeEssentials(const LogRange& diagnosis) {
        const std::optional<LogRange> lines[] = {outline_.last_start ? LineAt(*outline_.last_start) : std::nullopt,
                                                 outline_.crash ? LineAt(*outline_.crash) : std::nullopt, LastLine()};
        for (const std::optional<LogRange>& line : lines) {
            if (line && (line->end <= diagnosis.begin || line->begin >= diagnosis.end)) Take(*line, room_);
        }
    }

    void TakeDiagnosis() {
        if (outline_.diagnoses.empty()) return;
        const LogRange range = outline_.diagnoses.back();
        const std::string raw = ReadLogPart(file_, range.begin, size_t(std::min<uint64_t>(range.end - range.begin, kMostDiagnosisBytes)));
        std::string text = ScrubText(raw, facts_);
        if (!text.ends_with('\n')) text += '\n';
        MeasureRoom();
        TakeEssentials(range);
        if (raw.size() != range.end - range.begin) {
            diagnosis_left_out_ = true;
            return;
        }
        Keep(range, std::move(text));
        if (FitsReport(Joined().size())) return;
        const auto whole = std::find_if(pieces_.begin(), pieces_.end(), [&](const Piece& piece) { return piece.range.begin == range.begin; });
        whole_diagnosis_ = std::exchange(whole->text, {});
        MeasureRoom();
        whole->text = DiagnosisForReport(whole_diagnosis_, RoomBeforeEnd()).text;
    }

    // What of `range` is neither in the report yet nor an attempt's diagnosis, as far as whole lines fit `room`.
    void Take(const LogRange& range, size_t room) {
        std::vector<LogRange> closed = outline_.diagnoses;
        for (const Piece& piece : pieces_) closed.push_back(piece.range);
        closed.push_back({std::min(range.end, outline_.bytes), outline_.bytes});
        std::sort(closed.begin(), closed.end(), [](const LogRange& a, const LogRange& b) { return a.begin < b.begin; });
        uint64_t at = range.begin;
        for (const LogRange& next : closed) {
            const size_t before = room_;
            if (next.begin > at) TakePart({at, next.begin}, std::min(room, room_));
            room -= std::min(room, before - std::min(before, room_));
            at = std::max(at, next.end);
        }
    }

    void TakePart(const LogRange& range, size_t room) {
        std::string raw = ReadLogPart(file_, range.begin, size_t(range.end - range.begin));
        if (range.end < outline_.bytes) raw.resize(raw.rfind('\n') + 1);
        std::string text = ScrubText(raw, facts_);
        if (!text.empty() && text.back() != '\n') text += '\n';
        text.resize(WholeLines(text, room).size());
        if (text.empty()) return;
        size_t end = 0;
        for (auto lines = std::count(text.begin(), text.end(), '\n'); lines > 0; --lines) end = std::min(raw.find('\n', end), raw.size() - 1) + 1;
        Keep({range.begin, range.begin + end}, std::move(text));
    }

    // The rest of the room, from the last line backwards, around what was already taken.
    void TakeEnd() {
        uint64_t from = outline_.bytes - std::min<uint64_t>(outline_.bytes, kLogTailBytes);
        const std::string window = ReadLogPart(file_, from, size_t(outline_.bytes - from));
        std::string_view raw = window;
        if (from) {
            const size_t line = raw.find('\n');
            if (line == std::string_view::npos || line + 1 == raw.size()) return AddEndOfLine(raw);
            raw.remove_prefix(line + 1);
            from += line + 1;
        }
        uint64_t end = from + raw.size();
        for (size_t i = pieces_.size(); end > from; --i) {
            const uint64_t begin = i ? std::max(from, pieces_[i - 1].range.end) : from;
            if (begin < end && !AddLines(raw.substr(size_t(begin - from), size_t(end - begin)), begin)) return;
            if (!i) return;
            end = std::min(end, pieces_[i - 1].range.begin);
        }
    }

    // The end can begin inside an earlier attempt's diagnosis; without its first lines nobody could tell whose it is.
    void DropPartOfDiagnosis() {
        if (lines_.empty()) return;
        const uint64_t first = lines_.back().range.begin;
        for (const LogRange& diagnosis : outline_.diagnoses) {
            if (first <= diagnosis.begin || first >= diagnosis.end) continue;
            while (!lines_.empty() && lines_.back().range.begin < diagnosis.end) lines_.pop_back();
            return;
        }
    }

    bool AddLines(std::string_view raw, uint64_t offset) {
        while (!raw.empty()) {
            size_t from = 0;
            if (raw.size() > kBlockBytes) {
                const size_t line = raw.find('\n', raw.size() - kBlockBytes);
                from = line + 1 < raw.size() && line != std::string_view::npos ? line + 1 : raw.rfind('\n', raw.size() - 2) + 1;
            }
            if (!AddBlock(raw.substr(from), offset + from)) return false;
            raw = raw.substr(0, from);
        }
        return true;
    }

    // The filter keeps the number of lines, so both texts are walked together.
    bool AddBlock(std::string_view raw, uint64_t offset) {
        if (raw.size() > kMostRawLineBytes) return AddStartOfLine(raw, offset);
        const std::string text = ScrubText(raw, facts_);
        size_t after = raw.size();
        size_t raw_end = after - raw.ends_with('\n'), text_end = text.size() - text.ends_with('\n');
        for (;;) {
            const size_t raw_begin = raw_end ? raw.rfind('\n', raw_end - 1) + 1 : 0;
            const size_t text_begin = text_end ? text.rfind('\n', text_end - 1) + 1 : 0;
            if (!AddLine(ShortLine(std::string_view(text).substr(text_begin, text_end - text_begin)), {offset + raw_begin, offset + after})) return false;
            if (!raw_begin || !text_begin) return true;
            after = raw_begin;
            raw_end = raw_begin - 1;
            text_end = text_begin - 1;
        }
    }

    std::string ShortLine(std::string_view line) {
        if (line.size() <= kMostLineBytes) return std::string(line);
        const std::string_view front = FrontOf(line, kMostLineBytes);
        const uint64_t cut = line.size() - front.size();
        left_out_ += cut;
        return std::string(front) + " ... " + Bytes(cut) + " of this line left out here";
    }

    bool AddStartOfLine(std::string_view raw, uint64_t offset) {
        const std::string text = ScrubText(raw.substr(0, kMostRawLineBytes), facts_);
        const std::string_view front = FrontOf(text, std::min(kMostLineBytes, text.size() - std::min(text.size(), kUnsureBytes)));
        const uint64_t cut = raw.size() - std::min(raw.size(), front.size());
        left_out_ += cut;
        return AddLine(std::string(front) + " ... " + Bytes(cut) + " of this line left out here", {offset, offset + raw.size()});
    }

    void AddEndOfLine(std::string_view raw) {
        const std::string text = ScrubText(raw.substr(raw.size() - std::min(raw.size(), kMostRawLineBytes)), facts_);
        const size_t sure = text.size() - std::min(text.size(), kUnsureBytes);
        const std::string_view back = BackOf(text, std::min({sure, kMostLineBytes, room_ ? room_ - 1 : 0}));
        const uint64_t begin = std::max<uint64_t>(outline_.bytes - std::min<uint64_t>(outline_.bytes, back.size()), pieces_.empty() ? 0 : pieces_.back().range.end);
        if (!back.empty() && begin < outline_.bytes) AddLine(std::string(back.substr(0, back.size() - back.ends_with('\n'))), {begin, outline_.bytes});
    }

    bool AddLine(std::string line, const LogRange& range) {
        if (!lines_.empty() && lines_.back().range.begin == range.end && lines_.back().line == line) {
            Repeated& run = lines_.back();
            const size_t before = run.Size();
            ++run.count;
            run.range.begin = range.begin;
            room_ -= std::min(room_, run.Size() - before);
            return true;
        }
        if (line.size() + 1 > room_) return false;
        room_ -= line.size() + 1;
        lines_.push_back({range, std::move(line), 1});
        return true;
    }

    std::string TextOf(const Repeated& run) {
        std::string text;
        if (run.Plain() <= run.Size()) {
            for (size_t i = 0; i < run.count; ++i) text.append(run.line) += '\n';
            return text;
        }
        repeated_ += run.Plain() - run.line.size() - 1;
        return run.line + "\n... the line above " + std::to_string(run.count - 1) + " more times\n";
    }

    uint64_t LeftOut() const { return left_out_ + NotTaken(); }
    bool Whole() const { return !LeftOut() && !repeated_ && whole_diagnosis_.empty(); }

    std::string Joined() {
        std::stable_sort(pieces_.begin(), pieces_.end(), [](const Piece& a, const Piece& b) { return a.range.begin < b.range.begin; });
        std::string text = Whole() ? std::string() : Summary();
        uint64_t at = 0;
        const auto gap = [&](uint64_t next) {
            if (next > at) text += GapNotice(next - at);
        };
        for (const Piece& piece : pieces_) {
            gap(piece.range.begin);
            text += piece.text;
            at = piece.range.end;
        }
        gap(outline_.bytes);
        return text;
    }

    std::string Summary() const {
        std::string text = "Shortened for this report: " + Bytes(LeftOut()) + " of " + std::to_string(outline_.bytes) + " left out";
        if (repeated_) text += RepeatNotice(repeated_);
        text += ". The log file on the player's PC is whole.\n";
        if (outline_.diagnoses.size() > 1) text += "Installation reports in the log: " + std::to_string(outline_.diagnoses.size()) + ". The last one counts here.\n";
        if (!whole_diagnosis_.empty()) text += "The installation report does not fit and is INCOMPLETE below.\n";
        if (diagnosis_left_out_) {
            const LogRange& range = outline_.diagnoses.back();
            text += "An installation report of " + Bytes(range.end - range.begin) + " does not fit and is NOT below.\n";
        }
        if (outline_.unfinished) text += "Installation reports without an end: " + std::to_string(outline_.unfinished) + ".\n";
        return text;
    }

    const fs::path& file_;
    const LogOutline& outline_;
    const PrivateFacts& facts_;
    size_t room_ = 0;
    std::vector<Piece> pieces_; // the first one first
    std::vector<Repeated> lines_; // the last one first
    std::string whole_diagnosis_;
    bool diagnosis_left_out_ = false;
    uint64_t left_out_ = 0, repeated_ = 0;
};

} // namespace

std::string ReadLogPart(const fs::path& file, uint64_t offset, size_t size) {
    std::ifstream in(file, std::ios::binary);
    std::string text(size, '\0');
    in.seekg(std::streamoff(offset));
    in.read(text.data(), std::streamsize(size));
    text.resize(size_t(std::max<std::streamsize>(in.gcount(), 0)));
    return text;
}

LogOutline OutlineLog(const fs::path& file) {
    std::error_code ec;
    const uintmax_t size = fs::file_size(file, ec);
    std::ifstream in(file, std::ios::binary);
    std::string block(kBlockBytes, '\0');
    LogScanner scanner;
    // A running log grows meanwhile; what is written after this moment is not part of the report.
    for (uint64_t left = ec ? 0 : size; left && in;) {
        in.read(block.data(), std::streamsize(std::min<uint64_t>(left, block.size())));
        const size_t read = size_t(std::max<std::streamsize>(in.gcount(), 0));
        if (!read) break;
        scanner.Feed(std::string_view(block).substr(0, read));
        left -= read;
    }
    return scanner.Finish();
}

std::string LastBytes(std::string_view text, size_t most) {
    if (text.size() <= most) return std::string(text);
    const std::string_view tail = text.substr(text.size() - most);
    const size_t line = tail.find('\n');
    const bool whole_line = line != std::string_view::npos && line + 1 < tail.size();
    return std::string(whole_line ? tail.substr(line + 1) : BackOf(text, most));
}

ReportLog DiagnosisForReport(const std::string& text, size_t most) {
    if (text.size() <= most) return {text, false, {}};
    const std::string complete = "\n" + std::string(kComplete) + "\n", incomplete = "\n" + std::string(kIncomplete) + "\n";
    const auto notice = [](size_t bytes) {
        return "... " + Bytes(bytes) + " of this installation report do not fit here: it is INCOMPLETE. The log file on the player's PC holds it whole.\n";
    };
    size_t said = notice(text.size()).size();
    for (size_t at = text.find(complete); at != std::string::npos; at = text.find(complete, at + 1)) said += incomplete.size() - complete.size();
    const size_t room = most - std::min(most, said);
    const std::string_view front = WholeLines(text, room / 4 * 3);
    const std::string back = LastBytes(std::string_view(text).substr(front.size()), room / 4);
    std::string cut = std::string(front) + notice(text.size() - front.size() - back.size()) + back;
    for (size_t at = cut.find(complete); at != std::string::npos; at = cut.find(complete, at + 1)) cut.replace(at, complete.size(), incomplete);
    return {std::move(cut), true, text};
}

std::optional<ReportLog> LogForReport(const fs::path& file, const LogOutline& outline, const PrivateFacts& facts) {
    if (!outline.bytes) return std::nullopt;
    if (outline.bytes <= kWholeLogBytes) {
        std::string text = ScrubText(ReadLogPart(file, 0, size_t(outline.bytes)), facts);
        if (text.empty()) return std::nullopt;
        if (FitsReport(text.size())) return ReportLog{std::move(text), false, {}};
    }
    ReportLog log = Excerpt(file, outline, facts).Compose();
    return log.text.empty() ? std::nullopt : std::optional(std::move(log));
}

} // namespace tsr
