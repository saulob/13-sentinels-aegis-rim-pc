/* Save pictures on disk (issue 7): icon0.png through sceSaveDataSaveIcon and the save list's own decoder, and the slot
 * thumbnails inside ROBO13.DAT through the guest file calls. Everything happens in a scratch user folder whose path has
 * spaces and Unicode; the optional check of the user's saves reads copies. */
#include "runtime_savedata.c"
#include <png.h>

#include "png_bridge.h"

#define GUEST_RDONLY 0
#define GUEST_WRONLY 1
#define GUEST_RDWR 2
#define GUEST_CREAT 0x200
#define GUEST_TRUNC 0x400
#define MOUNT_RDWR 2
#define ICON_WIDTH 228
#define ICON_HEIGHT 128

static int checks, failures;
#define CHECK(condition) do { ++checks; if (!(condition)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #condition); } } while (0)

uintptr_t runtime_lookup(const RuntimeExport *table, size_t count, const char *name) {
    for (size_t i = 0; i < count; ++i) if (!strcmp(table[i].name, name)) return (uintptr_t)table[i].function;
    return 0;
}
int32_t runtime_guest_errno(int e) { return e == ENOENT ? 2 : 5; }
static int32_t guest_errno_value;
int32_t *runtime_errno(void) { return &guest_errno_value; }

typedef int32_t (ABI *InitializeFn)(const void *);
typedef int32_t (ABI *Mount2Fn)(const Mount2 *, MountResult *);
typedef int32_t (ABI *TransferFn)(const TransferringMount *, MountResult *);
typedef int32_t (ABI *UmountFn)(const MountPoint *);
typedef int32_t (ABI *IconFn)(const MountPoint *, const Icon *);
typedef int32_t (ABI *DeleteFn)(const Delete *);
typedef int64_t (ABI *OpenFn)(const char *, int, int);
typedef int64_t (ABI *CloseFn)(int);
typedef int64_t (ABI *PreadFn)(int, void *, uint64_t, int64_t);
typedef int64_t (ABI *PwriteFn)(int, const void *, uint64_t, int64_t);

static struct {
    InitializeFn init; Mount2Fn mount2; TransferFn transfer; UmountFn umount; IconFn icon; DeleteFn remove;
    OpenFn open; CloseFn close; PreadFn pread; PwriteFn pwrite;
} api;

static void *resolved(uintptr_t address, const char *name) {
    if (!address) { printf("FAIL: export %s is missing\n", name); exit(1); }
    return (void *)address;
}
#define SAVE_EXPORT(name) resolved(runtime_savedata_resolve(name), name)
#define FILE_EXPORT(name) resolved(runtime_file_resolve(name), name)
static void resolve_api(void) {
    api.init = SAVE_EXPORT("sceSaveDataInitialize3");
    api.mount2 = SAVE_EXPORT("sceSaveDataMount2");
    api.transfer = SAVE_EXPORT("sceSaveDataTransferringMount");
    api.umount = SAVE_EXPORT("sceSaveDataUmount");
    api.icon = SAVE_EXPORT("sceSaveDataSaveIcon");
    api.remove = SAVE_EXPORT("sceSaveDataDelete");
    api.open = FILE_EXPORT("sceKernelOpen");
    api.close = FILE_EXPORT("sceKernelClose");
    api.pread = FILE_EXPORT("sceKernelPread");
    api.pwrite = FILE_EXPORT("sceKernelPwrite");
}

static char test_root[600], user_root[700];

/* A whole host file; NULL when it cannot be read. */
static unsigned char *read_whole(const char *path, size_t *size) {
    *size = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    const long length = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *data = length < 0 ? NULL : malloc((size_t)length + 1);
    if (data) *size = fread(data, 1, (size_t)length, f);
    fclose(f);
    return data;
}
static int write_host(const char *path, const void *data, size_t size) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    const int written = fwrite(data, 1, size, f) == size;
    return !fclose(f) && written;
}
static int holds(const char *path, const void *data, size_t size) {
    size_t found;
    unsigned char *bytes = read_whole(path, &found);
    const int same = bytes && found == size && !memcmp(bytes, data, size);
    free(bytes);
    return same;
}
static int exists(const char *path) { struct stat st; return !stat(path, &st); }

typedef struct { unsigned char *data; size_t size; } Png;

