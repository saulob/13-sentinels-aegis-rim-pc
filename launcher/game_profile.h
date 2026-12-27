// The supported game builds. scripts/game_profiles.py mirrors the identity fields; tests/game_profile_tests.cpp checks they agree.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "tsr_resolution.h"

namespace tsr {

inline constexpr char kGameTitle[] = "13 Sentinels: Aegis Rim";
inline constexpr char kPortRepository[] = "github.com/saulob/13-sentinels-aegis-rim-pc";
// The bug report service (server/13-sentinels-bug-reports), https only. TSR_BUG_REPORT_URL overrides it for one run.
inline constexpr char kBugReportServiceUrl[] = "https://13-sentinels-bug-reports.saulobenigno.workers.dev";
inline constexpr char kIssuesUrl[] = "https://github.com/saulob/13-sentinels-aegis-rim-pc/issues";
inline constexpr char kAuthorUrl[] = "https://github.com/saulob";
inline constexpr char kSponsorUrl[] = "https://github.com/sponsors/saulob";

// A package of a build, by its param.sfo APP_VER and VERSION. An update (CATEGORY gp) is applied over the packages
// before it.
struct PackageLayer {
    const char* app_ver;
    const char* sfo_version;
    bool update;
};

// A system language the game can be told for its menus and subtitles.
struct TextLanguage {
    std::string_view key;
    std::string_view name;
    int ps4_id;
    std::string_view archive; // holds the language's text; the language is offered only when it is installed
};

struct GameBuild {
    const char* title_id;
    const char* content_id;
    const char* version;          // the profile version: the preparation marker's "version"
    const char* folder;           // under game\prepared and game\image; distinct for each build
    const char* eboot_sha256;     // lower-case hex of the finished game's eboot.bin
    const char* regional_archive; // the build's main archive
    std::span<const char* const> extra_files; // the other archives and files the build's executable needs
    const char* label;            // the name the log, the launcher and the loader show
    const char* region;
    std::span<const PackageLayer> layers; // base package first; the last layer is the finished game
    std::span<const TsrResolutionSite> resolution_sites; // empty: renders only at its native size
    std::span<const TextLanguage> text_languages;        // the first is the default
    std::span<const char* const> prompt_archives; // the archives the Xbox icons patch covers (controller_prompts.h)
    bool english_voices;           // ships the English voice bank and the game's Audio Language option
    const char* prompt_patch = ""; // the embedded Xbox icons patch: launcher/prompts/xbox-prompts-<prompt_patch>.dcpx
    const char* voice_archive = "";         // holds the Japanese cast (Sound/voice)
    const char* english_voice_archive = ""; // holds the English cast (Sound/voice2) when english_voices
    // The build key whose executable code this build runs, byte for byte apart from data no feature reads; the
    // feature site tables are keyed by it. Empty: the build's own key.
    const char* code_build = "";
    // Other packagings of the same finished game whose eboot.bin differs only in its SDK version fields.
    std::span<const char* const> alternate_eboots = {};
    bool update_modules = false; // the update's package replaces the base's sce_module
    // SHA-256 of the sce_module files that go with eboot_sha256, in kBundledModules order; builds share them.
    std::span<const char* const> modules = {};
    // The canonical identities (executable_identity.h) of eboot_sha256, alternate_eboots and modules, in their order. A file
    // that is none of those is still recognized by one of these; without one, only by its SHA-256.
    const char* eboot_canonical_sha256 = "";
    std::span<const char* const> alternate_canonical_sha256 = {};
    std::span<const char* const> module_canonical_sha256 = {};
    // Tells apart editions of a TITLE_ID that would otherwise have the same key, "v1.02" for example. It is part of the
    // build's keys, and `folder` has to differ too. Empty for every title with one edition.
    const char* edition = "";
    // SHA-256 of the sce_module files that come with alternate_eboots, in kBundledModules order.
    std::span<const char* const> alternate_modules = {};
    // The sizes of regional_archive and extra_files, in that order. Only a base game that has them can be installed
    // together with its update when its own eboot.bin is not known.
    std::span<const uint64_t> archive_sizes = {};
};

// An edition of the game a player's report has shown to exist and of which no file could be verified. It is named and
// diagnosed, never installed, and it is no GameBuild: what the report says of its files only tells whether other files
// are the reported ones.
struct RecognizedEdition {
    struct File {
        const char* name;
        uint64_t size;
    };
    const char* title_id;
    const char* content_id;
    PackageLayer layer;
    const char* label;
    const char* region;
    std::span<const File> archives;
    File eboot;
    const char* eboot_sha256;
    std::span<const char* const> modules; // SHA-256 in kBundledModules order
};
std::span<const RecognizedEdition> RecognizedEditions();

// An executable of a supported build's param.sfo that players reported and nobody could verify. It is named in the
// diagnosis and never makes a file accepted.
struct ReportedVariant {
    const char* build; // BuildKey
    const char* eboot_sha256;
    std::span<const char* const> modules; // SHA-256 in kBundledModules order
};
std::span<const ReportedVariant> ReportedVariants();
// The variant with this eboot.bin next to the param.sfo of `build`, or nullptr.
const ReportedVariant* ReportedVariantOf(const GameBuild& build, std::string_view eboot_sha256,
                                         std::span<const ReportedVariant> variants = ReportedVariants());

// The executable is one of the build's: its own eboot.bin or an alternate packaging of it.
bool IsBuildExecutable(const GameBuild& build, std::string_view sha256);
// The same by canonical identity; an empty one is no build's.
bool IsBuildCanonical(const GameBuild& build, std::string_view canonical_sha256);

// The supported builds: the base first, then its updates.
std::span<const GameBuild> SupportedBuilds();

// The labels of the builds that run with this file as their kBundledModules[module], empty for an unknown one.
std::string BuildsWithModule(size_t module, std::string_view sha256, std::span<const GameBuild> builds = SupportedBuilds());

// The finished game's layer: its param.sfo is the one of the installed game.
const PackageLayer& FinishedLayer(const GameBuild& build);

// The finished package's APP_VER and VERSION, formatted for display (01.00 becomes 1.00).
std::string BuildMetadataText(const GameBuild& build);

// True for a build finished by an update package.
inline bool IsUpdateBuild(const GameBuild& build) {
    return build.layers.size() > 1;
}

// Builds of one edition replace each other: a base and its updates.
bool SameEdition(const GameBuild& a, const GameBuild& b);

// "CUSA19610-1.00": the title ID and profile version, and the edition when it has a name.
std::string BuildKey(const GameBuild& build);

// The build whose base package a build's update is laid over, or nullptr when the build has no update.
const GameBuild* BaseBuildOf(const GameBuild& build, std::span<const GameBuild> builds = SupportedBuilds());
// The first update of a base build, or nullptr.
const GameBuild* UpdateOf(const GameBuild& base, std::span<const GameBuild> builds = SupportedBuilds());

// True when the build's executable has no verified render resolution sites: it then runs only at its native size.
// The launcher hides and the loader refuses a custom Render resolution for such a build; the unknown build (nullptr) is
// not restricted here, and the loader refuses to patch it anyway.
bool RestrictedToNativeResolution(const GameBuild* build);

// The build's languages; the first supported build's when the build is not known.
std::span<const TextLanguage> TextLanguagesOf(const GameBuild* build);

// The language of a saved key among `languages` (not empty); the first when the key is not one of them.
const TextLanguage& ResolveTextLanguage(std::span<const TextLanguage> languages, std::string_view key);

// The supported builds per title and region, for the Play page and messages: "CUSA19610 USA 1.00, 1.01, 1.02; ...".
std::string SupportedBuildsText();

// "CUSA19610-1.02": the key of the build whose executable code the build runs (its own unless code_build says).
std::string CodeBuildKey(const GameBuild& build);

// Files every complete game folder has, whatever the build. The build's archives are required too.
inline constexpr const char* kSharedGameFiles[] = {
    "eboot.bin",
    "sce_discmap.plt",
    "sce_module/libc.prx",
    "sce_module/libSceFios2.prx",
    "sce_module/libSceNpToolkit2.prx",
    "sce_sys/param.sfo",
};

// Linked after the eboot in this order: libc.prx needs libSceFios2.prx.
inline constexpr const char* kBundledModules[] = {"libc.prx", "libSceFios2.prx", "libSceNpToolkit2.prx"};

// Written last into a prepared game folder (scripts/game_view.py writes the same one).
inline constexpr char kPreparedMarker[] = ".tsr_view.json";

} // namespace tsr
