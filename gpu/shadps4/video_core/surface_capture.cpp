// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>

#include "video_core/surface_capture.h"

namespace VideoCore {

bool CanServeCapture(const CaptureRequest& request, const CaptureSurface& surface) {
    return surface.plain_color && surface.address == request.address &&
           surface.tiling.tile_mode == request.tile_mode &&
           surface.tiling.num_bits == request.num_bits && surface.pitch == request.pitch &&
           request.width != 0 && request.height != 0 && surface.width >= request.width &&
           surface.height >= request.height;
}

std::vector<u8> TileCapturedImage(const CapturedImage& image) {
    const auto& surface = image.surface;
    const size_t texel_bytes = surface.tiling.num_bits / 8;
    const u32 width = std::min({surface.width, surface.pitch, image.linear_pitch});
    const u32 height = std::min(surface.height, surface.tiled_height);
    const size_t tiled_bytes = size_t(surface.pitch) * surface.tiled_height * texel_bytes;
    if (width == 0 || height == 0 || texel_bytes == 0 || tiled_bytes > surface.guest_size ||
        image.texels.size() < size_t(image.linear_pitch) * height * texel_bytes) {
        return {};
    }
    std::vector<u8> tiled(surface.guest_size);
    const OpenGL::SurfaceTiler tiler{surface.tiling, surface.pitch, surface.tiled_height};
    tiler.Tile(image.texels.data(), image.linear_pitch, width, height, tiled.data(), tiled.size());
    return tiled;
}

bool IsBlack(const CapturedImage& image) {
    if (image.surface.tiling.num_bits != 32) {
        return false;
    }
    for (size_t i = 0; i + 4 <= image.texels.size(); i += 4) {
        if (image.texels[i] | image.texels[i + 1] | image.texels[i + 2]) {
            return false;
        }
    }
    return true;
}

} // namespace VideoCore
