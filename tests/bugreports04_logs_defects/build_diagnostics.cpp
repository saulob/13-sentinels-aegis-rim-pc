#include "build_map.h"

#include "defects.h"

namespace tsr {

static std::vector<std::string> DescribeInRoom(const BuildMapInput& input, size_t room) {
    const std::vector<std::string> map = DescribeBuildMap(input, room);
    if (!defects::Has(defects::Defect::kDiagnosisOf60KiB)) return map;
    size_t bytes = 0;
    for (const std::string& line : map) bytes += line.size() + 1;
    return DescribeBuildMap(input, bytes / 2);
}

} // namespace tsr

#define DescribeBuildMap DescribeInRoom
#include "../../launcher/build_diagnostics.cpp"
#undef DescribeBuildMap
