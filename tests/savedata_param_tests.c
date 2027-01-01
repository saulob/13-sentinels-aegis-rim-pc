/* param.bin of a save: whatever fails or ends the port while it writes, the file is the old one or the whole new one. The real
 * save layer over file calls that fail on request, and copies of this program that end or write at the same time. */
#define _GNU_SOURCE
#include "runtime.h"
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef _WIN32
#include <process.h>
#include <sys/utime.h>
#else
#include <ftw.h>
#include <sys/wait.h>
#include <utime.h>
#endif

enum Point { NOWHERE, AT_OPEN, AT_WRITE, AT_FLUSH, AT_SYNC, AT_CLOSE, AT_REPLACE, POINTS };
static const char *const point_names[] = {"", "open", "write", "flush", "sync", "close", "replace"};
static int failing, ending; /* a Point: the call that fails, or before which the process ends */
static int refusals = 1 << 20; /* how many replacements in a row fail */

static int stops(int point) {
    if (ending == point) _Exit(77);
    return failing == point;
}
static FILE *open_file(const char *path, const char *mode) {
    if (*mode == 'w' && stops(AT_OPEN)) { errno = EACCES; return NULL; }
    return fopen(path, mode);
}
static size_t write_part(const void *data, size_t size, size_t count, FILE *f) {
    if (ending == AT_WRITE || failing == AT_WRITE) {
        fwrite(data, 1, size * count / 3, f);
        fflush(f);
        if (stops(AT_WRITE)) { errno = ENOSPC; return 0; }
    }
    return fwrite(data, size, count, f);
}
static int flush_file(FILE *f) { return stops(AT_FLUSH) ? EOF : fflush(f); }
static int sync_file(int fd) { return stops(AT_SYNC) ? -1 : fsync(fd); }
static int close_file(FILE *f) {
    const int failed = ending == AT_CLOSE || failing == AT_CLOSE ? stops(AT_CLOSE) : 0;
    return fclose(f) || failed ? EOF : 0;
}
static int refuses(void) { return stops(AT_REPLACE) && refusals-- > 0; }
#ifdef _WIN32
static int replace_host(const char *from, const char *to) { return refuses() ? -1 : compat_replace_file(from, to); }
#undef fsync
#define compat_replace_file replace_host
#else
static int replace_host(const char *from, const char *to) { return refuses() ? -1 : rename(from, to); }
#define rename replace_host
#endif
#define fopen open_file
#define fwrite write_part
#define fflush flush_file
#define fsync sync_file
#define fclose close_file
#include TSR_RUNTIME_SAVEDATA
#undef fopen
#undef fwrite
#undef fflush
#undef fclose

static int checks, failures;
#define CHECK(condition) do { ++checks; if (!(condition)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #condition); } } while (0)

uintptr_t runtime_lookup(const RuntimeExport *table, size_t count, const char *name) {
    for (size_t i = 0; i < count; ++i) if (!strcmp(table[i].name, name)) return (uintptr_t)table[i].function;
    return 0;
}
int32_t runtime_guest_errno(int e) { return e; }
int32_t *runtime_errno(void) { static int32_t value; return &value; }

static char user_root[700], meta_dir[900], param_file[960];

