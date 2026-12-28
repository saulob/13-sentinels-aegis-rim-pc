#include "segment_references.h"

namespace tsr {
namespace {

constexpr SegmentReference kSegments[] = {
#include "segment_references.inc"
};

} // namespace

std::span<const SegmentReference> SegmentReferences() {
    return kSegments;
}

} // namespace tsr
