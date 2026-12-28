// What a bug report takes out of a log: the whole log while it fits, else its essential parts. A log of any size is read in
// blocks, never whole.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "log_scrubber.h"

namespace tsr {

// REPORT.logBytes of server/13-sentinels-bug-reports/src/reports.js.
inline constexpr size_t kMostLogBytes = 512 * 1024;
inline bool FitsReport(size_t bytes) { return bytes <= kMostLogBytes; }
// How much of a long log's end is looked at for the part that is sent.
inline constexpr size_t kLogTailBytes = 4 * 1024 * 1024;

struct LogRange {
    uint64_t begin = 0, end = 0;
    bool empty() const { return begin >= end; }
};

// Where the parts of a log are that a report must not lose, as byte offsets of whole lines.
struct LogOutline {
    uint64_t bytes = 0;
    // The whole ones, the last of them last: from the attempt's line to the reason it was refused for.
    std::vector<LogRange> diagnoses;
    size_t unfinished = 0;
    std::optional<uint64_t> first_attempt;
    std::optional<uint64_t> first_start, last_start; // of the game
    std::optional<uint64_t> crash;
    std::vector<LogRange> mods;
};
LogOutline OutlineLog(const std::filesystem::path& file);

struct ReportLog {
    std::string text;
    bool shortened = false;
    std::string whole_diagnosis; // filtered; only when `text` could not hold it
};

// Filtered and at most kMostLogBytes. nullopt when the log cannot be read or is empty.
std::optional<ReportLog> LogForReport(const std::filesystem::path& file, const LogOutline& outline, const PrivateFacts& facts);

// An installation's filtered technical report; its beginning and end when it is longer than a report's log can be.
ReportLog DiagnosisForReport(const std::string& text, size_t most = kMostLogBytes);

std::string ReadLogPart(const std::filesystem::path& file, uint64_t offset, size_t size);

// The end of `text`, at most `most` bytes, starting on a whole line; inside a line longer than that, on a whole character.
std::string LastBytes(std::string_view text, size_t most);

} // namespace tsr
