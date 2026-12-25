/* Game files the guest reads with byte ranges replaced and possibly past their end; the files on disk are never written. */
#ifndef TSR_FILE_OVERLAY_H
#define TSR_FILE_OVERLAY_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The replacement bytes are `data`, or, when that is NULL, the bytes of the host file `file` (UTF-8) from `file_offset`. */
typedef struct {
    uint64_t offset, size;
    const void *data;
    const char *file;
    uint64_t file_offset;
} RuntimeFilePatch;

/* The guest sees `guest` as `length` bytes: the host file, zeros past its end, and the patches on top. `data` is borrowed
 * and must outlive the process; `file` is opened here and stays open. Before the guest starts only; -1 with nothing
 * registered when the table is full, the path already has one, a patch falls outside `length` or a file cannot be opened
 * or is too short. */
int runtime_file_overlay(const char *guest, uint64_t length, const RuntimeFilePatch *patches, size_t count);
/* Drops every overlay; before the guest starts only. */
void runtime_file_clear_overlays(void);

#ifdef __cplusplus
}
#endif
#endif
