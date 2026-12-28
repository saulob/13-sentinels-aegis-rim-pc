#define ScrubText SoundScrubText
#include "../../launcher/log_scrubber.cpp"
#undef ScrubText

#include "defects.h"

#include <regex>

namespace tsr {

using defects::Defect;

std::string ScrubText(std::string_view text, const PrivateFacts& facts) {
    if (defects::Has(Defect::kTellPath)) {
        return std::string(text);
    }
    const std::string scrubbed = SoundScrubText(text, facts);
    return defects::Has(Defect::kLoseHashes) ? std::regex_replace(scrubbed, std::regex("[0-9a-f]{64}"), "<secret>") : scrubbed;
}

} // namespace tsr
