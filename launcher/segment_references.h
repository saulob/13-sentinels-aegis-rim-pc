// The loaded segments of the supported builds' executables and modules, for telling what an unsupported file shares with them.
// Nothing here recognizes a file or makes it accepted.
#pragma once

#include <cstdint>
#include <span>

namespace tsr {

struct SegmentReference {
    const char* file; // the canonical identity of the executable or module, or its SHA-256 where a build registers only that
    uint32_t type, flags;
    uint64_t address, size, memory;
    const char* sha256;
};
// In the order of each file's program headers.
std::span<const SegmentReference> SegmentReferences();

} // namespace tsr