/* The exports as the game calls them. */
static int32_t mount_save(uint32_t mode, MountResult *result) {
    static DirName dir = {"SAVEDATA00"};
    Mount2 m = {.user = 1, .dir = &dir, .blocks = 1024, .mode = mode};
    memset(result, 0, sizeof(*result));
    return ((int32_t (ABI *)(const Mount2 *, MountResult *))runtime_savedata_resolve("sceSaveDataMount2"))(&m, result);
}
static void umount_save(const MountResult *r) { ((int32_t (ABI *)(const MountPoint *))runtime_savedata_resolve("sceSaveDataUmount"))(&r->point); }
static int32_t set_all(const MountResult *r, const Param *p) {
    return ((int32_t (ABI *)(const MountPoint *, uint32_t, const void *, uint64_t))runtime_savedata_resolve("sceSaveDataSetParam"))(&r->point, 0, p, sizeof(*p));
}
static Param filled(char letter) {
    Param p; memset(&p, 0, sizeof(p));
    memset(p.title, letter, sizeof(p.title) - 1);
    memset(p.subtitle, letter, sizeof(p.subtitle) - 1);
    memset(p.detail, letter, sizeof(p.detail) - 1);
    p.user_param = (uint32_t)letter;
    return p;
}
/* The letter a whole file is made of; 0 when it is none, is cut or mixes two. */
static char letter_of(const char *path) {
    Param p; char extra;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    const int whole = fread(&p, sizeof(p), 1, f) == 1 && fread(&extra, 1, 1, f) == 0;
    fclose(f);
    if (!whole) return 0;
    const Param same = filled(p.title[0]);
    return !memcmp(p.title, same.title, sizeof(p.title)) && !memcmp(p.subtitle, same.subtitle, sizeof(p.subtitle)) &&
           !memcmp(p.detail, same.detail, sizeof(p.detail)) && p.user_param == same.user_param ? p.title[0] : 0;
}
static int files_beside(void) {
    int count = 0;
    DIR *d = opendir(meta_dir);
    for (struct dirent *e; d && (e = readdir(d));) count += e->d_name[0] != '.' && strcmp(e->d_name, "param.bin");
    if (d) closedir(d);
    return count;
}
static void new_save(char letter) {
    MountResult r;
    failing = ending = NOWHERE;
    remove_tree(user_root);
    initialized = 1;
    CHECK(mount_save(MODE_CREATE | 2, &r) == 0);
    const Param p = filled(letter);
    CHECK(set_all(&r, &p) == 0);
    umount_save(&r);
    CHECK(letter_of(param_file) == letter && !files_beside());
}

/* ----------------------------------------------------------------- other processes --- */

static const char *self;
static intptr_t start_child(const char *what, const char *point) {
    char defect[16]; snprintf(defect, sizeof(defect), "%d", param_defect);
#ifdef _WIN32
    char quoted[1200]; snprintf(quoted, sizeof(quoted), "\"%s\"", self);
    return _spawnl(_P_NOWAIT, self, quoted, what, point, defect, NULL);
#else
    const pid_t child = fork();
    if (!child) { execl(self, self, what, point, defect, (char *)NULL); _exit(99); }
    return child;
#endif
}
static int child_result(intptr_t child) {
    int status = -1;
#ifdef _WIN32
    if (child == -1 || _cwait(&status, child, 0) == -1) return -1;
    return status;
#else
    if (child < 0 || waitpid((pid_t)child, &status, 0) < 0) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}
static int as_child(char **args) {
    param_defect = atoi(args[2]);
    initialized = 1;
    MountResult r;
    if (mount_save(2, &r)) return 3;
    if (!strcmp(args[0], "--end")) {
        const Param p = filled('N');
        ending = atoi(args[1]);
        set_all(&r, &p);
        return 4; /* it was to end before this */
    }
    const Param p = filled(*args[1]);
    for (int i = 0; i < 150; ++i) if (set_all(&r, &p)) return 5;
    return 0;
}

/* --------------------------------------------------------------------- the rules --- */

typedef const char *(*Rule)(void); /* what is wrong, or NULL */

