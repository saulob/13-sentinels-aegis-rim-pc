/* Save thumbnails: the game renders the scene to a tiled target and its CPU encoder detiles that target from guest
 * memory. The renderer keeps such targets on the GPU, so the detiler's entry first asks for the pixels. */
#ifndef TSR_CAPTURE_READBACK_H
#define TSR_CAPTURE_READBACK_H

#include <stddef.h>
#include <stdint.h>

#include "code_survey.h"
#include "guest_hook.h"
#include "tsrgpu.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CAPTURE_READBACK_FOUND,
    CAPTURE_READBACK_UNKNOWN_BUILD,
    CAPTURE_READBACK_MISMATCH
} CaptureReadbackLocate;

/* The detiler's image offset for a build key ("CUSA19610-1.00"). Its code and the encoder's calls to it must be the
 * verified ones; on a mismatch `why` names the check that failed. */
CaptureReadbackLocate capture_readback_locate(const uint8_t *image, uint64_t size, const char *build, uint32_t *site,
                                              char *why, size_t why_size);

/* Looks for the detiler by its code: the one that code elsewhere calls, which only the thumbnail encoder does. */
void capture_readback_survey(const uint8_t *image, uint64_t size, CodeSurvey *survey);
/* The same against some of the known builds only. */
void capture_readback_survey_with(const uint8_t *image, uint64_t size, const CodeReferences *references, CodeSurvey *survey);

/* Brings the surface's pixels to guest memory; 1 when it did. */
typedef int (*CaptureReadbackHandler)(const TsrGpuSurface *surface);
void capture_readback_set_handler(CaptureReadbackHandler handler);

size_t capture_readback_stub_bytes(void);

/* Writes nothing and returns 0, saying why, when the build or its code is not the verified one. */
int capture_readback_install(uint8_t *image, uint64_t size, uint64_t entry, const char *build, uint8_t *stubs,
                             size_t stubs_size);

void GUEST_HOOK_ABI capture_readback_hook(GuestRegs *regs);

#ifdef __cplusplus
}
#endif

#endif
