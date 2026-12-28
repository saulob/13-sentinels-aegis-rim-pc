// The map of an unsupported build: every place its code would need for each feature, beside where every supported build has
// it, and what its files share with theirs. A maintainer reads the facts for new tables out of it. It is evidence from
// another computer and never input: nothing in the port reads a map back.
#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "build_survey.h"
#include "segment_references.h"

namespace tsr {

inline constexpr int kBuildMapSchema = 2; // 1 is the diagnosis of 0.1.0, which has no map
inline constexpr char kBuildMapBegin[] = "Build map, schema ";

struct BuildMapInput {
    const GameSource& source;
    const GameExecutables& files;
    const BuildSurvey& survey;
    const std::vector<SourceEntry>& listed;
    std::span<const GameBuild> builds;
    std::span<const SegmentReference> references = SegmentReferences();
};

// At most `room` bytes, line ends included: single places are left out first, and the map says so and calls itself
// incomplete. Its verdict always comes whole.
std::vector<std::string> DescribeBuildMap(const BuildMapInput& input, size_t room);

} // namespace tsr
