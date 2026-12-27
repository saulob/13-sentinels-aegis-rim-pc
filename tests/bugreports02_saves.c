/* The runtime's own save data and file layers, called by export name as the guest calls them. */
#include "runtime_savedata.c"
#include <fcntl.h>

#include "bugreports02_saves.h"

uintptr_t runtime_lookup(const RuntimeExport *table, size_t count, const char *name) {
    for (size_t i = 0; i < count; ++i)
        if (!strcmp(table[i].name, name)) return (uintptr_t)table[i].function;
    return 0;
}
int32_t runtime_guest_errno(int e) { return e == ENOENT ? 2 : 5; }

typedef int32_t (ABI *InitializeFn)(const void *);
typedef int32_t (ABI *MountFn)(const Mount2 *, MountResult *);
typedef int32_t (ABI *UmountFn)(const MountPoint *);
typedef int64_t (ABI *OpenFn)(const char *, int, int);
typedef int64_t (ABI *CloseFn)(int);
typedef int64_t (ABI *ReadFn)(int, void *, uint64_t);
typedef int64_t (ABI *WriteFn)(int, const void *, uint64_t);

void saves_start(const char *app0, const char *user_folder, const char *title) {
    runtime_file_configure(app0, user_folder);
    runtime_savedata_configure(title);
    ((InitializeFn)runtime_savedata_resolve("sceSaveDataInitialize3"))(NULL);
}
int32_t saves_mount(const char *name, int create, char *point, size_t size) {
    DirName dir = {0};
    snprintf(dir.data, sizeof(dir.data), "%s", name);
    Mount2 request = {0};
    request.user = 1;
    request.dir = &dir;
    request.blocks = 1024;
    request.mode = create ? MODE_CREATE2 | 2 : MODE_RDONLY;
    MountResult result = {0};
    const int32_t status = ((MountFn)runtime_savedata_resolve("sceSaveDataMount2"))(&request, &result);
    snprintf(point, size, "%s", result.point.data);
    return status;
}
int32_t saves_unmount(const char *point) {
    MountPoint mounted = {0};
    snprintf(mounted.data, sizeof(mounted.data), "%s", point);
    return ((UmountFn)runtime_savedata_resolve("sceSaveDataUmount"))(&mounted);
}
static int64_t transfer(const char *path, int flags, void *buffer, uint64_t size, const char *call) {
    const int64_t file = ((OpenFn)runtime_file_resolve("sceKernelOpen"))(path, flags, 0644);
    if (file < 0) return file;
    const int64_t done = ((ReadFn)runtime_file_resolve(call))((int)file, buffer, size);
    ((CloseFn)runtime_file_resolve("sceKernelClose"))((int)file);
    return done;
}
int64_t saves_read(const char *path, void *buffer, uint64_t size) { return transfer(path, 0, buffer, size, "sceKernelRead"); }
int64_t saves_write(const char *path, const void *data, uint64_t size) {
    return transfer(path, 1 | 0x200 | 0x400, (void *)data, size, "sceKernelWrite"); /* write only, create, truncate */
}
