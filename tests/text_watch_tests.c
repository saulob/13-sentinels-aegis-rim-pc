/* The hooks that tell which texts the game asks for: their places in the real boot images (only read), refusal of changed
 * code and unknown builds, and the hooks run on the processor over copies of the two shapes of code, from several threads. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "boot_image.h"
#include "test_pages.h"
#include "text_watch.h"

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

static int checks, failures;
#define CHECK(condition) do { ++checks; if (!(condition)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #condition); } } while (0)

enum { CODE = 8192, RECORDS = 200, READERS = 4 };

/* {folder of the image, its folder in game/work, the code it has} */
static const char *const kImages[][3] = {
    {"CUSA19610-1.00", "image-1.00", "CUSA19610-1.00"}, {"CUSA19610-1.01", "image-1.01", "CUSA19610-1.01"}, {"CUSA19610-1.02", "image-1.02", "CUSA19610-1.02"},
    {"CUSA19620-1.00", "none", "CUSA19610-1.00"},       {"CUSA19620-1.01", "none", "CUSA19610-1.01"},       {"CUSA10602-1.00", "none", "CUSA10602-1.00"},
    {"CUSA10602-1.03", "none", "CUSA10602-1.03"},       {"CUSA10602-1.04", "none", "CUSA10602-1.04"},       {"CUSA18093-1.00", "none", "CUSA18093-1.00"},
};
enum { IMAGES = sizeof(kImages) / sizeof(*kImages) };

/* Lookups of a record that was held against a count at +0x14, whatever the registers. */
static int lookups_in(const BootImage *image) {
    int found = 0;
    for (uint64_t at = 48; at + 5 <= image->size; ++at) {
        const uint8_t *const code = image->bytes + at;
        if (code[0] < 0x48 || code[0] > 0x4f || code[1] != 0x8b || (code[2] & 0xc7) != 0x44 || code[3] < 0xc0 || code[4] != 0x20) continue;
        for (int back = 3; back <= 16; ++back) {
            if (code[-back] == 0x39 && (code[-back + 1] & 0xc0) == 0x40 && code[-back + 2] == 0x14) {
                ++found;
                break;
            }
        }
    }
    return found;
}

static void test_real_code(void) {
    for (int i = 0; i < IMAGES; ++i) {
        BootImage image = {0};
        if (!boot_image_load_build(kImages[i][0], kImages[i][1], &image)) {
            CHECK(!boot_image_required());
            printf("skipped: no boot image of %s\n", kImages[i][0]);
            continue;
        }
        const int before = failures;
        uint32_t sites[TEXT_WATCH_SITES];
        CHECK(text_watch_locate(image.bytes, image.size, kImages[i][2], sites));
        CHECK(lookups_in(&image) == TEXT_WATCH_SITES);
        for (int other = 0; other < IMAGES; ++other) {
            uint32_t unused[TEXT_WATCH_SITES];
            CHECK(text_watch_locate(image.bytes, image.size, kImages[other][2], unused) == !strcmp(kImages[other][2], kImages[i][2]));
        }
        uint8_t *const stubs = (uint8_t *)malloc(text_watch_stub_bytes()), *const code = (uint8_t *)malloc(image.size);
        memcpy(code, image.bytes, image.size);
        for (int site = 0; site < TEXT_WATCH_SITES && failures == before; ++site) {
            for (int byte = -4; byte < TEXT_WATCH_LENGTH; ++byte) {
                if (byte == -4 || byte == -3) continue; /* the jump's length, and a prefix */
                image.bytes[sites[site] + (uint32_t)byte] ^= 0x10;
                CHECK(!text_watch_install(image.bytes, image.size, image.entry, kImages[i][2], stubs, text_watch_stub_bytes(), NULL));
                image.bytes[sites[site] + (uint32_t)byte] ^= 0x10;
            }
        }
        CHECK(!text_watch_install(image.bytes, image.size, image.entry, kImages[i][2], stubs, text_watch_stub_bytes() - 1, NULL));
        CHECK(!memcmp(code, image.bytes, image.size));
        printf("%s: %d places\n", kImages[i][0], (int)TEXT_WATCH_SITES);
        free(code);
        free(stubs);
        free(image.bytes);
    }
    uint32_t sites[TEXT_WATCH_SITES];
    const uint8_t small[64] = {0};
    CHECK(!text_watch_locate(small, sizeof(small), "CUSA19610-1.00", sites) && !text_watch_locate(small, sizeof(small), "CUSA99999-1.00", sites) &&
          !text_watch_locate(small, sizeof(small), NULL, sites));
}

