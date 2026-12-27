// SPDX-License-Identifier: GPL-2.0-or-later
// tsr: how the persistent pipeline cache puts files on disk: written beside the target and moved
// into place, so a reader sees the previous complete file or the new one. Every function returns
// the operating system's own error, empty on success.

#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <span>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "video_core/pipeline_cache_policy.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace PipelineCacheFiles {

namespace fs = std::filesystem;

#ifdef _WIN32

inline std::error_code LastError() {
    return {int(GetLastError()), std::system_category()};
}
inline bool IsMissing(const std::error_code& error) {
    return error.value() == ERROR_FILE_NOT_FOUND || error.value() == ERROR_PATH_NOT_FOUND;
}
inline bool IsHeldByAnother(const std::error_code& error) {
    return error.value() == ERROR_SHARING_VIOLATION;
}
/// Windows may refuse for seconds to replace a file it still works on, though not to rename it.
inline bool IsReplacementRefused(const std::error_code& error, const fs::path& file) {
    const DWORD attributes = GetFileAttributesW(file.c_str());
    constexpr DWORD NotReplaceable = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY;
    return error.value() == ERROR_ACCESS_DENIED &&
           (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & NotReplaceable));
}
/// Held for one file while it is replaced, when it may have no name. Other files never wait for it.
class NameLock {
public:
    explicit NameLock(const fs::path& file) : name{file.native()} {
        std::unique_lock lock{mutex};
        released.wait(lock, [this] { return std::ranges::find(held, name) == held.end(); });
        held.push_back(name);
    }
    ~NameLock() {
        {
            const std::scoped_lock lock{mutex};
            std::erase(held, name);
        }
        released.notify_all();
    }
    NameLock(const NameLock&) = delete;
    NameLock& operator=(const NameLock&) = delete;

private:
    static inline std::mutex mutex;
    static inline std::condition_variable released;
    static inline std::vector<std::wstring> held;
    const std::wstring name;
};

class Handle {
public:
    /// Shares everything, deletion too, so an open file can still be replaced or removed.
    Handle(const fs::path& file, DWORD access, DWORD creation)
        : handle{CreateFileW(file.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, creation, FILE_ATTRIBUTE_NORMAL, nullptr)} {}
    ~Handle() {
        Close();
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    explicit operator bool() const {
        return handle != INVALID_HANDLE_VALUE;
    }
    HANDLE Get() const {
        return handle;
    }
    void Close() {
        if (handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
            handle = INVALID_HANDLE_VALUE;
        }
    }

private:
    HANDLE handle;
};

/// `path` in the form that has no length limit.
inline fs::path LongPath(const fs::path& path) {
    // libc++ normalises \\?\C:\x into \\?\C:x, so an extended path is never normalised.
    if (path.native().starts_with(LR"(\\?\)") || path.native().starts_with(LR"(\\.\)")) {
        return fs::path{path}.make_preferred();
    }
    std::error_code error;
    const auto absolute = fs::absolute(path, error).lexically_normal().make_preferred();
    const auto& text = absolute.native();
    if (error || text.starts_with(LR"(\\?\)") || text.starts_with(LR"(\\.\)")) {
        return error ? path : absolute;
    }
    return text.starts_with(LR"(\\)") ? fs::path{LR"(\\?\UNC\)" + text.substr(2)}
                                      : fs::path{LR"(\\?\)" + text};
}

/// Both paths absolute.
inline std::error_code MoveIntoPlace(const fs::path& from, const fs::path& to) {
    // MoveFileExW refuses a target that a reader has open; only the POSIX rename replaces it.
    Handle file{from, DELETE | SYNCHRONIZE, OPEN_EXISTING};
    if (!file) {
        return LastError();
    }
    constexpr DWORD ReplaceIfExists = 1, PosixSemantics = 2;
    const auto& name = to.native();
    const auto name_bytes = DWORD(name.size() * sizeof(wchar_t));
    std::vector<std::byte> request(sizeof(FILE_RENAME_INFO) + name_bytes);
    const DWORD flags = ReplaceIfExists | PosixSemantics;
    std::memcpy(request.data(), &flags, sizeof(flags));
    std::memcpy(request.data() + offsetof(FILE_RENAME_INFO, FileNameLength), &name_bytes, sizeof(name_bytes));
    std::memcpy(request.data() + offsetof(FILE_RENAME_INFO, FileName), name.data(), name_bytes);
    if (SetFileInformationByHandle(file.Get(), FileRenameInfoEx, request.data(), DWORD(request.size()))) {
        return {};
    }
    const auto error = LastError();
    if (error.value() != ERROR_INVALID_PARAMETER && error.value() != ERROR_INVALID_FUNCTION &&
        error.value() != ERROR_NOT_SUPPORTED) {
        return error;
    }
    file.Close(); // a file system without POSIX renames, such as FAT
    return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING) ? std::error_code{} : LastError();
}

