#define _GNU_SOURCE
#include "defects.h"

#include <string.h>

#include "isa_emulate.h"
#include "runtime_redzone.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <ucontext.h>
#include <unistd.h>
#endif

static uintptr_t image_base;
static uint64_t image_size;

static int locate(uintptr_t rip, RedzonePlace *place) {
    if (active_defect == kIgnoreStubs) return 0;
    const int found = runtime_redzone_locate(rip, place);
    if (active_defect == kAnyExecutable && !found) {
        *place = (RedzonePlace){0, 0, 0, 15, 0};
        return 1;
    }
    if (active_defect == kAcceptPadding && (found ? !place->length : *(const uint8_t *)rip == 0xcc)) {
        *place = (RedzonePlace){0, 0, 0, 15, 0};
        return 1;
    }
    if (found && active_defect == kWrongOffset) place->instruction += 4;
    return found;
}
static unsigned emulated_set(const uint8_t *code, size_t available) {
    const unsigned set = isa_emulated_set(code, active_defect == kAcceptTruncated ? 15 : available);
    return !set && active_defect == kAcceptUnknown ? ISA_EMULATE_MOVBE : set;
}
static uint64_t thread_number(void) {
#ifdef _WIN32
    return GetCurrentThreadId();
#else
    return (uint64_t)gettid();
#endif
}
static size_t emulate_within(const uint8_t *code, size_t available, uint64_t rip, uint64_t gpr[16], uint64_t *flags) {
    static uint64_t last_thread, last_registers[16];
    const uint64_t flags_before = *flags;
    uint64_t kept[16];
    memcpy(kept, gpr, sizeof(kept));
    if (active_defect == kMixThreads) {
        const uint64_t last = __atomic_exchange_n(&last_thread, thread_number(), __ATOMIC_SEQ_CST);
        if (last && last != thread_number()) gpr[0] = __atomic_load_n(&last_registers[0], __ATOMIC_RELAXED);
        __atomic_store_n(&last_registers[0], kept[0], __ATOMIC_RELAXED);
    }
    size_t length = isa_emulate_within(code, active_defect == kAcceptTruncated ? 15 : available, rip, gpr, flags);
    switch (active_defect) {
    case kAcceptUnknown: return length ? length : 3;
    case kSkipInstruction: memcpy(gpr, kept, sizeof(kept)); *flags = flags_before; break;
    case kWrongResult:
        for (int i = 0; i < 16; ++i) if (gpr[i] != kept[i]) gpr[i] ^= 0x100;
        break;
    case kWrongLength: return length ? length + 1 : 0;
    case kLoseFlags: *flags = flags_before & ~UINT64_C(0x8d5); break;
    case kBreakRegister: ++gpr[15]; break;
    case kMoveRsp: gpr[4] += 8; break;
    default: break;
    }
    return length;
}
/* An exception frame that does not keep clear of the function's data. */
static void after_fault(void *context) {
    runtime_redzone_after_fault(context);
    if (active_defect != kBreakRedZone && active_defect != kNoProtection) return;
#ifdef _WIN32
    if (active_defect == kBreakRedZone) memset((void *)(uintptr_t)((CONTEXT *)context)->Rsp, 0xcc, 128);
#else
    memset((void *)(uintptr_t)(((ucontext_t *)context)->uc_mcontext.gregs[REG_RSP] - 128), 0xcc, 128);
#endif
}

#define runtime_redzone_locate locate
#define isa_emulated_set emulated_set
#define isa_emulate_within emulate_within
#define runtime_redzone_after_fault after_fault
#define isa_fault_publish port_publish
#define isa_fault_place port_place
#define isa_fault_resume port_resume
#include "../../src/isa_fault.c"
#undef isa_fault_publish
#undef isa_fault_place
#undef isa_fault_resume

int isa_fault_publish(const GuestCode *code) {
    uint64_t longer[3 * 64];
    GuestCode changed = *code;
    if (active_defect == kNotPublished) return 0;
    if (active_defect == kKeepOldImage && image_base) return 1;
    if (code->segments && code->segment_count <= 64 && active_defect == kIgnoreSegmentEnd) {
        memcpy(longer, code->segments, (size_t)code->segment_count * 24);
        for (uint64_t i = 0; i < code->segment_count; ++i) longer[3 * i + 1] = code->size - longer[3 * i];
        changed.segments = longer;
    }
#ifndef _WIN32
    /* Nothing is moved here: the port's own stubs and the image are the places there are. */
    if (active_defect == kIgnoreStubs) changed.patches = NULL;
#endif
    image_base = (uintptr_t)code->image;
    image_size = code->size;
    return port_publish(&changed);
}
int isa_fault_place(uintptr_t address, GuestPlace *place) {
    const int found = port_place(address, place);
#ifndef _WIN32
    if (found && active_defect == kWrongOffset) place->offset += 4;
    if (found && active_defect == kLoseMove) place->kind = GUEST_PLACE_NONE;
#endif
    return found;
}
int isa_fault_resume(void *context, const uint8_t *code, IsaFault *fault) {
#ifdef _WIN32
    const uintptr_t rip = (uintptr_t)((CONTEXT *)context)->Rip;
#else
    const uintptr_t rip = (uintptr_t)((ucontext_t *)context)->uc_mcontext.gregs[REG_RIP];
#endif
    if (active_defect == kOldCondition && rip - image_base >= image_size) {
        memset(fault, 0, sizeof(*fault));
        fault->result = ISA_FAULT_FOREIGN;
        return 0;
    }
    return port_resume(context, code, fault);
}
