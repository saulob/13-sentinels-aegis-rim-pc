#include "defects.h"

#define runtime_redzone_install port_redzone_install
#define runtime_redzone_site port_redzone_site
#include "../../src/runtime_redzone.c"
#undef runtime_redzone_install
#undef runtime_redzone_site

int runtime_redzone_site(uintptr_t rip, uint64_t *site) { return active_defect == kLoseMove ? 0 : port_redzone_site(rip, site); }
uint64_t runtime_redzone_install(unsigned char *image, uint64_t size, const uint64_t *segments, uint64_t count, unsigned emulated,
                                 const RedzonePatch *patches, size_t patch_count) {
    if (active_defect == kNoProtection) emulated = 0;
    const uint64_t moved = port_redzone_install(image, size, segments, count, emulated, patches, patch_count);
#ifdef _WIN32
    if (active_defect == kWrongReturn)
        for (size_t i = 0; i < rz_stub_count; ++i) {
            DWORD old;
            uint8_t *const back = (uint8_t *)rz_stubs[i].stub + rz_stubs[i].length - 4;
            VirtualProtect(back, 4, PAGE_EXECUTE_READWRITE, &old);
            ++*back;
        }
#endif
    return moved;
}
