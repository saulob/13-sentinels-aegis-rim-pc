// One defect at a time in what an unknown version is searched for and in how the report keeps it, for
// tsr-bugreports04-discovery-counterproofs alone. Each file of this folder compiles a launcher source with some functions
// renamed and puts functions in their place that ask for the defect.
#pragma once

#include <filesystem>
#include <span>
#include <string>

namespace tsr {
struct GameBuild;
}

namespace defects {

enum class Defect {
    kNone,
    kLeakAddress,
    kHiddenReference,
    kHiddenHash,
    kLoneGetterCounts,
    kPartIsProven,
    kIgnoreOtherCount,
    kLettersOfAnyone,
    kLoseLetters,
    kAnyTextureKnown,
    kOtherFirstPass,
    kAnyLzcnt,
    kOffsetsDecide,
    kSilentCut,
    kLoseLastPlaces,
    kLoseHash,
    kLoseRelation,
    kLoseValidator,
    kMixAttempts,
    kFirst256KiB,
    kCutLetter,
    kOtherRequest,
    kTellPath,
    kTrustReport,
    kPartIsWhole,
    kChangeFile,
    kPatchWhileLooking,
    kReportOf60KiB,
    kReserve5KiB,
    kReserve16KiB,
    kCutNeedlessly,
    kSharedSearches,
    kRelationIsProof,
    kFirstFormPass,
    kTitleKeyBySize,
};

inline Defect active = Defect::kNone;
inline bool Has(Defect defect) { return active == defect; }

// What a fixed reserve takes from a report of `bytes` whether it is needed or not.
inline size_t ReserveFor(size_t bytes) {
    switch (active) {
    case Defect::kReserve5KiB: return 5 * 1024;
    case Defect::kReserve16KiB: return 16 * 1024;
    case Defect::kCutNeedlessly: return bytes > 256 * 1024 ? 512 * 1024 : 0;
    default: return 0;
    }
}

inline std::span<const tsr::GameBuild> hidden; // what kHiddenHash knows
inline std::filesystem::path original;         // what kChangeFile writes into

} // namespace defects