static void pixel_of(int scene, int x, int y, unsigned char *rgba) {
    rgba[0] = (unsigned char)(x * 3 + scene * 40);
    rgba[1] = (unsigned char)(y * 5 + scene * 70);
    rgba[2] = (unsigned char)((x ^ y) + scene * 90);
    rgba[3] = (unsigned char)(255 - (x + y + scene) % 256);
}
enum { SCENE_BLACK = -1 };
static unsigned char *picture_of(int scene, int width, int height) {
    unsigned char *rgba = calloc((size_t)width * (size_t)height, 4);
    if (!rgba) exit(1);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            unsigned char *at = rgba + ((size_t)y * (size_t)width + (size_t)x) * 4;
            if (scene == SCENE_BLACK) at[3] = 255; else pixel_of(scene, x, y, at);
        }
    }
    return rgba;
}
static Png encode(int scene, int width, int height) {
    unsigned char *rgba = picture_of(scene, width, height);
    png_image image; memset(&image, 0, sizeof(image));
    image.version = PNG_IMAGE_VERSION;
    image.width = (png_uint_32)width; image.height = (png_uint_32)height; image.format = PNG_FORMAT_RGBA;
    png_alloc_size_t size = PNG_IMAGE_PNG_SIZE_MAX(image);
    Png png = {malloc(size), 0};
    if (!png.data || !png_image_write_to_memory(&image, png.data, &size, 0, rgba, 0, NULL)) { printf("FAIL: libpng: %s\n", image.message); exit(1); }
    png.size = size;
    free(rgba);
    return png;
}
static int shows(const char *path, int scene) {
    PngPicture picture;
    if (!png_bridge_load(path, &picture)) return 0;
    int same = picture.width == ICON_WIDTH && picture.height == ICON_HEIGHT;
    if (same) {
        unsigned char *expected = picture_of(scene, ICON_WIDTH, ICON_HEIGHT);
        same = !memcmp(expected, picture.rgba, ICON_WIDTH * ICON_HEIGHT * 4);
        free(expected);
    }
    free(picture.rgba);
    return same;
}
static int decodes(const char *path) {
    PngPicture picture;
    const int loaded = png_bridge_load(path, &picture);
    free(picture.rgba);
    return loaded;
}

static DirName dir_name(const char *name) { DirName d; memset(&d, 0, sizeof(d)); snprintf(d.data, sizeof(d.data), "%s", name); return d; }
static MountResult mounted(const char *name, uint32_t mode) {
    DirName dir = dir_name(name);
    Mount2 m; memset(&m, 0, sizeof(m));
    m.user = 1; m.dir = &dir; m.blocks = 1024; m.mode = mode;
    MountResult r; memset(&r, 0, sizeof(r));
    CHECK(api.mount2(&m, &r) == 0);
    return r;
}
static int32_t save_picture(const MountResult *r, const void *data, uint64_t buffer_size, uint64_t data_size) {
    Icon icon; memset(&icon, 0, sizeof(icon));
    icon.buffer = data; icon.buffer_size = buffer_size; icon.data_size = data_size;
    return api.icon(&r->point, &icon);
}
static const char *icon_path(const char *name) {
    static char path[900];
    CHECK(runtime_savedata_icon(1, name, path, sizeof(path)) == 0);
    return path;
}
static void save_scene(const char *name, uint32_t mode, int scene) {
    Png png = encode(scene, ICON_WIDTH, ICON_HEIGHT);
    MountResult r = mounted(name, mode);
    CHECK(save_picture(&r, png.data, png.size, png.size) == 0);
    CHECK(api.umount(&r.point) == 0);
    free(png.data);
}

static void test_round_trip(void) {
    MountResult r = mounted("ROUNDTRIP", MODE_CREATE | MOUNT_RDWR);
    const char *path = icon_path("ROUNDTRIP");
    CHECK(!exists(path) && !decodes(path)); /* a new save without a picture */
    Png png = encode(1, ICON_WIDTH, ICON_HEIGHT);
    CHECK(save_picture(&r, png.data, png.size, png.size) == 0);
    CHECK(holds(path, png.data, png.size) && shows(path, 1));
    CHECK(api.umount(&r.point) == 0);
    r = mounted("ROUNDTRIP", MODE_RDONLY);
    CHECK(shows(path, 1));
    CHECK(api.umount(&r.point) == 0);

    /* The game hands over a padded buffer: the bytes after the PNG's end are kept and ignored. */
    const size_t padded_size = (png.size + 0xffff) & ~(size_t)0xffff;
    unsigned char *padded = calloc(1, padded_size);
    if (!padded) exit(1);
    memcpy(padded, png.data, png.size);
    r = mounted("ROUNDTRIP", MOUNT_RDWR);
    CHECK(save_picture(&r, padded, padded_size, padded_size) == 0);
    CHECK(holds(path, padded, padded_size) && shows(path, 1));
    CHECK(api.umount(&r.point) == 0);
    free(padded);
    free(png.data);

    save_scene("ROUNDTRIP", MOUNT_RDWR, SCENE_BLACK);
    CHECK(shows(path, SCENE_BLACK)); /* black is a picture, not an error */
}

