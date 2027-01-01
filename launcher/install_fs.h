// File operations of the game installer. On Windows paths reach Win32 in extended-length form, so files past MAX_PATH
// work. Links and junctions are reported, never followed.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace tsr::installfs {

enum class FsProblem { kNone, kOther, kPathTooLong, kAccessDenied, kInUse, kDiskFull, kNotFound };

struct FsError {
    std::string operation; // empty: no error
    std::filesystem::path path;
    std::error_code code;

    bool failed() const { return !operation.empty(); }
    FsProblem problem() const;
    std::string Describe() const; // for the log, not the UI
    std::string System() const;   // the system's code and text, without the path
};

std::filesystem::path Extended(const std::filesystem::path& path);
// The path with its 8.3 names written out: the shell returns those for a path past MAX_PATH in a process without long paths.
std::filesystem::path FullName(const std::filesystem::path& path);
// Whether code that does not use Extended, such as the game's own file layer, can open the path. Past MAX_PATH that takes
// Windows' LongPathsEnabled besides the program's manifest.
bool OpensWithoutPrefix(const std::filesystem::path& path);

// Tests only: an error the hook returns fails that operation.
using FaultHook = std::function<std::error_code(std::string_view operation, const std::filesystem::path& path)>;
void SetFaultHookForTesting(FaultHook hook);
// Whether the hook fails an operation that several calls below make up.
bool FailsInTest(const char* operation, const std::filesystem::path& path, FsError& error);

bool CreateDirectories(const std::filesystem::path& dir, FsError& error);
bool Rename(const std::filesystem::path& from, const std::filesystem::path& to, FsError& error);
bool HardLink(const std::filesystem::path& existing, const std::filesystem::path& link, FsError& error);
// The free space of the drive that holds `dir`, which does not have to exist yet.
bool SpaceAvailable(const std::filesystem::path& dir, uint64_t& available, FsError& error);

// Deletes a file or a folder with its contents; a link inside is deleted itself, its target is not touched. A missing
// path is a success.
bool RemoveTree(const std::filesystem::path& path, FsError& error);

enum class EntryKind { kMissing, kFile, kFolder, kLink, kSpecial, kUnknown };
// What has this name, without following a link. kUnknown when the system does not tell.
// Absolute, without links and `..`.
std::filesystem::path Normal(const std::filesystem::path& path);
EntryKind KindOf(const std::filesystem::path& path);
bool ListNames(const std::filesystem::path& dir, std::vector<std::filesystem::path>& names, FsError& error);

// Renames again for a few seconds while the system refuses: a virus scanner can hold a freshly written folder for a moment.
bool RenameWithRetry(const std::filesystem::path& from, const std::filesystem::path& to, FsError& error);

// Deletes a folder that has nothing in it.
bool RemoveEmptyFolder(const std::filesystem::path& path, FsError& error);

// A symbolic link, or a junction or mount point on Windows.
bool IsLink(const std::filesystem::path& path);

enum class CopyOutcome { kCopied, kCancelled, kReadFailed, kWriteFailed };

// Copies the contents of a file of `size` bytes into a new file. The source is only read; its attributes, times and
// permissions are not carried over.
CopyOutcome CopyFileTo(const std::filesystem::path& from, const std::filesystem::path& to, uint64_t size,
                       const std::function<bool(uint64_t copied)>& progress, FsError& error);

// Reads a file of at most `most` bytes.
bool ReadWholeFile(const std::filesystem::path& from, uint64_t most, std::vector<uint8_t>& out, FsError& error);

// Writes a new file; one that exists already is an error.
bool WriteNewFile(const std::filesystem::path& to, const void* data, size_t size, FsError& error);

// Gives `path` these contents once they are on the drive; a file that was there stays whole until then.
bool WriteOver(const std::filesystem::path& path, const void* data, size_t size, FsError& error);
// Writes what the system still holds of a file to the drive.
bool SyncFile(const std::filesystem::path& path, FsError& error);

// Whether the file the player chose is an ordinary one, also behind a link. False with `error` when the system cannot tell.
bool IsOrdinaryFile(const std::filesystem::path& path, bool& ordinary, FsError& error);

// Calls `read_some(done, data, size)` until `size` bytes are there. It returns the bytes it read, 0 at the end of the file
// and a negative number for an error. `received` counts the bytes that arrived; true when that is all of them.
bool ReadAllWith(void* data, size_t size, const std::function<int64_t(size_t done, void* data, size_t size)>& read_some, size_t& received);

class File;
struct OpenFile {
    OpenFile();
    ~OpenFile();
    OpenFile(const OpenFile&) = delete;
    OpenFile& operator=(const OpenFile&) = delete;
    std::unique_ptr<File> file;
    uint64_t size = 0;
    int64_t modified = 0;
};
bool OpenToRead(const std::filesystem::path& path, OpenFile& in, uint64_t& size, FsError& error);
// `path` only names the file in `error`. False without an error when the file ended before `size` bytes.
bool ReadAt(OpenFile& in, uint64_t offset, void* data, size_t size, size_t& received, const std::filesystem::path& path, FsError& error);
// Whether the file still has the size and the time it was opened with.
bool IsUnchanged(const OpenFile& in);

// A new file; whatever had the name before is deleted, not written through.
bool CreateToWrite(const std::filesystem::path& path, OpenFile& out, FsError& error);
bool WriteTo(OpenFile& out, const void* data, size_t size, const std::filesystem::path& path, FsError& error);
// Closes the file. One of kSyncBytes or more is written to the drive first, so that a late error is not lost.
bool FinishWriting(OpenFile& out, const std::filesystem::path& path, FsError& error);
inline constexpr uint64_t kSyncBytes = 16u << 20;
inline constexpr char kReplacementSuffix[] = ".new";

struct TreeFile {
    std::filesystem::path relative;
    uint64_t size = 0;
};

enum class TreeProblem { kNone, kLink, kSpecialFile, kTooDeep, kUnreadable };

struct TreeListing {
    std::vector<TreeFile> files;
    uint64_t bytes = 0;
    TreeProblem problem = TreeProblem::kNone;
    std::filesystem::path where; // the entry the problem is about
    FsError error;               // kUnreadable
};

// Every file below `root`, each one opened to see that it can be read. Stops at the first entry that is not a plain
// file or folder.
TreeListing ListTree(const std::filesystem::path& root, const std::function<bool(const std::filesystem::path& name)>& skip);

} // namespace tsr::installfs