/// A file that is not there counts as removed.
inline std::error_code RemoveFile(const fs::path& file) {
    if (DeleteFileW(file.c_str())) {
        return {};
    }
    const auto error = LastError();
    return IsMissing(error) ? std::error_code{} : error;
}

inline std::error_code ReadNow(const fs::path& file, std::vector<std::uint8_t>& bytes) {
    bytes.clear();
    const Handle handle{file, GENERIC_READ, OPEN_EXISTING};
    LARGE_INTEGER size{};
    if (!handle || !GetFileSizeEx(handle.Get(), &size)) {
        return LastError();
    }
    if (std::uint64_t(size.QuadPart) > PipelineCachePolicy::MaxBlobBytes + PipelineCachePolicy::SealSize) {
        return {ERROR_FILE_TOO_LARGE, std::system_category()};
    }
    bytes.resize(std::size_t(size.QuadPart));
    DWORD read = 0;
    if (!bytes.empty() && !ReadFile(handle.Get(), bytes.data(), DWORD(bytes.size()), &read, nullptr)) {
        const auto error = LastError();
        bytes.clear();
        return error;
    }
    if (read != bytes.size()) {
        bytes.clear();
        return {ERROR_HANDLE_EOF, std::system_category()};
    }
    return {};
}

inline std::error_code ReadWholeFile(const fs::path& file, std::vector<std::uint8_t>& bytes) {
    const auto error = ReadNow(file, bytes);
    if (!IsMissing(error)) {
        return error;
    }
    const NameLock lock{file};
    return ReadNow(file, bytes);
}

inline std::error_code WriteNewFile(const fs::path& file, std::span<const std::uint8_t> bytes) {
    const Handle handle{file, GENERIC_WRITE, CREATE_ALWAYS};
    DWORD written = 0;
    if (!handle || (!bytes.empty() &&
                    !WriteFile(handle.Get(), bytes.data(), DWORD(bytes.size()), &written, nullptr))) {
        return LastError();
    }
    return written == bytes.size() ? std::error_code{} : std::error_code{ERROR_DISK_FULL, std::system_category()};
}

#else

inline std::error_code LastError() {
    return {errno ? errno : EIO, std::system_category()};
}
inline bool IsMissing(const std::error_code& error) {
    return error.value() == ENOENT || error.value() == ENOTDIR;
}
inline bool IsHeldByAnother(const std::error_code&) {
    return false;
}
inline fs::path LongPath(const fs::path& path) {
    return path;
}

inline std::error_code MoveIntoPlace(const fs::path& from, const fs::path& to) {
    return ::rename(from.c_str(), to.c_str()) == 0 ? std::error_code{} : LastError();
}

/// A file that is not there counts as removed.
inline std::error_code RemoveFile(const fs::path& file) {
    if (::unlink(file.c_str()) == 0) {
        return {};
    }
    const auto error = LastError();
    return IsMissing(error) ? std::error_code{} : error;
}

