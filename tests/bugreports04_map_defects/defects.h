// One defect at a time in the diagnosis of an unsupported build and its report, for tsr-bugreports04-map-counterproofs
// alone. Each file of this folder compiles a launcher source with some functions renamed and puts functions in their place
// that ask for the defect.
#pragma once

#include <filesystem>
#include <string>

namespace defects {

enum class Defect {
    kNone,
    kStopAtVersion,
    kWrongCanonical,
    kFalseMatch,
    kWrongSegment,
    kFalseModule,
    kTwiceIsUnique,
    kMissingIsValid,
    kInvalidIsVerified,
    kIgnoreRelation,
    kProfileIsProof,
    kNeedTable,
    kLeakReference,
    kClaimFeatures,
    kReadOnce,
    kChangeInstallation,
    kLoseHashes,
    kCutBlock,
    kFirstAttempt,
    kTellPath,
    kTrustReport,
    kPartIsWhole,
    kTellSystem,
    kHideReadError,
    kPatchImage,
    kOldReport,
};

inline Defect active = Defect::kNone;
inline bool Has(Defect defect) { return active == defect; }

inline std::filesystem::path installation; // what kChangeInstallation writes into
inline std::string report;                 // what kTrustReport believes

} // namespace defects
