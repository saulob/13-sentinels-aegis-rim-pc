#include "text_watch.h"

#include <stdio.h>
#include <string.h>

/* Built with -mgeneral-regs-only: the stubs save xmm0-7 only, and the drawing code uses the others. */

typedef struct {
    const char *build;
    uint32_t ask, give, draw; /* `ask` is in the function that every screen takes its texts from */
    uint32_t queue;           /* where the queue writes itself into what it takes, at QUEUED_IN */
    uint8_t draw_code;        /* of kDraw */
    uint8_t alpha;            /* where an element has it, after ALPHA_FROM */
} BuildSites;

enum { ALPHA_FROM = 0x100, ELEMENT_CHARS = 0x10, ELEMENT_LENGTH = 0x20, ELEMENT_ROOM = 0x28, IN_PLACE = 16, QUEUED_IN = 0x68 };

/* By code key: Europe has the USA's code. */
static const BuildSites kBuilds[] = {
    {"CUSA19610-1.00", 0x66e563, 0x66f620, 0x674eb4, 0x67da8f, 0, 7},
    {"CUSA19610-1.01", 0x6707a3, 0x671860, 0x6770f4, 0x67fd1f, 0, 7},
    {"CUSA19610-1.02", 0x5a6d42, 0x5a7eb0, 0x5aeaca, 0x5b95e6, 0, 7},
    {"CUSA10602-1.00", 0x6017d3, 0x602900, 0x607cbd, 0x610630, 2, 0xf},
    {"CUSA10602-1.03", 0x66eba3, 0x66fc80, 0x67558c, 0x67e1bf, 1, 7},
    {"CUSA10602-1.04", 0x5a4fd2, 0x5a6140, 0x5acd5a, 0x5b7876, 0, 7},
    {"CUSA18093-1.00", 0x6740c3, 0x6751f0, 0x67a5ad, 0x682f20, 2, 7},
};

typedef enum { IN_RBX, IN_R12, IN_R13 } ElementRegister;

/* The end of the drawing function: element->vtable[..](element, what was queued for the graphics card). */
static const struct {
    uint8_t length, whole; /* the replaced instructions, and all that is compared */
    uint8_t code[14];
    ElementRegister element;
} kDraw[] = {
    {6, 12, {0x48, 0x8b, 0x03, 0x48, 0x89, 0xdf, 0x4c, 0x89, 0xe6, 0xff, 0x50, 0x48}, IN_RBX},
    {7, 13, {0x49, 0x8b, 0x04, 0x24, 0x4c, 0x89, 0xe7, 0x4c, 0x89, 0xee, 0xff, 0x50, 0x48}, IN_R12},
    {6, 9, {0x4c, 0x89, 0xef, 0x4c, 0x89, 0xe6, 0xff, 0x50, 0x40}, IN_R13},
};
static const uint8_t kAsk[] = {0x48, 0x8b, 0x44, 0xc8, 0x20}; /* mov rax, [rax + rcx * 8 + 0x20]: the table, a record in it */
static const uint8_t kQueue[] = {0x4c, 0x89, 0x73, QUEUED_IN};                    /* mov [rbx + QUEUED_IN], r14 */
static const uint8_t kGive[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56}; /* entry: rdi the element, rsi its text */
enum { BEFORE_ASK = 8, GIVE_LENGTH = 6, TABLE_HEAD = 0x20 };

static const TextWatchList *watched;
static const uint64_t *presented;
static uint64_t image_from, image_bytes;
static uint32_t element_alpha;
static ElementRegister drawn_in;

static void add(uint32_t *count) { __atomic_fetch_add(count, 1, __ATOMIC_RELAXED); }
static void add_wide(uint64_t *count) { __atomic_fetch_add(count, 1, __ATOMIC_RELAXED); }

