// Made-up logs of any size around an installation's diagnosis, and what must be true of the report made of one.
#pragma once

#include "diagnosis_pages.h"

#ifdef _WIN32
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

namespace edition {

inline constexpr size_t kKiB = 1024, kMiB = 1024 * 1024;
inline constexpr char kLeftOut[] = " of the log left out here\n", kShortened[] = "Shortened for this report: ";
inline constexpr char kWhyRefused[] = "Launcher: game install failed: a test\n";

// Numbered lines, exactly `bytes` long.
inline std::string LinesOf(size_t bytes, std::string_view words = "of the made-up session") {
    std::string text;
    text.reserve(bytes + 200);
    for (size_t i = 0; text.size() < bytes; ++i) {
        text.append("line ").append(std::to_string(i)).append(" ").append(words) += '\n';
    }
    if (text.size() > bytes) {
        const size_t line = bytes > 1 ? text.rfind('\n', bytes - 2) : std::string::npos;
        text.resize(line == std::string::npos ? 0 : line + 1);
        if (text.size() < bytes) {
            text.append(bytes - text.size() - 1, 'x') += '\n';
        }
    }
    return text;
}

// The block an attempt leaves in the log, with more places in its map until it has `bytes`.
inline std::string BlockOf(const InstallResult& result, size_t attempt, size_t bytes = 0) {
    std::string block;
    for (const std::string& line : AttemptLogLines(result, attempt)) {
        block += line + "\n";
    }
    block += kWhyRefused;
    if (block.size() >= bytes) {
        return block;
    }
    std::string places;
    for (size_t i = 0;; ++i) {
        const std::string line = "  point Made-up / place " + std::to_string(i) + ": UNIQUE, expected 1, found 1, at 0x" + std::to_string(4096 + i) +
                                 ", length 5; hangs on place " + std::to_string(i / 2) + "\n";
        if (block.size() + places.size() + line.size() > bytes) {
            break;
        }
        places += line;
    }
    const size_t at = block.find("\n  feature 1 ");
    if (at == std::string::npos) {
        throw std::runtime_error("the block has no build map");
    }
    return block.insert(at + 1, places);
}

// A made-up attempt's block of exactly `bytes`: places, hashes, relations and validators in turn, `words` in some lines.
inline std::string MadeUpBlock(size_t attempt, size_t bytes, std::string_view words = "made up") {
    const std::string number = std::to_string(attempt);
    std::string block = kAttemptLine + number + " of this session was refused: a test\n" + kDiagnosticsBegin + "\n";
    const std::string end = std::string("  evidence: complete\n") + kDiagnosticsEnd + "\n" + kWhyRefused;
    for (size_t i = 0;; ++i) {
        const std::string index = std::to_string(i), hash = Sha256(number + " " + index);
        const std::string lines[] = {"  point Made-up / place " + index + ": UNIQUE, expected 1, found 1, at 0x" + std::to_string(4096 + i) + "; " + std::string(words) + "\n",
                                     "  file " + index + ".bin: SHA-256 " + hash + "\n", "  point Made-up / call " + index + ": UNIQUE; hangs on place " + index + "\n",
                                     "    validator on the sites found: accepts them, set " + index + "\n"};
        const std::string& line = lines[i % std::size(lines)];
        if (block.size() + line.size() + end.size() + 200 > bytes) {
            break;
        }
        block += line;
    }
    if (block.size() + end.size() + 4 > bytes) {
        throw std::logic_error("no room for a block");
    }
    block += "  " + std::string(bytes - block.size() - end.size() - 3, 'x') + "\n";
    return block + end;
}

inline InstallResult WithPlaces(const InstallResult& result, size_t bytes) {
    InstallResult large = result;
    const std::string block = BlockOf(result, 1, bytes);
    large.diagnostics.clear();
    for (size_t at = block.find('\n') + 1; at < block.size();) {
        const size_t end = block.find('\n', at);
        const std::string line = block.substr(at, end - at);
        if (kWhyRefused != line + "\n") {
            large.diagnostics.push_back(line);
        }
        at = end + 1;
    }
    return large;
}

class LogFile {
public:
    LogFile() : path_(folder_.path() / kRunningLog), out_(path_, std::ios::binary) {}

