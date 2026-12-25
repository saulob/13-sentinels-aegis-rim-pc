// The save list's PNG decoder (gpu/shim/tsr_png.cpp) for C tests.
#include <cstdlib>
#include <cstring>

#include "png_bridge.h"
#include "tsr_png.h"

extern "C" int png_bridge_load(const char* path, PngPicture* picture) {
    TsrPng::Image image;
    *picture = {};
    if (!TsrPng::LoadRgba(path, image)) return 0;
    picture->width = image.width;
    picture->height = image.height;
    picture->rgba = static_cast<unsigned char*>(std::malloc(image.rgba.size()));
    if (!picture->rgba) return 0;
    std::memcpy(picture->rgba, image.rgba.data(), image.rgba.size());
    return 1;
}
