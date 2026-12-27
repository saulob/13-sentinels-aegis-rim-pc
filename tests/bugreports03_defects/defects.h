// One defect at a time in the launcher's rules, for tsr-bugreports03-counterproofs alone. Each file of this folder compiles
// a launcher source with one function renamed and puts a function in its place that asks for the defect.
#pragma once

#include <string>

namespace defects {

enum class Defect {
    kNone,
    kAcceptSize,
    kAcceptTitle,
    kAcceptVersion,
    kAcceptArchives,
    kAcceptReported,
    kIgnoreCode,
    kIgnoreData,
    kIgnoreRelocations,
    kIgnoreImports,
    kAcceptUnknownModule,
    kAcceptMixedModule,
    kAcceptIncompletePackage,
    kUpdateIsBase,
    kAcceptOtherGame,
    kAcceptOtherRegion,
    kAcceptOtherImage,
    kHooksForUnknown,
    kReadyBeforeChecks,
    kDropEarlierFirst,
    kWriteOriginal,
    kHideVariant,
    kTellPath,
    kKeepEarlierReport,
    kHideAccessError,
    kUnknownIsUnreadable,
};

inline Defect active = Defect::kNone;
inline bool Has(Defect defect) { return active == defect; }

inline std::string known_eboot;       // the registered European executable of the lab
inline std::string reported_sha256;   // stands in for the reported executable

} // namespace defects
