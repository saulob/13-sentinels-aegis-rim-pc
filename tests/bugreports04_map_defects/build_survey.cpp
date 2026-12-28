#define ReadExecutables SoundReadExecutables
#define SurveyBuild SoundSurveyBuild
#include "../../launcher/build_survey.cpp"
#undef ReadExecutables
#undef SurveyBuild

#include "defects.h"

namespace tsr {

using defects::Defect;

GameExecutables ReadExecutables(const GameSource& source, const std::string& sfo, std::span<const GameBuild> builds) {
    GameExecutables files = SoundReadExecutables(source, sfo, builds);
    std::string& canonical = files.eboot.identity.canonical_sha256;
    if (defects::Has(Defect::kWrongCanonical)) {
        std::reverse(canonical.begin(), canonical.end());
    }
    if (defects::Has(Defect::kFalseMatch)) {
        files.eboot.identity.build = &builds.front();
        files.eboot.identity.kind = FileKind::kEquivalent;
    }
    if (defects::Has(Defect::kFalseModule)) {
        files.modules[0].identity.build = &builds.front();
        files.modules[0].identity.exact = true;
    }
    return files;
}

static bool IsWrong(const SurveyedPoint& point) {
    const bool code = point.found.problem && std::string_view(point.found.problem) == "code differs";
    switch (point.state) {
    case PointState::kAmbiguous: return defects::Has(Defect::kTwiceIsUnique);
    case PointState::kMissing: return defects::Has(Defect::kMissingIsValid);
    case PointState::kInvalid: return defects::Has(code ? Defect::kInvalidIsVerified : Defect::kIgnoreRelation);
    default: return false;
    }
}

BuildSurvey SurveyBuild(const GameSource& source, const std::string& sfo, const GameExecutables& files, std::span<const GameBuild> builds) {
    BuildSurvey survey = SoundSurveyBuild(source, sfo, files, defects::Has(Defect::kLeakReference) ? SupportedBuilds() : builds);
    for (SurveyedPoint& point : survey.code.points) {
        if (IsWrong(point)) {
            point.state = PointState::kVerified;
        }
    }
    if (defects::Has(Defect::kNeedTable) && !survey.code.build) {
        survey.code.points.clear();
    }
    if (defects::Has(Defect::kPatchImage)) {
        const_cast<GameExecutables&>(files).eboot.bytes.back() ^= 0xCC;
    }
    return survey;
}

} // namespace tsr
