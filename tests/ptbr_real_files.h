// The player's own files for tests/ptbr_real_tests.cpp, only read: installed games in place, the archives of the other versions
// as packs of the parts the tests need. No whole archive is ever written.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "game_profile.h"
#include "storage_guard.h"
#include "text_packs.h"
#include "virtual_archive.h"

namespace real_files {

using packs::IsSampled;
using packs::Lower;

std::filesystem::path Repository();
// cache/localization of this checkout, and the one both platforms share (TSR_TEST_LOCALIZATION), which has the packs and scans.
std::filesystem::path OwnCache();
std::filesystem::path SharedCache();
std::filesystem::path Updates(); // tools/localization/inventory.py reads it
std::filesystem::path Reports();
std::filesystem::path ImagesFolder();
// The game's languages whose place the translation takes.
inline constexpr std::string_view kReplaced[] = {"english", "japanese", "tchinese", "schinese"};
std::vector<std::string> ArchivesOf(const tsr::GameBuild& build);
// Empty when it is not here with every archive.
std::filesystem::path PreparedGame(const tsr::GameBuild& build);
// Whether every archive of the version can be read: installed, or its base game's installed ones with packs for the rest.
bool IsReadable(const tsr::GameBuild& build);

// The folder the port is started on: the installed game, or empty files in `work` read from the parts that are here.
struct Playable {
    std::filesystem::path app0;
    std::unique_ptr<virtual_archive::Folder> made; // nothing for an installed game
};
std::optional<Playable> Play(const tsr::GameBuild& build, const std::filesystem::path& work);

// Work on one version: when it ends early that is a failure of its own and the next version still has its turn.
void Each(const std::string& name, const std::function<void()>& work);

struct Boot {
    std::vector<uint8_t> bytes; // the image, then room for the loader
    uint64_t size = 0;
};
std::optional<Boot> BootOf(const tsr::GameBuild& build);

struct FoundFile {
    std::vector<uint8_t> bytes; // empty: `why` tells
    std::string why;
};
FoundFile FileOf(const tsr::GameBuild& build, std::string_view path, std::string_view language);

struct PackCounts {
    size_t reused = 0, made = 0, old_folders_removed = 0;
    uint64_t read_from_packages = 0;
};
extern PackCounts pack_counts;
storage::Guard& CacheGuard(); // of everything these tests write in the caches

// Scenario: packs for every archive that is not installed, out of its package, and why each package is used or not.
void PacksFromPackages();

// The files of the updates' archives that `wanted` takes by their lower-case path, read in place out of the official packages.
// The number of archives that were read.
size_t EachFileOfUpdates(const std::function<bool(const std::string& path)>& wanted,
                         const std::function<void(const std::string& archive, const std::string& path, const std::vector<uint8_t>& bytes)>& use);

} // namespace real_files
