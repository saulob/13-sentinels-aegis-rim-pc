/* The hooks that tell which texts the game asks for, gives to an element and sends to be drawn: their places in the nine
 * real boot images, whether the game can get there, refusal of changed code, and the game's own routines run with the hooks
 * in copies of the images, also from several threads. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "boot_image.h"
#include "test_pages.h"
#include "text_watch.h"
#include "text_watch_lab.h"

#ifdef _WIN32
#include <process.h>
typedef HANDLE Thread;
#define THREAD_RESULT unsigned __stdcall
static Thread thread_start(unsigned(__stdcall *run)(void *), void *with) { return (HANDLE)_beginthreadex(NULL, 0, run, with, 0, NULL); }
static void thread_join(Thread thread) { WaitForSingleObject(thread, INFINITE); CloseHandle(thread); }
#else
#include <pthread.h>
typedef pthread_t Thread;
#define THREAD_RESULT void *
static Thread thread_start(void *(*run)(void *), void *with) { pthread_t thread; pthread_create(&thread, NULL, run, with); return thread; }
static void thread_join(Thread thread) { pthread_join(thread, NULL); }
#endif

#define CHECK(condition) text_watch_lab_check((condition) != 0, __LINE__, #condition)

enum { CODE = 8192, RECORDS = 200, THREADS = 4 };

/* {folder of the image, its folder in game/work, the code it has} */
static const char *const kImages[][3] = {
    {"CUSA19610-1.00", "image-1.00", "CUSA19610-1.00"}, {"CUSA19610-1.01", "image-1.01", "CUSA19610-1.01"}, {"CUSA19610-1.02", "image-1.02", "CUSA19610-1.02"},
    {"CUSA19620-1.00", "none", "CUSA19610-1.00"},       {"CUSA19620-1.01", "none", "CUSA19610-1.01"},       {"CUSA10602-1.00", "none", "CUSA10602-1.00"},
    {"CUSA10602-1.03", "none", "CUSA10602-1.03"},       {"CUSA10602-1.04", "none", "CUSA10602-1.04"},       {"CUSA18093-1.00", "none", "CUSA18093-1.00"},
};
enum { IMAGES = sizeof(kImages) / sizeof(*kImages) };
_Static_assert((int)IMAGES == (int)WATCHED_BUILDS, "a build without its tests");

/* Read by a fault handler. */
static struct {
    const char *volatile build, *volatile step, *volatile ended;
    const uint8_t *volatile code;
    volatile uint64_t size;
    TextWatchSite sites[TEXT_WATCH_SITES];
} now;
static void begin(const char *step) {
    now.ended = now.step;
    now.step = step;
}

/* Lookups with the right code in functions that nothing calls: watched there, every text counts as never shown. */
static const struct {
    const char *build;
    uint32_t sites[8];
} kDeadPlaces[] = {
    {"CUSA19610-1.00", {0x66e583, 0x67200c, 0x6721a3, 0x672203, 0x6722d0, 0x67236a, 0x672431, 0x6724d0}},
    {"CUSA19610-1.01", {0x6707c3, 0x67424c, 0x6743e3, 0x674443, 0x674510, 0x6745aa, 0x674671, 0x674710}},
    {"CUSA19610-1.02", {0x5a6d62, 0x5aaeab, 0x5ab043, 0x5ab0a3, 0x5ab170, 0x5ab20a, 0x5ab2d1, 0x5ab370}},
    {"CUSA10602-1.00", {0x6017f3, 0x604edc, 0x605073, 0x6050d3, 0x6051a0, 0x60523a, 0x605301, 0x6053a0}},
    {"CUSA10602-1.03", {0x66ebc3, 0x67266c, 0x672803, 0x672863, 0x672930, 0x6729ca, 0x672a91, 0x672b30}},
    {"CUSA10602-1.04", {0x5a4ff2, 0x5a913b, 0x5a92d3, 0x5a9333, 0x5a9400, 0x5a949a, 0x5a9561, 0x5a9600}},
    {"CUSA18093-1.00", {0x6740e3, 0x6777dc, 0x677973, 0x6779d3, 0x677aa0, 0x677b3a, 0x677c01, 0x677ca0}},
};

/* The functions that read a table of names or thoughts. Without a call the player never sees that table. */
static const struct {
    const char *build;
    uint32_t unused[3]; /* dramaname, battlestagename, battlestagetime */
    uint32_t thoughts;  /* cloudthink, in the Japanese versions */
} kReaders[] = {
    {"CUSA19610-1.00", {0xc5c0, 0x44a10, 0x44a30}, 0},       {"CUSA19610-1.01", {0xc5c0, 0x44e30, 0x44e50}, 0},
    {"CUSA19610-1.02", {0xcd10, 0x46cf0, 0x46d10}, 0},       {"CUSA10602-1.00", {0xc330, 0x45520, 0x45540}, 0x22780},
    {"CUSA10602-1.03", {0xc5c0, 0x447c0, 0x447e0}, 0x22820}, {"CUSA10602-1.04", {0xcd10, 0x46970, 0x46990}, 0x247c0},
    {"CUSA18093-1.00", {0xc720, 0x472e0, 0x47300}, 0},
};

/* ------------------------------------------------------------- made-up texts --- */

