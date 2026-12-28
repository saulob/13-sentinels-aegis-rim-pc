/* True Ultrawide and True Aspect Ratio: the game's cameras already follow the shape of the render target, but its interface,
 * screen copies, transitions and one camera limit are made for 16:9. These hooks keep the interface at its own proportions in
 * the middle and let everything that covers the screen reach the new edges. */
#ifndef TSR_WIDE_VIEW_H
#define TSR_WIDE_VIEW_H

#include <stddef.h>
#include <stdint.h>

#include "code_survey.h"
#include "guest_hook.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    WIDE_SITE_PROJECTION, /* a render pass gets its projection */
    WIDE_SITE_FILL,       /* a rectangle of one colour */
    WIDE_SITE_GRADIENT,   /* a rectangle with a colour at each corner */
    WIDE_SITE_PASSES,     /* the render passes of a frame are about to be recorded */
    WIDE_SITE_COPY_0,     /* the rendered scene drawn over the whole screen */
    WIDE_SITE_COPY_1,
    WIDE_SITE_COPY_2,
    WIDE_SITE_COPY_3,
    WIDE_SITE_COPY_4,
    WIDE_SITE_ART_0,      /* a 16:9 illustration */
    WIDE_SITE_ART_1,
    WIDE_SITE_ART_2,
    WIDE_SITE_MARKER,     /* whether a marker is on the screen */
    WIDE_SITE_LIMIT_FOV,  /* the tangent of half the field of view, for the camera's limits */
    WIDE_SITE_LIMIT_SHAPE, /* from here on, places that read a constant */
    WIDE_SITE_TILE_ROWS,
    WIDE_SITE_TILE_LOW,
    WIDE_SITE_TILE_HIGH,
    WIDE_SITE_TILE_COLUMNS,
    WIDE_SITE_TILE_TOP,
    WIDE_SITE_TILE_LEFT,
    WIDE_SITE_TILE_TEXTURE,
    WIDE_SITE_CLOUD_0,
    WIDE_SITE_CLOUD_1,
    WIDE_SITE_CLOUD_2,
    WIDE_SITE_CLOUD_3,
    WIDE_SITE_CLOUD_4,
    WIDE_SITE_CLOUD_5,
    WIDE_SITE_CLOUD_6,
    WIDE_SITE_CLOUD_7,
    WIDE_SITE_COUNT,
    WIDE_SITE_FIRST_CONSTANT = WIDE_SITE_LIMIT_SHAPE
} WideSite;

typedef enum { WIDE_VIEW_FOUND, WIDE_VIEW_UNKNOWN_BUILD, WIDE_VIEW_MISMATCH } WideViewLocate;

typedef struct {
    uint32_t offset; /* 0: the build has no such place */
    uint8_t length;
    uint8_t right;   /* the build's code is there, and nowhere else */
} WideSiteFound;

/* Where a build's render passes keep what the hooks read. */
typedef struct {
    uint32_t pass_size, viewport, frame, frame_size, frame_index, queue, first_world_pass;
} WideLayout;

const char *wide_site_name(WideSite site);
int wide_view_known(const char *build);
int wide_view_site_count(const char *build);
const WideLayout *wide_view_layout(const char *build);
/* The code around a site as hexadecimal bytes (?? is any byte), the site in [ ]. NULL when the build has none. */
const char *wide_site_code(const char *build, WideSite site);

/* The sites of a build key. They work together, so one that is not right makes the whole feature unavailable. */
WideViewLocate wide_view_locate(const uint8_t *image, uint64_t size, const char *build, WideSiteFound sites[WIDE_SITE_COUNT],
                                char *why, size_t why_size);

void wide_view_survey(const uint8_t *image, uint64_t size, CodeSurvey *survey);
/* The same against some of the known builds only. */
void wide_view_survey_with(const uint8_t *image, uint64_t size, const CodeReferences *references, CodeSurvey *survey);

size_t wide_view_stub_bytes(void);

/* Changes every site for a render target of this size, or none: 0 and the reason in `why` then. */
int wide_view_install(uint8_t *image, uint64_t size, uint64_t entry, const char *build, int width, int height, uint8_t *stubs,
                      size_t stubs_size, char *why, size_t why_size);

/* Puts the game's own code back. */
void wide_view_remove(uint8_t *image);

/* Told once a frame whether what lies outside the 16:9 picture is to be covered: menus, videos and illustrations have
 * nothing to show there. */
void wide_view_set_cover_handler(void (*handler)(int covered));

/* What the hooks work with, for a target of this size. */
void wide_view_configure(const WideLayout *layout, int width, int height);

void GUEST_HOOK_ABI wide_projection_hook(GuestRegs *regs);
void GUEST_HOOK_ABI wide_fill_hook(GuestRegs *regs);
void GUEST_HOOK_ABI wide_gradient_hook(GuestRegs *regs);
void GUEST_HOOK_ABI wide_passes_hook(GuestRegs *regs);
void GUEST_HOOK_ABI wide_copy_hook(GuestRegs *regs);
void GUEST_HOOK_ABI wide_art_hook(GuestRegs *regs);
void GUEST_HOOK_ABI wide_marker_hook(GuestRegs *regs);
void GUEST_HOOK_ABI wide_limit_hook(GuestRegs *regs);

#ifdef __cplusplus
}
#endif

#endif
