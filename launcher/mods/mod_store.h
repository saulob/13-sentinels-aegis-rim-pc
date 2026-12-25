// The mods folder (user/mods): one folder per mod, named by its id, with manifest.json and the resources it lists. Mods
// are prepared in .staging and renamed in; .old keeps the version being replaced until then, .removed what is being
// deleted and .cache what was verified. The game's own folders are only read.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "install_fs.h"
#include "mods/mod_manifest.h"

namespace tsr::mods {

inline constexpr char kModsFolder[] = "mods"; // under user/
inline constexpr char kModsLockFile[] = "mods.lock";

struct InstalledMod {
    std::string id; // the folder's name
    std::filesystem::path folder;
    ModManifest manifest;        // empty when `problem` is set
    std::string manifest_sha256;
    std::string problem;         // why the folder cannot be used, for the player
    bool usable() const { return problem.empty(); }
    std::filesystem::path FileOf(const ModResource& resource) const;
};

// Every mod in the folder, in id order; what cannot be used is listed with its problem.
std::vector<InstalledMod> ListMods(const std::filesystem::path& mods);
const InstalledMod* FindMod(const std::vector<InstalledMod>& mods, std::string_view id);
// The mod in a folder of any name.
InstalledMod ReadModFolder(const std::filesystem::path& folder);

using ModProgress = std::function<bool(uint64_t done, uint64_t total)>; // false cancels

struct ModFilesCheck {
    bool cancelled = false, unreadable = false;
    std::string problem; // for the player; empty: every file is the one the manifest names
};
// Reads every file: a plain file inside the mod's folder, with the manifest's size and SHA-256 and valid contents.
ModFilesCheck CheckModFiles(const InstalledMod& mod, const ModProgress& progress = {});
// Why the bytes are no text table, texture or font for `path`; empty when they are.
std::string ContentProblem(std::string_view path, const std::vector<uint8_t>& bytes);

// What was verified of a mod, so the game does not read every file again at each start: it holds while the manifest, the
// files' sizes and times and the game's own archives are the same.
class ModCache {
public:
    ModCache(const std::filesystem::path& mods, const InstalledMod& mod);
    bool files_verified() const;
    bool game_verified(std::string_view build, std::string_view fingerprint) const;
    void SetFilesVerified();
    void SetGameVerified(std::string_view build, std::string_view fingerprint);
    static void Forget(const std::filesystem::path& mods, std::string_view id);

private:
    void Write() const;
    std::filesystem::path file_;
    std::string files_, verified_files_;
    std::vector<std::pair<std::string, std::string>> games_;
};

std::filesystem::path StagingFolder(const std::filesystem::path& mods, std::string_view id);
// Puts a prepared staging folder in place of the installed mod of the same id, which stays until the new one is there.
bool ActivateStagedMod(const std::filesystem::path& mods, std::string_view id, installfs::FsError& error);
// Deletes a mod. It is renamed out of the way first: a removal that cannot start changes nothing.
bool RemoveMod(const std::filesystem::path& mods, std::string_view id, installfs::FsError& error);
// Undoes or completes what an interruption left; true when there was something. The caller holds the lock.
bool FinishInterruptedMods(const std::filesystem::path& mods);
// The same at the program's start: takes the lock itself, and does nothing while another window holds it.
bool RecoverMods(const std::filesystem::path& mods);

} // namespace tsr::mods