static const char *failed_write(void) {
    for (int point = AT_OPEN; point < POINTS; ++point) {
        new_save('O');
        MountResult r;
        const Param next = filled('N');
        CHECK(mount_save(2, &r) == 0);
        failing = point;
        refusals = 1 << 20;
        const int32_t result = set_all(&r, &next);
        failing = NOWHERE;
        const char found = letter_of(param_file);
        const int left = files_beside();
        umount_save(&r);
        if (found != 'O') { printf("a failed %s\n", point_names[point]); return "the old file is lost"; }
        if (!result) return "the failure is not told";
        if (left) return "a part of the new file stays";
        CHECK(mount_save(2, &r) == 0 && set_all(&r, &next) == 0 && letter_of(param_file) == 'N');
        umount_save(&r);
    }
    return NULL;
}
static const char *ended_process(void) {
    for (int point = AT_OPEN; point < POINTS; ++point) {
        new_save('O');
        char number[8]; snprintf(number, sizeof(number), "%d", point);
        const int code = child_result(start_child("--end", number));
        CHECK(code == 77);
        if (letter_of(param_file) != 'O') { printf("ended before %s\n", point_names[point]); return "the old file is lost"; }
    }
    return NULL;
}
static const char *leftovers(void) {
    new_save('O');
    char old[1000], fresh[1000];
    snprintf(old, sizeof(old), "%s/abc.1~", meta_dir);
    snprintf(fresh, sizeof(fresh), "%s/abd.2~", meta_dir);
    for (int i = 0; i < 2; ++i) { FILE *f = fopen(i ? fresh : old, "wb"); CHECK(f && fwrite("part", 1, 4, f) == 4); if (f) fclose(f); }
    struct utimbuf hour_ago = {time(NULL) - 3600, time(NULL) - 3600};
    CHECK(!utime(old, &hour_ago));
    MountResult r;
    CHECK(mount_save(MODE_RDONLY, &r) == 0);
    umount_save(&r);
    if (files_beside() != 2) return "a read-only mount changes the save";
    CHECK(mount_save(2, &r) == 0);
    umount_save(&r);
    struct stat st;
    if (!stat(old, &st)) return "what an ended run left stays";
    if (stat(fresh, &st)) return "what another run is writing is removed";
    return letter_of(param_file) == 'O' ? NULL : "the old file is lost";
}
static const char *cut_file(void) { /* as 0.1.0 could leave it */
    new_save('O');
    const Param p = filled('O');
    FILE *f = fopen(param_file, "wb");
    CHECK(f && fwrite(&p, 1, 700, f) == 700);
    if (f) fclose(f);
    Param read;
    if (runtime_savedata_param(1, "SAVEDATA00", &read) != -1) return "a cut file counts as whole";
    MountResult r;
    CHECK(mount_save(2, &r) == 0);
    const int32_t result = ((int32_t (ABI *)(const MountPoint *, uint32_t, const void *, uint64_t))runtime_savedata_resolve("sceSaveDataSetParam"))(&r.point, 1, "New", 4);
    umount_save(&r);
    if (result) return "the save cannot be written again";
    CHECK(!runtime_savedata_param(1, "SAVEDATA00", &read) && !strcmp(read.title, "New"));
    return read.detail[0] || read.subtitle[0] ? "parts of a cut file are used" : NULL;
}
static const char *held_for_a_moment(void) {
    new_save('O');
    MountResult r;
    CHECK(mount_save(2, &r) == 0);
    const Param next = filled('N');
    failing = AT_REPLACE;
    refusals = 5;
    const int32_t result = set_all(&r, &next);
    failing = NOWHERE;
    umount_save(&r);
    return result || letter_of(param_file) != 'N' ? "a moment's refusal loses the save" : NULL;
}
static const char *failed_creation(void) {
    failing = NOWHERE;
    remove_tree(user_root);
    initialized = 1;
    MountResult r;
    failing = AT_WRITE;
    const int32_t result = mount_save(MODE_CREATE | 2, &r);
    failing = NOWHERE;
    if (!result) return "the failure is not told";
    CHECK(mount_save(2, &r) == ERR_NOT_FOUND);
    if (mount_save(MODE_CREATE | 2, &r)) return "the save cannot be created afterwards";
    umount_save(&r);
    return NULL;
}
/* Two copies of the game on one save, while a third reads it. */
static const char *two_games(void) {
    new_save('A');
    const intptr_t children[2] = {start_child("--write", "A"), start_child("--write", "B")};
    int reads = 0, wrong = 0;
    const time_t limit = time(NULL) + 60;
    for (char seen[2] = {0, 0}; time(NULL) < limit && (!seen[0] || !seen[1] || reads < 50);) {
        const char letter = letter_of(param_file);
        if (letter) { ++reads; if (letter == 'A') seen[0] = 1; if (letter == 'B') seen[1] = 1; }
        else { struct stat st; wrong += !stat(param_file, &st) && st.st_size != (off_t)sizeof(Param); }
        nanosleep(&(struct timespec){0, 200000}, NULL);
    }
    const int first = child_result(children[0]), second = child_result(children[1]);
    CHECK(reads >= 50);
    if (first || second) { printf("the writers ended with %d and %d\n", first, second); return "a write fails beside another"; }
    if (wrong || !letter_of(param_file)) return "two writers mix their files";
    return files_beside() ? "a part of the new file stays" : NULL;
}
#ifdef _WIN32
static const char *locked_file(void) {
    new_save('O');
    MountResult r;
    CHECK(mount_save(2, &r) == 0);
    const Param next = filled('N');
    FILE *held = fopen(param_file, "rb"); /* the C library does not share deletion */
    CHECK(held != NULL);
    const int32_t result = set_all(&r, &next);
    if (held) fclose(held);
    const char found = letter_of(param_file);
    umount_save(&r);
    if (!result) return "the failure is not told";
    return found != 'O' || files_beside() ? "the old file is lost" : NULL;
}
#endif

