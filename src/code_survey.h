/* What a feature's own code finds in the image of a build it has no sites for. Only read: a survey never makes a
 * feature available for that build. */
#ifndef TSR_CODE_SURVEY_H
#define TSR_CODE_SURVEY_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "code_signature.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CODE_SURVEY_CHECKS 12
#define CODE_SURVEY_RANGES 96
#define CODE_SURVEY_POINTS 40
#define CODE_SURVEY_VALUES 4

typedef struct {
    const char *name;
    uint32_t expected, found;
    uint32_t offset; /* of the first one found */
} CodeCheck;

typedef struct {
    uint32_t offset, length;
} CodeRange;

/* One place the feature needs. */
typedef struct {
    const char *name;
    uint32_t expected; /* 0: code of this form has no such place */
    uint32_t found;
    uint32_t offset, length;
    const char *problem; /* what the feature's own check has against it */
    int unchecked;       /* the feature's own check does not look at it */
    const char *needs;   /* the place without which this one cannot be looked for */
    /* Of a place that is not there: where most of its code is, and a known build whose form of it is there once. */
    uint32_t near_offset, near_matching, near_fixed, near_places;
    const char *other_form;
    uint32_t other_offset;
    /* Of a place found without its bytes (src/code_shape.h): how, and from which other place. How well the structure agrees, how
     * well at most and how well the next best place does; alike_offset is the best one when it cannot be told apart. */
    const char *found_by, *found_from;
    uint32_t score, full_score, next_score, alike_offset;
} CodePoint;

typedef struct {
    const char *name;
    uint32_t value;
} CodeValue;

/* The known builds a survey may compare with, by key; NULL stands for all of them. */
typedef struct {
    const char *const *builds;
    size_t count;
} CodeReferences;

typedef struct {
    CodeCheck checks[CODE_SURVEY_CHECKS];
    size_t check_count;
    CodeRange ranges[CODE_SURVEY_RANGES]; /* the bytes the feature would replace */
    size_t range_count;
    char like[160];    /* the known builds whose code has the same form, by key */
    int validated;     /* the feature's own validator was run on the sites found */
    char problem[160]; /* why it refuses them; empty when it accepts them */
    CodePoint points[CODE_SURVEY_POINTS];
    size_t point_count;
    CodeValue values[CODE_SURVEY_VALUES]; /* what the feature reads out of the code */
    size_t value_count;
    const char *undecided; /* what the feature also needs and the code does not tell */
    /* Where a known build has points[point]; 0 when it has none. */
    uint32_t (*known)(const char *build, size_t point);
} CodeSurvey;

static inline int code_reference(const CodeReferences *references, const char *build) {
    if (!references) return 1;
    for (size_t i = 0; i < references->count; ++i)
        if (!strcmp(references->builds[i], build)) return 1;
    return 0;
}

static inline CodePoint *code_survey_point(CodeSurvey *survey, const char *name, uint32_t expected, uint32_t found, uint32_t offset,
                                           uint32_t length) {
    static CodePoint spare;
    CodePoint *point = survey->point_count < CODE_SURVEY_POINTS ? &survey->points[survey->point_count++] : &spare;
    memset(point, 0, sizeof(*point));
    point->name = name;
    point->expected = expected;
    point->found = found;
    point->offset = found ? offset : 0;
    point->length = length;
    return point;
}

/* For a place that is not there: where its code comes closest, if that is closer than what the point already has. */
static inline void code_survey_near(CodePoint *point, const uint8_t *image, uint64_t size, const short *signature, size_t length,
                                    uint32_t site) {
    enum { EXECUTABLE_REACH = 0xc00000 }; /* no known one has code or tables of its own behind it */
    if (!point->expected || point->found) return;
    uint32_t at, fixed, places;
    const uint32_t matching = code_signature_closest(image, size < EXECUTABLE_REACH ? size : EXECUTABLE_REACH, signature, length, &at,
                                                     &fixed, &places);
    if (!matching || (point->near_fixed && (uint64_t)matching * point->near_fixed <= (uint64_t)point->near_matching * fixed)) return;
    point->near_offset = at + site;
    point->near_matching = matching;
    point->near_fixed = fixed;
    point->near_places = places;
}

static inline void code_survey_value(CodeSurvey *survey, const char *name, uint32_t value) {
    const CodeValue entry = {name, value};
    if (survey->value_count < CODE_SURVEY_VALUES) survey->values[survey->value_count++] = entry;
}

static inline void code_survey_check(CodeSurvey *survey, const char *name, uint32_t expected, uint32_t found, uint32_t offset) {
    const CodeCheck check = {name, expected, found, offset};
    if (survey->check_count < CODE_SURVEY_CHECKS) survey->checks[survey->check_count++] = check;
}

static inline void code_survey_range(CodeSurvey *survey, uint32_t offset, uint32_t length) {
    const CodeRange range = {offset, length};
    if (survey->range_count < CODE_SURVEY_RANGES) survey->ranges[survey->range_count++] = range;
}

static inline void code_survey_like(CodeSurvey *survey, const char *build) {
    const size_t used = strlen(survey->like);
    snprintf(survey->like + used, sizeof(survey->like) - used, "%s%s", used ? ", " : "", build);
}

#ifdef __cplusplus
}
#endif

#endif
