/* Issue 2: game files as the running game reads them with a mod laid over them, through the real guest file layer. The
 * files on disk are compared before and after. */
#include "runtime.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int checks, failures;
#define CHECK(condition) do { ++checks; if (!(condition)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #condition); } } while (0)

uintptr_t runtime_lookup(const RuntimeExport *table, size_t count, const char *name) {
    for (size_t i = 0; i < count; ++i) if (!strcmp(table[i].name, name)) return (uintptr_t)table[i].function;
    return 0;
}
int32_t runtime_guest_errno(int e) { return e == ENOENT ? 2 : e == EBADF ? 9 : e == EROFS ? 30 : 5; }
static int32_t guest_errno_value;
int32_t *runtime_errno(void) { return &guest_errno_value; }

enum { ORIGINAL = 200000, LENGTH = 260000, STAT_SIZE = 72 };
static unsigned char original[ORIGINAL], expected[LENGTH], buffer[LENGTH + 64];
static unsigned char in_memory[3000], in_file[20000];
static char root[600], archive[700], other[700], mod_file[700];

static void fill(unsigned char *out, size_t size, uint32_t seed) {
    for (size_t i = 0; i < size; ++i) { seed = seed * 1103515245u + 12345u; out[i] = (unsigned char)(seed >> 16 | 1); }
}
static int write_host(const char *path, const void *data, size_t size) {
    FILE *f = fopen(path, "wb");
    const int written = f && fwrite(data, 1, size, f) == size;
    return f && !fclose(f) && written;
}
static int host_holds(const char *path, const void *data, size_t size) {
    static unsigned char now[ORIGINAL + 1];
    FILE *f = fopen(path, "rb");
    const size_t got = f ? fread(now, 1, sizeof(now), f) : 0;
    if (f) fclose(f);
    return got == size && !memcmp(now, data, size);
}
static int64_t seen_size(const char *guest) {
    _Alignas(8) unsigned char info[120];
    int64_t size = -1;
    if (!runtime_file_stat(guest, info)) memcpy(&size, info + STAT_SIZE, sizeof(size));
    return size;
}

/* A file made while it is read; nothing when `context` is NULL. */
static int read_made(void *context, uint64_t offset, void *out, uint64_t size) {
    if (context) memcpy(out, (const unsigned char *)context + offset, size);
    return context != NULL;
}

/* The patches of a mod: one from memory, one from a file, two in a row from the same file, one made while it is read, and
 * one past the end. */
static void laid_over(RuntimeFilePatch *patches, size_t *count) {
    const RuntimeFilePatch all[] = {
        {1000, 3000, in_memory, NULL, 0, NULL, NULL},
        {50000, 7000, NULL, mod_file, 100, NULL, NULL},
        {57000, 13, NULL, mod_file, 0, NULL, NULL},
        {70000, 2500, NULL, NULL, 0, read_made, in_memory},
        {ORIGINAL - 500, 1500, NULL, mod_file, 9000, NULL, NULL},
        {LENGTH - 10, 10, in_memory, NULL, 0, NULL, NULL},
    };
    *count = sizeof(all) / sizeof(all[0]);
    memcpy(patches, all, sizeof(all));
    memset(expected, 0, sizeof(expected));
    memcpy(expected, original, ORIGINAL);
    for (size_t i = 0; i < *count; ++i)
        memcpy(expected + all[i].offset, all[i].read ? all[i].context : all[i].data ? (const unsigned char *)all[i].data : in_file + all[i].file_offset, all[i].size);
}

