#include "text_watch.h"

#include <stdio.h>
#include <string.h>

/* Built with -mgeneral-regs-only: the stubs save xmm0-7 only, and one site is in a function that uses the others. */

typedef struct {
    const char *build;
    uint32_t sites[TEXT_WATCH_SITES];
} BuildSites;

/* By code key: Europe has the USA's code. Each site is `mov rax or rsi, [rax + rcx * 8 + 0x20]`: rax the table, rcx a record in it. */
static const BuildSites kBuilds[] = {
    {"CUSA19610-1.00", {0x66e563, 0x66e583, 0x67200c, 0x6721a3, 0x672203, 0x6722d0, 0x67236a, 0x672431, 0x6724d0, 0x6738da}},
    {"CUSA19610-1.01", {0x6707a3, 0x6707c3, 0x67424c, 0x6743e3, 0x674443, 0x674510, 0x6745aa, 0x674671, 0x674710, 0x675b1a}},
    {"CUSA19610-1.02", {0x5a6d42, 0x5a6d62, 0x5aaeab, 0x5ab043, 0x5ab0a3, 0x5ab170, 0x5ab20a, 0x5ab2d1, 0x5ab370, 0x5acdb3}},
    {"CUSA10602-1.00", {0x6017d3, 0x6017f3, 0x604edc, 0x605073, 0x6050d3, 0x6051a0, 0x60523a, 0x605301, 0x6053a0, 0x6066cb}},
    {"CUSA10602-1.03", {0x66eba3, 0x66ebc3, 0x67266c, 0x672803, 0x672863, 0x672930, 0x6729ca, 0x672a91, 0x672b30, 0x673f48}},
    {"CUSA10602-1.04", {0x5a4fd2, 0x5a4ff2, 0x5a913b, 0x5a92d3, 0x5a9333, 0x5a9400, 0x5a949a, 0x5a9561, 0x5a9600, 0x5ab043}},
    {"CUSA18093-1.00", {0x6740c3, 0x6740e3, 0x6777dc, 0x677973, 0x6779d3, 0x677aa0, 0x677b3a, 0x677c01, 0x677ca0, 0x678fbb}},
};

enum { BEFORE = 8 }; /* bytes that is_site looks at before a site */
static const uint8_t kAsk[] = {0x48, 0x8b, 0x44, 0xc8, 0x20}, kGive[] = {0x48, 0x8b, 0x74, 0xc8, 0x20};

static const TextWatchList *watched;

static void note(const GuestRegs *regs, int given) {
    const TextWatchList *const list = __atomic_load_n(&watched, __ATOMIC_ACQUIRE);
    if (!list) return;
    const uint8_t *const table = (const uint8_t *)(uintptr_t)regs->rax;
    const uint32_t record = (uint32_t)regs->rcx, bytes = *(const uint32_t *)(table + 4), records = *(const uint32_t *)(table + 0x14);
    for (size_t i = 0; i < list->count; ++i) {
        const TextWatchTable *const known = &list->tables[i];
        if (known->bytes != bytes || known->records != records || record >= records) continue;
        uint64_t *const word = &(given ? known->given : known->asked)[record / 64];
        const uint64_t bit = (uint64_t)1 << record % 64;
        if (!(__atomic_load_n(word, __ATOMIC_RELAXED) & bit)) __atomic_fetch_or(word, bit, __ATOMIC_RELAXED);
        return;
    }
    __atomic_fetch_add(list->unknown, 1, __ATOMIC_RELAXED);
}

static void GUEST_HOOK_ABI on_ask(GuestRegs *regs) { note(regs, 0); }
static void GUEST_HOOK_ABI on_give(GuestRegs *regs) { note(regs, 1); }

/* cmp [rax+0x14], index; jbe; then the index into rcx: the count is checked right before. */
static int is_site(const uint8_t *at, int gives) {
    const int sign_extended = (at[-3] == 0x48 || at[-3] == 0x49) && at[-2] == 0x63 && at[-1] == 0xce;
    const int copied = at[-2] == 0x89 && (at[-1] == 0xf1 || at[-1] == 0xd9);
    if (!sign_extended && !copied) return 0;
    const uint8_t *const compare = at - (sign_extended || at[-3] == 0x44 ? 3 : 2) - 5;
    return compare[0] == 0x39 && (compare[1] == 0x70 || compare[1] == 0x58) && compare[2] == 0x14 && compare[3] == 0x76 &&
           !memcmp(at, gives ? kGive : kAsk, TEXT_WATCH_LENGTH);
}

int text_watch_locate(const uint8_t *image, uint64_t size, const char *build, uint32_t sites[TEXT_WATCH_SITES]) {
    for (size_t i = 0; build && i < sizeof(kBuilds) / sizeof(*kBuilds); ++i) {
        if (strcmp(build, kBuilds[i].build)) continue;
        for (int site = 0; site < TEXT_WATCH_SITES; ++site) {
            const uint32_t at = kBuilds[i].sites[site];
            if (at < BEFORE || (uint64_t)at + TEXT_WATCH_LENGTH > size || !is_site(image + at, site >= TEXT_WATCH_ASKED)) return 0;
            sites[site] = at;
        }
        return 1;
    }
    return 0;
}

size_t text_watch_stub_bytes(void) { return TEXT_WATCH_SITES * guest_hook_stub_size(); }

void text_watch_use(const TextWatchList *list) { __atomic_store_n(&watched, list, __ATOMIC_RELEASE); }

int text_watch_install(uint8_t *image, uint64_t size, uint64_t entry, const char *build, uint8_t *stubs, size_t stubs_size,
                       const TextWatchList *list) {
    uint32_t sites[TEXT_WATCH_SITES];
    if (!text_watch_locate(image, size, build, sites)) {
        puts("Text watch: not installed: the code that reads the text tables is not a known one");
        return 0;
    }
    GuestHook hooks[TEXT_WATCH_SITES];
    for (int i = 0; i < TEXT_WATCH_SITES; ++i) {
        hooks[i] = (GuestHook){i < TEXT_WATCH_ASKED ? "text asked for" : "text given", sites[i], TEXT_WATCH_LENGTH, {0}, i < TEXT_WATCH_ASKED ? on_ask : on_give};
        memcpy(hooks[i].original, image + sites[i], TEXT_WATCH_LENGTH);
    }
    const GuestImageId id = {size, entry};
    const GuestHookStatus status = guest_hooks_install(image, size, entry, &id, hooks, TEXT_WATCH_SITES, stubs, stubs_size, NULL);
    if (status != GUEST_HOOK_OK) {
        printf("Text watch: not installed: %s\n", guest_hook_status_text(status));
        return 0;
    }
    text_watch_use(list);
    printf("Text watch: %d places\n", (int)TEXT_WATCH_SITES);
    return 1;
}
