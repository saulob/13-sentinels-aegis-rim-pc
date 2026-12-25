// user/mods/<id>/manifest.json, format 1 (docs/MODS.md): what a mod replaces and for which builds. A manifest is only
// what the mod says of itself; mod_store.h checks its files and mod_plan.h checks them against the installed game.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "game_profile.h"
#include "mods/glyph_tables.h"

namespace tsr::mods {

inline constexpr int kManifestFormat = 1;
inline constexpr char kManifestFile[] = "manifest.json";
inline constexpr size_t kMostManifestBytes = 4u << 20;
inline constexpr uint64_t kMostResourceBytes = 64u << 20;

enum class ModType { kTranslation, kResources };

struct ModResource {
    std::string path; // in the game's archives, lower case: fms/scripttext.fms
    std::string file; // in the mod's folder: resources/fms/scripttext.fms
    uint32_t size = 0;
    std::string sha256;
    std::vector<std::string> builds; // the builds this file is for; empty: all of the mod's
    // SHA-256 of the game's own entry it replaces, by build. Empty when the mod does not say.
    std::vector<std::pair<std::string, std::string>> sources;

    bool For(std::string_view build) const;
};

struct ModManifest {
    std::string id, name, version, author, description;
    ModType type = ModType::kResources;
    std::string language;          // BCP 47 tag of a translation: "ru"
    std::string language_name;     // "Russian"
    std::string replaces_language; // a translation: the key of the game language it is shown in place of ("english")
    std::vector<std::string> builds; // BuildKey of each compatible build
    int priority = 0;                // the higher one stays when two enabled mods cannot be used together
    std::vector<std::string> requires_mods, conflicts;
    std::vector<ModResource> resources;
    std::vector<GlyphRecord> glyphs;

    bool Supports(const GameBuild& build) const;
    // The files that apply to a build.
    std::vector<const ModResource*> ResourcesFor(const GameBuild& build) const;
};

// Nothing when the text is not a valid manifest of a known format; `error` says why, for the player.
std::optional<ModManifest> ParseManifest(std::string_view text, std::string* error = nullptr);
std::string WriteManifest(const ModManifest& manifest);

// 1 to 64 of a-z, 0-9 and '-', starting and ending with a letter or a digit; never a device name of Windows.
bool IsModId(std::string_view id);
// A relative '/' separated path that names the same single file on every system, inside the folder it is appended to.
bool IsSafeRelativePath(std::string_view path);
// An entry a mod may replace: text tables, textures and font files. Everything else, code and scripts above all, is not.
bool IsReplaceablePath(std::string_view path);

// A comma separated list of mod ids, as the enabled_mods setting holds it, in its order. Spaces around an id mean nothing;
// empty, repeated and invalid items are left out.
std::vector<std::string> ParseModList(std::string_view text);
// Whether every item is empty or a valid id.
bool IsModList(std::string_view text);
std::string FormatModList(const std::vector<std::string>& ids);

} // namespace tsr::mods