typedef struct {
    uint8_t *image;
    uint64_t size;
    uint32_t sites[TEXT_WATCH_SITES];
} MadeGame;

/* An image with nothing but the ten functions, each at its real place and ending in a return of what it read. */
static int make_game(MadeGame *game) {
    BootImage real = {0};
    if (!boot_image_load_build("CUSA19610-1.00", "image-1.00", &real)) return 0;
    CHECK(text_watch_locate(real.bytes, real.size, "CUSA19610-1.00", game->sites));
    free(real.bytes);
    game->size = 0x700000;
    game->image = test_pages(game->size + CODE, 1);
    if (!game->image) return 0;
    static const uint8_t ask[] = {0x48, 0x89, 0xf8, 0x39, 0x70, 0x14, 0x76, 0x09, 0x48, 0x63, 0xce, 0x48, 0x8b, 0x44, 0xc8, 0x20, 0xc3, 0x31, 0xc0, 0xc3};
    static const uint8_t give[] = {0x48, 0x89, 0xf8, 0x39, 0x70, 0x14, 0x76, 0x0c, 0x48, 0x63, 0xce, 0x48, 0x8b, 0x74, 0xc8, 0x20, 0x48, 0x89, 0xf0, 0xc3, 0x31, 0xc0, 0xc3};
    for (int i = 0; i < TEXT_WATCH_SITES; ++i) {
        const int gives = i >= TEXT_WATCH_ASKED;
        memcpy(game->image + game->sites[i] - 11, gives ? give : ask, gives ? sizeof(give) : sizeof(ask));
    }
    return 1;
}
typedef uint64_t(GUEST_HOOK_ABI *Lookup)(const void *table, uint32_t record);
static Lookup lookup_of(const MadeGame *game, int site) { return (Lookup)(uintptr_t)(game->image + game->sites[site] - 11); }

typedef struct {
    uint32_t head[8];
    uint64_t text[RECORDS];
} Table;
static void fill(Table *table, uint32_t bytes, uint32_t records) {
    memset(table, 0, sizeof(*table));
    table->head[1] = bytes;
    table->head[5] = records;
    for (uint64_t i = 0; i < records; ++i) table->text[i] = 0x1000 + i;
}
static int bit(const uint64_t *bits, uint32_t record) { return (int)(bits[record / 64] >> record % 64 & 1); }

static const MadeGame *shared;
static Table first, second, stranger;

static THREAD_RESULT reader(void *which) {
    const uint32_t start = (uint32_t)(uintptr_t)which;
    for (uint32_t round = 0; round < 2000; ++round) {
        for (uint32_t record = start; record < RECORDS; record += READERS) lookup_of(shared, 3)(&first, record);
        lookup_of(shared, 0)(&stranger, 1);
    }
    return 0;
}

