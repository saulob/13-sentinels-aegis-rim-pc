#ifndef TSR_TITLE_ART_H
#define TSR_TITLE_ART_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The title's painting and rubble end where a 16:9 picture does. For a wider one, the title's sprite layout in memory gets
 * more of them beyond those ends, laid out of parts of its own textures and under what it has. Its petals fade beside 16:9.
 * No file is written. */
typedef int (*TitleArtReadable)(const void *start, uint64_t size);

/* The game hands the tables of a layout to the graphics card as they are, by 40-bit addresses. */
typedef struct {
    TitleArtReadable readable; /* by the processor */
    TitleArtReadable drawable; /* by the graphics card */
    void *(*take)(uint64_t size); /* drawable memory, never given back; NULL when there is none */
    uint64_t (*reads)(void); /* how often the graphics card was given some of it; NULL: not known */
} TitleArtMemory;

typedef enum {
    TITLE_ART_OTHER,   /* not the title's painting, or a picture no wider than 16:9 */
    TITLE_ART_SHOWN,   /* the title's painting, continued beside the 16:9 part */
    TITLE_ART_REFUSED, /* the title's painting in a layout that is left, or put back, as it was */
} TitleArtResult;

typedef struct {
    int painting, foreground, elements; /* sprites added, and elements that got some */
    int particles;                      /* keyframes that fade a petal, -1 when there was no memory to find them */
    uint32_t sprites, extended;         /* sprites of the layout before and after */
    int confirmed;                      /* the graphics card was given the added tables since */
    const char *refusal;                /* why the layout was left as it is, NULL otherwise */
} TitleArtReport;

/* What the layouts continued so far took. */
typedef struct {
    int made, reused;
    size_t bytes;
} TitleArtCost;

/* `element` of the sprite file `file` is about to be drawn into a canvas `canvas_width` units wide. Render thread. */
TitleArtResult title_art_show(uint8_t *file, const uint8_t *element, int canvas_width, const TitleArtMemory *memory);
TitleArtReport title_art_report(void);
TitleArtCost title_art_cost(void);

/* The section of the layout `table` is this module's copy of, with its size, or -1. Any thread. */
int title_art_section(const void *table, uint64_t *bytes);

/* Tests only: forgets the copies. No layout may still point at them. */
void title_art_reset(void);

#ifdef __cplusplus
}
#endif

#endif