typedef struct {
    uint32_t head[8];
    uint64_t text[RECORDS];
    char words[RECORDS][8];
} Table;
static void fill(Table *table, uint32_t records, int with_words) {
    memset(table, 0, sizeof(*table));
    table->head[1] = sizeof(*table) - 32;
    table->head[5] = records;
    for (uint32_t i = 0; i < records; ++i) {
        if (with_words) snprintf(table->words[i], sizeof(table->words[i]), "w%u", (unsigned)i);
        table->text[i] = (uint64_t)(uintptr_t)table->words[i];
    }
}

/* What the hooks and the game's routines read of a text element, in every build. */
typedef struct {
    const void *const *functions;
    uint8_t before[8];
    union {
        char here[16];
        const char *there;
    } text;
    uint64_t length, room;
    uint8_t between[0x200 - 0x30];
} Element;
static void set_text(Element *element, const char *text, const void *const *functions) {
    memset(element, 0, sizeof(*element));
    memset(element->between, 0xff, sizeof(element->between)); /* wherever the opacity is */
    element->functions = functions;
    element->length = strlen(text);
    element->room = element->length < 16 ? 15 : element->length;
    if (element->length < 16) memcpy(element->text.here, text, element->length);
    else element->text.there = text;
}

enum { CONTENTS = 256, SEEN = 32, HEADS = 4, STRANGERS = 64, REQUESTS = 16 };
typedef struct {
    TextWatchTable table;
    uint64_t asked[4];
    uint16_t heads[HEADS];
    TextWatchContent contents[CONTENTS];
    TextWatchSeen seen[SEEN];
    TextWatchStranger strangers[STRANGERS];
    TextWatchRequest requests[REQUESTS];
    TextWatchCounts counts;
    uint32_t scene;
    TextWatchList list;
} Watch;
static void start_watch(Watch *watch, const Table *known) {
    memset(watch, 0, sizeof(*watch));
    watch->table = (TextWatchTable){known->head[1], known->head[5], watch->asked};
    watch->heads[text_watch_head(watch->table.bytes, watch->table.records) % HEADS] = 1;
    watch->list = (TextWatchList){&watch->table, 1, watch->heads, HEADS, watch->contents, CONTENTS, watch->seen, SEEN, watch->strangers, STRANGERS, watch->requests, REQUESTS, &watch->counts, &watch->scene};
}
static TextWatchContent *content_of(Watch *watch, const char *text, int put) {
    const uint64_t hash = text_watch_hash(text, strlen(text));
    for (size_t i = text_watch_place(hash, CONTENTS);; ++i) {
        TextWatchContent *const place = &watch->contents[i % CONTENTS];
        if (place->hash == hash) return place;
        if (place->hash) continue;
        if (!put) return NULL;
        place->hash = hash;
        return place;
    }
}
/* What is noted of a known text; zeros before it is seen. */
static TextWatchSeen seen_of(const Watch *watch, const TextWatchContent *content) {
    const TextWatchSeen never = {0};
    return content->seen ? watch->seen[content->seen - 1] : never;
}
static const TextWatchStranger *stranger_of(const Watch *watch, const char *text) {
    for (int i = 0; i < STRANGERS; ++i)
        if (watch->strangers[i].ready && watch->strangers[i].hash == text_watch_hash(text, strlen(text))) return &watch->strangers[i];
    return NULL;
}
static int kept_strangers(const Watch *watch) {
    int found = 0;
    for (int i = 0; i < STRANGERS; ++i) found += watch->strangers[i].ready != 0;
    return found;
}

/* ----------------------------------------------------- places in the real code --- */

/* Direct calls of and jumps to the start of a function. */
static int calls_to(const BootImage *image, uint32_t start) {
    enum { CODE_END = 0x900000 };
    int found = 0;
    for (uint32_t at = 0; at + 5 <= CODE_END; ++at) {
        if (image->bytes[at] != 0xe8 && image->bytes[at] != 0xe9) continue;
        int32_t distance;
        memcpy(&distance, image->bytes + at + 1, 4);
        found += at + 5 + (uint32_t)distance == start;
    }
    return found;
}
static uint32_t start_of(const uint8_t *code, uint32_t place) {
    uint32_t start = place & ~15u;
    while (start && memcmp(code + start, "\x55\x48\x89\xe5", 4) && memcmp(code + start, "\x85\xf6\x78", 3)) start -= 16;
    return start;
}
static int calls_of(const BootImage *image, uint32_t place) { return calls_to(image, start_of(image->bytes, place)); }

static void test_readers(const BootImage *image, const char *build) {
    int known = 0;
    for (size_t i = 0; i < sizeof(kReaders) / sizeof(*kReaders); ++i) {
        if (strcmp(kReaders[i].build, build)) continue;
        ++known;
        for (int table = 0; table < 3; ++table) CHECK(calls_to(image, kReaders[i].unused[table]) == 0);
        if (kReaders[i].thoughts) CHECK(calls_to(image, kReaders[i].thoughts) > 0);
    }
    CHECK(known == 1);
}

