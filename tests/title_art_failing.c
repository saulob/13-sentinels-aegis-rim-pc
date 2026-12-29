/* title_art.c once more under other names, with an allocator that fails when its count is used up. Memory for the graphics card
 * counts as well. */
#include <stdlib.h>

extern int failing_title_art_allow;
int failing_title_art_allow;

static void *counted_calloc(size_t count, size_t size) { return failing_title_art_allow-- > 0 ? calloc(count, size) : NULL; }
static void *counted_malloc(size_t size) { return failing_title_art_allow-- > 0 ? malloc(size) : NULL; }

#define calloc counted_calloc
#define malloc counted_malloc
#define title_art_show failing_title_art_show
#define title_art_report failing_title_art_report
#define title_art_cost failing_title_art_cost
#define title_art_section failing_title_art_section
#define title_art_reset failing_title_art_reset
#include "../src/title_art.c"
