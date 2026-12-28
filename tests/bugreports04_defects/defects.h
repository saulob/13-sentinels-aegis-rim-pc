// One defect at a time in the launcher's rules, for tsr-bugreports04-counterproofs alone. Each file of this folder compiles
// a launcher source with some functions renamed and puts functions in their place that ask for the defect.
#pragma once

namespace defects {

enum class Defect {
    kNone,
    kNameTellsGame,
    kAcceptVersion,
    kAppVerIsVersion,
    kAcceptExecutable,
    kAcceptModule,
    kDeleteUnknown,
    kWriteThroughLink,
    kFollowLink,
    kPublishEarly,
    kLoseOldGame,
    kSwapSides,
    kPartIsWhole,
    kEndIsWhole,
    kOffset32,
    kIgnoreUnpacking,
    kIgnoreWrite,
    kIgnoreFlush,
    kIgnoreNoSpace,
    kAcceptIncomplete,
    kNoAdvance,
    kLoseCode,
    kCleaningReplaces,
    kTellPath,
    kWrongPercent,
    kMarkerIsProof,
    kPublishAfterCancel,
    kMixRegions,
    kChangeSettings,
    kTouchOldGame,
    kGenericDiagnostics,
};

inline Defect active = Defect::kNone;
inline bool Has(Defect defect) { return active == defect; }

} // namespace defects
