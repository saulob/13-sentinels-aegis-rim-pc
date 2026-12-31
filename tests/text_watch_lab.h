/* The tests of src/text_watch.c on the nine real images, and what a crash in them has to say. */
#ifndef TSR_TESTS_TEXT_WATCH_LAB_H
#define TSR_TESTS_TEXT_WATCH_LAB_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { WATCHED_BUILDS = 9 };

/* Every test on one build. */
void text_watch_lab_build(int which);
void text_watch_lab_unknown_images(void);

/* Each ends the process on USA 1.02: a table where USA 1.00 has it, and a text at no address given with the hooks on. They
 * return 0 when the image is not here. */
int text_watch_lab_wrong_table(void);
int text_watch_lab_wrong_text(void);

/* For a fault handler: the build, the step, the last one that ended, and the place `at` is in. */
void text_watch_lab_where(char *out, size_t size, uintptr_t at);
/* The hook a return address belongs to; 0 for any other address. */
int text_watch_lab_hook(char *out, size_t size, uintptr_t address);

/* Of the program that runs them. */
void text_watch_lab_check(int passed, int line, const char *what);
void text_watch_lab_skip(const char *why);

#ifdef __cplusplus
}
#endif

#endif
