#include "install_lock.h"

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
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <cerrno>
#include <chrono>
#include <system_error>
#include <thread>

#include "install_fs.h"

namespace tsr {

#ifdef _WIN32

FileLock::FileLock(const std::filesystem::path& path, LockKind kind) {
    const bool shared = kind == LockKind::kShared;
    std::error_code ec;
    std::filesystem::create_directories(installfs::Extended(path.parent_path()), ec);
    // An exclusive holder's file goes with its handle; while that is pending, opening it is denied for a moment.
    for (int attempt = 0; attempt < 50; ++attempt) {
        const HANDLE handle = CreateFileW(installfs::Extended(path).c_str(), shared ? GENERIC_READ : GENERIC_READ | GENERIC_WRITE | DELETE,
                                          shared ? FILE_SHARE_READ : 0, nullptr, OPEN_ALWAYS,
                                          shared ? FILE_ATTRIBUTE_NORMAL : FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (handle != INVALID_HANDLE_VALUE) {
            handle_ = handle;
            shared_path_ = shared ? path : std::filesystem::path();
            return;
        }
        const DWORD error = GetLastError();
        if (error == ERROR_SHARING_VIOLATION) {
            held_ = false;
            return;
        }
        if (error != ERROR_ACCESS_DENIED && error != ERROR_DELETE_PENDING) {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

FileLock::~FileLock() {
    if (handle_) {
        CloseHandle(static_cast<HANDLE>(handle_));
        if (!shared_path_.empty()) {
            DeleteFileW(installfs::Extended(shared_path_).c_str()); // refused while another holder has it open
        }
    }
}

#else

// A holder removes the file before it releases the lock, and a lock only counts while the path still names the locked
// file: a process that locked a removed file tries again on the new one, so two holders never share a path.
FileLock::FileLock(const std::filesystem::path& path, LockKind kind) : path_(path) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    for (int attempt = 0; attempt < 5; ++attempt) {
        const int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        if (fd < 0) {
            return;
        }
        if (flock(fd, (kind == LockKind::kShared ? LOCK_SH : LOCK_EX) | LOCK_NB) != 0) {
            held_ = errno != EWOULDBLOCK;
            close(fd);
            return;
        }
        struct stat on_disk {}, opened {};
        if (stat(path.c_str(), &on_disk) == 0 && fstat(fd, &opened) == 0 && on_disk.st_ino == opened.st_ino &&
            on_disk.st_dev == opened.st_dev) {
            fd_ = fd;
            return;
        }
        close(fd);
    }
    held_ = false;
}

FileLock::~FileLock() {
    if (fd_ >= 0) {
        if (flock(fd_, LOCK_EX | LOCK_NB) == 0) { // the last holder
            unlink(path_.c_str());
        }
        close(fd_);
    }
}

#endif

// Another launcher that only asks holds a game folder for an instant.
static constexpr int kAskingTries = 10;

std::filesystem::path InstallLockPath(const GameRoots& roots) {
    return installfs::Normal(roots.prepared).parent_path() / kInstallLockFile;
}

std::filesystem::path GameUsePath(const std::filesystem::path& app0) {
    const std::filesystem::path folder = installfs::Normal(app0);
    std::filesystem::path name = folder.filename();
    name += ".in-use";
    return folder.parent_path().parent_path() / name;
}

std::unique_ptr<FileLock> WaitForLock(const std::filesystem::path& path, LockKind kind, int tries) {
    for (int attempt = 0; attempt < tries; ++attempt) {
        if (auto lock = std::make_unique<FileLock>(path, kind); lock->held()) {
            return lock;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return nullptr;
}

bool GameFolderFree(const std::filesystem::path& app0) {
    return FileLock(GameUsePath(app0)).held();
}

bool GameFolderPlayable(const std::filesystem::path& app0) {
    return FileLock(GameUsePath(app0), LockKind::kShared).held();
}

std::unique_ptr<FileLock> HoldGameFolder(const std::filesystem::path& app0) {
    return WaitForLock(GameUsePath(app0), LockKind::kShared, kAskingTries);
}

std::unique_ptr<FileLock> ChangeGameFolder(const std::filesystem::path& app0) {
    return WaitForLock(GameUsePath(app0), LockKind::kExclusive, kAskingTries);
}

} // namespace tsr
