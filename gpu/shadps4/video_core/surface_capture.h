// SPDX-License-Identifier: GPL-2.0-or-later
// A finished tiled render target on its way back to the guest memory the game's CPU code reads.
#pragma once

#include <vector>
#include "common/types.h"
#include "video_core/renderer_opengl/gl_detile.h"

namespace VideoCore {

/// The surface as the game's CPU detiler is about to read it.
struct CaptureRequest {
    VAddr address;
    AmdGpu::TileMode tile_mode;
    u32 width;
    u32 height;
    u32 pitch;
    u32 num_bits;
};

/// A guest image as the renderer knows it.
struct CaptureSurface {
    VAddr address{};
    u32 guest_size{};
    OpenGL::TilingParams tiling{};
    u32 width{};
    u32 height{};
    u32 pitch{};
    u32 tiled_height{};
    bool plain_color{}; ///< one uncompressed, single-sample 2D color image
};

struct CapturedImage {
    CaptureSurface surface;
    u32 linear_pitch{}; ///< in texels
    std::vector<u8> texels;
};

/// Whether `surface` holds, in the layout the request reads, every texel it reads.
bool CanServeCapture(const CaptureRequest& request, const CaptureSurface& surface);

/// The guest memory contents of the image; empty when it does not fit its own guest size.
std::vector<u8> TileCapturedImage(const CapturedImage& image);

/// A 16:9 surface that holds a picture of another shape: its original 16:9 part fills the surface instead, as it does in
/// the captures of the original game. Other surfaces stay as they are.
void KeepOriginalFraming(CapturedImage& image, u32 picture_width, u32 picture_height);

/// Whether no texel of a 32-bit image has any color, alpha aside.
bool IsBlack(const CapturedImage& image);

} // namespace VideoCore
