// One defect at a time in the key of the Cheats menu, for tsr-cheats-hotkey-counterproofs alone. The files of this folder
// compile a source of the port as it is and put a function of their own in the place of one of its functions.
#pragma once

namespace defects {

enum class Defect {
    kNone,
    kIgnored,
    kTurnsOn,
    kRepeats,
    kReleaseLeaks,
    kPressLeaks,
    kNoWait,
    kTakesOthersKey,
    kFixedText,
    kOncePerFrame,
};

inline Defect active = Defect::kNone;
inline bool Has(Defect defect) { return active == defect; }

} // namespace defects
