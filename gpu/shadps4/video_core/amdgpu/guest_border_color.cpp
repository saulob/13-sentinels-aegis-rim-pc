// SPDX-License-Identifier: GPL-2.0-or-later
// tsr: apart from the other descriptor checks, which need no guest memory map.

#include <cstring>
#include "core/memory.h"
#include "video_core/amdgpu/guest_descriptor.h"

namespace AmdGpu::GuestDescriptors {

bool ReadBorderColor(VAddr table, u32 index, float (&color)[4]) noexcept {
    const VAddr address = table + u64(index) * sizeof(color);
    if (table != 0 &&
        Core::Memory::Instance()->ClampRangeSize(address, sizeof(color)) == sizeof(color)) {
        std::memcpy(color, reinterpret_cast<const void*>(address), sizeof(color));
        return true;
    }
    RejectBorderColor(table, index);
    std::memset(color, 0, sizeof(color));
    return false;
}

} // namespace AmdGpu::GuestDescriptors
