/* Which texts the game asks its tables for, gives to a text element and sends to be drawn, and whether its queue took them.
 * A text in the queue may still be covered or outside of the picture. */
#ifndef TSR_TEXT_WATCH_H
#define TSR_TEXT_WATCH_H

#include <stddef.h>
#include <stdint.h>

#include "guest_hook.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    TEXT_WATCH_SITES = 3,
    TEXT_WATCH_MOST_LENGTH = 7,
    TEXT_WATCH_MOST_BYTES = 16384, /* a longer text of an element is not read */
    TEXT_WATCH_KEPT = 240,         /* of a text that is in no table */
    TEXT_WATCH_PROBES = 16         /* places looked at before a new entry is given up */
};

typedef struct TextWatchTable {
    uint32_t bytes, records; /* the two numbers of the table's head that tell it from the others */
    uint64_t *asked;         /* a bit for each record, set with atomic operations */
} TextWatchTable;

/* The frame and the scene (TextWatchList.scene) of the first and the last time. */
typedef struct TextWatchTimes {
    uint32_t first_frame, last_frame;
    uint16_t first_scene, last_scene;
} TextWatchTimes;

/* `clear`: drawn wholly transparent; `dropped`: any other drawn one that the game left out of its queue, as in a frame it skips. */
typedef struct TextWatchSeen {
    uint32_t given, drawn, clear, dropped;
    uint32_t presented; /* 1: a frame was presented after it was in the queue and before it was seen again */
    TextWatchTimes when;
} TextWatchSeen;

typedef struct TextWatchContent {
    uint64_t hash;  /* text_watch_hash, 0: a free place. Never changes while the game runs */
    uint32_t seen;  /* 1 + its place in TextWatchList.seen, 0 for a text that was never given nor drawn */
    uint32_t owner; /* of the reader of the list; the hooks leave it alone */
} TextWatchContent;

/* A text of no table: made by the game, or in its code. The copy stays in memory. */
typedef struct TextWatchStranger {
    uint64_t hash; /* 0: free; claimed by an exchange */
    uint32_t ready, length;
    TextWatchSeen seen;
    char text[TEXT_WATCH_KEPT];
} TextWatchStranger;

/* Requests of a table that is not in the list, by the table and the code that asked. */
typedef struct TextWatchRequest {
    uint64_t key; /* 0: free */
    uint32_t bytes, records, caller; /* `caller` is an offset in the image, 0 when it is outside */
    uint32_t count, empty, first_record, last_record;
    TextWatchTimes when;
} TextWatchRequest;

typedef struct TextWatchCounts {
    uint64_t asked, given, drawn, clear, dropped; /* every time, repeats too */
    uint64_t unknown_asked;
    uint64_t without_letters;  /* times a text of no table had only numbers and marks */
    uint64_t unreadable;       /* elements that do not look as they are known */
    uint64_t strangers_lost, requests_lost, seen_lost; /* no room */
    uint32_t seen_used;
} TextWatchCounts;

/* Read by the game's threads: it and all it points to stay where they are until the process ends. The counts of strangers,
 * requests and heads are powers of two. */
typedef struct TextWatchList {
    const TextWatchTable *tables;
    size_t count;
    const uint16_t *heads; /* 1 + a table's number, from text_watch_head on */
    size_t head_places;
    TextWatchContent *contents;
    size_t content_places;
    TextWatchSeen *seen; /* in the order they were first seen */
    size_t seen_places;
    TextWatchStranger *strangers;
    size_t stranger_places;
    TextWatchRequest *requests;
    size_t request_places;
    TextWatchCounts *counts;
    const uint32_t *scene;
} TextWatchList;

typedef struct TextWatchSite {
    const char *name;
    uint32_t offset;
    uint8_t length;
} TextWatchSite;

/* Never 0. A space and a line break are the same: the game turns one into the other to wrap a text. */
#define TEXT_WATCH_HASH_START UINT64_C(0xcbf29ce484222325)
static inline uint64_t text_watch_hash_byte(uint64_t hash, uint8_t byte) { return (hash ^ (byte == '\n' ? ' ' : byte)) * UINT64_C(0x100000001b3); }
static inline uint64_t text_watch_hash_end(uint64_t hash) {
    hash ^= hash >> 32;
    return hash ? hash : 1;
}
static inline uint64_t text_watch_hash(const char *text, size_t length) {
    uint64_t hash = TEXT_WATCH_HASH_START;
    for (size_t i = 0; i < length; ++i) hash = text_watch_hash_byte(hash, (uint8_t)text[i]);
    return text_watch_hash_end(hash);
}

static inline size_t text_watch_place(uint64_t hash, size_t places) { return (size_t)((hash & 0xffffffffu) * places >> 32); }
static inline size_t text_watch_head(uint32_t bytes, uint32_t records) { return (size_t)((bytes * 0x9e3779b1u ^ records) * 0x85ebca6bu >> 16); }

/* Fills `sites` when the build is known and every place has the known code. */
int text_watch_locate(const uint8_t *image, uint64_t size, const char *build, TextWatchSite sites[TEXT_WATCH_SITES]);
size_t text_watch_stub_bytes(void);
/* All sites or none. */
int text_watch_install(uint8_t *image, uint64_t size, uint64_t entry, const char *build, uint8_t *stubs, size_t stubs_size,
                       const TextWatchList *list);
/* NULL stops the watching and leaves the hooks. */
void text_watch_use(const TextWatchList *list);
/* The count of presented frames; NULL: every frame is 0. */
void text_watch_count_frames(const uint64_t *frames);

#ifdef __cplusplus
}
#endif

#endif
