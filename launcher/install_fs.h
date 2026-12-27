// File operations of the game installer. On Windows paths reach Win32 in extended-length form, so files past MAX_PATH
// work. Links and junctions are reported, never followed.
#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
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

bool CreateDirectories(const std::filesystem::path& dir, FsError& error);
bool Rename(const std::filesystem::path& from, const std::filesystem::path& to, FsError& error);
bool HardLink(const std::filesystem::path& existing, const std::filesystem::path& link, FsError& error);
// The free space of the drive that holds `dir`, which does not have to exist yet.
bool SpaceAvailable(const std::filesystem::path& dir, uint64_t& available, FsError& error);

// Deletes a file or a folder with its contents; a link inside is deleted itself, its target is not touched. A missing
// path is a success.
bool RemoveTree(const std::filesystem::path& path, FsError& error);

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

// Whether the file the player chose is an ordinary one, also behind a link. False with `error` when the system cannot tell.
bool IsOrdinaryFile(const std::filesystem::path& path, bool& ordinary, FsError& error);
bool OpenToRead(const std::filesystem::path& path, std::ifstream& in, uint64_t& size, FsError& error);
// `path` only names the file in `error`.
bool ReadAt(std::ifstream& in, uint64_t offset, void* data, size_t size, const std::filesystem::path& path, FsError& error);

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
