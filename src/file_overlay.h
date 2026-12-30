/* Game files the guest reads with byte ranges replaced and possibly past their end; the files on disk are never written. */
#ifndef TSR_FILE_OVERLAY_H
#define TSR_FILE_OVERLAY_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Fills `out` with `size` bytes from `offset` of a piece; 0 when it cannot. Called on the guest's threads. */
typedef int (*RuntimePieceReader)(void *context, uint64_t offset, void *out, uint64_t size);

/* The replacement bytes are `data`, or what `read` gives, or the bytes of the host file `file` (UTF-8) from `file_offset`. */
typedef struct {
    uint64_t offset, size;
    const void *data;
    const char *file;
    uint64_t file_offset;
    RuntimePieceReader read;
    void *context;
} RuntimeFilePatch;

/* The guest sees `guest` as `length` bytes: the host file, zeros past its end, and the patches on top. `data` and
 * `context` are borrowed and must outlive the process. Before the guest starts only; -1 with nothing registered. */
int runtime_file_overlay(const char *guest, uint64_t length, const RuntimeFilePatch *patches, size_t count);
/* Drops every overlay; before the guest starts only. */
void runtime_file_clear_overlays(void);

#ifdef __cplusplus
}
#endif
#endif
