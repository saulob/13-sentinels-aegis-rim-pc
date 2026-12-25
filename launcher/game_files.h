// The one readiness check for the game: the launcher, Play and the installer all use it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "executable_identity.h"
#include "game_profile.h"

namespace tsr {

enum class GameFileState { kMissing, kValid, kDifferentVersion, kReadError };

// The prepared /app0 tree (game\prepared\<folder>) and the loader's boot image (game\image\<folder>) of one build.
struct GamePaths {
    std::filesystem::path app0;
    std::filesystem::path image_dir;
};

// The two folders the builds' folders sit in: game\prepared and game\image.
struct GameRoots {
    std::filesystem::path prepared;
    std::filesystem::path image;
};

struct GameCheck {
    GameFileState state = GameFileState::kMissing;
    std::string detail;       // for the log, not the UI
    std::string eboot_sha256; // lower-case hex, set once eboot.bin was read
    FileIdentity executable;  // what eboot.bin was found to be, likewise
    std::string missing;      // kMissing: the game file that is absent or empty
    std::string file;         // the game file that is damaged, or that belongs to `foreign`
    const GameBuild* foreign = nullptr; // kDifferentVersion: the supported build `file` was found to be from
    const GameBuild* build = nullptr; // the supported build the files were identified as
    size_t layer = 0;                 // for a package: its index in build->layers
};

// The "scope" of a folder's preparation marker: "full", "core" (development) or empty.
std::string PreparationScope(const std::filesystem::path& app0);
GamePaths BuildPaths(const GameRoots& roots, const GameBuild& build);
// The effective active build: of the title (region) and edition installed last, the highest-precedence (SupportedBuilds() order:
// base, then its updates from oldest to newest) build whose folder is completely prepared, or nullptr when none is.
// This alone decides which build plays, so installing or removing another build of a title never silently changes it
// to a lower one; the regions' folders are separate and never overwrite each other.
const GameBuild* LastPreparedBuild(const GameRoots& roots, std::span<const GameBuild> builds = SupportedBuilds());
// Every supported build whose complete folder is prepared, in profile order.
std::vector<const GameBuild*> PreparedBuilds(const GameRoots& roots, std::span<const GameBuild> builds = SupportedBuilds());
// The folders of the installed build: the complete game that was prepared last, else the first build's.
GamePaths ActiveBuildPaths(const GameRoots& roots, std::span<const GameBuild> builds = SupportedBuilds());
GameRoots RootsOf(const GamePaths& paths);

// The build TSR_GAME_BUILD names, used instead of the active build so a test run does not follow the launcher's
// selection. `set` without `build` carries the reason it cannot be used.
inline constexpr char kPinnedBuildVariable[] = "TSR_GAME_BUILD";
struct PinnedBuild {
    bool set = false;
    const GameBuild* build = nullptr;
    std::string error;
};
PinnedBuild PinnedBuildOf(const GameRoots& roots, std::string_view key, std::span<const GameBuild> builds = SupportedBuilds());
PinnedBuild PinnedBuildFromEnvironment(const GameRoots& roots);

// Reads the build from param.sfo, then the preparation marker, the boot image report and eboot.bin (about 15 MB). The
// game data archives are only checked for presence: the marker records that their extraction finished.
GameCheck CheckGameFiles(const GamePaths& paths, std::span<const GameBuild> builds = SupportedBuilds());

// The game itself, without a preparation marker or boot image: param.sfo, the required files, eboot.bin and the modules.
// The installer checks what it unpacked or the folder the player chose with it. A module of another build is refused; one
// that is whole but no known one is accepted and named in `detail`.
GameCheck CheckGameTree(const std::filesystem::path& app0, std::span<const GameBuild> builds = SupportedBuilds());

// Whether files are those of an update alone: param.sfo says update and none of the base game's archives is `present`.
bool IsUpdateAlone(const std::string& sfo, const GameBuild& base, const std::function<bool(const char* name)>& present);
// The same of a folder identified as an update build.
bool HoldsUpdateOnly(const std::filesystem::path& app0, const GameBuild& build,
                     std::span<const GameBuild> builds = SupportedBuilds());
// The same check as CheckGameTree for such a folder: everything the update's package brings.
GameCheck CheckUpdateTree(const std::filesystem::path& app0, std::span<const GameBuild> builds = SupportedBuilds());

// What the identity of an eboot.bin next to a param.sfo that names `build` means for the game: the same everywhere.
GameCheck CheckExecutable(const FileIdentity& found, const GameBuild& build, std::span<const GameBuild> builds = SupportedBuilds());

// TITLE_ID, CONTENT_ID, APP_VER and VERSION of a finished game's param.sfo name a supported build.
GameCheck CheckSfoIdentity(const std::string& sfo, std::span<const GameBuild> builds = SupportedBuilds());

// The edition a base game's param.sfo names when it is a known one that is not supported yet, or nullptr. TITLE_ID,
// CONTENT_ID, APP_VER, VERSION and CATEGORY all have to be the edition's.
const RecognizedEdition* EditionOfSfo(const std::string& sfo);

// The build whose finished game a package's param.sfo names, and the package's layer in that build.
GameCheck CheckPackageIdentity(const std::string& sfo, std::span<const GameBuild> builds = SupportedBuilds());

// The build's languages whose archive `app0` holds; all of them when nothing can be told yet.
std::vector<TextLanguage> InstalledTextLanguages(const std::filesystem::path& app0, const GameBuild* build);

// A string value of param.sfo, empty when the key is absent or not a string.
std::string SfoString(const std::string& sfo, const char* key);
// The supported build a boot image folder (UTF-8 path) was built from, or nullptr when it is not one.
const GameBuild* BuildOfImageDir(const char* image_dir);

// Every parameter of param.sfo with a printable value (integers in hex, other binary values by length).
struct SfoField {
    std::string key;
    std::string value;
};
std::vector<SfoField> SfoFields(const std::string& sfo);

// An integer value of param.sfo: `absent` when the key is missing, nothing when it is not an integer.
std::optional<uint32_t> SfoInteger(const std::string& sfo, const char* key, uint32_t absent);

// Lower-case hex SHA-256 of a file, empty when it cannot be read.
std::string Sha256Hex(const std::filesystem::path& file);
// The same of bytes in memory, empty on failure.
std::string Sha256Hex(std::span<const uint8_t> bytes);

// The string value of a top-level-looking "key": "value" pair in JSON text; empty when absent.
std::string JsonString(const std::string& text, const std::string& key);

const char* StateName(GameFileState state);

// For the player, which file is from which build in a folder that mixes them; empty when none was found.
std::string MixedFilesText(const GameCheck& check);

// The About page's name for the installed game, or "Not installed".
std::string InstalledGameName(GameFileState state, const GameBuild* build);

} // namespace tsr
