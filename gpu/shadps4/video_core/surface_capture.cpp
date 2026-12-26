// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstring>

#include "tsr_picture.h"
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

void KeepOriginalFraming(CapturedImage& image, u32 picture_width, u32 picture_height) {
    const u32 width = std::min(image.surface.width, image.linear_pitch), height = image.surface.height;
    const size_t texel_bytes = image.surface.tiling.num_bits / 8;
    const size_t row_bytes = size_t(image.linear_pitch) * texel_bytes;
    if (width == 0 || height == 0 || picture_width == 0 || picture_height == 0 || texel_bytes == 0 ||
        image.texels.size() < row_bytes * height || !TsrPicture::IsOriginal(float(width) / float(height))) {
        return;
    }
    const TsrPicture::Area original = TsrPicture::Original({0, 0, int(width), int(height)},
                                                           float(picture_width) / float(picture_height));
    if (original.width == int(width) && original.height == int(height)) {
        return;
    }
    const std::vector<u8> whole = image.texels;
    for (u32 y = 0; y < height; ++y) {
        const u8* const from = whole.data() + row_bytes * (u32(original.y) + (2 * y + 1) * u32(original.height) / (2 * height));
        u8* const to = image.texels.data() + row_bytes * y;
        for (u32 x = 0; x < width; ++x) {
            const u32 source = u32(original.x) + (2 * x + 1) * u32(original.width) / (2 * width);
            std::memcpy(to + x * texel_bytes, from + source * texel_bytes, texel_bytes);
        }
    }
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
