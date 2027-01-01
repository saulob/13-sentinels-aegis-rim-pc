// What the translation's tests may write: small files in their own folder, each checked before it is opened. The game's archives
// and packages are read in place, so a whole one is refused under any name.
#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "install_fs.h"
#include "utf8.h"

namespace storage {

namespace fs = std::filesystem;

struct Limits {
    uint64_t file = 64ull << 20;
    uint64_t run = 300ull << 20; // everything one run writes
};

class Refused : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

inline bool IsGameArchive(std::span<const uint8_t> start) {
    const std::string_view head(reinterpret_cast<const char*>(start.data()), std::min<size_t>(start.size(), 4));
    return head == "CPK " || head == std::string_view("\x7F" "CNT", 4);
}

class Guard {
public:
    explicit Guard(fs::path root, Limits limits = {}) : root_(std::move(root)), limits_(limits) {}

    // Throws before anything of the file exists.
    void Allow(const fs::path& file, uint64_t size, std::string_view stage, std::string_view component) {
        const auto refuse = [&](const std::string& why) {
            ++refused;
            throw Refused("storage: " + why + ": file " + tsr::Utf8(file.lexically_relative(root_).empty() ? file.filename() : file.lexically_relative(root_)) +
                          ", " + std::to_string(size) + " bytes, stage " + std::string(stage) + ", component " + std::string(component));
        };
        const fs::path relative = file.lexically_normal().lexically_relative(root_.lexically_normal());
        if (relative.empty() || relative == "." || *relative.begin() == "..") refuse("outside of the work folder");
        if (*relative.begin() == "games") refuse("the cache keeps no copies of games");
        if (size > limits_.file) refuse("larger than the " + std::to_string(limits_.file) + " bytes a file may have");
        if (size > limits_.run - std::min(written, limits_.run)) refuse("more than the " + std::to_string(limits_.run) + " bytes a run may write");
        fs::path at = root_;
        if (tsr::installfs::IsLink(at)) refuse("the work folder is a link");
        for (const fs::path& part : relative) {
            at /= part;
            if (tsr::installfs::IsLink(at)) refuse("a link leads out of the work folder");
        }
        std::error_code ec;
        const tsr::installfs::EntryKind kind = tsr::installfs::KindOf(file);
        if (kind != tsr::installfs::EntryKind::kMissing && kind != tsr::installfs::EntryKind::kFile) refuse("it is no ordinary file");
        if (kind == tsr::installfs::EntryKind::kFile && fs::hard_link_count(tsr::installfs::Extended(file), ec) > 1) refuse("another name shares its contents");
    }

    // The whole file or, when this is cut short, the one that was there.
    void Write(const fs::path& file, std::span<const uint8_t> bytes, std::string_view stage, std::string_view component) {
        fs::path part = file;
#ifdef _WIN32
        part += ".windows-" + std::to_string(::GetCurrentProcessId()) + ".part";
#else
        part += ".linux-" + std::to_string(::getpid()) + ".part";
#endif
        Allow(file, bytes.size(), stage, component);
        Allow(part, bytes.size(), stage, component);
        if (IsGameArchive(bytes)) {
            ++refused;
            throw Refused("storage: a whole archive of the game: file " + tsr::Utf8(file.filename()) + ", " + std::to_string(bytes.size()) + " bytes, stage " +
                          std::string(stage) + ", component " + std::string(component));
        }
        tsr::installfs::FsError error;
        const auto write = [&] {
            tsr::installfs::OpenFile out;
            return tsr::installfs::CreateDirectories(file.parent_path(), error) && tsr::installfs::CreateToWrite(part, out, error) &&
                   tsr::installfs::WriteTo(out, bytes.data(), bytes.size(), part, error) && tsr::installfs::FinishWriting(out, part, error);
        };
        const bool whole = write(); // closes the file before it is renamed or removed
        if (!whole || !tsr::installfs::RenameWithRetry(part, file, error)) {
            const std::string why = error.Describe();
            tsr::installfs::RemoveTree(part, error);
            throw std::runtime_error("cannot write " + tsr::Utf8(file.filename()) + ": " + why);
        }
        written += bytes.size();
        largest = std::max<uint64_t>(largest, bytes.size());
        ++files;
    }
    void Write(const fs::path& file, std::string_view text, std::string_view stage, std::string_view component) {
        Write(file, std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()), stage, component);
    }