/* `first` when this is the first time; two threads at once may both be. */
static void note_time(TextWatchTimes *when, const TextWatchList *list, int first) {
    const uint64_t *const frames = __atomic_load_n(&presented, __ATOMIC_ACQUIRE);
    const uint32_t frame = frames ? (uint32_t)__atomic_load_n(frames, __ATOMIC_RELAXED) : 0;
    const uint16_t scene = (uint16_t)__atomic_load_n(list->scene, __ATOMIC_RELAXED);
    if (first) {
        __atomic_store_n(&when->first_frame, frame, __ATOMIC_RELAXED);
        __atomic_store_n(&when->first_scene, scene, __ATOMIC_RELAXED);
    }
    if (__atomic_load_n(&when->last_frame, __ATOMIC_RELAXED) != frame) __atomic_store_n(&when->last_frame, frame, __ATOMIC_RELAXED);
    if (__atomic_load_n(&when->last_scene, __ATOMIC_RELAXED) != scene) __atomic_store_n(&when->last_scene, scene, __ATOMIC_RELAXED);
}

typedef enum { GIVEN, DRAWN, DRAWN_CLEAR, DROPPED } Step;

static void note_presented(TextWatchSeen *seen) {
    const uint64_t *const frames = __atomic_load_n(&presented, __ATOMIC_ACQUIRE);
    const uint32_t left_out = __atomic_load_n(&seen->clear, __ATOMIC_RELAXED) + __atomic_load_n(&seen->dropped, __ATOMIC_RELAXED);
    if (!frames || __atomic_load_n(&seen->presented, __ATOMIC_RELAXED) || __atomic_load_n(&seen->drawn, __ATOMIC_RELAXED) <= left_out) return;
    if (__atomic_load_n(&seen->when.last_frame, __ATOMIC_RELAXED) != (uint32_t)__atomic_load_n(frames, __ATOMIC_RELAXED)) __atomic_store_n(&seen->presented, 1, __ATOMIC_RELAXED);
}

static void count_step(TextWatchSeen *seen, const TextWatchList *list, Step step) {
    const int first = !__atomic_load_n(&seen->given, __ATOMIC_RELAXED) && !__atomic_load_n(&seen->drawn, __ATOMIC_RELAXED);
    note_presented(seen);
    if (step == DRAWN_CLEAR) add(&seen->clear);
    if (step == DROPPED) add(&seen->dropped);
    add(step == GIVEN ? &seen->given : &seen->drawn);
    note_time(&seen->when, list, first);
}

