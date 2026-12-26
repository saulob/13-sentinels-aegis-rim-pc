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
#include "executable_identity.h"
#include "game_profile.h"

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
                      kSurveyText[] = "Text location", kSurveyInterface[] = "Interface files", kSurveyVoices[] = "Voices";

struct BuildSurvey {
    std::vector<FeatureSurvey> features;
    std::vector<std::string> archives; // the CPK archives, described for the log
    std::vector<std::string> closest;  // the known builds that share the most code forms, by key
    size_t shared_forms = 0, compared_forms = 0;
    size_t patch_sites = 0, overlapping_sites = 0;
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

BuildSurvey SurveyBuild(const GameSource& source, const std::string& sfo, const GameExecutables& files, std::span<const GameBuild> builds);

} // namespace tsr
