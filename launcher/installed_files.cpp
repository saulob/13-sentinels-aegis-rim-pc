#include "installed_files.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "game_files.h"
#include "utf8.h"

namespace tsr {
namespace {

namespace fs = std::filesystem;
using installfs::EntryKind;

constexpr std::string_view kImageFiles[] = {"boot.bin", "content.bin", "image.json"};
constexpr std::string_view kUndo = ".undo";

bool IsArchive(std::string_view name, std::span<const GameBuild> builds) {
    const bool built = std::any_of(builds.begin(), builds.end(), [&](const GameBuild& build) {
        return name == build.regional_archive || std::find(build.extra_files.begin(), build.extra_files.end(), name) != build.extra_files.end();
    });
    return built || std::ranges::any_of(RecognizedEditions(), [&](const RecognizedEdition& edition) {
               return std::ranges::any_of(edition.archives, [&](const RecognizedEdition::File& file) { return name == file.name; });
           });
}

bool SameSize(const fs::path& a, const fs::path& b) {
    if (installfs::KindOf(b) != EntryKind::kFile) {
        return false;
    }
    std::error_code first, second;
    const uint64_t size = fs::file_size(installfs::Extended(a), first), other = fs::file_size(installfs::Extended(b), second);
    return !first && !second && size == other;
}

class Removal {
public:
    Removal(const fs::path& top, InstalledFolder kind, const fs::path& replacement, bool marked, std::span<const GameBuild> builds)
        : top_(top), replacement_(replacement), builds_(builds), kind_(kind), marked_(marked) {}

    // False when one of the port's files could not be deleted. A folder the system does not list stays whole.
    bool Folder(const fs::path& relative) {
        std::vector<fs::path> names;
        installfs::FsError unlisted;
        if (!installfs::ListNames(top_ / relative, names, unlisted)) {
            rest_ = true;
            return true;
        }
        // param.sfo goes last: an interrupted removal can then still tell whose folder it is.
        std::ranges::stable_partition(names, [](const fs::path& name) { return name != "sce_sys" && name != "param.sfo"; });
        return std::all_of(names.begin(), names.end(), [&](const fs::path& name) { return Entry(relative / name); });
    }
    bool rest() const { return rest_; }
    const installfs::FsError& error() const { return error_; }

private:
    bool Entry(const fs::path& relative) {
        const fs::path path = top_ / relative;
        const EntryKind kind = installfs::KindOf(path);
        if (kind == EntryKind::kFolder) {
            const bool rest_before = std::exchange(rest_, false);
            const bool removed = Folder(relative);
            installfs::FsError not_empty;
            rest_ = rest_before || rest_ || (removed && !installfs::RemoveEmptyFolder(path, not_empty));
            return removed;
        }
        if (kind == EntryKind::kFile && IsOwn(relative)) {
            return relative == kPreparedMarker || installfs::RemoveTree(path, error_);
        }
        rest_ |= kind != EntryKind::kMissing;
        return true;
    }

    bool IsOwn(const fs::path& relative) const {
        const std::u8string generic = relative.generic_u8string();
        const std::string name(generic.begin(), generic.end());
        if (kind_ == InstalledFolder::kImage || name == kPreparedMarker) {
            return IsInstalledName(kind_, name, builds_);
        }
        if (replacement_.empty()) {
            return IsInstalledName(kind_, name, builds_) || name.starts_with("sce_sys/") || name.starts_with("sce_module/");
        }
        const bool named = IsInstalledName(kind_, name, builds_) || installfs::KindOf(replacement_ / relative) == EntryKind::kFile;
        return named && (marked_ || SameSize(top_ / relative, replacement_ / relative));
    }

    const fs::path& top_;
    const fs::path& replacement_;
    std::span<const GameBuild> builds_;
    InstalledFolder kind_;
    bool marked_, rest_ = false;
    installfs::FsError error_;
};

fs::path FreeName(const fs::path& wanted) {
    fs::path name = wanted;
    for (int n = 2; installfs::KindOf(name) != EntryKind::kMissing; ++n) {
        name = wanted;
        name += "-" + std::to_string(n);
    }
    return name;
}

} // namespace

bool IsInstalledName(InstalledFolder kind, std::string_view relative, std::span<const GameBuild> builds) {
    if (kind == InstalledFolder::kImage) {
        return std::ranges::find(kImageFiles, relative) != std::end(kImageFiles);
    }
    if (relative.ends_with(std::string(kUndo) + installfs::kReplacementSuffix)) {
        relative.remove_suffix(std::string_view(installfs::kReplacementSuffix).size());
    }
    if (relative.ends_with(kUndo)) {
        relative.remove_suffix(kUndo.size());
        return IsArchive(relative, builds);
    }
    return relative == kPreparedMarker || IsArchive(relative, builds) ||
           std::ranges::any_of(kSharedGameFiles, [&](std::string_view file) { return file == relative; });
}

bool IsMarkedAs(const fs::path& app0, const GameBuild& build, std::span<const GameBuild> builds) {
    std::vector<uint8_t> sfo;
    installfs::FsError error;
    return PreparationScope(app0) == "full" && installfs::ReadWholeFile(app0 / "sce_sys" / "param.sfo", 1u << 20, sfo, error) &&
           CheckSfoIdentity({sfo.begin(), sfo.end()}, builds).build == &build;
}

Retired RetireFolder(const fs::path& folder, InstalledFolder kind, const fs::path& replacement, const fs::path& keep_as,
                     const GameBuild& build, std::span<const GameBuild> builds) {
    Retired result;
    const EntryKind found = installfs::KindOf(folder);
    if (found == EntryKind::kMissing) {
        result.done = true;
        return result;
    }
    bool rest = found != EntryKind::kFolder;
    if (!rest) {
        if (installfs::FailsInTest("remove", folder, result.error)) {
            return result;
        }
        Removal removal(folder, kind, replacement, kind == InstalledFolder::kGame && IsMarkedAs(folder, build, builds), builds);
        if (!removal.Folder({})) {
            result.error = removal.error();
            return result;
        }
        rest = removal.rest();
    }
    if (kind == InstalledFolder::kGame && found == EntryKind::kFolder && installfs::KindOf(folder / kPreparedMarker) == EntryKind::kFile &&
        !installfs::RemoveTree(folder / kPreparedMarker, result.error)) {
        return result;
    }
    if (!rest && installfs::RemoveEmptyFolder(folder, result.error)) {
        result.done = true;
        return result;
    }
    const fs::path kept = FreeName(keep_as);
    if (installfs::RenameWithRetry(folder, kept, result.error)) {
        result.error = {};
        result.done = true;
        result.kept = kept;
    }
    return result;
}

} // namespace tsr
