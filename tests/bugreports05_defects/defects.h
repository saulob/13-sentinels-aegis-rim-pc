/* The defects of bugreports05_counterproofs.cpp. The port's sources are built here with their calls to each other, or
 * their own functions, passing through one that has the active defect; without one they are the port's. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    kNoDefect,
    kOldCondition,
    kIgnoreStubs,
    kAnyExecutable,
    kWrongOffset,
    kAcceptPadding,
    kSkipInstruction,
    kWrongResult,
    kWrongLength,
    kLoseFlags,
    kBreakRegister,
    kBreakRedZone,
    kWrongReturn,
    kMoveRsp,
    kIgnoreMovbe,
    kIgnoreBmi1,
    kNeedAvx2,
    kIgnoreOsxsave,
    kIgnoreXcr0,
    kLzcntAsBsr,
    kAcceptUnknown,
    kAcceptTruncated,
    kIgnoreSegmentEnd,
    kMixThreads,
    kNotPublished,
    kKeepOldImage,
    kNoProtection,
    kPatchUnknown,
    kAcceptOverlap,
    kLoseMove,
} Defect05;
extern Defect05 active_defect;

#ifdef __cplusplus
}
#endif
