#include "defects.h"

#define isa_features port_features
#define isa_emulation_needed port_emulation_needed
#define isa_missing_sets port_missing_sets
#define isa_avx_state port_avx_state
#include "../../src/isa_emulate.c"
#undef isa_features
#undef isa_emulation_needed
#undef isa_missing_sets
#undef isa_avx_state

IsaAvxState isa_avx_state(uint32_t leaf1_ecx, uint64_t xcr0) {
    if (active_defect == kIgnoreOsxsave && !(leaf1_ecx & bit_OSXSAVE)) return port_avx_state(leaf1_ecx | bit_OSXSAVE, 7);
    return port_avx_state(leaf1_ecx, active_defect == kIgnoreXcr0 && (leaf1_ecx & bit_OSXSAVE) ? 7 : xcr0);
}
IsaHostFeatures isa_features(uint32_t leaf1_ecx, uint32_t leaf7_ebx, uint32_t ext1_ecx, uint64_t xcr0) {
    return port_features(leaf1_ecx, leaf7_ebx, ext1_ecx, xcr0);
}
unsigned isa_emulation_needed(IsaHostFeatures host) {
    const unsigned needed = port_emulation_needed(host);
    return active_defect == kIgnoreMovbe ? needed & ~(unsigned)ISA_EMULATE_MOVBE : active_defect == kIgnoreBmi1 ? needed & ~(unsigned)ISA_EMULATE_BMI1 : needed;
}
int isa_missing_sets(IsaHostFeatures host, int emulated, char *out, size_t size) {
    if (active_defect == kNeedAvx2 && !emulated && !(host.leaf7_ebx & bit_AVX2)) host.leaf1_ecx &= ~(uint32_t)bit_AVX;
    return port_missing_sets(host, emulated, out, size);
}
