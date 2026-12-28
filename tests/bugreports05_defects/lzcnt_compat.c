#include "defects.h"

#define lzcnt_compat_apply port_apply
#define lzcnt_compat_install port_install
#include "../../src/lzcnt_compat.c"
#undef lzcnt_compat_apply
#undef lzcnt_compat_install

LzcntCompatStatus lzcnt_compat_apply(uint8_t *image, uint64_t size, const uint32_t *offsets, const LzcntShape *shapes, size_t count,
                                     uint8_t *stubs, size_t stubs_size) {
    if (active_defect == kLzcntAsBsr) { /* what such a processor makes of it: the prefix does nothing */
        for (size_t i = 0; i < count; ++i) image[offsets[i] + shapes[i].first] = 0x3e;
        return LZCNT_COMPAT_OK;
    }
    if (active_defect == kAcceptOverlap) { /* each site by itself */
        port_apply(image, size, offsets, shapes, 1, stubs, stubs_size);
        return LZCNT_COMPAT_OK;
    }
    return port_apply(image, size, offsets, shapes, count, stubs, stubs_size);
}
LzcntCompatStatus lzcnt_compat_install(uint8_t *image, uint64_t size, uint64_t entry, uint8_t *stubs, size_t stubs_size, const LzcntBuild **build) {
    const LzcntCompatStatus status = port_install(image, size, entry, stubs, stubs_size, build);
    if (active_defect == kPatchUnknown && status == LZCNT_COMPAT_UNKNOWN_IMAGE) {
        image[entry] = 0xe9;
        return LZCNT_COMPAT_OK;
    }
    return status;
}
