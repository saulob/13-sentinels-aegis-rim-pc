#define IdentifyExecutable SoundIdentifyExecutable
#define LoadedSegments SoundLoadedSegments
#include "../../launcher/executable_identity.cpp"
#undef IdentifyExecutable
#undef LoadedSegments

#include "defects.h"

namespace tsr {

using defects::Defect;

static FileIdentity Judged(FileIdentity found, const GameBuild* named) {
    if (defects::Has(Defect::kTrustReport) && named && defects::report.find("canonical match proven") != std::string::npos) {
        found.kind = FileKind::kEquivalent;
        found.build = named;
    }
    return found;
}

FileIdentity IdentifyExecutable(std::span<const uint8_t> file, const GameBuild* named, std::string_view title_id, std::span<const GameBuild> builds) {
    return Judged(SoundIdentifyExecutable(file, named, title_id, builds), named);
}
FileIdentity IdentifyExecutable(const std::filesystem::path& file, const GameBuild& named, std::span<const GameBuild> builds) {
    return Judged(SoundIdentifyExecutable(file, named, builds), &named);
}

std::vector<SegmentPrint> LoadedSegments(const SelfImage& image) {
    std::vector<SegmentPrint> segments = SoundLoadedSegments(image);
    for (SegmentPrint& segment : segments) {
        if (defects::Has(Defect::kWrongSegment)) {
            std::reverse(segment.sha256.begin(), segment.sha256.end());
        }
    }
    return segments;
}

} // namespace tsr