/* The names a new file beside this one can have; how many were made, found or removed. */
enum NewFiles { LOOK, BLOCK, FILL, CLEAR };
static int new_files(const char *path, enum NewFiles what) {
    int count = 0;
    for (int i = 0; i < 16; ++i) {
        char temp[960];
        snprintf(temp, sizeof(temp), "%.*s%lx.%x~", (int)(strrchr(path, '/') + 1 - path), path, (unsigned long)getpid(), i);
        if (what == LOOK) count += exists(temp);
        if (what == BLOCK) count += mkdir(temp, 0755) == 0;
        if (what == CLEAR) count += rmdir(temp) == 0 || remove(temp) == 0;
#ifdef __linux__
        if (what == FILL) count += symlink("/dev/full", temp) == 0;
#endif
    }
    return count;
}

static void test_slots_and_updates(void) {
    static const char *const names[] = {"SLOTA", "SLOTB", "SLOTC"};
    for (int i = 0; i < 3; ++i) save_scene(names[i], MODE_CREATE | MOUNT_RDWR, 10 + i);
    for (int i = 0; i < 3; ++i) CHECK(shows(icon_path(names[i]), 10 + i));
    save_scene("SLOTB", MOUNT_RDWR, 20);
    CHECK(shows(icon_path("SLOTA"), 10) && shows(icon_path("SLOTB"), 20) && shows(icon_path("SLOTC"), 12));
    CHECK(!new_files(icon_path("SLOTB"), LOOK));

    DirName dir = dir_name("SLOTC");
    Delete d; memset(&d, 0, sizeof(d)); d.user = 1; d.dir = &dir;
    CHECK(api.remove(&d) == 0);
    CHECK(!decodes(icon_path("SLOTC")));
    MountResult r = mounted("SLOTC", MODE_CREATE | MOUNT_RDWR);
    CHECK(!decodes(icon_path("SLOTC"))); /* nothing of the deleted save comes back */
    CHECK(api.umount(&r.point) == 0);
}

static void test_regions(void) {
    static const char *const titles[] = {"CUSA19610", "CUSA19620", "CUSA10602", "CUSA18093"};
    for (int i = 0; i < 4; ++i) {
        runtime_savedata_configure(titles[i]);
        save_scene("SAVEDATA00", MODE_CREATE | MOUNT_RDWR, 30 + i);
        CHECK(strstr(icon_path("SAVEDATA00"), titles[i]));
    }
    for (int i = 0; i < 4; ++i) {
        runtime_savedata_configure(titles[i]);
        CHECK(shows(icon_path("SAVEDATA00"), 30 + i));
    }
    runtime_savedata_configure("CUSA19610");
}

static void test_refusals_keep_the_picture(void) {
    save_scene("KEPT", MODE_CREATE | MOUNT_RDWR, 2);
    const char *path = icon_path("KEPT");
    Png other = encode(3, ICON_WIDTH, ICON_HEIGHT);
    MountResult r = mounted("KEPT", MOUNT_RDWR);
    CHECK(api.icon(&r.point, NULL) == ERR_PARAMETER);
    CHECK(save_picture(&r, NULL, other.size, other.size) == ERR_PARAMETER);
    CHECK(save_picture(&r, other.data, other.size, 0) == ERR_PARAMETER);
    CHECK(save_picture(&r, other.data, other.size, other.size + 1) == ERR_PARAMETER);
    CHECK(save_picture(&r, other.data, 0, other.size) == ERR_PARAMETER);
    CHECK(save_picture(&r, other.data, other.size, UINT64_MAX) == ERR_PARAMETER);
    MountResult nowhere; memset(&nowhere, 0, sizeof(nowhere)); strcpy(nowhere.point.data, "/savedata9");
    CHECK(save_picture(&nowhere, other.data, other.size, other.size) == ERR_NOT_MOUNTED);
    CHECK(shows(path, 2));

    /* The new file cannot be written: the picture before it stays. */
    CHECK(new_files(path, BLOCK) == 16);
    CHECK(save_picture(&r, other.data, other.size, other.size) == ERR_INTERNAL);
    CHECK(shows(path, 2));
    CHECK(new_files(path, CLEAR) == 16);
#ifdef __linux__
    CHECK(new_files(path, FILL) == 16);
    CHECK(save_picture(&r, other.data, other.size, other.size) == ERR_INTERNAL);
    CHECK(shows(path, 2) && new_files(path, CLEAR) == 15); /* its own is gone */
#endif
    CHECK(save_picture(&r, other.data, other.size, other.size) == 0);
    CHECK(shows(path, 3) && !new_files(path, LOOK));

    /* The finished file cannot take the picture's place. */
    CHECK(remove(path) == 0 && mkdir(path, 0755) == 0);
    CHECK(save_picture(&r, other.data, other.size, other.size) == ERR_INTERNAL);
    CHECK(!new_files(path, LOOK));
    CHECK(rmdir(path) == 0);
    CHECK(api.umount(&r.point) == 0);
    CHECK(save_picture(&r, other.data, other.size, other.size) == ERR_NOT_MOUNTED);
    free(other.data);
}

