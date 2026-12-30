// Installs a mod: a translation that comes as a PS4 update package (the PKG itself or its extracted folder), or a mod
// folder with a manifest.json. Only texts, textures, fonts and letter records are taken from a package; its executable and
// modules are never used and the installed game is only read. docs/MODS.md describes the rules.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include "game_files.h"
#include "game_install.h"
#include "mods/mod_store.h"

namespace tsr::mods {

enum class ImportStatus {
    kInstalled,
    kAlreadyInstalled,
    kCancelled,
    kBusy,
    kNotAMod,
    kWrongGame,
    kUnknownVersion,
    kOfficialPackage,  // the base game
    kOfficialUpdate,
    kBaseMissing,
    kOtherRegion,
    kOtherBuild,       // for the title, but for none of its installed builds
    kUnknownExecutable,
    kIncomplete,
    kDamaged,
    kIncompatible,     // its files do not fit the installed game
    kNothingToImport,
    kUnsafe,
    kNoSpace,
    kReadFailed,
    kWriteFailed,
    kPathTooLong,
};

struct ImportResult {
    ImportStatus status = ImportStatus::kInstalled;
    InstallSource source = InstallSource::kPackage;
    std::string reason;            // a detail of the status for the player
    std::vector<std::string> log;  // for the log, not the UI
    std::string id, name, version, language_name;
    std::string made_for;          // label of the build the package was made for
    std::string region;
    std::vector<std::string> builds;    // labels of the builds the mod can be used with
    std::vector<std::string> installed; // labels of the installed builds of the same edition
    size_t files = 0;
    uint64_t bytes = 0;
    uint64_t space_needed = 0, space_available = 0;
    bool ok() const { return status == ImportStatus::kInstalled || status == ImportStatus::kAlreadyInstalled; }
};

struct ImportHooks {
    std::function<void(const char* phase)> phase;
    ModProgress progress; // false cancels, until the mod is activated
};

// `path` is a .pkg file or a folder. A mod of the same id is replaced once the new one is complete; on any failure it stays.
ImportResult ImportMod(InstallSource source, const std::filesystem::path& path, const GameRoots& roots,
                       const std::filesystem::path& mods, const ImportHooks& hooks = {},
                       std::span<const GameBuild> builds = SupportedBuilds());

InstallMessage DescribeImport(const ImportResult& result);

// Bytes of the installed game's boot image, empty when they cannot be read.
std::vector<uint8_t> ReadBootImage(const std::filesystem::path& image_dir, uint64_t address, size_t size);
// The first pages of the texture fonts the build has in a language, from its installed boot image; empty when they are
// not the original.
std::vector<std::vector<uint8_t>> ReadGlyphPages(const std::filesystem::path& image_dir, const GameBuild& build,
                                                 std::string_view language = {});

} // namespace tsr::mods