static void test_places(const BootImage *image, const char *const names[3]) {
    TextWatchSite sites[TEXT_WATCH_SITES] = {{0}};
    CHECK(text_watch_locate(image->bytes, image->size, names[2], sites));
    for (int i = 0; i < TEXT_WATCH_SITES; ++i) {
        const int calls = calls_of(image, sites[i].offset);
        printf("  %s at 0x%x: called from %d places\n", sites[i].name, (unsigned)sites[i].offset, calls);
        CHECK(calls > 0 && sites[i].length >= GUEST_HOOK_MIN_LENGTH && sites[i].length <= TEXT_WATCH_MOST_LENGTH);
    }
    for (size_t i = 0; i < sizeof(kDeadPlaces) / sizeof(*kDeadPlaces); ++i) {
        if (strcmp(kDeadPlaces[i].build, names[2])) continue;
        for (int place = 0; place < 8; ++place) CHECK(calls_of(image, kDeadPlaces[i].sites[place]) == 0);
    }
    for (int other = 0; other < IMAGES; ++other) {
        TextWatchSite unused[TEXT_WATCH_SITES];
        CHECK(text_watch_locate(image->bytes, image->size, kImages[other][2], unused) == !strcmp(kImages[other][2], names[2]));
    }
    CHECK(!text_watch_locate(image->bytes, sites[2].offset + 2, names[2], sites)); /* an image that ends too early */
}

static uint32_t called_from(const uint8_t *code, uint32_t at) {
    int32_t distance;
    memcpy(&distance, code + at + 1, 4);
    return at + 5 + (uint32_t)distance;
}

/* The queue that the drawing function calls last writes itself into what it takes and leaves it alone in a frame it skips;
 * what it is given starts without one. */
static void test_queue(const BootImage *image, const char *build) {
    static const uint8_t writes[] = {0x4c, 0x89, 0x73, 0x68}, skips[] = {0x0f, 0x8c}, starts[] = {0x48, 0xc7, 0x47, 0x68, 0, 0, 0, 0};
    TextWatchSite sites[TEXT_WATCH_SITES];
    if (!text_watch_locate(image->bytes, image->size, build, sites)) return;
    uint32_t call = sites[2].offset - 5, written = 0, skipped = 0, begun = 0;
    while (call > sites[2].offset - 0x20 && image->bytes[call] != 0xe8) --call;
    const uint32_t queue = called_from(image->bytes, call);
    for (uint32_t at = queue; at < queue + 0x120; ++at) {
        if (!skipped && !memcmp(image->bytes + at, skips, sizeof(skips))) skipped = at;
        if (!written && !memcmp(image->bytes + at, writes, sizeof(writes))) written = at;
    }
    int32_t distance = 0;
    memcpy(&distance, image->bytes + skipped + 2, 4);
    CHECK(skipped && written > skipped && skipped + 6 + (uint32_t)distance > written);
    for (uint32_t at = 0x500000; at < 0x700000; ++at) begun += !memcmp(image->bytes + at, starts, sizeof(starts));
    CHECK(begun > 0);
    uint8_t *const changed = malloc(image->size);
    CHECK(changed != NULL);
    if (!changed) return;
    memcpy(changed, image->bytes, image->size);
    changed[written + 3] = 0x70;
    CHECK(!text_watch_locate(changed, image->size, build, sites));
    free(changed);
}

/* One changed byte at one place, or too little room for the jumps: nothing of the game is changed. */
static void test_all_or_none(const BootImage *image, const char *build, uint8_t *code) {
    TextWatchSite sites[TEXT_WATCH_SITES];
    if (!text_watch_locate(image->bytes, image->size, build, sites)) return;
    uint8_t *const stubs = code + image->size;
    for (int site = 0; site < TEXT_WATCH_SITES; ++site) {
        for (uint32_t byte = 0; byte < sites[site].length; ++byte) {
            code[sites[site].offset + byte] ^= 0x10;
            CHECK(!text_watch_install(code, image->size, image->entry, build, stubs, CODE, NULL));
            code[sites[site].offset + byte] ^= 0x10;
        }
    }
    CHECK(!text_watch_install(code, image->size, image->entry, build, stubs, text_watch_stub_bytes() - 1, NULL));
    CHECK(!memcmp(code, image->bytes, image->size));
    for (size_t i = 0; i < text_watch_stub_bytes(); ++i) {
        if (stubs[i]) {
            CHECK(!"a stub of an installation that was refused");
            break;
        }
    }
}

/* ------------------------------------------------- the game's own routines run --- */

/* What a table is asked for through; each build has its place for the table. */
typedef struct {
    uint8_t bytes[0x200];
} Manager;
typedef const char *(GUEST_HOOK_ABI *GetText)(const Manager *manager, uint32_t record);
typedef void (GUEST_HOOK_ABI *SetText)(Element *element, const char *text);

static uint64_t GUEST_HOOK_ABI guest_strlen(const char *text) { return strlen(text); }
static int GUEST_HOOK_ABI guest_strcmp(const char *a, const char *b) { return strcmp(a, b); }

/* Gives the import that is called after `before`, close to `from`, a function of the test. */
static int bind_import(uint8_t *code, uint32_t from, const char *before, uint64_t function) {
    for (uint32_t at = from; at < from + 0x180; ++at) {
        if (memcmp(code + at, before, 3) || code[at + 3] != 0xe8) continue;
        int32_t distance;
        memcpy(&distance, code + at + 4, 4);
        uint8_t *const jump = code + at + 8 + distance;
        if (jump[0] != 0xff || jump[1] != 0x25) return 0;
        memcpy(&distance, jump + 2, 4);
        memcpy(jump + 6 + distance, &function, 8);
        return 1;
    }
    return 0;
}

