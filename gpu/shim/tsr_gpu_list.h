// SPDX-License-Identifier: GPL-2.0-or-later
// Vulkan detection through a given entry point.
#pragma once

#include "tsr_gpu_probe.h"
#include "video_core/renderer_vulkan/vk_common.h"

namespace TsrGpuProbe {

struct Entry {
    bool loader = false; // the Vulkan library was opened
    PFN_vkGetInstanceProcAddr address = nullptr;
};

// Reports every Vulkan failure instead of asserting; a faulty driver can still crash or hang the calling process.
Report Probe(Entry entry);

} // namespace TsrGpuProbe