static void test_running(MadeGame *game) {
    static uint64_t asked[2][4], given[2][4], unknown;
    fill(&first, 5000, RECORDS);
    fill(&second, 5000, 7); /* the same size, another count */
    fill(&stranger, 4000, 9);
    const TextWatchTable tables[] = {{5000, RECORDS, asked[0], given[0]}, {5000, 7, asked[1], given[1]}};
    const TextWatchList list = {tables, 2, &unknown};
    CHECK(text_watch_install(game->image, game->size, 0, "CUSA19610-1.00", game->image + game->size, CODE, &list));
    for (int site = 0; site < TEXT_WATCH_SITES; ++site) {
        const uint32_t record = (uint32_t)(60 + site);
        CHECK(lookup_of(game, site)(&first, record) == 0x1000 + record);
        CHECK(bit(asked[0], record) == (site < TEXT_WATCH_ASKED) && bit(given[0], record) == (site >= TEXT_WATCH_ASKED));
        CHECK(lookup_of(game, site)(&first, RECORDS) == 0); /* refused by the game before the hook */
    }
    CHECK(lookup_of(game, 0)(&second, 6) == 0x1006 && asked[1][0] == 1u << 6 && !given[1][0] && !unknown);
    CHECK(lookup_of(game, 0)(&stranger, 3) == 0x1003 && unknown == 1);

    shared = game;
    unknown = 0;
    Thread threads[READERS];
    for (uintptr_t i = 0; i < READERS; ++i) threads[i] = thread_start(reader, (void *)i);
    for (int i = 0; i < READERS; ++i) thread_join(threads[i]);
    int all = 1;
    for (uint32_t record = 0; record < RECORDS; ++record) all &= bit(given[0], record);
    CHECK(all && unknown == READERS * 2000 && !(given[0][3] >> (RECORDS - 192)));

    const clock_t began = clock();
    for (uint32_t i = 0; i < 1000000; ++i) lookup_of(game, 3)(&first, i % RECORDS);
    const double each = (double)(clock() - began) / CLOCKS_PER_SEC * 1000; /* ns */
    printf("one watched lookup: %.0f ns\n", each);
    CHECK(each < 2000);

    memset(given, 0, sizeof(given));
    text_watch_use(NULL);
    CHECK(lookup_of(game, 5)(&first, 9) == 0x1009 && !given[0][0]);
}

/* What a hook must leave as it was: the other registers, the vector ones the stub does not save, and the flags. */
static void test_registers(const MadeGame *game) {
#if defined(__x86_64__)
    static uint64_t asked[4], given[4], unknown;
    const TextWatchTable table = {5000, RECORDS, asked, given};
    const TextWatchList list = {&table, 1, &unknown};
    text_watch_use(&list);
    uint64_t in[2] = {0x1122334455667788u, 0x99aabbccddeeff00u}, low[2] = {0}, high[2] = {0}, kept = 0, read = 0;
    const Lookup call = lookup_of(game, 9);
    __asm__ volatile("movups %[in], %%xmm8\n\tmovups %[in], %%xmm15\n\tmovups %[in], %%xmm3\n\tmovq $77, %%r10\n\t"
                     "call *%[call]\n\t"
                     "movups %%xmm8, %[low]\n\tmovups %%xmm15, %[high]\n\tmovq %%r10, %[kept]\n\t"
                     : [low] "=m"(low), [high] "=m"(high), [kept] "=m"(kept), "=a"(read)
                     : [in] "m"(in), [call] "r"(call), "D"(&first), "S"((uint64_t)5)
                     : "rcx", "rdx", "r8", "r9", "r10", "r11", "xmm3", "xmm8", "xmm15", "cc", "memory");
    CHECK(read == 0x1005 && kept == 77 && !memcmp(low, in, sizeof(in)) && !memcmp(high, in, sizeof(in)) && bit(given, 5));
    text_watch_use(NULL);
#else
    (void)game;
#endif
}

int main(void) {
    test_real_code();
    MadeGame game = {0};
    if (make_game(&game)) {
        test_running(&game);
        test_registers(&game);
        test_pages_free(game.image, game.size + CODE);
    } else {
        CHECK(!boot_image_required());
        printf("skipped: the hooks were not run, there is no boot image of CUSA19610-1.00\n");
    }
    printf("text watch: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