/* Runs the end of the game's drawing function up to its last call, with three elements where one of them is the drawn one. The
 * stack is aligned there as in the middle of the game's function, and nothing below it is lost. */
static const Element *run_draw(const uint8_t *site, const Element *rbx, const Element *r12, const Element *r13, const void *const *functions) {
    const void *const registers[] = {functions, rbx, r12, r13, site};
    uint64_t rax = (uint64_t)(uintptr_t)registers;
#if defined(__x86_64__)
    __asm__ volatile("movq %%rsp, %%rcx\n\tleaq -128(%%rsp), %%rsp\n\tandq $-16, %%rsp\n\tpushq %%rcx\n\t"
                     "movq 8(%%rax), %%rbx\n\tmovq 16(%%rax), %%r12\n\tmovq 24(%%rax), %%r13\n\tmovq 32(%%rax), %%rdx\n\tmovq (%%rax), %%rax\n\t"
                     "call *%%rdx\n\tpopq %%rsp"
                     : "+a"(rax)
                     :
                     : "rbx", "r12", "r13", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", "cc", "memory");
#endif
    return (const Element *)(uintptr_t)rax;
}

typedef struct {
    uint8_t *code; /* the image with the hooks, runnable */
    uint64_t size;
    TextWatchSite sites[TEXT_WATCH_SITES];
    uint32_t get_text_at, table_at; /* the function in the image, and the table in its manager */
    GetText get_text;
    SetText set_text;
    const uint8_t *draw;
    const void *functions[64]; /* of an element: each gives back the element it was called with, from the drawing function */
} Game;

/* test esi, esi; js; mov rax, [rdi + place]: the place is part of the code, and not the same in every build. */
static int find_table(Game *game) {
    static const uint8_t begins[] = {0x85, 0xf6, 0x78}, loads[] = {0x48, 0x8b, 0x87};
    game->get_text_at = start_of(game->code, game->sites[0].offset);
    const uint8_t *const code = game->code + game->get_text_at;
    if (game->sites[0].offset - game->get_text_at > 0x18 || memcmp(code, begins, sizeof(begins)) || memcmp(code + 4, loads, sizeof(loads))) return 0;
    memcpy(&game->table_at, code + 7, 4);
    return game->table_at <= sizeof(Manager) - 8;
}
static Manager manager_of(const Game *game, const void *table) {
    Manager manager = {{0}};
    memcpy(manager.bytes + game->table_at, &table, sizeof(table));
    return manager;
}

static int make_runnable(Game *game, const BootImage *image, const char *build, uint8_t *code) {
    static const uint8_t give_back[] = {0x48, 0x89, 0xf8, 0x48, 0x83, 0xc4, 0x08, 0xc3}; /* mov rax, rdi; add rsp, 8; ret */
    game->code = code;
    game->size = image->size;
    if (!text_watch_locate(code, image->size, build, game->sites)) return 0;
    memcpy(code + image->size + CODE - 16, give_back, sizeof(give_back));
    for (int i = 0; i < 64; ++i) game->functions[i] = code + image->size + CODE - 16;
    if (!find_table(game)) return 0;
    game->get_text = (GetText)(uintptr_t)(code + game->get_text_at);
    game->set_text = (SetText)(uintptr_t)(code + game->sites[1].offset);
    game->draw = code + game->sites[2].offset;
    return bind_import(code, game->sites[1].offset, "\x4c\x89\xf7", (uint64_t)(uintptr_t)guest_strlen) &&
           bind_import(code, game->sites[1].offset, "\x4c\x89\xf6", (uint64_t)(uintptr_t)guest_strcmp);
}

static void test_game_routines(Game *game, const char *build, uint64_t entry) {
    static Table known, other;
    static Watch watch;
    static uint64_t frames;
    static const char kLong[] = "Um texto que n\xc3\xa3o cabe no elemento e fica fora dele";
    fill(&known, RECORDS, 1);
    fill(&other, 9, 0);
    start_watch(&watch, &known);
    TextWatchContent *const ours = content_of(&watch, kLong, 1), *const shorter = content_of(&watch, "w7", 1);
    const Manager manager = manager_of(game, &known), strange = manager_of(game, &other);

    /* Without the hooks first: the same routines, the same answers. */
    begin("a text asked for without the hooks");
    Element element, second, third;
    set_text(&element, kLong, game->functions);
    set_text(&second, "w7", game->functions);
    set_text(&third, "outro", game->functions);
    CHECK(game->get_text(&manager, 7) == known.words[7] && !game->get_text(&manager, RECORDS));
    begin("a text given without the hooks");
    game->set_text(&element, kLong);
    begin("a text drawn without the hooks");
    const Element *const drawn = run_draw(game->draw, &element, &second, &third, game->functions);
    CHECK(drawn == &element || drawn == &second || drawn == &third);
    CHECK(!watch.counts.asked && !watch.counts.given && !watch.counts.drawn);

    begin("the hooks installed");
    text_watch_count_frames(&frames);
    CHECK(text_watch_install(game->code, game->size, entry, build, game->code + game->size, CODE - 16, &watch.list));
    begin("a text asked for with the hooks");
    frames = 41, watch.scene = 3;
    CHECK(game->get_text(&manager, 7) == known.words[7] && !game->get_text(&manager, RECORDS) && !game->get_text(&manager, (uint32_t)-1));
    CHECK(watch.asked[0] == 1u << 7 && watch.counts.asked == 1 && !watch.counts.unknown_asked);
    CHECK(!ours->seen && !watch.counts.seen_used); /* asked for is not shown */

    begin("a text given with the hooks");
    const Element before = element;
    game->set_text(&element, kLong);
    CHECK(!memcmp(&before, &element, sizeof(element)) && seen_of(&watch, ours).given == 1 && !seen_of(&watch, ours).drawn);
    set_text(&second, "w7", game->functions);
    game->set_text(&second, "w7");
    CHECK(seen_of(&watch, shorter).given == 1 && !seen_of(&watch, shorter).drawn && watch.counts.given == 2 && watch.counts.seen_used == 2);

    begin("a text drawn with the hooks");
    frames = 44, watch.scene = 5;
    set_text(&element, drawn == &element ? kLong : "nada", game->functions);
    set_text(&second, drawn == &second ? kLong : "nada", game->functions);
    set_text(&third, drawn == &third ? kLong : "nada", game->functions);
    CHECK(run_draw(game->draw, &element, &second, &third, game->functions) == drawn);
    TextWatchSeen seen = seen_of(&watch, ours);
    CHECK(seen.drawn == 1 && watch.counts.drawn == 1 && !seen.clear && !seen.dropped && !seen.presented && !stranger_of(&watch, "nada"));
    CHECK(seen.when.first_frame == 41 && seen.when.last_frame == 44 && seen.when.first_scene == 3 && seen.when.last_scene == 5);
    Element clear = *drawn;
    memset(clear.between, 0, sizeof(clear.between));
    CHECK(run_draw(game->draw, &clear, &clear, &clear, game->functions) == &clear);
    seen = seen_of(&watch, ours);
    CHECK(seen.drawn == 2 && seen.clear == 1 && watch.counts.clear == 1 && !seen.presented && !seen.dropped);

    /* Drawn again after the next frame was presented; and one that the queue did not take. */
    frames = 45;
    set_text(&element, kLong, game->functions);
    run_draw(game->draw, &element, &element, &element, game->functions);
    seen = seen_of(&watch, ours);
    CHECK(seen.drawn == 3 && seen.presented == 1 && !seen.dropped);
    set_text(&second, "w7", game->functions);
    memset((uint8_t *)&second + 0x68, 0, 8);
    frames = 50;
    for (int i = 0; i < 2; ++i, ++frames) run_draw(game->draw, &second, &second, &second, game->functions);
    seen = seen_of(&watch, shorter);
    CHECK(seen.drawn == 2 && seen.dropped == 2 && !seen.clear && !seen.presented && watch.counts.dropped == 2);

    /* The table of another file, asked for from a known place of the game's code and from outside of it. */
    begin("a table of another file");
    uint8_t *const caller = game->code + game->get_text_at + 0x20; /* a function nothing calls */
    const int32_t distance = -0x25;
    caller[0] = 0xe8, caller[5] = 0xc3;
    memcpy(caller + 1, &distance, 4);
    for (uint32_t record = 0; record < 9; ++record) ((GetText)(uintptr_t)caller)(&strange, record);
    game->get_text(&strange, 4);
    int from_game = 0, from_outside = 0;
    for (int i = 0; i < REQUESTS; ++i) {
        const TextWatchRequest *const request = &watch.requests[i];
        if (!request->key) continue;
        CHECK(request->bytes == other.head[1] && request->records == 9 && request->empty == request->count);
        from_game += request->caller == game->get_text_at + 0x25 && request->count == 9 && request->first_record == 0 && request->last_record == 8;
        from_outside += request->caller == 0 && request->count == 1 && request->first_record == 4;
    }
    CHECK(from_game == 1 && from_outside == 1 && watch.counts.unknown_asked == 10 && watch.asked[0] == 1u << 7);
    other.text[2] = 0x10; /* no address of the table: not followed */
    CHECK(game->get_text(&strange, 2) == (const char *)(uintptr_t)0x10 && watch.counts.unknown_asked == 11);
    text_watch_use(NULL);
    text_watch_count_frames(NULL);
}

/* -------------------------------------------------- limits, damage and threads --- */

static const Game *shared;
static Watch busy;
static Table busy_table;

static THREAD_RESULT worker(void *which) {
    const uint32_t mine = (uint32_t)(uintptr_t)which;
    const Manager manager = manager_of(shared, &busy_table);
    Element known, fresh;
    set_text(&known, "um texto conhecido de todos", shared->functions);
    for (uint32_t round = 0; round < 3000; ++round) {
        char text[40];
        snprintf(text, sizeof(text), "texto novo n\xc3\xbamero %u", (unsigned)(round % 20));
        set_text(&fresh, text, shared->functions);
        shared->get_text(&manager, (round * THREADS + mine) % RECORDS);
        shared->set_text(&known, known.text.there);
        run_draw(shared->draw, &known, &known, &known, shared->functions);
        run_draw(shared->draw, &fresh, &fresh, &fresh, shared->functions);
    }
    return 0;
}

static void test_threads(const Game *game) {
    fill(&busy_table, RECORDS, 1);
    start_watch(&busy, &busy_table);
    const TextWatchContent *const known = content_of(&busy, "um texto conhecido de todos", 1);
    shared = game;
    text_watch_use(&busy.list);
    Thread threads[THREADS];
    for (uintptr_t i = 0; i < THREADS; ++i) threads[i] = thread_start(worker, (void *)i);
    for (int i = 0; i < THREADS; ++i) thread_join(threads[i]);
    uint32_t drawn = 0;
    for (int i = 0; i < STRANGERS; ++i) drawn += busy.strangers[i].seen.drawn;
    const TextWatchSeen seen = seen_of(&busy, known);
    CHECK(busy.counts.asked == THREADS * 3000 && seen.given == THREADS * 3000 && seen.drawn == THREADS * 3000 && busy.counts.seen_used <= THREADS);
    CHECK(drawn == THREADS * 3000 && kept_strangers(&busy) == 20 && !busy.counts.strangers_lost && !busy.counts.unreadable);
    CHECK(busy.asked[0] == ~(uint64_t)0 && busy.asked[3] == ((uint64_t)1 << (RECORDS - 192)) - 1);
    text_watch_use(NULL);
}

static void test_limits(const Game *game) {
    static Watch watch;
    start_watch(&watch, &busy_table);
    text_watch_use(&watch.list);
    Element element;
    for (int i = 0; i < 5000; ++i) {
        char text[64];
        snprintf(text, sizeof(text), "um de muitos textos feitos pelo jogo: %d", i);
        set_text(&element, text, game->functions);
        run_draw(game->draw, &element, &element, &element, game->functions);
    }
    CHECK(kept_strangers(&watch) <= STRANGERS && kept_strangers(&watch) > STRANGERS / 2);
    CHECK(watch.counts.drawn == 5000 && watch.counts.strangers_lost >= 5000 - STRANGERS);

    set_text(&element, "12:34 / 56%", game->functions);
    run_draw(game->draw, &element, &element, &element, game->functions);
    CHECK(watch.counts.without_letters == 1 && !stranger_of(&watch, "12:34 / 56%"));

    /* Elements that are not as they are known are counted and their text is not read. */
    set_text(&element, "um texto que fica fora do elemento", game->functions);
    const struct {
        uint64_t length, room;
        const char *text;
    } damaged[] = {{40, 39, element.text.there}, {34, 34, NULL}, {34, 34, (const char *)(uintptr_t)8}, {(uint64_t)1 << 40, (uint64_t)1 << 41, element.text.there}, {3, 3, element.text.there}, {TEXT_WATCH_MOST_BYTES, TEXT_WATCH_MOST_BYTES, element.text.there}};
    for (size_t i = 0; i < sizeof(damaged) / sizeof(*damaged); ++i) {
        element.length = damaged[i].length, element.room = damaged[i].room, element.text.there = damaged[i].text;
        run_draw(game->draw, &element, &element, &element, game->functions);
        CHECK(watch.counts.unreadable == i + 1);
    }

    static char huge[TEXT_WATCH_MOST_BYTES + 100];
    memset(huge, 'a', sizeof(huge) - 1);
    set_text(&element, huge, game->functions);
    game->set_text(&element, huge);
    CHECK(watch.counts.unreadable == sizeof(damaged) / sizeof(*damaged) + 1);
    text_watch_use(NULL);
}

static void test_repeats_and_wraps(const Game *game) {
    static Watch watch;
    start_watch(&watch, &busy_table);
    TextWatchContent *const known = content_of(&watch, "uma linha que o jogo quebra", 1);
    text_watch_use(&watch.list);
    Element element;
    set_text(&element, "uma linha\nque o jogo\nquebra", game->functions); /* as the game wraps it inside the element */
    for (int i = 0; i < 1000; ++i) run_draw(game->draw, &element, &element, &element, game->functions);
    CHECK(seen_of(&watch, known).drawn == 1000 && !kept_strangers(&watch));
    char longer[TEXT_WATCH_KEPT + 80];
    memset(longer, 'b', sizeof(longer) - 1);
    longer[sizeof(longer) - 1] = 0;
    set_text(&element, longer, game->functions);
    run_draw(game->draw, &element, &element, &element, game->functions);
    const TextWatchStranger *const cut = stranger_of(&watch, longer);
    CHECK(cut && cut->length == sizeof(longer) - 1 && strlen(cut->text) == TEXT_WATCH_KEPT - 1);
    CHECK(text_watch_hash("a b", 3) == text_watch_hash("a\nb", 3) && text_watch_hash("a b", 3) != text_watch_hash("a b", 2) && text_watch_hash("", 0));
    text_watch_use(NULL);
}

/* More known texts than there is room to note: the others are counted and nothing is written past the end. */
static void test_full(const Game *game) {
    static Watch watch;
    static char texts[SEEN + 40][16];
    start_watch(&watch, &busy_table);
    for (int i = 0; i < SEEN + 40; ++i) {
        snprintf(texts[i], sizeof(texts[i]), "conhecido %d", i);
        content_of(&watch, texts[i], 1);
    }
    text_watch_use(&watch.list);
    Element element;
    for (int round = 0; round < 3; ++round) {
        for (int i = 0; i < SEEN + 40; ++i) {
            set_text(&element, texts[i], game->functions);
            run_draw(game->draw, &element, &element, &element, game->functions);
        }
    }
    text_watch_use(NULL);
    uint32_t drawn = 0;
    for (int i = 0; i < SEEN; ++i) drawn += watch.seen[i].drawn;
    CHECK(drawn == 3 * SEEN && watch.counts.seen_lost == 3 * 40 && watch.counts.seen_used == SEEN && !kept_strangers(&watch) && watch.table.bytes == busy_table.head[1]);
}

/* As many tables as the game has, each found by its head. */
static void test_heads(const Game *game) {
    enum { TABLES = 200, PLACES = 1024 };
    static Watch watch;
    static TextWatchTable tables[TABLES];
    static uint64_t asked[TABLES];
    static uint16_t heads[PLACES];
    static Table table;
    memset(heads, 0, sizeof(heads));
    memset(asked, 0, sizeof(asked));
    fill(&table, RECORDS, 1);
    start_watch(&watch, &table);
    for (uint32_t i = 0; i < TABLES; ++i) {
        tables[i] = (TextWatchTable){4096 + i / 3 * 64, 10 + i % 3, &asked[i]};
        size_t at = text_watch_head(tables[i].bytes, tables[i].records) % PLACES;
        while (heads[at]) at = (at + 1) % PLACES;
        heads[at] = (uint16_t)(i + 1);
    }
    watch.list.tables = tables, watch.list.count = TABLES, watch.list.heads = heads, watch.list.head_places = PLACES;
    text_watch_use(&watch.list);
    const Manager manager = manager_of(game, &table);
    for (uint32_t i = 0; i < TABLES; ++i) {
        table.head[1] = tables[i].bytes, table.head[5] = tables[i].records;
        game->get_text(&manager, i % 10);
        CHECK(asked[i] == (uint64_t)1 << i % 10);
    }
    CHECK(!watch.counts.unknown_asked && watch.counts.asked == TABLES);
    const clock_t began = clock();
    for (int i = 0; i < 1000000; ++i) game->get_text(&manager, 3);
    const double took = (double)(clock() - began) / CLOCKS_PER_SEC * 1000;
    printf("  one text asked for among %d tables: %.0f ns\n", TABLES, took);
    CHECK(took < 1000);
    table.head[5] = 77;
    game->get_text(&manager, 3);
    CHECK(watch.counts.unknown_asked == 1);
    text_watch_use(NULL);
}

static void test_cost(const Game *game) {
    static Watch watch;
    start_watch(&watch, &busy_table);
    Element element;
    set_text(&element, "um texto do tamanho de uma fala comum, com umas sessenta letras", game->functions);
    content_of(&watch, element.text.there, 1);
    double took[2];
    for (int on = 0; on < 2; ++on) {
        text_watch_use(on ? &watch.list : NULL);
        const clock_t began = clock();
        for (int i = 0; i < 1000000; ++i) run_draw(game->draw, &element, &element, &element, game->functions);
        took[on] = (double)(clock() - began) / CLOCKS_PER_SEC * 1000; /* ns each */
    }
    text_watch_use(NULL);
    printf("  one drawn text of 63 letters: %.0f ns watched, %.0f ns not; 200 texts are %.3f ms of a frame\n", took[1], took[0], (took[1] - took[0]) * 200 / 1e6);
    CHECK(took[1] < 5000 && watch.counts.drawn == 1000000 && !kept_strangers(&watch));
}

/* What a hook must leave as it was: the other registers, the vector ones the stub does not save, and the flags. */
static void test_registers(const Game *game) {
#if defined(__x86_64__)
    static Watch watch;
    start_watch(&watch, &busy_table);
    text_watch_use(&watch.list);
    Element element;
    set_text(&element, "registradores", game->functions);
    uint64_t in[2] = {0x1122334455667788u, 0x99aabbccddeeff00u}, low[2] = {0}, middle[2] = {0}, high[2] = {0}, kept = 0, rax = (uint64_t)(uintptr_t)game->functions;
    __asm__ volatile("leaq -128(%%rsp), %%rsp\n\tmovups (%[in]), %%xmm8\n\tmovups (%[in]), %%xmm15\n\tmovups (%[in]), %%xmm3\n\tmovq $77, %%r10\n\t"
                     "movq %[e], %%rbx\n\tmovq %[e], %%r12\n\tmovq %[e], %%r13\n\tcall *%[site]\n\tleaq 128(%%rsp), %%rsp\n\t"
                     "movups %%xmm8, (%[low])\n\tmovups %%xmm3, (%[middle])\n\tmovups %%xmm15, (%[high])\n\tmovq %%r10, %[kept]"
                     : [kept] "=r"(kept), "+a"(rax)
                     : [in] "r"(in), [low] "r"(low), [middle] "r"(middle), [high] "r"(high), [e] "r"(&element), [site] "r"(game->draw)
                     : "rbx", "r12", "r13", "rdi", "rsi", "r10", "xmm3", "xmm8", "xmm15", "cc", "memory");
    CHECK(rax == (uint64_t)(uintptr_t)&element && kept == 77 && !memcmp(low, in, sizeof(in)) && !memcmp(middle, in, sizeof(in)) && !memcmp(high, in, sizeof(in)));
    CHECK(watch.counts.drawn == 1 && stranger_of(&watch, "registradores"));
    text_watch_use(NULL);
#else
    (void)game;
#endif
}

/* ---------------------------------------------------------- one build at a time --- */

static int load(int which, BootImage *image, uint8_t **code) {
    now.build = kImages[which][0];
    now.step = now.ended = "nothing";
    now.code = NULL;
    begin("the image loaded");
    if (!boot_image_load_build(kImages[which][0], kImages[which][1], image)) return 0;
    *code = test_pages(image->size + CODE, 1);
    if (!*code) {
        free(image->bytes);
        return 0;
    }
    memcpy(*code, image->bytes, image->size);
    now.code = *code;
    now.size = image->size;
    text_watch_locate(*code, image->size, kImages[which][2], now.sites);
    return 1;
}

static void run_game(Game *game, const char *build, uint64_t entry) {
    static const struct {
        const char *name;
        void (*run)(const Game *game);
    } kTests[] = {{"many threads", test_threads}, {"limits and damaged elements", test_limits}, {"repeats and wraps", test_repeats_and_wraps}, {"a full list", test_full},
                  {"many tables", test_heads},    {"registers", test_registers},                {"cost", test_cost}};
    test_game_routines(game, build, entry);
    for (size_t i = 0; i < sizeof(kTests) / sizeof(*kTests); ++i) {
        begin(kTests[i].name);
        kTests[i].run(game);
    }
}

void text_watch_lab_build(int which) {
    const char *const *const names = kImages[which];
    BootImage image = {0};
    uint8_t *code = NULL;
    if (!load(which, &image, &code)) {
        CHECK(!boot_image_required());
        char why[64];
        snprintf(why, sizeof(why), "no boot image of %s", names[0]);
        text_watch_lab_skip(why);
        return;
    }
    printf("%s\n", names[0]);
    begin("the places in the code");
    test_places(&image, names);
    test_readers(&image, names[2]);
    test_queue(&image, names[2]);
    begin("refused installations");
    test_all_or_none(&image, names[2], code);
    begin("the game made runnable");
    Game game = {0};
    const int runs = make_runnable(&game, &image, names[2], code);
    CHECK(runs);
    if (runs) {
        printf("  its table is at +0x%x\n", (unsigned)game.table_at);
        run_game(&game, names[2], image.entry);
        printf("coverage: Portuguese (Brazil): texts followed from the game to its draw queue | %s\n", names[0]);
    }
    begin("the end");
    now.code = NULL;
    test_pages_free(code, image.size + CODE);
    free(image.bytes);
}

void text_watch_lab_unknown_images(void) {
    TextWatchSite sites[TEXT_WATCH_SITES];
    const uint8_t small[64] = {0};
    CHECK(!text_watch_locate(small, sizeof(small), "CUSA19610-1.00", sites) && !text_watch_locate(small, sizeof(small), "CUSA99999-1.00", sites) &&
          !text_watch_locate(small, sizeof(small), NULL, sites));
}

/* ----------------------------------------------------------- crashes on purpose --- */

enum { USA_LAST = 2, TABLE_OF_THE_FIRST = 0x108 };

static int runnable_last(Game *game, BootImage *image) {
    uint8_t *code = NULL;
    if (!load(USA_LAST, image, &code)) return 0;
    begin("the game made runnable");
    return make_runnable(game, image, kImages[USA_LAST][2], code);
}

int text_watch_lab_wrong_table(void) {
    static Table table;
    BootImage image = {0};
    Game game = {0};
    if (!runnable_last(&game, &image)) return 0;
    fill(&table, RECORDS, 1);
    game.table_at = TABLE_OF_THE_FIRST;
    const Manager manager = manager_of(&game, &table);
    begin("a table in the wrong place");
    return game.get_text(&manager, 7) != NULL || 1;
}

int text_watch_lab_wrong_text(void) {
    static Table table;
    static Watch watch;
    BootImage image = {0};
    Game game = {0};
    if (!runnable_last(&game, &image)) return 0;
    fill(&table, RECORDS, 1);
    start_watch(&watch, &table);
    if (!text_watch_install(game.code, game.size, image.entry, kImages[USA_LAST][2], game.code + game.size, CODE - 16, &watch.list)) return 1;
    Element element;
    set_text(&element, "nada", game.functions);
    begin("a text at no address");
    game.set_text(&element, (const char *)(uintptr_t)0x10);
    return 1;
}

int text_watch_lab_hook(char *out, size_t size, uintptr_t address) {
    const uintptr_t stubs = (uintptr_t)now.code + (uintptr_t)now.size;
    return now.code && address - stubs < CODE && guest_hook_describe(out, size, address);
}

void text_watch_lab_where(char *out, size_t size, uintptr_t at) {
    char place[256];
    const uint64_t offset = at - (uintptr_t)now.code;
    if (!now.code || offset >= now.size + CODE) {
        snprintf(place, sizeof(place), "outside of the guest's code");
    } else if (offset >= now.size) {
        if (!text_watch_lab_hook(place, sizeof(place), at)) snprintf(place, sizeof(place), "after the guest's code");
    } else {
        const int told = snprintf(place, sizeof(place), "guest code 0x%x", (unsigned)offset);
        for (int i = 0; i < TEXT_WATCH_SITES; ++i) {
            const int64_t before = (int64_t)now.sites[i].offset - (int64_t)offset;
            if (before > -0x200 && before < 0x200)
                snprintf(place + told, sizeof(place) - (size_t)told, ", %d bytes %s the hook \"%s\"", (int)(before < 0 ? -before : before), before < 0 ? "after" : "before", now.sites[i].name);
        }
    }
    snprintf(out, size, "build %s, step: %s, last one that ended: %s; %s", now.build ? now.build : "none", now.step ? now.step : "none", now.ended ? now.ended : "none", place);
}