inline std::error_code ReadWholeFile(const fs::path& file, std::vector<std::uint8_t>& bytes) {
    bytes.clear();
    errno = 0;
    std::FILE* stream = std::fopen(file.c_str(), "rb");
    if (!stream) {
        return LastError();
    }
    std::error_code error;
    struct stat status {}; // of the open file: another one may have taken its name
    if (::fstat(::fileno(stream), &status) != 0) {
        error = LastError();
    } else if (!S_ISREG(status.st_mode)) {
        error = {EISDIR, std::system_category()}; // a directory opens too
    } else if (std::uint64_t(status.st_size) > PipelineCachePolicy::MaxBlobBytes + PipelineCachePolicy::SealSize) {
        error = {EFBIG, std::system_category()};
    }
    if (!error) {
        bytes.resize(std::size_t(status.st_size));
        if (std::fread(bytes.data(), 1, bytes.size(), stream) != bytes.size()) {
            error = LastError();
        }
    }
    std::fclose(stream);
    if (error) {
        bytes.clear();
    }
    return error;
}

inline std::error_code WriteNewFile(const fs::path& file, std::span<const std::uint8_t> bytes) {
    errno = 0;
    std::FILE* stream = std::fopen(file.c_str(), "wb");
    if (!stream) {
        return LastError();
    }
    std::error_code error;
    if (std::fwrite(bytes.data(), 1, bytes.size(), stream) != bytes.size()) {
        error = LastError();
    }
    if (std::fclose(stream) != 0 && !error) {
        error = LastError();
    }
    return error;
}

#endif

/// Unique per process and per call, so writers of one target never share a temporary file.
inline fs::path TempPathFor(const fs::path& file) {
    static std::atomic<std::uint64_t> sequence{0};
#ifdef _WIN32
    const auto process = std::uint64_t(GetCurrentProcessId());
#else
    const auto process = std::uint64_t(getpid());
#endif
    auto temp = file;
    temp += "." + std::to_string(process) + "." + std::to_string(sequence++) + ".tmp";
    return temp;
}

/// `file` becomes `temp`, or is as it was.
inline std::error_code Replace(const fs::path& temp, const fs::path& file) {
#ifdef _WIN32
    const NameLock lock{file};
    auto error = MoveIntoPlace(temp, file);
    for (int turn = 0; turn < 3 && IsReplacementRefused(error, file); ++turn) {
        const auto old = TempPathFor(file);
        const bool set_aside = !MoveIntoPlace(file, old);
        error = MoveIntoPlace(temp, file);
        if (set_aside && (!error || MoveIntoPlace(old, file))) {
            RemoveFile(old);
        }
    }
    return error;
#else
    return MoveIntoPlace(temp, file);
#endif
}

/// The waits for a file that a virus scanner holds add up to a quarter of a second.
inline constexpr std::chrono::milliseconds LongestWait{128};

/// On success `file` holds exactly `bytes`; otherwise it is as it was, with nothing left beside it.
inline std::error_code WriteFileAtomically(const fs::path& file, std::span<const std::uint8_t> bytes,
                                           std::chrono::milliseconds longest_wait = LongestWait) {
    const auto temp = TempPathFor(file);
    auto error = WriteNewFile(temp, bytes);
    if (!error) {
        error = Replace(temp, file);
        for (std::chrono::milliseconds wait{1}; IsHeldByAnother(error) && wait <= longest_wait; wait *= 2) {
            std::this_thread::sleep_for(wait);
            error = Replace(temp, file);
        }
    }
    if (error) {
        RemoveFile(temp);
    }
    return error;
}

/// Removes the unfinished writes of earlier sessions; returns how many.
inline unsigned RemoveLeftoverTemps(const fs::path& directory) {
    unsigned removed = 0;
    std::error_code error;
    for (fs::directory_iterator it{directory, error}, end; !error && it != end; it.increment(error)) {
        std::error_code entry_error;
        if (it->path().extension() == ".tmp" && it->is_regular_file(entry_error) &&
            !RemoveFile(it->path())) {
            ++removed;
        }
    }
    return removed;
}

} // namespace PipelineCacheFiles
