#ifndef TSR_RUNTIME_REDZONE_H
#define TSR_RUNTIME_REDZONE_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A jump out of the image that comes back to the instruction after the `length` bytes it replaced. */
typedef struct { uint64_t offset; uint32_t length; } RedzonePatch;
/* Windows: in guest functions that keep data below rsp (the System V red zone), instructions that can
 * fault run with rsp 128 lower, so the exception frame of a GPU page-tracking fault or of an emulated
 * instruction (`emulated`: ISA_EMULATE_*) cannot overwrite that data (runtime_redzone.c). segments:
 * {address, size, flags} triples, flag 1 = executable. Before guest code runs: nothing locks the tables. */
uint64_t runtime_redzone_install(unsigned char *image, uint64_t size, const uint64_t *segments, uint64_t count, unsigned emulated,
                                 const RedzonePatch *patches, size_t patch_count);
/* After a handled GPU page-tracking fault or before an emulation, with the faulting rip, before the thread resumes. */
void runtime_redzone_after_fault(void *context);
/* 1 when rip is in a red-zone stub; *site (may be null) gets the guest offset it replaces. */
int runtime_redzone_site(uintptr_t rip, uint64_t *site);
/* The same with the moved instruction rip is at the start of; length 0 when it is at none (the stub's own code). */
typedef struct { uint64_t site, instruction; uint32_t into_stub; uint8_t length, lowered; } RedzonePlace;
int runtime_redzone_locate(uintptr_t rip, RedzonePlace *place);

#ifdef __cplusplus
}
#endif

#endif
