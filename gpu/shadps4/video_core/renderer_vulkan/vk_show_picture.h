// SPDX-FileCopyrightText: Copyright 2024-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later
// Where a finished frame goes in the swapchain image, as commands.
#pragma once

#include <array>

#include "common/types.h"
#include "tsr_picture.h"
#include "video_core/renderer_vulkan/vk_common.h"

#ifdef MemoryBarrier
#undef MemoryBarrier // winnt.h macro, clashes with vk::MemoryBarrier
#endif

namespace Vulkan {

[[nodiscard]] inline vk::ImageBlit MakeImageBlit(s32 frame_width, s32 frame_height, const TsrPicture::Area& shown) {
    constexpr vk::ImageSubresourceLayers color{
        .aspectMask = vk::ImageAspectFlagBits::eColor,
        .mipLevel = 0,
        .baseArrayLayer = 0,
        .layerCount = 1,
    };
    return vk::ImageBlit{
        .srcSubresource = color,
        .srcOffsets = std::array{vk::Offset3D{0, 0, 0}, vk::Offset3D{frame_width, frame_height, 1}},
        .dstSubresource = color,
        .dstOffsets = std::array{vk::Offset3D{shown.x, shown.y, 0},
                                 vk::Offset3D{shown.x + shown.width, shown.y + shown.height, 1}},
    };
}

/// The whole window black, then the whole frame in its place. Both images are in their transfer layouts.
template <typename CommandBuffer>
void RecordPicture(const CommandBuffer& cmdbuf, vk::Image frame, s32 frame_width, s32 frame_height,
                   vk::Image swapchain_image, vk::Extent2D window, bool stretch) {
    const vk::ImageSubresourceRange color_range{
        .aspectMask = vk::ImageAspectFlagBits::eColor,
        .baseMipLevel = 0,
        .levelCount = 1,
        .baseArrayLayer = 0,
        .layerCount = VK_REMAINING_ARRAY_LAYERS,
    };
    const vk::ClearColorValue black{std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f}};
    cmdbuf.clearColorImage(swapchain_image, vk::ImageLayout::eTransferDstOptimal, black, color_range);
    const vk::MemoryBarrier clear_done{
        .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
        .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
    };
    cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eTransfer,
                           vk::DependencyFlagBits::eByRegion, clear_done, {}, {});
    const s32 width = s32(window.width), height = s32(window.height);
    const TsrPicture::Area shown = stretch ? TsrPicture::Area{0, 0, width, height}
                                           : TsrPicture::Blit(frame_width, frame_height, width, height);
    cmdbuf.blitImage(frame, vk::ImageLayout::eTransferSrcOptimal, swapchain_image,
                     vk::ImageLayout::eTransferDstOptimal, MakeImageBlit(frame_width, frame_height, shown),
                     vk::Filter::eLinear);
}

} // namespace Vulkan
