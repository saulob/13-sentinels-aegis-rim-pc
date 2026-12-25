/* What a feature's own code finds in the image of a build it has no sites for. Only read: a survey never makes a
 * feature available for that build. */
#ifndef TSR_CODE_SURVEY_H
#define TSR_CODE_SURVEY_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CODE_SURVEY_CHECKS 8
#define CODE_SURVEY_RANGES 96

typedef struct {
    const char *name;
    uint32_t expected, found;
    uint32_t offset; /* of the first one found */
} CodeCheck;

typedef struct {
    uint32_t offset, length;
} CodeRange;

typedef struct {
    CodeCheck checks[CODE_SURVEY_CHECKS];
    size_t check_count;
    CodeRange ranges[CODE_SURVEY_RANGES]; /* the bytes the feature would replace */
    size_t range_count;
    char like[160];    /* the known builds whose code has the same form, by key */
    int validated;     /* the feature's own validator was run on the sites found */
    char problem[160]; /* why it refuses them; empty when it accepts them */
} CodeSurvey;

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