static void test_reads(void) {
    RuntimeFilePatch patches[8];
    size_t count;
    laid_over(patches, &count);
    CHECK(!runtime_file_overlay("/app0/ROBO_US.CPK", LENGTH, patches, count));
    CHECK(seen_size("/app0/ROBO_US.CPK") == LENGTH && seen_size("ROBO_US.CPK") == LENGTH && seen_size("/app0/robo_us.cpk") == LENGTH);
    CHECK(seen_size("/app0/OTHER.CPK") == ORIGINAL);

    const int fd = (int)runtime_file_open("/app0/ROBO_US.CPK", 0, 0);
    CHECK(fd >= 0);
    CHECK(runtime_file_pread(fd, buffer, LENGTH, 0) == LENGTH && !memcmp(buffer, expected, LENGTH));
    CHECK(runtime_file_lseek(fd, 0, 2) == LENGTH && runtime_file_read(fd, buffer, 64) == 0);
    CHECK(runtime_file_lseek(fd, -10, 2) == LENGTH - 10 && runtime_file_read(fd, buffer, 64) == 10 && !memcmp(buffer, expected + LENGTH - 10, 10));
    CHECK(runtime_file_pread(fd, buffer, 64, LENGTH) == 0 && runtime_file_pread(fd, buffer, 64, LENGTH + 5000) == 0);

    /* Every read around every edge, whole and in part. */
    int wrong = 0;
    for (size_t i = 0; i < count; ++i)
        for (int edge = 0; edge < 2; ++edge)
            for (int before = 0; before <= 3; ++before)
                for (int size = 1; size <= 9; ++size) {
                    const int64_t at = (int64_t)(patches[i].offset + (edge ? patches[i].size : 0)) - before;
                    const int64_t want = at + size > LENGTH ? LENGTH - at : size;
                    wrong += runtime_file_pread(fd, buffer, (uint64_t)size, at) != want || memcmp(buffer, expected + at, (size_t)want);
                }
    CHECK(!wrong);

    /* Read from start to end in uneven parts, as the game streams an archive. */
    uint32_t seed = 7;
    int64_t at = runtime_file_lseek(fd, 0, 0);
    while (at < LENGTH) {
        seed = seed * 1103515245u + 12345u;
        const uint64_t size = 1 + (seed >> 16) % 9000;
        const int64_t got = runtime_file_read(fd, buffer, size);
        wrong += got <= 0 || memcmp(buffer, expected + at, (size_t)got);
        if (got <= 0) break;
        at += got;
        wrong += runtime_file_lseek(fd, 0, 1) != at;
    }
    CHECK(at == LENGTH && !wrong);
    CHECK(runtime_file_write(fd, "x", 1) < 0 && runtime_file_open("/app0/ROBO_US.CPK", 1, 0) < 0);
    CHECK(!runtime_file_close(fd));

    const int plain = (int)runtime_file_open("/app0/OTHER.CPK", 0, 0);
    CHECK(runtime_file_pread(plain, buffer, LENGTH, 0) == ORIGINAL && !memcmp(buffer, original, ORIGINAL));
    CHECK(!runtime_file_close(plain));

    runtime_file_clear_overlays();
    const int again = (int)runtime_file_open("/app0/ROBO_US.CPK", 0, 0);
    CHECK(seen_size("/app0/ROBO_US.CPK") == ORIGINAL);
    CHECK(runtime_file_pread(again, buffer, LENGTH, 0) == ORIGINAL && !memcmp(buffer, original, ORIGINAL));
    CHECK(!runtime_file_close(again));
}

/* A file that cannot be made fails the reads that need it and no other. */
static void test_failed_makes(void) {
    const RuntimeFilePatch failing = {1000, 100, NULL, NULL, 0, read_made, NULL};
    CHECK(!runtime_file_overlay("/app0/ROBO_US.CPK", LENGTH, &failing, 1));
    const int fd = (int)runtime_file_open("/app0/ROBO_US.CPK", 0, 0);
    CHECK(runtime_file_pread(fd, buffer, 64, 1090) < 0 && runtime_file_pread(fd, buffer, 1000, 500) < 0);
    CHECK(runtime_file_pread(fd, buffer, 1000, 0) == 1000 && runtime_file_pread(fd, buffer, 64, 1100) == 64 && !memcmp(buffer, original + 1100, 64));
    CHECK(!runtime_file_close(fd));
    runtime_file_clear_overlays();
}

