/* Japanese Menu Buttons: the game takes its Confirm and Cancel buttons, and the prompts that show them, from the
 * system's enter button setting. The option only answers that setting; this checks that the running code follows it. */
#ifndef TSR_MENU_BUTTONS_H
#define TSR_MENU_BUTTONS_H

#include <stddef.h>
#include <stdint.h>

#include "code_survey.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MENU_BUTTONS_FOUND,
    MENU_BUTTONS_UNKNOWN_BUILD,
    MENU_BUTTONS_MISMATCH
} MenuButtonsLocate;

/* Image offsets of the code that reads the setting and the code that follows it. */
typedef struct {
    uint32_t query;    /* asks the system for the enter button */
    uint32_t layout;   /* "Circle does not confirm" */
    uint32_t setup;    /* assigns the buttons of Confirm and Cancel */
    uint32_t defaults; /* Confirm and Cancel in the default key table */
    uint32_t picker;   /* chooses the icon of a prompt */
    uint32_t icons;    /* its Confirm case; the Cancel case follows */
} MenuButtonsSites;

/* The sites of a build key ("CUSA19610-1.00"); on a mismatch `why` names the check that failed. */
MenuButtonsLocate menu_buttons_locate(const uint8_t *image, uint64_t size, const char *build, MenuButtonsSites *sites,
                                      char *why, size_t why_size);

/* Looks for the same code in the image of any build. */
void menu_buttons_survey(const uint8_t *image, uint64_t size, CodeSurvey *survey);
/* The same against some of the known builds only. */
void menu_buttons_survey_with(const uint8_t *image, uint64_t size, const CodeReferences *references, CodeSurvey *survey);

/* 1 when Circle confirms in this run: `wanted`, and the build is a verified one. Prints which layout runs and why. */
int menu_buttons_select(const uint8_t *image, uint64_t size, const char *build, int wanted);

#ifdef __cplusplus
}
#endif

#endif
