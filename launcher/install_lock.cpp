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

FileLock::FileLock(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::create_directories(installfs::Extended(path.parent_path()), ec);
    // The file goes with its last handle; while that is pending, opening it is denied for a moment.
    for (int attempt = 0; attempt < 50; ++attempt) {
        const HANDLE handle = CreateFileW(installfs::Extended(path).c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr,
                                          OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (handle != INVALID_HANDLE_VALUE) {
            handle_ = handle;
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
    }
}

#else

// A holder removes the file before it releases the lock, and a lock only counts while the path still names the locked
// file: a process that locked a removed file tries again on the new one, so two holders never share a path.
FileLock::FileLock(const std::filesystem::path& path) : path_(path) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    for (int attempt = 0; attempt < 5; ++attempt) {
        const int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        if (fd < 0) {
            return;
        }
        if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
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
        unlink(path_.c_str());
        close(fd_);
    }
}

#endif

} // namespace tsr
