/* The enabled mods (user/mods) for the loader. */
#ifndef TSR_MODS_H
#define TSR_MODS_H

#include <stddef.h>
#include <stdint.h>

#include "file_overlay.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *settings_file; /* user/tsr.ini, with the mods folder next to it */
    const char *app0;
    const char *image_dir;
    unsigned char *image; /* the boot image in memory, before its pages are protected */
    uint64_t image_size;
    int (*overlay)(const char *guest, uint64_t length, const RuntimeFilePatch *patches, size_t count); /* runtime_file_overlay */
    void (*clear_overlays)(void);
} TsrModsStart;

/* Lays the enabled mods over the game's files for this run and logs what is used and what is not as "Mods:" lines. The
 * files on disk are only read; on any problem the game runs without the mod. The PS4 language the game has to be told for
 * the translation in use, or -1 to keep the text language setting's. */
int tsr_mods_start(const TsrModsStart *start);

#ifdef __cplusplus
}
#endif
#endif
