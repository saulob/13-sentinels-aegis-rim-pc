// One defect at a time in the way of a metadata entry and of the trophies, for tsr-pr09-counterproofs alone. Each file of
// this folder compiles a source of the port with some functions renamed and puts functions in their place that ask for the defect.
#pragma once

namespace defects {

enum class Defect {
    kNone,
    kSealedTail,
    kCutLastBlock,
    kStoredSize,
    kFirstByte,
    kFooterByte,
    kMoreBytes,
    kIgnoreReadError,
    kAcceptIncomplete,
    kCutPlain,
    kRefuseAligned,
    kSwapEntries,
    kBaseGoesFirst,
    kTableGoesFirst,
    kKeepPartial,
    kLoseOldGame,
    kDeleteTrophies,
    kChangeDates,
    kOldPackStays,
    kMixRegions,
    kSizeIsEnough,
};

inline Defect active = Defect::kNone;
inline bool Has(Defect defect) { return active == defect; }

} // namespace defects
