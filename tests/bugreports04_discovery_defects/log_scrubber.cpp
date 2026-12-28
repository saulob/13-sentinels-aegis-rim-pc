#define ScrubText SoundScrubText
#include "../../launcher/log_scrubber.cpp"
#undef ScrubText

#include "defects.h"

namespace tsr {

std::string ScrubText(std::string_view text, const PrivateFacts& facts) {
    return defects::Has(defects::Defect::kTellPath) ? std::string(text) : SoundScrubText(text, facts);
}

} // namespace tsr