static void test_read_only_save(void) {
    runtime_savedata_configure("CUSA17627");
    save_scene("SAVEDATA00", MODE_CREATE | MOUNT_RDWR, 4);
    char path[900]; snprintf(path, sizeof(path), "%s", icon_path("SAVEDATA00"));
    runtime_savedata_configure("CUSA10602");
    TitleId demo; memset(&demo, 0, sizeof(demo)); memcpy(demo.data, "CUSA17627", 9);
    DirName dir = dir_name("SAVEDATA00");
    TransferringMount m; memset(&m, 0, sizeof(m)); m.user = 1; m.title = &demo; m.dir = &dir;
    MountResult r; memset(&r, 0, sizeof(r));
    CHECK(api.transfer(&m, &r) == 0);
    Png other = encode(5, ICON_WIDTH, ICON_HEIGHT);
    CHECK(save_picture(&r, other.data, other.size, other.size) == ERR_NO_PERMISSION);
    CHECK(shows(path, 4));
    CHECK(api.umount(&r.point) == 0);
    free(other.data);
    runtime_savedata_configure("CUSA19610");
}

static void test_damaged_pictures(void) {
    MountResult r = mounted("DAMAGED", MODE_CREATE | MOUNT_RDWR);
    CHECK(api.umount(&r.point) == 0);
    const char *path = icon_path("DAMAGED");
    Png png = encode(6, ICON_WIDTH, ICON_HEIGHT);
    CHECK(write_host(path, png.data, png.size) && shows(path, 6));
    CHECK(write_host(path, png.data, png.size / 2) && !decodes(path));
    CHECK(write_host(path, png.data, 20) && !decodes(path));
    CHECK(write_host(path, "", 0) && !decodes(path));
    CHECK(write_host(path, "this is not a PNG file at all", 29) && !decodes(path));
    const unsigned char width = png.data[19];
    png.data[19] = 0; /* IHDR width 0 */
    CHECK(write_host(path, png.data, png.size) && !decodes(path));
    png.data[19] = width;
    free(png.data);
    png = encode(6, 4097, 1);
    CHECK(write_host(path, png.data, png.size) && !decodes(path));
    free(png.data);
    CHECK(remove(path) == 0 && !decodes(path));
}

/* ROBO13.DAT: a header, then the slots, each with a JPEG thumbnail of the scene. */
enum { DATA_HEADER = 64, SLOT_BYTES = 0xb1d38, SLOT_THUMBNAIL = 0x6302c, THUMBNAIL_BYTES = 0x32000, SLOT_COUNT = 10 };
static int64_t thumbnail_at(int slot) { return DATA_HEADER + (int64_t)slot * SLOT_BYTES + SLOT_THUMBNAIL; }

static int is_jpeg(const unsigned char *data) { return data[0] == 0xff && data[1] == 0xd8 && data[2] == 0xff; }
static void fill_thumbnail(unsigned char *data, int scene) {
    for (int i = 0; i < THUMBNAIL_BYTES; ++i) data[i] = (unsigned char)(i * 7 + (i >> 8) + scene * 53);
    data[0] = 0xff; data[1] = 0xd8; data[2] = 0xff;
}

