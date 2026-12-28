// One defect at a time in the way of a long log into a report and back, for tsr-bugreports04-logs-counterproofs alone. Each
// file of this folder compiles a launcher source with some functions renamed and puts functions in their place that ask for
// the defect.
#pragma once

namespace defects {

enum class Defect {
    kNone,
    kDiagnosisOf60KiB,
    kLogOf64KiB,
    kReplyOf256KiB,
    kWindowOf256KiB,
    kOnlyLast4MiB,
    kCutCharacter,
    kCutHash,
    kCutRelation,
    kLosePlaces,
    kCutInJson,
    kOtherPreview,
    kTellPath,
    kSuccessWhenRefused,
};

inline Defect active = Defect::kNone;
inline bool Has(Defect defect) { return active == defect; }

} // namespace defects
