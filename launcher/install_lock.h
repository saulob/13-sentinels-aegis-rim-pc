#pragma once

#include <filesystem>
#include <memory>
#include <string>

#include "game_files.h"

namespace tsr {

// Next to prepared/ and image/: held while an installation or its recovery changes them.
inline constexpr char kInstallLockFile[] = "install.lock";

// Shared holders exclude an exclusive one, not each other.
enum class LockKind { kExclusive, kShared };

// A lock on a file that is removed when its last holder releases it, held across processes and threads. held() is false
// only while a holder it cannot be with has it; a folder that cannot be written does not count as one.
class FileLock {
public:
    explicit FileLock(const std::filesystem::path& path, LockKind kind = LockKind::kExclusive);
    ~FileLock();
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;
    bool held() const { return held_; }

private:
    bool held_ = true;
#ifdef _WIN32
    void* handle_ = nullptr;
    std::filesystem::path shared_path_;
#else
    std::filesystem::path path_;
    int fd_ = -1;
#endif
};

// Waits up to two seconds for what is only ever held for an instant, such as a settings file; nullptr when it stays held.
std::unique_ptr<FileLock> WaitForLock(const std::filesystem::path& path, LockKind kind = LockKind::kExclusive, int tries = 100);

std::filesystem::path InstallLockPath(const GameRoots& roots);

// Beside the install lock: a running game holds it shared, and what changes the files of its folder holds it alone.
std::filesystem::path GameUsePath(const std::filesystem::path& app0);

// False while a game runs from that folder, or while another launcher changes it.
bool GameFolderFree(const std::filesystem::path& app0);
// The same as seen by a game about to start: only a change is in its way.
bool GameFolderPlayable(const std::filesystem::path& app0);

// What a running game keeps for as long as it runs; nullptr while its folder is being changed.
std::unique_ptr<FileLock> HoldGameFolder(const std::filesystem::path& app0);
// Kept while the folder is changed; nullptr while a game runs from it.
std::unique_ptr<FileLock> ChangeGameFolder(const std::filesystem::path& app0);

} // namespace tsr
