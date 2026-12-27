/* Save data as the guest reaches it, for the scenarios of report 13S-V7K86M. */
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void saves_start(const char *app0, const char *user_folder, const char *title);
/* Zero when mounted; `point` is then the guest's folder. Without `create` the mount only reads. */
int32_t saves_mount(const char *name, int create, char *point, size_t size);
int32_t saves_unmount(const char *point);
int64_t saves_read(const char *path, void *buffer, uint64_t size);
int64_t saves_write(const char *path, const void *data, uint64_t size);

#ifdef __cplusplus
}
#endif
