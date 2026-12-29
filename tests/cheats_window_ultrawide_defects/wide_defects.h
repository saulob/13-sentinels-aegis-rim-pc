/* One defect at a time in the wider picture, for tsr-ultrawide-scenes-counterproofs alone. wide_view.c of this folder compiles
 * the port's own file as it is and puts these between the game's code and its hooks. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    WIDE_SOUND,
    WIDE_WRONG_QUEUE,      /* where the earlier builds were read before */
    WIDE_VIEWPORT_169,
    WIDE_SCISSOR_169,
    WIDE_NEVER_COVERED,
    WIDE_CAMERA_LIMIT_169,
    WIDE_STRETCHED,
    WIDE_HUD_STRETCHED,
    WIDE_ZOOM_ALL,
    WIDE_HUD_ZOOMED,
    WIDE_PICTURE_ZOOM_084, /* session 084: a picture over the whole canvas enlarged until it fills the width */
    WIDE_PICTURE_ZOOM_136,
    WIDE_MARKERS_169,
    WIDE_FADE_169,
    WIDE_FRAME_169,
    WIDE_WRONG_PLACE,
    WIDE_CHANGES_169,
    WIDE_KEYFRAME_AS_FILE,  /* session 083: a neighbouring element taken for the sprite file */
    WIDE_NO_PASSES_YET,     /* the list of passes used before there is one */
    WIDE_KEEPS_FIRST_FRAME, /* what the first frame showed is told for every one after it */
    WIDE_KEEPS_TITLE,       /* every frame after the title's still counts as the title */
    WIDE_NEVER_RECORDED,    /* the hook in a function nothing calls */
    WIDE_OTHER_BAD_POINTER, /* no pointer as well, but not the one of session 083 */
    WIDE_OPACITY_OF_NEIGHBOUR, /* read one byte further in the command */
    WIDE_OLD_SHAPE,         /* the hooks go on working for the first size */
    WIDE_PICTURE_CUT_TOP,
    WIDE_PICTURE_CUT_BOTTOM,
    WIDE_PICTURE_SHRUNK,
    WIDE_FLAT_TWICE,
    WIDE_PANEL_OPEN,        /* the sides are left open while a black panel hides the 16:9 part */
    WIDE_LIGHT_169,         /* flat pieces along one side end where 16:9 does */
    WIDE_LIGHT_FROM_MIDDLE, /* and are resized around the middle of the picture */
    WIDE_VERTICAL_FOV,      /* the world taller: another vertical field of view */
    WIDE_CAMERA_MOVED,      /* the camera closer to the world */
    WIDE_PRESENTER_STRETCH, /* the 16:9 view of the world pulled over the whole width */
    WIDE_UNCHECKED_READS,   /* every pointer taken for one that can be read */
    WIDE_UV_CROP,           /* a picture's sprite pointed at another part of its texture */
    WIDE_COPY_CROP          /* a screen copy enlarged down as much as across */
} WideDefect;

extern WideDefect wide_defect;

#ifdef __cplusplus
}
#endif