static void test_slot_thumbnails(void) {
    unsigned char *file = calloc(1, DATA_HEADER + SLOT_COUNT * (size_t)SLOT_BYTES), *thumbnail = malloc(THUMBNAIL_BYTES),
                  *back = malloc(THUMBNAIL_BYTES);
    if (!file || !thumbnail || !back) exit(1);
    const size_t file_size = DATA_HEADER + SLOT_COUNT * (size_t)SLOT_BYTES;
    static const int used[] = {0, 1, 3};
    for (int i = 0; i < 3; ++i) fill_thumbnail(file + thumbnail_at(used[i]), used[i]);
    MountResult r = mounted("DATA", MODE_CREATE | MOUNT_RDWR);
    char guest[64]; snprintf(guest, sizeof(guest), "%s/ROBO13.DAT", r.point.data);
    int fd = (int)api.open(guest, GUEST_WRONLY | GUEST_CREAT | GUEST_TRUNC, 0644);
    CHECK(fd >= 3 && api.pwrite(fd, file, file_size, 0) == (int64_t)file_size);
    CHECK(api.close(fd) == 0 && api.umount(&r.point) == 0);

    char host[960]; snprintf(host, sizeof(host), "%s/savedata/1/CUSA19610/DATA/ROBO13.DAT", user_root);
    r = mounted("DATA", MODE_RDONLY);
    CHECK(api.umount(&r.point) == 0);
    CHECK(holds(host, file, file_size)); /* listing a save never rewrites it, whatever its pictures are */

    r = mounted("DATA", MOUNT_RDWR);
    fd = (int)api.open(guest, GUEST_RDWR, 0);
    fill_thumbnail(thumbnail, 77);
    CHECK(fd >= 3 && api.pwrite(fd, thumbnail, THUMBNAIL_BYTES, thumbnail_at(1)) == THUMBNAIL_BYTES);
    CHECK(api.close(fd) == 0 && api.umount(&r.point) == 0);
    memcpy(file + thumbnail_at(1), thumbnail, THUMBNAIL_BYTES);

    r = mounted("DATA", MODE_RDONLY);
    fd = (int)api.open(guest, GUEST_RDONLY, 0);
    CHECK(fd >= 3);
    for (int slot = 0; slot < SLOT_COUNT; ++slot) {
        CHECK(api.pread(fd, back, THUMBNAIL_BYTES, thumbnail_at(slot)) == THUMBNAIL_BYTES);
        CHECK(!memcmp(back, file + thumbnail_at(slot), THUMBNAIL_BYTES));
        CHECK(is_jpeg(back) == (slot == 0 || slot == 1 || slot == 3));
    }
    CHECK(api.close(fd) == 0 && api.umount(&r.point) == 0);
    CHECK(holds(host, file, file_size));
    free(file); free(thumbnail); free(back);
}

static const char *const titles[] = {"CUSA19610", "CUSA19620", "CUSA10602", "CUSA18093"};

/* The guest path of a file of a mounted save. */
static const char *guest_file(const MountResult *r, const char *name) {
    static char path[96];
    snprintf(path, sizeof(path), "%s/%s", r->point.data, name);
    return path;
}

/* A whole save of each title, made by the port's own save and file calls: the list's picture and the thumbnails of its
 * slots, read back through them after another slot is saved. */