static void test_refusals(void) {
    char absent[800], folder[800];
    snprintf(absent, sizeof(absent), "%s/absent.ftx", root);
    snprintf(folder, sizeof(folder), "%s/app0", root);
    const RuntimeFilePatch good = {0, 10, in_memory, NULL, 0, NULL, NULL};
    const RuntimeFilePatch bad[] = {
        {LENGTH - 9, 10, in_memory, NULL, 0, NULL, NULL},
        {LENGTH + 1, 0, in_memory, NULL, 0, NULL, NULL},
        {UINT64_MAX - 4, 10, in_memory, NULL, 0, NULL, NULL},
        {0, 10, NULL, NULL, 0, NULL, NULL},
        {0, 10, NULL, absent, 0, NULL, NULL},
        {0, 10, NULL, folder, 0, NULL, NULL},
        {0, sizeof(in_file) + 1, NULL, mod_file, 0, NULL, NULL},
        {0, 10, NULL, mod_file, sizeof(in_file) - 9, NULL, NULL},
        {0, 10, NULL, mod_file, UINT64_MAX - 4, NULL, NULL},
        {LENGTH - 9, 10, NULL, NULL, 0, read_made, in_memory},
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        const RuntimeFilePatch both[] = {good, bad[i]};
        CHECK(runtime_file_overlay("/app0/ROBO_US.CPK", LENGTH, both, 2) == -1);
        CHECK(seen_size("/app0/ROBO_US.CPK") == ORIGINAL);
    }
    CHECK(runtime_file_overlay(NULL, LENGTH, &good, 1) == -1);
    CHECK(!runtime_file_overlay("/app0/ROBO_US.CPK", LENGTH, &good, 1));
    CHECK(runtime_file_overlay("/app0/robo_us.cpk", LENGTH, &good, 1) == -1);
    runtime_file_clear_overlays();

    /* More than fit are refused one by one, and clearing makes room again. */
    for (int round = 0; round < 3; ++round) {
        const RuntimeFilePatch from_file = {0, 10, NULL, mod_file, 0, NULL, NULL};
        int registered = 0;
        for (int i = 0; i < 40; ++i) {
            char name[64];
            snprintf(name, sizeof(name), "/app0/made up %d.CPK", i);
            registered += !runtime_file_overlay(name, LENGTH, &from_file, 1);
        }
        CHECK(registered >= 9 && registered < 40); /* a build has at most nine archives */
        runtime_file_clear_overlays();
    }
    CHECK(!remove(mod_file) && write_host(mod_file, in_file, sizeof(in_file))); /* nothing holds the mod's file open */
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    char app0[700], user[700];
    snprintf(root, sizeof(root), "%s", TSR_FILE_OVERLAY_TEST_ROOT);
    snprintf(app0, sizeof(app0), "%s/app0", root);
    snprintf(user, sizeof(user), "%s/user", root);
    snprintf(archive, sizeof(archive), "%s/ROBO_US.CPK", app0);
    snprintf(other, sizeof(other), "%s/OTHER.CPK", app0);
    snprintf(mod_file, sizeof(mod_file), "%s/tradu\xC3\xA7\xC3\xA3o font.ftx", root);
    mkdir(root, 0755);
    mkdir(app0, 0755);
    fill(original, sizeof(original), 1);
    fill(in_memory, sizeof(in_memory), 2);
    fill(in_file, sizeof(in_file), 3);
    if (!write_host(archive, original, ORIGINAL) || !write_host(other, original, ORIGINAL) || !write_host(mod_file, in_file, sizeof(in_file))) {
        puts("FAIL: the test's own files cannot be written");
        return 1;
    }
    runtime_file_configure(app0, user);

    test_reads();
    test_failed_makes();
    test_refusals();
    CHECK(host_holds(archive, original, ORIGINAL) && host_holds(other, original, ORIGINAL) && host_holds(mod_file, in_file, sizeof(in_file)));

    printf("file overlay: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