/* The place of a key, taken for it when it is new; NULL when there is no room near its own place. */
static uint64_t *place_of(uint8_t *places, size_t stride, size_t count, uint64_t key, int *is_new) {
    for (size_t i = 0; i < TEXT_WATCH_PROBES && i < count; ++i) {
        uint64_t *const held = (uint64_t *)(void *)(places + ((key + i) & (count - 1)) * stride);
        uint64_t found = __atomic_load_n(held, __ATOMIC_ACQUIRE);
        *is_new = !found && __atomic_compare_exchange_n(held, &found, key, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
        if (*is_new || found == key) return held;
    }
    return NULL;
}

static void note_stranger(const TextWatchList *list, uint64_t hash, const char *text, size_t length, Step step) {
    int is_new = 0;
    TextWatchStranger *const stranger = (TextWatchStranger *)(void *)place_of((uint8_t *)list->strangers, sizeof(*list->strangers), list->stranger_places, hash, &is_new);
    if (!stranger) {
        add_wide(&list->counts->strangers_lost);
        return;
    }
    if (is_new) {
        const size_t kept = length < TEXT_WATCH_KEPT - 1 ? length : TEXT_WATCH_KEPT - 1;
        for (size_t i = 0; i < kept; ++i) stranger->text[i] = text[i];
        stranger->length = (uint32_t)length;
        __atomic_store_n(&stranger->ready, 1, __ATOMIC_RELEASE);
    }
    count_step(&stranger->seen, list, step);
}

/* What is noted of a known text, begun the first time; of two threads at once one wastes a place. */
static TextWatchSeen *seen_of(const TextWatchList *list, TextWatchContent *content) {
    uint32_t place = __atomic_load_n(&content->seen, __ATOMIC_ACQUIRE);
    if (place) return &list->seen[place - 1];
    if (__atomic_load_n(&list->counts->seen_used, __ATOMIC_RELAXED) >= list->seen_places) return NULL;
    const uint32_t mine = __atomic_fetch_add(&list->counts->seen_used, 1, __ATOMIC_RELAXED);
    if (mine >= list->seen_places) return NULL;
    if (__atomic_compare_exchange_n(&content->seen, &place, mine + 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) place = mine + 1;
    return &list->seen[place - 1];
}

static void note_text(const TextWatchList *list, const char *text, size_t length, uint64_t hash, int letters, Step step) {
    add_wide(step == GIVEN ? &list->counts->given : &list->counts->drawn);
    if (step == DRAWN_CLEAR) add_wide(&list->counts->clear);
    if (step == DROPPED) add_wide(&list->counts->dropped);
    size_t at = text_watch_place(hash, list->content_places);
    for (size_t i = 0; i < list->content_places && list->contents[at].hash; ++i, at = at + 1 == list->content_places ? 0 : at + 1) {
        if (list->contents[at].hash != hash) continue;
        TextWatchSeen *const seen = seen_of(list, &list->contents[at]);
        if (seen) count_step(seen, list, step);
        else add_wide(&list->counts->seen_lost);
        return;
    }
    if (letters) note_stranger(list, hash, text, length, step);
    else add_wide(&list->counts->without_letters);
}

static int is_letter(uint8_t byte) { return byte >= 0x80 || (uint8_t)((byte | 0x20) - 'a') < 26; }

/* The text ends at a zero byte, or at `most` when its length is known. */
static void read_text(const TextWatchList *list, const char *text, size_t most, Step step) {
    uint64_t hash = TEXT_WATCH_HASH_START;
    int letters = 0;
    size_t length = 0;
    for (; length < most && text[length]; ++length) {
        hash = text_watch_hash_byte(hash, (uint8_t)text[length]);
        letters |= is_letter((uint8_t)text[length]);
    }
    if (length == TEXT_WATCH_MOST_BYTES) add_wide(&list->counts->unreadable);
    else if (length) note_text(list, text, length, text_watch_hash_end(hash), letters, step);
}

static uint32_t word(const uint8_t *at) { return *(const uint32_t *)(const void *)at; }

/* A record is only read where the table says it has its texts. */
static int is_empty(const uint8_t *table, uint32_t bytes, uint32_t record) {
    const uint64_t text = *(const uint64_t *)(const void *)(table + TABLE_HEAD + (uint64_t)record * 8), from = (uint64_t)(uintptr_t)table;
    return text >= from + TABLE_HEAD && text - from < (uint64_t)bytes + TABLE_HEAD && !*(const uint8_t *)(uintptr_t)text;
}

static void note_unknown(const TextWatchList *list, const GuestRegs *regs, const uint8_t *table, uint32_t bytes, uint32_t records, uint32_t record) {
    add_wide(&list->counts->unknown_asked);
    const uint64_t back = *(const uint64_t *)(const void *)(regs + 1) - image_from; /* the function has pushed nothing */
    const uint32_t caller = back < image_bytes ? (uint32_t)back : 0;
    const uint64_t mixed = (((uint64_t)bytes << 32 | records) * 0x9e3779b97f4a7c15u ^ caller) * 0x9e3779b97f4a7c15u, key = mixed ^ (mixed >> 32);
    int is_new = 0;
    TextWatchRequest *const request = (TextWatchRequest *)(void *)place_of((uint8_t *)list->requests, sizeof(*list->requests), list->request_places, key ? key : 1, &is_new);
    if (!request) {
        add_wide(&list->counts->requests_lost);
        return;
    }
    if (is_new) {
        request->first_record = record;
        request->caller = caller;
        request->records = records;
        __atomic_store_n(&request->bytes, bytes, __ATOMIC_RELEASE);
    }
    add(&request->count);
    if (is_empty(table, bytes, record)) add(&request->empty);
    __atomic_store_n(&request->last_record, record, __ATOMIC_RELAXED);
    note_time(&request->when, list, is_new);
}

static void GUEST_HOOK_ABI on_ask(GuestRegs *regs) {
    const TextWatchList *const list = __atomic_load_n(&watched, __ATOMIC_ACQUIRE);
    if (!list) return;
    const uint8_t *const table = (const uint8_t *)(uintptr_t)regs->rax;
    const uint32_t record = (uint32_t)regs->rcx, bytes = word(table + 4), records = word(table + 0x14);
    add_wide(&list->counts->asked);
    for (size_t at = text_watch_head(bytes, records), i = 0; i < list->head_places; ++i, ++at) {
        const uint16_t number = list->heads[at & (list->head_places - 1)];
        if (!number) break;
        const TextWatchTable *const known = &list->tables[number - 1];
        if (known->bytes != bytes || known->records != records || record >= records) continue;
        uint64_t *const bits = &known->asked[record / 64];
        const uint64_t bit = (uint64_t)1 << record % 64;
        if (!(__atomic_load_n(bits, __ATOMIC_RELAXED) & bit)) __atomic_fetch_or(bits, bit, __ATOMIC_RELAXED);
        return;
    }
    note_unknown(list, regs, table, bytes, records, record);
}

static void GUEST_HOOK_ABI on_give(GuestRegs *regs) {
    const TextWatchList *const list = __atomic_load_n(&watched, __ATOMIC_ACQUIRE);
    if (list && regs->rsi) read_text(list, (const char *)(uintptr_t)regs->rsi, TEXT_WATCH_MOST_BYTES, GIVEN);
}

static void GUEST_HOOK_ABI on_draw(GuestRegs *regs) {
    const TextWatchList *const list = __atomic_load_n(&watched, __ATOMIC_ACQUIRE);
    if (!list) return;
    const uint8_t *const element = (const uint8_t *)(uintptr_t)(drawn_in == IN_RBX ? regs->rbx : drawn_in == IN_R12 ? regs->r12 : regs->r13);
    const uint8_t *const made = (const uint8_t *)(uintptr_t)(drawn_in == IN_R12 ? regs->r13 : regs->r12); /* for the queue, which writes itself into it */
    const uint64_t length = *(const uint64_t *)(const void *)(element + ELEMENT_LENGTH), room = *(const uint64_t *)(const void *)(element + ELEMENT_ROOM);
    const char *const text = room < IN_PLACE ? (const char *)element + ELEMENT_CHARS : *(const char *const *)(const void *)(element + ELEMENT_CHARS);
    if (length > room || length >= TEXT_WATCH_MOST_BYTES || room >> 32 || room < IN_PLACE - 1 || (uintptr_t)text < 0x10000) {
        add_wide(&list->counts->unreadable);
        return;
    }
    const int is_queued = made && *(const uint64_t *)(const void *)(made + QUEUED_IN);
    read_text(list, text, (size_t)length, !element[element_alpha] ? DRAWN_CLEAR : is_queued ? DRAWN : DROPPED);
}

/* cmp [rax+0x14], index; jbe; then the index into rcx: the count is checked right before. */
static int is_ask(const uint8_t *at) {
    const int sign_extended = (at[-3] == 0x48 || at[-3] == 0x49) && at[-2] == 0x63 && at[-1] == 0xce;
    const int copied = at[-2] == 0x89 && (at[-1] == 0xf1 || at[-1] == 0xd9);
    if (!sign_extended && !copied) return 0;
    const uint8_t *const compare = at - (sign_extended || at[-3] == 0x44 ? 3 : 2) - 5;
    return compare[0] == 0x39 && (compare[1] == 0x70 || compare[1] == 0x58) && compare[2] == 0x14 && compare[3] == 0x76 && !memcmp(at, kAsk, sizeof(kAsk));
}

static const BuildSites *build_of(const char *build) {
    for (size_t i = 0; build && i < sizeof(kBuilds) / sizeof(*kBuilds); ++i)
        if (!strcmp(build, kBuilds[i].build)) return &kBuilds[i];
    return NULL;
}

int text_watch_locate(const uint8_t *image, uint64_t size, const char *build, TextWatchSite sites[TEXT_WATCH_SITES]) {
    const BuildSites *const known = build_of(build);
    if (!known) return 0;
    const uint32_t places[] = {known->ask, known->give, known->draw};
    for (int i = 0; i < TEXT_WATCH_SITES; ++i)
        if (places[i] < BEFORE_ASK || (uint64_t)places[i] + sizeof(kDraw[0].code) > size) return 0;
    if ((uint64_t)known->queue + sizeof(kQueue) > size || memcmp(image + known->queue, kQueue, sizeof(kQueue))) return 0;
    if (!is_ask(image + known->ask) || memcmp(image + known->give, kGive, sizeof(kGive)) ||
        memcmp(image + known->draw, kDraw[known->draw_code].code, kDraw[known->draw_code].whole))
        return 0;
    sites[0] = (TextWatchSite){"text asked for", known->ask, sizeof(kAsk)};
    sites[1] = (TextWatchSite){"text given to an element", known->give, GIVE_LENGTH};
    sites[2] = (TextWatchSite){"text sent to be drawn", known->draw, kDraw[known->draw_code].length};
    return 1;
}

size_t text_watch_stub_bytes(void) { return TEXT_WATCH_SITES * guest_hook_stub_size(); }

void text_watch_use(const TextWatchList *list) { __atomic_store_n(&watched, list, __ATOMIC_RELEASE); }

void text_watch_count_frames(const uint64_t *frames) { __atomic_store_n(&presented, frames, __ATOMIC_RELEASE); }

int text_watch_install(uint8_t *image, uint64_t size, uint64_t entry, const char *build, uint8_t *stubs, size_t stubs_size,
                       const TextWatchList *list) {
    TextWatchSite sites[TEXT_WATCH_SITES];
    if (!text_watch_locate(image, size, build, sites)) {
        puts("Text watch: not installed: the code that reads, keeps and draws the texts is not a known one");
        return 0;
    }
    static const GuestHookHandler handlers[TEXT_WATCH_SITES] = {on_ask, on_give, on_draw};
    GuestHook hooks[TEXT_WATCH_SITES];
    for (int i = 0; i < TEXT_WATCH_SITES; ++i) {
        hooks[i] = (GuestHook){sites[i].name, sites[i].offset, sites[i].length, {0}, handlers[i]};
        memcpy(hooks[i].original, image + sites[i].offset, sites[i].length);
    }
    const GuestImageId id = {size, entry};
    const GuestHookStatus status = guest_hooks_install(image, size, entry, &id, hooks, TEXT_WATCH_SITES, stubs, stubs_size, NULL);
    if (status != GUEST_HOOK_OK) {
        printf("Text watch: not installed: %s\n", guest_hook_status_text(status));
        return 0;
    }
    const BuildSites *const known = build_of(build);
    image_from = (uint64_t)(uintptr_t)image;
    image_bytes = size;
    element_alpha = (uint32_t)ALPHA_FROM + known->alpha;
    drawn_in = kDraw[known->draw_code].element;
    text_watch_use(list);
    printf("Text watch: %d places: asked for, given to an element, sent to be drawn\n", (int)TEXT_WATCH_SITES);
    return 1;
}