    uint64_t written = 0, largest = 0, files = 0, refused = 0;

private:
    fs::path root_;
    Limits limits_;
};

// What a folder holds, without following a link.
struct Usage {
    uint64_t files = 0, logical = 0, allocated = 0, largest = 0, links = 0, shared = 0, sparse = 0;
    std::vector<std::string> problems; // what the guard would have refused
};

inline uint64_t AllocatedBytes(const fs::path& file) {
#ifdef _WIN32
    DWORD high = 0;
    const DWORD low = GetCompressedFileSizeW(tsr::installfs::Extended(file).c_str(), &high);
    return low == INVALID_FILE_SIZE && GetLastError() != NO_ERROR ? 0 : uint64_t(high) << 32 | low;
#else
    struct stat s {};
    return lstat(file.c_str(), &s) == 0 ? uint64_t(s.st_blocks) * 512 : 0;
#endif
}

// More bytes than the drive holds for it, by a hole in the file and not by the drive's compression.
inline bool IsSparse(const fs::path& file, [[maybe_unused]] uint64_t size, [[maybe_unused]] uint64_t allocated) {
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(tsr::installfs::Extended(file).c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_SPARSE_FILE) != 0;
#else
    return !file.empty() && allocated + (1u << 16) < size;
#endif
}

inline void Measure(const fs::path& folder, const fs::path& root, const Limits& limits, std::string_view left_out, Usage& usage) {
    using tsr::installfs::EntryKind;
    std::vector<fs::path> names;
    tsr::installfs::FsError error;
    if (!tsr::installfs::ListNames(folder, names, error)) return;
    for (const fs::path& name : names) {
        const fs::path path = folder / name;
        const std::string shown = tsr::Utf8(path.lexically_relative(root));
        if (shown == left_out) continue;
        const EntryKind kind = tsr::installfs::KindOf(path);
        if (kind == EntryKind::kFolder) {
            if (folder == root && name == "games") usage.problems.push_back(shown + ": copies of games");
            Measure(path, root, limits, left_out, usage);
            continue;
        }
        if (kind != EntryKind::kFile) {
            ++usage.links;
            usage.problems.push_back(shown + ": a link");
            continue;
        }
        std::error_code ec;
        const uint64_t size = fs::file_size(tsr::installfs::Extended(path), ec), allocated = AllocatedBytes(path);
        uint8_t start[4] = {};
        std::ifstream(tsr::installfs::Extended(path), std::ios::binary).read(reinterpret_cast<char*>(start), sizeof(start));
        ++usage.files;
        usage.logical += size;
        usage.allocated += allocated;
        usage.largest = std::max(usage.largest, size);
        const bool shared = fs::hard_link_count(tsr::installfs::Extended(path), ec) > 1, sparse = IsSparse(path, size, allocated);
        usage.shared += shared;
        usage.sparse += sparse;
        if (size > limits.file) usage.problems.push_back(shown + ": " + std::to_string(size) + " bytes");
        if (IsGameArchive(start)) usage.problems.push_back(shown + ": an archive of the game");
        if (shared) usage.problems.push_back(shown + ": another name shares its contents");
        if (sparse) usage.problems.push_back(shown + ": a sparse file");
    }
}
// `left_out` is one entry of the folder that is not looked into.
inline Usage UsageOf(const fs::path& root, const Limits& limits = {}, std::string_view left_out = {}) {
    Usage usage;
    Measure(root, root, limits, left_out, usage);
    if (usage.logical > limits.run) usage.problems.push_back("all together: " + std::to_string(usage.logical) + " bytes");
    return usage;
}

} // namespace storage
