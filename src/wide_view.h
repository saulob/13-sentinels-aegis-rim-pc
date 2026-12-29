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
    WIDE_SITE_PASSES,     /* the game's render thread takes up the passes of a frame */
    WIDE_SITE_LAYER,      /* a layer of a sprite is about to be queued */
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
    uint32_t command_bounds;   /* in a sprite layer's drawing command */
    uint32_t command_resource; /* its sprite resource */
    uint32_t resource_file;    /* the sprite file in that */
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

/* Told once a frame the shape around the centre that has something to show, 0 when all of the target has; the rest is to be
 * covered. Pages of text and screens without a backdrop keep 16:9. */
void wide_view_set_cover_handler(void (*handler)(float kept));

/* Answers for the game's own mappings, so that checking a pointer of its structures needs no system call. */
typedef int (*WideMapped)(uintptr_t address, uint64_t size);
void wide_view_set_memory_map(WideMapped mapped);
/* Memory the graphics card reads like the game's own, and how often it was given some of it. Without it the title keeps 16:9. */
void wide_view_set_card_memory(void *(*take)(uint64_t size), uint64_t (*reads)(void));

typedef enum {
    WIDE_WORLD,
    WIDE_FLAT, /* a flat colour reaches the edges */
    WIDE_ILLUSTRATION,
    WIDE_ORIGINAL,
    WIDE_CLOSED, /* a panel of a scene change hides the whole 16:9 part behind black */
    WIDE_TITLE,  /* the title's painting, continued beside the 16:9 part */
    WIDE_COMPOSITIONS
} WideComposition;

typedef struct {
    WideComposition now;
    unsigned frames[WIDE_COMPOSITIONS], changes;
} WideCompositions;

const char *wide_composition_name(WideComposition composition);

/* The last textured layer over the whole canvas, in canvas units; `area` is the part of the texture its sprites show. */
typedef struct {
    float low[2], high[2], area_low[2], area_high[2];
    int texture, sprites, known; /* known: 0 when there was none */
} WidePicture;
WidePicture wide_view_picture(void);
/* That picture's source, size, place and scale in one line. */
void wide_view_picture_text(char *out, size_t size);

/* What the camera of the last perspective view shows: its width over its height, in times 16:9, and how often that changed. */
typedef struct {
    float expansion;
    unsigned changes;
} WideCamera;
WideCamera wide_view_camera(void);
WideCompositions wide_view_compositions(void);

typedef enum {
    WIDE_HOOK_PROJECTION,
    WIDE_HOOK_FILL,
    WIDE_HOOK_GRADIENT,
    WIDE_HOOK_PASSES,
    WIDE_HOOK_LAYER,
    WIDE_HOOK_COPY,
    WIDE_HOOK_ART,
    WIDE_HOOK_MARKER,
    WIDE_HOOK_LIMIT,
    WIDE_HOOKS
} WideHook;

/* What became of each call of the sprite layer hook. */
typedef enum {
    WIDE_LAYER_GROWN,
    WIDE_LAYER_NOT_CANVAS,
    WIDE_LAYER_INCOMPLETE, /* no command, sprite file, element or sprite yet */
    WIDE_LAYER_SMALL,
    WIDE_LAYER_PICTURE_KEPT, /* a picture over the whole canvas, left as the game has it */
    WIDE_LAYER_INVALID,      /* a pointer or a count that does not hold what it should; the game's own call goes on */
    WIDE_LAYER_OUTCOMES
} WideLayerOutcome;

/* Which of the game's structures did not hold what it should. */
typedef enum {
    WIDE_BAD_COMMAND,
    WIDE_BAD_RESOURCE,
    WIDE_BAD_FILE,
    WIDE_BAD_ELEMENT,
    WIDE_BAD_NUMBERS,
    WIDE_BAD_SPRITES,
    WIDE_BAD_COLOURS,
    WIDE_BAD_PASSES,
    WIDE_BAD_KINDS
} WideBad;

/* Since the hooks were set up. For render passes, applied counts the frames shown over the whole target. */
typedef struct {
    uint64_t calls[WIDE_HOOKS], applied[WIDE_HOOKS];
    uint64_t first_frame[WIDE_HOOKS]; /* render passes frames before the first call */
    uint64_t layers[WIDE_LAYER_OUTCOMES];
    uint64_t bad[WIDE_BAD_KINDS];
} WideHookCounts;

enum { WIDE_HOOK_TEXT = 1024, WIDE_PICTURE_TEXT = 512 };

WideHookCounts wide_view_hook_counts(void);
/* One line, safe for a fault handler: no locks and no memory of its own. */
void wide_view_hook_text(char *out, size_t size);

/* What the hooks work with, for a target of this size. */
void wide_view_configure(const WideLayout *layout, int width, int height);

void GUEST_HOOK_ABI wide_projection_hook(GuestRegs *regs);
void GUEST_HOOK_ABI wide_fill_hook(GuestRegs *regs);
void GUEST_HOOK_ABI wide_gradient_hook(GuestRegs *regs);
void GUEST_HOOK_ABI wide_passes_hook(GuestRegs *regs);
void GUEST_HOOK_ABI wide_layer_hook(GuestRegs *regs);
void GUEST_HOOK_ABI wide_copy_hook(GuestRegs *regs);
void GUEST_HOOK_ABI wide_art_hook(GuestRegs *regs);
void GUEST_HOOK_ABI wide_marker_hook(GuestRegs *regs);
void GUEST_HOOK_ABI wide_limit_hook(GuestRegs *regs);

#ifdef __cplusplus
}
#endif

#endif
