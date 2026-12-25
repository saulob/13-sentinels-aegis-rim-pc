#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int width, height;
    unsigned char *rgba; /* malloc */
} PngPicture;

int png_bridge_load(const char *path, PngPicture *picture);

#ifdef __cplusplus
}
#endif