    LogFile& Add(std::string_view text) {
        out_.write(text.data(), std::streamsize(text.size()));
        return *this;
    }
    // At least `bytes` of the same numbered lines, made once and written again and again.
    LogFile& Fill(size_t bytes) {
        static const std::string block = LinesOf(kMiB, "of a long session");
        for (; bytes > block.size(); bytes -= block.size()) {
            Add(block);
        }
        return Add(LinesOf(bytes, "of the rest of it"));
    }
    const fs::path& path() {
        out_.flush();
        return path_;
    }
    std::optional<IncidentPackage> TryReport() {
        GameLog log;
        log.path = path();
        log.name = kRunningLog;
        log.bytes = fs::file_size(path_);
        return BuildIncidentPackage("The game could not be installed", log, Installed(), Private());
    }
    IncidentPackage Report() {
        std::optional<IncidentPackage> package = TryReport();
        if (!package) {
            throw std::runtime_error("no report of the log");
        }
        return std::move(*package);
    }

private:
    TempFolder folder_;
    fs::path path_;
    std::ofstream out_;
};
inline IncidentPackage ReportOfLog(std::string_view text) { return LogFile().Add(text).Report(); }

inline bool IsUtf8(std::string_view text) {
    for (size_t at = 0; at < text.size();) {
        const auto lead = static_cast<unsigned char>(text[at]);
        const size_t size = lead < 0x80 ? 1 : lead >= 0xC2 && lead < 0xE0 ? 2 : (lead & 0xF0) == 0xE0 ? 3 : lead >= 0xF0 && lead < 0xF5 ? 4 : 0;
        if (!size || at + size > text.size()) {
            return false;
        }
        for (size_t i = 1; i < size; ++i) {
            if ((static_cast<unsigned char>(text[at + i]) & 0xC0) != 0x80) {
                return false;
            }
        }
        at += size;
    }
    return true;
}

// Without its summary, every part of `text` is in `whole` and every gap has the size its notice says.
inline bool AccountsFor(std::string_view text, std::string_view whole) {
    size_t left_out = 0, at = 0, total = 0;
    if (text.starts_with(kShortened)) {
        total = std::stoul(std::string(text.substr(std::string_view(kShortened).size(), 20)));
        while (!text.starts_with("... ") && !whole.starts_with(text.substr(0, text.find('\n') + 1))) {
            text.remove_prefix(text.find('\n') + 1);
        }
    }
    while (!text.empty()) {
        const std::string_view line = text.substr(0, std::min(text.find('\n'), text.size() - 1) + 1);
        if (line.starts_with("... ") && line.ends_with(kLeftOut)) {
            const size_t gap = std::stoul(std::string(line.substr(4)));
            left_out += gap;
            at += gap;
        } else if (whole.substr(std::min(at, whole.size()), line.size()) != line) {
            return false;
        } else {
            at += line.size();
        }
        text.remove_prefix(line.size());
    }
    return at == whole.size() && left_out == total;
}

inline size_t MostMemoryUsed() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS counters{};
    K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters));
    return counters.PeakWorkingSetSize;
#else
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    return size_t(usage.ru_maxrss) * 1024;
#endif
}

inline std::string WithoutSpaces(std::string text) {
    std::erase_if(text, [](char c) { return c == ' ' || c == '\n' || c == '\t'; });
    return text;
}

inline IncidentPackage WithLog(IncidentPackage package, std::string log) {
    for (IncidentField& field : package.fields) {
        if (field.key == "log_text") {
            field.value = std::move(log);
        }
    }
    return package;
}

} // namespace edition
