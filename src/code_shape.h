/* Places of known code looked for by what the code does, not by its bytes: instructions are compared as an operation and
 * the offset or number it uses, so that other registers, another order or an extra instruction do not hide a place. What is
 * found is evidence for a diagnosis and never a site to change. */
#ifndef TSR_CODE_SHAPE_H
#define TSR_CODE_SHAPE_H

#include <stddef.h>
#include <stdint.h>

#include "code_survey.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Code as src/code_signature.h has it, and where in it the place is. */
typedef struct {
    const short *code; /* NULL: this form has no such place, or may not be used */
    size_t length, site;
} CodeShape;

typedef enum {
    CODE_FOUND_NOT,
    CODE_FOUND_EXACT,     /* by its bytes */
    CODE_FOUND_NEAR,      /* by its structure, beside a place that was found before */
    CODE_FOUND_STRUCTURE, /* by its structure, in the whole code */
    CODE_FOUND_RELATION,  /* by what calls it, what it calls or the only constant it can read */
    CODE_FOUND_CLOSED     /* there more than once: not looked for by structure */
} CodeFound;

typedef struct {
    CodeFound how;
    uint32_t at;
    unsigned beside; /* CODE_FOUND_NEAR and CODE_FOUND_RELATION: which place */
    /* How well the structure agrees, how well at most, and how well the next best place does. Kept for a place that is
     * refused too, with `at` 0 and `alike` where it would have been. */
    uint32_t score, full, next, alike;
} CodeShapePlace;

typedef struct {
    size_t forms, sites, places; /* the places after `sites` are only learned, never looked for */
    const CodeShape *shapes;     /* [form * sites + site] */
    size_t builds;
    uint32_t (*known)(const void *context, size_t build, size_t place); /* where a build that may be compared with has it, 0 for nowhere */
    void *context;
    /* Both may be NULL. `learn` sees the places before every round and adds what they tell. */
    void (*learn)(void *context, CodeShapePlace *places);
    int (*fits)(const void *context, size_t site, uint32_t at);
    /* The function the site calls, 0 when it is not known or calls none. NULL: no site calls one. */
    uint32_t (*callee)(const void *context, size_t site);
    /* Which call of that function the site is, counted from 1 through the image, and the place that says so; 0 when nothing does. */
    unsigned (*call_number)(const void *context, const CodeShapePlace *places, size_t site, unsigned *beside);
    /* Whether `fits` alone names the site when a single instruction beside a place found before passes it. */
    int (*fits_alone)(const void *context, size_t site);
} CodeShapeSearch;

/* Fills the places that are CODE_FOUND_NOT and can be told apart from every other place. */
void code_shape_find(const uint8_t *image, uint64_t size, const CodeShapeSearch *search, CodeShapePlace *places);

/* The bytes of the instruction there, 0 when it is none. */
uint32_t code_shape_length(const uint8_t *image, uint64_t size, uint32_t at);

/* The function a five byte call at `at` calls, 0 when there is no such call. */
uint32_t code_call_target(const uint8_t *image, uint64_t size, uint64_t at);

/* The next call of `function` at or after `from`; UINT64_MAX when there is none. */
uint64_t code_next_call(const uint8_t *image, uint64_t size, uint32_t function, uint64_t from);

/* Whether a direct jump or call anywhere in the code leads into the bytes behind the first one of a range. */
void code_shape_entered(const uint8_t *image, uint64_t size, const CodeRange *ranges, size_t count, uint8_t *entered);

/* Tells the survey how a place was found, or why what looks like it was not taken. */
void code_survey_found(CodePoint *point, const uint8_t *image, uint64_t size, const CodeShapePlace *place, const char *beside);

#ifdef __cplusplus
}
#endif

#endif
