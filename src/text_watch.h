/* Which records of its text tables the game asks for, and which it gives to a text element of its own. Whether the player
 * saw one is not known here. */
#ifndef TSR_TEXT_WATCH_H
#define TSR_TEXT_WATCH_H

#include <stddef.h>
#include <stdint.h>

#include "guest_hook.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct TextWatchTable {
    uint32_t bytes, records; /* the two numbers of the table's head that tell it from the others */
    uint64_t *asked, *given; /* a bit for each record, set with atomic operations */
} TextWatchTable;

/* Read by the game's threads: it and all it points to stay as they are until the process ends. */
typedef struct TextWatchList {
    const TextWatchTable *tables;
    size_t count;
    uint64_t *unknown; /* requests of a table that is not in the list */
} TextWatchList;

enum { TEXT_WATCH_ASKED = 3, TEXT_WATCH_SITES = 10, TEXT_WATCH_LENGTH = 5 }; /* the first sites only ask */

/* Fills `sites` when the build is known and every place has the known code. */
int text_watch_locate(const uint8_t *image, uint64_t size, const char *build, uint32_t sites[TEXT_WATCH_SITES]);
size_t text_watch_stub_bytes(void);
/* All sites or none. */
int text_watch_install(uint8_t *image, uint64_t size, uint64_t entry, const char *build, uint8_t *stubs, size_t stubs_size,
                       const TextWatchList *list);
/* NULL stops the watching and leaves the hooks. */
void text_watch_use(const TextWatchList *list);

#ifdef __cplusplus
}
#endif

#endif