static void holds(int number, const char *name, Rule rule) {
    printf("start   %d %s\n", number, name);
    const char *const wrong = rule();
    if (wrong) printf("wrong: %s\n", wrong);
    CHECK(!wrong);
}
static void detects(int number, const char *name, int defect, Rule rule, const char *problem) {
    printf("start   %d %s\n", number, name);
    param_defect = defect;
    const char *const wrong = rule();
    param_defect = PARAM_SOUND;
    printf("with the defect: %s\n", wrong ? wrong : "nothing wrong");
    CHECK(wrong && !strcmp(wrong, problem));
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    self = argv[0];
    snprintf(user_root, sizeof(user_root), "%s/user", TSR_SAVEDATA_TEST_ROOT);
    snprintf(meta_dir, sizeof(meta_dir), "%s/savedata/1/CUSA19610/SAVEDATA00.sce_sys", user_root);
    snprintf(param_file, sizeof(param_file), "%s/param.bin", meta_dir);
    runtime_file_configure(TSR_SAVEDATA_TEST_ROOT, user_root);
    runtime_savedata_configure("CUSA19610");
    if (argc == 4) return as_child(argv + 1);

    holds(1241, "each step of a write fails: disk full, denied, refused", failed_write);
    holds(1242, "the process ends before each step", ended_process);
    holds(1243, "what an ended run left is cleared, another's is not", leftovers);
    holds(1244, "a file cut short by 0.1.0", cut_file);
    holds(1245, "a scanner has the file open for a moment", held_for_a_moment);
    holds(1246, "a new save that cannot be written", failed_creation);
    holds(1247, "two running games write one save", two_games);
#ifdef _WIN32
    holds(1248, "the file is open in another program all the time", locked_file);
#else
    puts("not applicable: Linux replaces a file that is open");
#endif
    detects(1251, "written in place, the disk fills up", PARAM_IN_PLACE, failed_write, "the old file is lost");
    detects(1252, "written in place, the process ends", PARAM_IN_PLACE, ended_process, "the old file is lost");
    detects(1253, "a failure the game is not told of", PARAM_FAILURE_IGNORED, failed_write, "the failure is not told");
    detects(1254, "parts of a cut file", PARAM_PART_READ, cut_file, "parts of a cut file are used");
    detects(1255, "leftovers are never cleared", PARAM_LEFTOVERS_KEPT, leftovers, "what an ended run left stays");
    detects(1256, "one try only", PARAM_ONE_TRY, held_for_a_moment, "a moment's refusal loses the save");
    remove_tree(user_root);
    printf("savedata param: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
