// What the port's own checks find in a game the port does not support: each version dependent feature is looked for with
// its own locator and validator. Strictly read-only, and nothing found makes a build supported.
#pragma once

#include <array>
#include <cstddef>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "build_diagnostics.h"
#include "code_survey.h"
#include "executable_identity.h"
#include "game_profile.h"
#include "lzcnt_compat.h"
#include "mods/glyph_tables.h"

namespace tsr {

enum class SurveyState {
    kVerified,    // the registered code or files of a supported build, and its validator accepts them
    kMatched,     // unknown code or files in which everything looked for was found once
    kAmbiguous,   // found more than once, or it cannot be told which one counts
    kMissing,     // something looked for is not there
    kUnsupported, // found, but the validator refuses it
    kNotChecked,  // there was nothing to check it in, or it belongs to a base game that is not part of the selected update
};
const char* SurveyStateName(SurveyState state);

struct FeatureSurvey {
    const char* name;
    SurveyState state = SurveyState::kNotChecked;
    std::string reason;
    std::vector<std::string> details;
};

inline constexpr char kSurveyBootImage[] = "Boot image", kSurveyImports[] = "Runtime imports", kSurveyModules[] = "Modules",
                      kSurveyCpu[] = "CPU compatibility", kSurveySkipIntro[] = "Skip Intro", kSurveyExitGame[] = "Exit Game",
                      kSurveyResolution[] = "Render Resolution", kSurveyThumbnails[] = "Save thumbnail readback",
                      kSurveyMenuButtons[] = "Japanese Menu Buttons", kSurveyCheats[] = "Cheats",
                      kSurveyWideView[] = "Ultrawide and Aspect Ratio",
                      kSurveyPrompts[] = "Controller prompts", kSurveyLanguages[] = "Languages", kSurveyKorean[] = "Korean",
                      kSurveyText[] = "Text location", kSurveyFonts[] = "Font letters", kSurveyInterface[] = "Interface files", kSurveyVoices[] = "Voices";

// One place of the game's code a feature needs.
enum class PointState {
    kVerified,      // there once, and the feature's own check accepts it
    kUnique,        // there once; the feature's check did not judge it, so it can be another function's
    kAmbiguous,     // there more often than it should be
    kInvalid,       // there, but its content or what it leads to is not what the feature needs
    kMissing,
    kUnresolved,    // it cannot be looked for: the place it hangs on, the image or the file is missing
    kNotApplicable, // code of this form has no such place
};
const char* PointStateName(PointState state);

struct SurveyedPoint {
    const char* feature; // kSurvey...
    CodePoint found;
    PointState state = PointState::kUnresolved;
    std::vector<uint32_t> known; // where the builds of BuildSurvey::compared have it, 0 for nowhere
};
struct SurveyedValue {
    const char* feature;
    CodeValue value;
};
struct UndecidedNeed {
    const char* feature;
    const char* what;
};
struct FittingBuilds {
    const char* feature;
    std::vector<std::string> builds; // whose registered places are exactly the ones in the code, by key
};
struct ReplacedCode {
    const char* feature;
    CodeRange range;
};
struct EntryFact {
    std::string archive, path;
    uint32_t size = 0, crc = 0;
    std::vector<std::string> made; // how it is made and what of Exit Game fits it
};

// The code of the executable as far as it could be looked into.
struct CodeMap {
    bool looked = false, linked = false;
    std::string problem; // why it was not linked
    const GameBuild* build = nullptr; // the supported build whose executable it is
    uint64_t size = 0, entry = 0;
    std::vector<std::string> compared; // the builds with code of their own, by key
    std::vector<SurveyedPoint> points;
    std::vector<SurveyedValue> values;
    std::vector<UndecidedNeed> undecided;
    std::vector<FittingBuilds> fitting;
    std::vector<LzcntSite> lzcnt;
    std::vector<mods::GlyphTable> letters; // every table of letters, whether its letters are known or not
    std::vector<ReplacedCode> replaced;
};

struct BuildSurvey {
    std::vector<FeatureSurvey> features;
    std::vector<std::string> archives; // the CPK archives, described for the log
    std::vector<std::string> closest;  // the known builds that share the most code forms, by key
    size_t shared_forms = 0, compared_forms = 0;
    size_t patch_sites = 0, overlapping_sites = 0;
    CodeMap code;
    std::vector<EntryFact> title_files; // of the title menu, which Exit Game's label art is made for
    std::vector<std::string> fonts;     // the archives with a font
    std::vector<std::string> unlisted;  // the archives that could not be listed
    bool update_alone = false; // the selection is an update without the base game it is laid over

    const FeatureSurvey* Find(std::string_view name) const;
    size_t Count(SurveyState state) const;
};

// The game's executable files, each read once.
struct GameExecutables {
    struct File {
        bool read = false;
        std::vector<uint8_t> bytes;
        FileIdentity identity;
    };
    File eboot;
    std::array<File, std::size(kBundledModules)> modules;
    const GameBuild* named = nullptr; // the supported build param.sfo names
};
GameExecutables ReadExecutables(const GameSource& source, const std::string& sfo, std::span<const GameBuild> builds);

// Title files unpacked, and uses of what an equal one had given, since the process began or forgot them.
struct TitleWork {
    size_t unpacked = 0, reused = 0;
};
TitleWork TitleWorkSoFar();
void ForgetTitleWork();

BuildSurvey SurveyBuild(const GameSource& source, const std::string& sfo, const GameExecutables& files, std::span<const GameBuild> builds);

} // namespace tsr