static void test_whole_saves(void) {
    const size_t file_size = DATA_HEADER + SLOT_COUNT * (size_t)SLOT_BYTES;
    unsigned char *file = malloc(file_size), *back = malloc(file_size);
    if (!file || !back) exit(1);
    for (int title = 0; title < 4; ++title) {
        runtime_savedata_configure(titles[title]);
        memset(file, 0, file_size);
        for (int slot = 0; slot < SLOT_COUNT; slot += 2) fill_thumbnail(file + thumbnail_at(slot), title * 20 + slot);
        MountResult r = mounted("SAVEDATA01", MODE_CREATE | MOUNT_RDWR);
        int fd = (int)api.open(guest_file(&r, "ROBO13.DAT"), GUEST_WRONLY | GUEST_CREAT | GUEST_TRUNC, 0644);
        CHECK(fd >= 3 && api.pwrite(fd, file, file_size, 0) == (int64_t)file_size && api.close(fd) == 0);
        Png png = encode(10 + title, ICON_WIDTH, ICON_HEIGHT);
        CHECK(save_picture(&r, png.data, png.size, png.size) == 0);
        CHECK(api.umount(&r.point) == 0);
        const char *icon = icon_path("SAVEDATA01");
        CHECK(strstr(icon, titles[title]) && !strncmp(icon, user_root, strlen(user_root)));
        CHECK(holds(icon, png.data, png.size) && shows(icon, 10 + title));

        r = mounted("SAVEDATA01", MOUNT_RDWR);
        fill_thumbnail(file + thumbnail_at(1), title * 20 + 15);
        fd = (int)api.open(guest_file(&r, "ROBO13.DAT"), GUEST_RDWR, 0);
        CHECK(fd >= 3 && api.pwrite(fd, file + thumbnail_at(1), THUMBNAIL_BYTES, thumbnail_at(1)) == THUMBNAIL_BYTES && api.close(fd) == 0);
        CHECK(api.umount(&r.point) == 0);

        r = mounted("SAVEDATA01", MODE_RDONLY);
        fd = (int)api.open(guest_file(&r, "ROBO13.DAT"), GUEST_RDONLY, 0);
        CHECK(fd >= 3 && api.pread(fd, back, file_size, 0) == (int64_t)file_size && api.close(fd) == 0);
        CHECK(!memcmp(back, file, file_size));
        for (int slot = 0; slot < SLOT_COUNT; ++slot) {
            CHECK(is_jpeg(back + thumbnail_at(slot)) == (slot == 1 || slot % 2 == 0));
            for (int other = 0; other < slot; ++other) {
                CHECK(!is_jpeg(back + thumbnail_at(slot)) || memcmp(back + thumbnail_at(slot), back + thumbnail_at(other), THUMBNAIL_BYTES));
            }
        }
        CHECK(api.umount(&r.point) == 0 && shows(icon, 10 + title));
        free(png.data);
    }
    runtime_savedata_configure(titles[0]);
    CHECK(shows(icon_path("SAVEDATA01"), 10)); /* the other titles' saves left it alone */
    free(file); free(back);
}

/* Copies of the user's own saves: counts only, the originals are compared afterwards. */
static void test_user_saves(void) {
    int found = 0;
    for (int i = 0; i < 4; ++i) {
        char original[1100], copy[900]; size_t size = 0;
        snprintf(original, sizeof(original), "%s/user/savedata/1/%s/SAVEDATA00.sce_sys/icon0.png", TSR_SOURCE_DIR, titles[i]);
        unsigned char *bytes = read_whole(original, &size);
        if (bytes) {
            snprintf(copy, sizeof(copy), "%s/copy.png", test_root);
            CHECK(write_host(copy, bytes, size) && decodes(copy));
            CHECK(holds(original, bytes, size));
            free(bytes);
            ++found;
        }
        snprintf(original, sizeof(original), "%s/user/savedata/1/%s/SAVEDATA00/ROBO13.DAT", TSR_SOURCE_DIR, titles[i]);
        bytes = read_whole(original, &size);
        if (!bytes) continue;
        int pictures = 0, repeated = 0;
        for (int slot = 0; slot < SLOT_COUNT && (size_t)thumbnail_at(slot) + THUMBNAIL_BYTES <= size; ++slot) {
            if (!is_jpeg(bytes + thumbnail_at(slot))) continue;
            ++pictures;
            for (int other = 0; other < slot; ++other) {
                if (!memcmp(bytes + thumbnail_at(slot), bytes + thumbnail_at(other), THUMBNAIL_BYTES)) { ++repeated; break; }
            }
        }
        free(bytes);
        printf("note: %s: %d slot thumbnails, %d the same as an earlier slot's\n", titles[i], pictures, repeated);
    }
    if (!found) printf("optional: no saves of the user in user/savedata/1; the ones made here are whole\n");
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    snprintf(test_root, sizeof(test_root), "%s", TSR_SAVE_IMAGE_TEST_ROOT);
    snprintf(user_root, sizeof(user_root), "%s/pasta do usu\xc3\xa1rio \xe6\x97\xa5\xe6\x9c\xac/user", test_root);
    remove_tree(test_root);
    char app0[700]; snprintf(app0, sizeof(app0), "%s/app0", test_root);
    if (make_dirs(app0) || make_dirs(user_root)) { printf("FAIL: %s cannot be created\n", test_root); return 1; }
    runtime_file_configure(app0, user_root);
    runtime_savedata_configure("CUSA19610");
    resolve_api();
    CHECK(api.init(NULL) == 0);

    test_round_trip();
    test_slots_and_updates();
    test_regions();
    test_refusals_keep_the_picture();
    test_read_only_save();
    test_damaged_pictures();
    test_slot_thumbnails();
    test_whole_saves();
    test_user_saves();

    remove_tree(test_root);
    printf("save pictures: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
