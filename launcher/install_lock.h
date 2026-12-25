#pragma once

#include <filesystem>

namespace tsr {

// Next to prepared/ and image/: held while an installation or its recovery changes them.
inline constexpr char kInstallLockFile[] = "install.lock";

// An exclusive lock on a file that is removed when the lock is released, held across processes and threads. held() is
// false only while another holder has it; a folder that cannot be written does not count as one.
class FileLock {
public:
    explicit FileLock(const std::filesystem::path& path);
    ~FileLock();
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;
    bool held() const { return held_; }

private:
    bool held_ = true;
#ifdef _WIN32
    void* handle_ = nullptr;
#else
    std::filesystem::path path_;
    int fd_ = -1;
#endif
};

} // namespace tsr
