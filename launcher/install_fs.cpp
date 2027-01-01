#include "install_fs.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cwctype>
#include <thread>
#include <utility>

#include "utf8.h"

namespace tsr::installfs {
namespace {

namespace fs = std::filesystem;

constexpr size_t kCopyBlock = 4u << 20;
constexpr int kMaxDepth = 64;
constexpr int kRenameAttempts = 10;

FaultHook& Hook() {
    static FaultHook hook;
    return hook;
}

std::error_code LastError() {
#ifdef _WIN32
    const DWORD error = GetLastError();
    return {static_cast<int>(error ? error : ERROR_GEN_FAILURE), std::system_category()};
#else
    return {errno ? errno : EIO, std::generic_category()};
#endif
}

fs::path Plain(const fs::path& path) {
#ifdef _WIN32
    const std::wstring& text = path.native();
    if (text.starts_with(L"\\\\?\\UNC\\")) {
        return fs::path(L"\\\\" + text.substr(8));
    }
    if (text.starts_with(L"\\\\?\\")) {
        return fs::path(text.substr(4));
    }
#endif
    return path;
}

bool Fail(FsError& error, const char* operation, const fs::path& path, std::error_code code) {
    error.operation = operation;
    error.path = Plain(path);
    error.code = code;
    return false;
}

bool Injected(FsError& error, const char* operation, const fs::path& path) {
    const std::error_code code = Hook() ? Hook()(operation, Plain(path)) : std::error_code();
    return code && !Fail(error, operation, path, code);
}

} // namespace

#ifdef _WIN32
class File {
public:
    File() = default;
    ~File() { Close(); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    bool OpenRead(const fs::path& path, bool = false) {
        handle_ = CreateFileW(Extended(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        return handle_ != INVALID_HANDLE_VALUE;
    }
    bool CreateNew(const fs::path& path) {
        handle_ = CreateFileW(Extended(path).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
        return handle_ != INVALID_HANDLE_VALUE;
    }
    bool OpenExisting(const fs::path& path) {
        handle_ = CreateFileW(Extended(path).c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        return handle_ != INVALID_HANDLE_VALUE;
    }
    // The bytes read, 0 at the end of the file, -1 on an error.
    int64_t Read(void* data, size_t size) {
        DWORD got = 0;
        return ReadFile(handle_, data, static_cast<DWORD>(size), &got, nullptr) ? static_cast<int64_t>(got) : -1;
    }
    int64_t ReadAt(uint64_t offset, void* data, size_t size) {
        OVERLAPPED at{};
        at.Offset = static_cast<DWORD>(offset);
        at.OffsetHigh = static_cast<DWORD>(offset >> 32);
        DWORD got = 0;
        if (ReadFile(handle_, data, static_cast<DWORD>(size), &got, &at)) {
            return static_cast<int64_t>(got);
        }
        return GetLastError() == ERROR_HANDLE_EOF ? 0 : -1;
    }
    bool Stamp(uint64_t& size, int64_t& modified) const {
        BY_HANDLE_FILE_INFORMATION info;
        if (!GetFileInformationByHandle(handle_, &info)) {
            return false;
        }
        size = static_cast<uint64_t>(info.nFileSizeHigh) << 32 | info.nFileSizeLow;
        modified = static_cast<int64_t>(static_cast<uint64_t>(info.ftLastWriteTime.dwHighDateTime) << 32 | info.ftLastWriteTime.dwLowDateTime);
        return true;
    }
    bool Sync() { return FlushFileBuffers(handle_); }
    bool Write(const void* data, size_t size) {
        DWORD put = 0;
        if (!WriteFile(handle_, data, static_cast<DWORD>(size), &put, nullptr)) {
            return false;
        }
        if (put != size) {
            SetLastError(ERROR_DISK_FULL);
        }
        return put == size;
    }
    bool Close() {
        const HANDLE handle = std::exchange(handle_, INVALID_HANDLE_VALUE);
        return handle == INVALID_HANDLE_VALUE || CloseHandle(handle);
    }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};
#else
class File {
public:
    File() = default;
    ~File() { Close(); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    bool OpenRead(const fs::path& path, bool follow = false) {
        fd_ = open(path.c_str(), O_RDONLY | O_CLOEXEC | (follow ? 0 : O_NOFOLLOW));
        return fd_ >= 0;
    }
    bool CreateNew(const fs::path& path) {
        fd_ = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
        return fd_ >= 0;
    }
    bool OpenExisting(const fs::path& path) {
        fd_ = open(path.c_str(), O_WRONLY | O_CLOEXEC);
        return fd_ >= 0;
    }
    // The bytes read, 0 at the end of the file, -1 on an error.
    int64_t Read(void* data, size_t size) {
        ssize_t got;
        do {
            got = read(fd_, data, size);
        } while (got < 0 && errno == EINTR);
        return got;
    }
    int64_t ReadAt(uint64_t offset, void* data, size_t size) {
        static_assert(sizeof(off_t) == 8);
        ssize_t got;
        do {
            got = pread(fd_, data, size, static_cast<off_t>(offset));
        } while (got < 0 && errno == EINTR);
        return got;
    }
    bool Stamp(uint64_t& size, int64_t& modified) const {
        struct stat info;
        if (fstat(fd_, &info) != 0) {
            return false;
        }
        size = static_cast<uint64_t>(info.st_size);
        modified = static_cast<int64_t>(info.st_mtim.tv_sec) * 1000000000 + info.st_mtim.tv_nsec;
        return true;
    }
    // A file system that cannot sync says EINVAL or ENOTSUP, which is no failure to write.
    bool Sync() {
        int result;
        do {
            result = fsync(fd_);
        } while (result != 0 && errno == EINTR);
        return result == 0 || errno == EINVAL || errno == ENOTSUP;
    }
    bool Write(const void* data, size_t size) {
        const char* bytes = static_cast<const char*>(data);
        while (size > 0) {
            const ssize_t put = write(fd_, bytes, size);
            if (put < 0 && errno == EINTR) {
                continue;
            }
            if (put <= 0) {
                errno = put == 0 ? ENOSPC : errno;
                return false;
            }
            bytes += put;
            size -= static_cast<size_t>(put);
        }
        return true;
    }
    bool Close() {
        const int fd = std::exchange(fd_, -1);
        return fd < 0 || close(fd) == 0;
    }

private:
    int fd_ = -1;
};
#endif

namespace {

struct Entry {
    EntryKind kind = EntryKind::kUnknown;
    uint64_t size = 0;
    std::error_code error; // kUnknown
};

#ifdef _WIN32
// Compressed, deduplicated and cloud-synchronized files are ordinary files behind a reparse point.
bool HoldsFileData(DWORD tag) {
    constexpr DWORD kDedup = 0x80000013, kCompressed = 0x80000017, kOneDrive = 0x80000021;
    constexpr DWORD kCloud = 0x9000001A, kCloudMask = 0xFFFF0FFF;
    return tag == kDedup || tag == kCompressed || tag == kOneDrive || (tag & kCloudMask) == kCloud;
}

DWORD ReparseTag(const fs::path& extended) {
    const HANDLE handle = CreateFileW(extended.c_str(), FILE_READ_ATTRIBUTES,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    FILE_ATTRIBUTE_TAG_INFO info{};
    if (handle != INVALID_HANDLE_VALUE) {
        GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &info, sizeof(info));
        CloseHandle(handle);
    }
    return info.ReparseTag;
}

Entry EntryOf(const fs::path& extended) {
    Entry entry;
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExW(extended.c_str(), GetFileExInfoStandard, &data)) {
        entry.error = LastError();
        const DWORD code = static_cast<DWORD>(entry.error.value());
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) {
            entry.kind = EntryKind::kMissing;
        }
        return entry;
    }
    if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        const DWORD tag = ReparseTag(extended);
        if (IsReparseTagNameSurrogate(tag)) {
            entry.kind = EntryKind::kLink;
            return entry;
        }
        if (!HoldsFileData(tag)) {
            entry.kind = EntryKind::kSpecial;
            return entry;
        }
    }
    entry.kind = data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? EntryKind::kFolder : EntryKind::kFile;
    entry.size = static_cast<uint64_t>(data.nFileSizeHigh) << 32 | data.nFileSizeLow;
    return entry;
}

// Ignoring the read-only attribute instead of clearing it leaves the other hard links of the file as they are.
bool DeleteEntry(const fs::path& extended, std::error_code& error) {
    const HANDLE handle = CreateFileW(extended.c_str(), DELETE | FILE_READ_ATTRIBUTES,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        error = LastError();
        return false;
    }
    constexpr auto kDispositionInfoEx = static_cast<FILE_INFO_BY_HANDLE_CLASS>(21);
    constexpr ULONG kDeletePosixIgnoreReadOnly = 0x1 | 0x2 | 0x10;
    ULONG flags = kDeletePosixIgnoreReadOnly;
    bool deleted = SetFileInformationByHandle(handle, kDispositionInfoEx, &flags, sizeof(flags));
    if (!deleted) {
        BY_HANDLE_FILE_INFORMATION info;
        if (GetFileInformationByHandle(handle, &info) && info.nNumberOfLinks <= 1 &&
            (info.dwFileAttributes & FILE_ATTRIBUTE_READONLY)) {
            SetFileAttributesW(extended.c_str(), info.dwFileAttributes & ~DWORD(FILE_ATTRIBUTE_READONLY));
        }
        FILE_DISPOSITION_INFO disposition{TRUE};
        deleted = SetFileInformationByHandle(handle, FileDispositionInfo, &disposition, sizeof(disposition));
        if (!deleted) {
            error = LastError();
        }
    }
    CloseHandle(handle);
    return deleted;
}
#else
Entry EntryOf(const fs::path& path) {
    Entry entry;
    struct stat info;
    if (lstat(path.c_str(), &info) != 0) {
        entry.error = LastError();
        if (errno == ENOENT || errno == ENOTDIR) {
            entry.kind = EntryKind::kMissing;
        }
        return entry;
    }
    entry.kind = S_ISREG(info.st_mode)   ? EntryKind::kFile
                 : S_ISDIR(info.st_mode) ? EntryKind::kFolder
                 : S_ISLNK(info.st_mode) ? EntryKind::kLink
                                         : EntryKind::kSpecial;
    entry.size = static_cast<uint64_t>(info.st_size);
    return entry;
}

bool DeleteEntry(const fs::path& path, std::error_code& error) {
    if (remove(path.c_str()) == 0) {
        return true;
    }
    error = LastError();
    return false;
}
#endif

bool ChildrenOf(const fs::path& extended, std::vector<fs::path>& children, std::error_code& error) {
    for (fs::directory_iterator it(extended, error), end; !error && it != end; it.increment(error)) {
        children.push_back(it->path());
    }
    return !error;
}

bool RemoveEntry(const fs::path& extended, FsError& error) {
    const Entry entry = EntryOf(extended);
    if (entry.kind == EntryKind::kMissing) {
        return true;
    }
    if (entry.kind == EntryKind::kUnknown) {
        return Fail(error, "remove", extended, entry.error);
    }
    std::error_code code;
    if (entry.kind == EntryKind::kFolder) {
        std::vector<fs::path> children;
        if (!ChildrenOf(extended, children, code)) {
            return Fail(error, "remove", extended, code);
        }
        for (const fs::path& child : children) {
            if (!RemoveEntry(child, error)) {
                return false;
            }
        }
    }
    return DeleteEntry(extended, code) || Fail(error, "remove", extended, code);
}

class TreeWalk {
public:
    TreeWalk(TreeListing& out, const std::function<bool(const fs::path&)>& skip) : out_(out), skip_(skip) {}

    bool Folder(const fs::path& extended, const fs::path& relative, int depth) {
        if (depth > kMaxDepth) {
            return Stop(TreeProblem::kTooDeep, relative);
        }
        std::vector<fs::path> children;
        std::error_code code;
        if (Injected(out_.error, "list folder", extended)) {
            return Stop(TreeProblem::kUnreadable, relative);
        }
        if (!ChildrenOf(extended, children, code)) {
            Fail(out_.error, "list folder", extended, code);
            return Stop(TreeProblem::kUnreadable, relative);
        }
        std::sort(children.begin(), children.end());
        for (const fs::path& child : children) {
            const fs::path name = child.filename();
            if (!(skip_ && skip_(name)) && !Child(child, relative / name, depth)) {
                return false;
            }
        }
        return true;
    }

private:
    bool Child(const fs::path& extended, const fs::path& relative, int depth) {
        const Entry entry = EntryOf(extended);
        switch (entry.kind) {
        case EntryKind::kFolder: return Folder(extended, relative, depth + 1);
        case EntryKind::kFile: break;
        case EntryKind::kLink: return Stop(TreeProblem::kLink, relative);
        case EntryKind::kSpecial: return Stop(TreeProblem::kSpecialFile, relative);
        case EntryKind::kMissing:
        case EntryKind::kUnknown:
            Fail(out_.error, "read file type", extended, entry.error);
            return Stop(TreeProblem::kUnreadable, relative);
        }
        File file;
        if (Injected(out_.error, "open file", extended)) {
            return Stop(TreeProblem::kUnreadable, relative);
        }
        if (!file.OpenRead(extended)) {
            Fail(out_.error, "open file", extended, LastError());
            return Stop(TreeProblem::kUnreadable, relative);
        }
        out_.files.push_back({relative, entry.size});
        out_.bytes += entry.size;
        return true;
    }

    bool Stop(TreeProblem problem, const fs::path& where) {
        out_.problem = problem;
        out_.where = where;
        return false;
    }

    TreeListing& out_;
    const std::function<bool(const fs::path&)>& skip_;
};

} // namespace

FsProblem FsError::problem() const {
    if (!failed()) {
        return FsProblem::kNone;
    }
#ifdef _WIN32
    if (code.category() == std::system_category()) {
        switch (code.value()) {
        case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: return FsProblem::kNotFound;
        case ERROR_ACCESS_DENIED: case ERROR_WRITE_PROTECT: return FsProblem::kAccessDenied;
        case ERROR_SHARING_VIOLATION: case ERROR_LOCK_VIOLATION: case ERROR_USER_MAPPED_FILE: return FsProblem::kInUse;
        case ERROR_HANDLE_DISK_FULL: case ERROR_DISK_FULL: return FsProblem::kDiskFull;
        case ERROR_FILENAME_EXCED_RANGE: return FsProblem::kPathTooLong;
        default: return FsProblem::kOther;
        }
    }
#endif
    switch (code.value()) {
    case ENOENT: return FsProblem::kNotFound;
    case EACCES: case EPERM: case EROFS: return FsProblem::kAccessDenied;
    case EBUSY: case ETXTBSY: return FsProblem::kInUse;
    case ENOSPC:
#ifdef EDQUOT
    case EDQUOT:
#endif
        return FsProblem::kDiskFull;
    case ENAMETOOLONG: return FsProblem::kPathTooLong;
    default: return FsProblem::kOther;
    }
}

std::string FsError::Describe() const {
    if (!failed()) {
        return {};
    }
    return "cannot " + operation + " " + Utf8(path) + " (" + System() + ")";
}

std::string FsError::System() const {
    std::string message = code.message();
    std::replace_if(message.begin(), message.end(), [](char c) { return c == '\r' || c == '\n'; }, ' ');
    return "error " + std::to_string(code.value()) + ": " + message;
}

fs::path Extended(const fs::path& path) {
#ifdef _WIN32
    if (path.empty()) {
        return path;
    }
    if (path.native().starts_with(L"\\\\?\\") || path.native().starts_with(L"\\\\.\\")) {
        fs::path same = path;
        return same.make_preferred();
    }
    std::error_code ec;
    const fs::path absolute = path.is_absolute() ? path : fs::absolute(path, ec);
    if (ec) {
        return path;
    }
    std::wstring full = absolute.lexically_normal().make_preferred().native();
    while (full.size() > 3 && full.back() == L'\\') {
        full.pop_back();
    }
    if (full.size() >= 3 && std::iswalpha(full[0]) && full[1] == L':' && full[2] == L'\\') {
        return fs::path(L"\\\\?\\" + full);
    }
    if (full.size() > 2 && full[0] == L'\\' && full[1] == L'\\' && full[2] != L'\\') {
        return fs::path(L"\\\\?\\UNC\\" + full.substr(2));
    }
#endif
    return path;
}

bool IsOrdinaryFile(const fs::path& path, bool& ordinary, FsError& error) {
    ordinary = false;
    if (Injected(error, "look at file", path)) {
        return false;
    }
    std::error_code ec;
    const fs::file_status status = fs::status(Extended(path), ec);
    if (status.type() == fs::file_type::not_found) {
        return Fail(error, "look at file", path, ec ? ec : std::make_error_code(std::errc::no_such_file_or_directory));
    }
    if (ec || status.type() == fs::file_type::none) {
        return Fail(error, "look at file", path, ec ? ec : std::make_error_code(std::errc::io_error));
    }
    ordinary = fs::is_regular_file(status);
    return true;
}

OpenFile::OpenFile() = default;
OpenFile::~OpenFile() = default;

bool ReadAllWith(void* data, size_t size, const std::function<int64_t(size_t, void*, size_t)>& read_some, size_t& received) {
    received = 0;
    while (received < size) {
        const size_t wanted = std::min(size - received, kCopyBlock);
        const int64_t got = read_some(received, static_cast<char*>(data) + received, wanted);
        if (got <= 0 || static_cast<uint64_t>(got) > wanted) {
            return false;
        }
        received += static_cast<size_t>(got);
    }
    return true;
}

bool OpenToRead(const fs::path& path, OpenFile& in, uint64_t& size, FsError& error) {
    if (Injected(error, "open file", path)) {
        return false;
    }
    in.file = std::make_unique<File>();
    if (!in.file->OpenRead(path, true)) {
        return Fail(error, "open file", path, LastError());
    }
    if (!in.file->Stamp(in.size, in.modified)) {
        return Fail(error, "read file size", path, LastError());
    }
    size = in.size;
    return true;
}

bool ReadAt(OpenFile& in, uint64_t offset, void* data, size_t size, size_t& received, const fs::path& path, FsError& error) {
    received = 0;
    if (Injected(error, "read file", path)) {
        return false;
    }
    std::error_code code;
    const auto read_some = [&](size_t done, void* to, size_t wanted) {
        const int64_t got = in.file->ReadAt(offset + done, to, wanted);
        if (got < 0) {
            code = LastError();
        }
        return got;
    };
    const bool whole = ReadAllWith(data, size, read_some, received);
    return code ? Fail(error, "read file", path, code) : whole;
}

bool IsUnchanged(const OpenFile& in) {
    uint64_t size = 0;
    int64_t modified = 0;
    return in.file && in.file->Stamp(size, modified) && size == in.size && modified == in.modified;
}

bool CreateToWrite(const fs::path& path, OpenFile& out, FsError& error) {
    if (Injected(error, "create file", path) || !RemoveEntry(Extended(path), error)) {
        return false;
    }
    out.file = std::make_unique<File>();
    out.size = 0;
    return out.file->CreateNew(path) || Fail(error, "create file", path, LastError());
}

bool WriteTo(OpenFile& out, const void* data, size_t size, const fs::path& path, FsError& error) {
    if (Injected(error, "write", path)) {
        return false;
    }
    for (size_t done = 0; done < size;) {
        const size_t part = std::min(size - done, kCopyBlock);
        if (!out.file->Write(static_cast<const char*>(data) + done, part)) {
            return Fail(error, "write", path, LastError());
        }
        done += part;
    }
    out.size += size;
    return true;
}

bool FinishWriting(OpenFile& out, const fs::path& path, FsError& error) {
    if (Injected(error, "flush", path)) {
        return false;
    }
    if (out.size >= kSyncBytes && !out.file->Sync()) {
        return Fail(error, "flush", path, LastError());
    }
    return out.file->Close() || Fail(error, "flush", path, LastError());
}

fs::path FullName(const fs::path& path) {
#ifdef _WIN32
    const fs::path extended = Extended(path);
    std::wstring full(GetLongPathNameW(extended.c_str(), nullptr, 0), L'\0');
    const DWORD length = GetLongPathNameW(extended.c_str(), full.data(), static_cast<DWORD>(full.size()));
    if (length > 0 && length < full.size()) {
        full.resize(length);
        return Plain(full);
    }
#endif
    return path;
}

bool OpensWithoutPrefix(const fs::path& path) {
#ifdef _WIN32
    using Query = BOOLEAN(NTAPI*)();
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto long_paths = ntdll ? reinterpret_cast<Query>(reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlAreLongPathsEnabled")))
                                  : nullptr;
    return path.native().size() < MAX_PATH || (long_paths && long_paths());
#else
    static_cast<void>(path);
    return true;
#endif
}

void SetFaultHookForTesting(FaultHook hook) {
    Hook() = std::move(hook);
}

bool FailsInTest(const char* operation, const fs::path& path, FsError& error) {
    return Injected(error, operation, path);
}

bool CreateDirectories(const fs::path& dir, FsError& error) {
    if (Injected(error, "create folder", dir)) {
        return false;
    }
    std::error_code ec;
    fs::create_directories(Extended(dir), ec);
    return !ec || Fail(error, "create folder", dir, ec);
}

bool Rename(const fs::path& from, const fs::path& to, FsError& error) {
    if (Injected(error, "rename", from)) {
        return false;
    }
    std::error_code ec;
    fs::rename(Extended(from), Extended(to), ec);
    return !ec || Fail(error, "rename", from, ec);
}

bool RenameWithRetry(const fs::path& from, const fs::path& to, FsError& error) {
    for (int attempt = 0; attempt < kRenameAttempts; ++attempt) {
        error = {};
        if (Rename(from, to, error)) {
            return true;
        }
        if (error.problem() == FsProblem::kNotFound || error.problem() == FsProblem::kDiskFull) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
    return false;
}

bool HardLink(const fs::path& existing, const fs::path& link, FsError& error) {
    if (Injected(error, "link", existing)) {
        return false;
    }
#ifdef _WIN32
    return CreateHardLinkW(Extended(link).c_str(), Extended(existing).c_str(), nullptr) ||
           Fail(error, "link", existing, LastError());
#else
    std::error_code ec;
    fs::create_hard_link(existing, link, ec);
    return !ec || Fail(error, "link", existing, ec);
#endif
}

bool SpaceAvailable(const fs::path& dir, uint64_t& available, FsError& error) {
    if (Injected(error, "read the free space of", dir)) {
        return false;
    }
    fs::path existing = dir;
    std::error_code ec;
    while (existing.has_relative_path() && !fs::is_directory(Extended(existing), ec)) {
        existing = existing.parent_path();
    }
    const fs::space_info space = fs::space(Extended(existing), ec);
    available = ec ? 0 : space.available;
    return !ec || Fail(error, "read the free space of", existing, ec);
}

bool RemoveTree(const fs::path& path, FsError& error) {
    return !Injected(error, "remove", path) && RemoveEntry(Extended(path), error);
}

bool RemoveEmptyFolder(const fs::path& path, FsError& error) {
    std::error_code code;
    return DeleteEntry(Extended(path), code) || Fail(error, "remove", path, code);
}

bool IsLink(const fs::path& path) {
    return KindOf(path) == EntryKind::kLink;
}

fs::path Normal(const fs::path& path) {
    std::error_code ec;
    const fs::path absolute = fs::weakly_canonical(fs::absolute(path, ec), ec);
    return (ec ? path : absolute).lexically_normal();
}

EntryKind KindOf(const fs::path& path) {
    return EntryOf(Extended(path)).kind;
}

bool ListNames(const fs::path& dir, std::vector<fs::path>& names, FsError& error) {
    if (Injected(error, "list folder", dir)) {
        return false;
    }
    std::error_code code;
    if (!ChildrenOf(Extended(dir), names, code)) {
        return Fail(error, "list folder", dir, code);
    }
    for (fs::path& name : names) {
        name = name.filename();
    }
    return true;
}

CopyOutcome CopyFileTo(const fs::path& from, const fs::path& to, uint64_t size,
                       const std::function<bool(uint64_t)>& progress, FsError& error) {
    const auto read_failed = [&](std::error_code code) {
        Fail(error, "read", from, code);
        return CopyOutcome::kReadFailed;
    };
    const auto write_failed = [&](std::error_code code) {
        Fail(error, "write", to, code);
        return CopyOutcome::kWriteFailed;
    };
    File in, out;
    if (!in.OpenRead(from)) {
        return read_failed(LastError());
    }
    if (!out.CreateNew(to)) {
        return write_failed(LastError());
    }
    // One byte more than a small file needs, so that a file that grew is noticed.
    std::vector<char> block(static_cast<size_t>(std::min<uint64_t>(size, kCopyBlock - 1)) + 1);
    uint64_t copied = 0;
    for (;;) {
        if (Injected(error, "read", from)) {
            return CopyOutcome::kReadFailed;
        }
        const int64_t got = in.Read(block.data(), block.size());
        if (got < 0) {
            return read_failed(LastError());
        }
        if (got == 0) {
            break;
        }
        if (Injected(error, "write", to)) {
            return CopyOutcome::kWriteFailed;
        }
        if (!out.Write(block.data(), static_cast<size_t>(got))) {
            return write_failed(LastError());
        }
        copied += static_cast<uint64_t>(got);
        if (progress && !progress(copied)) {
            return CopyOutcome::kCancelled;
        }
    }
    if (copied != size) {
        return read_failed(std::make_error_code(std::errc::io_error));
    }
    if (copied >= kSyncBytes) {
        if (Injected(error, "sync", to)) {
            return CopyOutcome::kWriteFailed;
        }
        if (!out.Sync()) {
            return write_failed(LastError());
        }
    }
    return out.Close() ? CopyOutcome::kCopied : write_failed(LastError());
}

bool ReadWholeFile(const fs::path& from, uint64_t most, std::vector<uint8_t>& out, FsError& error) {
    if (Injected(error, "read", from)) {
        return false;
    }
    std::error_code ec;
    const uint64_t size = fs::file_size(Extended(from), ec);
    if (ec || size > most) {
        return Fail(error, "read", from, ec ? ec : std::make_error_code(std::errc::file_too_large));
    }
    File in;
    if (!in.OpenRead(from)) {
        return Fail(error, "read", from, LastError());
    }
    out.resize(static_cast<size_t>(size));
    for (size_t done = 0; done < out.size();) {
        const int64_t got = in.Read(out.data() + done, std::min(out.size() - done, kCopyBlock));
        if (got <= 0) {
            return Fail(error, "read", from, got < 0 ? LastError() : std::make_error_code(std::errc::io_error));
        }
        done += static_cast<size_t>(got);
    }
    return true;
}

bool WriteNewFile(const fs::path& to, const void* data, size_t size, FsError& error) {
    if (Injected(error, "write", to)) {
        return false;
    }
    File out;
    if (!out.CreateNew(to)) {
        return Fail(error, "write", to, LastError());
    }
    const char* bytes = static_cast<const char*>(data);
    while (size > 0) {
        const size_t part = std::min(size, kCopyBlock);
        if (!out.Write(bytes, part)) {
            return Fail(error, "write", to, LastError());
        }
        bytes += part;
        size -= part;
    }
    return out.Close() || Fail(error, "write", to, LastError());
}

bool WriteOver(const fs::path& path, const void* data, size_t size, FsError& error) {
    fs::path temp = path;
    temp += kReplacementSuffix;
    FsError ignored;
    if (!RemoveTree(temp, error)) {
        return false;
    }
    if (!WriteNewFile(temp, data, size, error) || !SyncFile(temp, error) || !RenameWithRetry(temp, path, error)) {
        RemoveTree(temp, ignored);
        return false;
    }
    return true;
}

bool SyncFile(const fs::path& path, FsError& error) {
    if (Injected(error, "sync", path)) {
        return false;
    }
    File file;
    return (file.OpenExisting(path) && file.Sync() && file.Close()) || Fail(error, "sync", path, LastError());
}

TreeListing ListTree(const fs::path& root, const std::function<bool(const fs::path&)>& skip) {
    TreeListing listing;
    TreeWalk(listing, skip).Folder(Extended(root), {}, 0);
    return listing;
}

} // namespace tsr::installfs
