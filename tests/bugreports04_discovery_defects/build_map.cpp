#define DescribeBuildMap SoundDescribeBuildMap
#include "../../launcher/build_map.cpp"
#undef DescribeBuildMap

#include "defects.h"

namespace tsr {

using defects::Defect;

std::vector<std::string> DescribeBuildMap(const BuildMapInput& input, size_t room) {
    constexpr std::string_view kClosest = "  closest reference: ", kOffsets = "offsets ";
    std::vector<std::string> lines = SoundDescribeBuildMap(input, room);
    std::string by_offsets;
    for (std::string& line : lines) {
        if (line.starts_with("  closest by part: ")) {
            by_offsets = line.substr(line.rfind(kOffsets) + kOffsets.size(), 1);
        }
        if (defects::Has(Defect::kOffsetsDecide) && line.starts_with(kClosest)) {
            line.replace(kClosest.size(), 1, by_offsets);
        }
        if (defects::Has(Defect::kPartIsWhole) && line == "  evidence: incomplete") {
            line = "  evidence: complete";
        }
    }
    return lines;
}

} // namespace tsr
