/* The picture shapes the launcher offers and the size the game renders for one of them. */
#ifndef TSR_ASPECT_H
#define TSR_ASPECT_H

#include <stddef.h>

#include "tsr_resolution.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { TSR_ASPECT_NONE, TSR_ASPECT_WIDER, TSR_ASPECT_TALLER } TsrAspectKind;

typedef struct {
    int width, height;
} TsrSize;

#define TSR_ASPECT_SIZES 6

typedef struct {
    const char *key;  /* display_aspect in tsr.ini */
    const char *name; /* launcher label */
    int width, height; /* nominal shape; 0: the display's own */
    TsrSize sizes[TSR_ASPECT_SIZES]; /* common displays of the shape; ends at a 0 */
} TsrAspect;

#define TSR_ASPECT_COUNT 7
#define TSR_ASPECT_ORIGINAL 0
#define TSR_ASPECT_AUTOMATIC 1
extern const TsrAspect tsr_aspects[TSR_ASPECT_COUNT];

/* Index of the key, TSR_ASPECT_ORIGINAL when it is not listed. */
int tsr_aspect_index(const char *key);

/* Whether a shape is wider or taller than the game's 16:9 picture; NONE when it is 16:9. */
TsrAspectKind tsr_aspect_kind(int width, int height);

/* The shape of the picture for an aspect: the real one of the window (0 when it covers the display) or of the display when
 * it belongs to the aspect, such as 43:18 for 3440 x 1440, else the nominal one. *source names where it comes from. */
TsrSize tsr_aspect_shape(int aspect, TsrSize display, TsrSize window, const char **source);

typedef struct {
    int aspect;              /* index into tsr_aspects */
    int true_ultrawide;      /* the player's choices */
    int true_aspect_ratio;
} TsrViewChoice;

typedef struct {
    TsrAspectKind kind;      /* NONE: the original picture */
    TsrSize shape;           /* the shape that was asked for */
    TsrSize target;          /* the game's main render target */
    int pro_memory;          /* as TsrResolution's */
    int reduced;             /* the target was made smaller to stay inside the proven memory */
    const char *source;
    const char *reason;      /* why the picture stays the original one; empty otherwise */
} TsrView;

/* The render size for a choice at a render resolution: the same height for a wider picture and the same width for a taller
 * one, so what the original 16:9 picture shows keeps its size in the target. */
TsrView tsr_view_select(const TsrViewChoice *choice, const TsrResolution *resolution, TsrSize display, TsrSize window);

/* Whether a render target of this size stays inside what the game allocates for its own 4K picture and what every renderer
 * accepts. */
int tsr_render_target_fits(int width, int height);

/* The centred 16:9 part of a picture of this size. */
typedef struct {
    int x, y, width, height;
} TsrFrame;
TsrFrame tsr_original_frame(int width, int height);

#ifdef __cplusplus
}
#endif

#endif
