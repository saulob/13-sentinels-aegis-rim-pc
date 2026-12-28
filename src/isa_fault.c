#define _GNU_SOURCE
#include "isa_fault.h"
#include "isa_emulate.h"
#include "runtime_redzone.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <signal.h>
#include <ucontext.h>
#endif

enum { MAX_SEGMENTS = 64, MAX_BYTES_SHOWN = 15 };

static GuestCode code_of_game;
static uint64_t code_segments[3 * MAX_SEGMENTS];
static int published;
static uint64_t emulated[2], emulated_moved, first_offset;
static int first_known;

int isa_fault_publish(const GuestCode *code) {
    __atomic_store_n(&published, 0, __ATOMIC_RELEASE);
    emulated[0] = emulated[1] = emulated_moved = first_offset = 0;
    first_known = 0;
    if (!code->image || !code->segment_count || code->segment_count > MAX_SEGMENTS) return 0;
    for (uint64_t i = 0; i < code->segment_count; ++i)
        if (code->segments[3 * i] > code->size || code->segments[3 * i + 1] > code->size - code->segments[3 * i]) return 0;
    memcpy(code_segments, code->segments, (size_t)code->segment_count * 3 * sizeof(*code_segments));
    code_of_game = *code;
    code_of_game.segments = code_segments;
    __atomic_store_n(&published, 1, __ATOMIC_RELEASE);
    return 1;
}

int isa_fault_place(uintptr_t address, GuestPlace *place) {
    *place = (GuestPlace){GUEST_PLACE_NONE, 0, 0, 0, 0};
    if (!__atomic_load_n(&published, __ATOMIC_ACQUIRE)) return 0;
    const uint64_t offset = address - (uintptr_t)code_of_game.image;
    for (uint64_t i = 0; i < code_of_game.segment_count; ++i) {
        const uint64_t *segment = &code_segments[3 * i];
        if (!(segment[2] & 1) || offset < segment[0] || offset - segment[0] >= segment[1]) continue;
        *place = (GuestPlace){GUEST_PLACE_IMAGE, offset, 0, 0, (size_t)(segment[0] + segment[1] - offset)};
        return 1;
    }
    const uint64_t into_patches = address - (uintptr_t)code_of_game.patches;
    if (code_of_game.patches && into_patches < code_of_game.patch_bytes) {
        *place = (GuestPlace){GUEST_PLACE_PATCH, into_patches, 0, 0, code_of_game.patch_bytes - (size_t)into_patches};
        return 1;
    }
    RedzonePlace moved;
    if (!runtime_redzone_locate(address, &moved)) return 0;
    *place = (GuestPlace){GUEST_PLACE_MOVED, moved.instruction, moved.into_stub, moved.lowered, moved.length};
    return 1;
}

static void count_emulated(const IsaFault *fault) {
    __atomic_add_fetch(&emulated[fault->set == ISA_EMULATE_BMI1], 1, __ATOMIC_RELAXED);
    if (fault->place.kind == GUEST_PLACE_MOVED) __atomic_add_fetch(&emulated_moved, 1, __ATOMIC_RELAXED);
    if (!__atomic_load_n(&first_known, __ATOMIC_RELAXED) && !__atomic_exchange_n(&first_known, 1, __ATOMIC_RELAXED))
        __atomic_store_n(&first_offset, fault->place.offset, __ATOMIC_RELAXED);
}

static size_t emulate(void *context, uint64_t rip, const uint8_t *code, uint64_t gpr[16], uint64_t *flags, IsaFault *fault) {
    memset(fault, 0, sizeof(*fault));
    fault->result = ISA_FAULT_FOREIGN;
    if (!isa_fault_place((uintptr_t)rip, &fault->place)) return 0;
    fault->result = ISA_FAULT_NO_INSTRUCTION;
    if (!fault->place.available) return 0;
    fault->result = ISA_FAULT_UNKNOWN;
    fault->set = isa_emulated_set(code, fault->place.available);
    if (!fault->set) return 0;
    runtime_redzone_after_fault(context);
    fault->length = isa_emulate_within(code, fault->place.available, rip, gpr, flags);
    if (!fault->length) return 0;
    fault->result = ISA_FAULT_EMULATED;
    count_emulated(fault);
    return fault->length;
}

int isa_fault_resume(void *context, const uint8_t *code, IsaFault *fault) {
#ifdef _WIN32
    CONTEXT *c = context;
    _Static_assert(offsetof(CONTEXT, R15) - offsetof(CONTEXT, Rax) == 15 * sizeof(DWORD64), "CONTEXT register order");
    uint64_t flags = c->EFlags;
    const size_t length = emulate(context, c->Rip, code, &c->Rax, &flags, fault);
    if (!length) return 0;
    c->EFlags = (DWORD)flags;
    c->Rip += length;
#else
    static const int order[16] = {REG_RAX, REG_RCX, REG_RDX, REG_RBX, REG_RSP, REG_RBP, REG_RSI, REG_RDI,
                                  REG_R8, REG_R9, REG_R10, REG_R11, REG_R12, REG_R13, REG_R14, REG_R15};
    greg_t *registers = ((ucontext_t *)context)->uc_mcontext.gregs;
    uint64_t gpr[16], flags = (uint64_t)registers[REG_EFL];
    for (int i = 0; i < 16; ++i) gpr[i] = (uint64_t)registers[order[i]];
    const size_t length = emulate(context, (uint64_t)registers[REG_RIP], code, gpr, &flags, fault);
    if (!length) return 0;
    for (int i = 0; i < 16; ++i) registers[order[i]] = (greg_t)gpr[i];
    registers[REG_EFL] = (greg_t)flags;
    registers[REG_RIP] += (greg_t)length;
#endif
    return 1;
}

IsaFaultCounts isa_fault_counts(void) {
    return (IsaFaultCounts){__atomic_load_n(&emulated[0], __ATOMIC_RELAXED), __atomic_load_n(&emulated[1], __ATOMIC_RELAXED),
                            __atomic_load_n(&emulated_moved, __ATOMIC_RELAXED), __atomic_load_n(&first_offset, __ATOMIC_RELAXED)};
}

void isa_fault_describe_counts(char *out, size_t size) {
    const IsaFaultCounts counts = isa_fault_counts();
    if (!(counts.movbe + counts.bmi1)) snprintf(out, size, "0 instructions emulated");
    else
        snprintf(out, size, "%" PRIu64 " instructions emulated (MOVBE %" PRIu64 ", BMI1 %" PRIu64 "; %" PRIu64
                 " of them moved), the first at guest offset 0x%" PRIx64, counts.movbe + counts.bmi1, counts.movbe, counts.bmi1,
                 counts.moved, counts.first);
}

void isa_fault_describe(char *out, size_t size, const IsaFault *fault, const uint8_t *code, size_t readable) {
    static const char *const results[] = {"emulated", "not the game's code", "no instruction of the game starts there",
                                          "not an instruction the port emulates"};
    char where[96], bytes[3 * MAX_BYTES_SHOWN + 1] = "";
    const GuestPlace *place = &fault->place;
    switch (place->kind) {
    case GUEST_PLACE_IMAGE: snprintf(where, sizeof(where), "in the image at guest offset 0x%" PRIx64, place->offset); break;
    case GUEST_PLACE_PATCH: snprintf(where, sizeof(where), "in the port's changes at +0x%" PRIx64, place->offset); break;
    case GUEST_PLACE_MOVED:
        snprintf(where, sizeof(where), "moved from guest offset 0x%" PRIx64 ", +%u in its stub", place->offset, (unsigned)place->into_stub);
        break;
    default: snprintf(where, sizeof(where), "outside the game's code"); break;
    }
    if (place->available < readable) readable = place->available;
    for (size_t i = 0; i < readable && i < MAX_BYTES_SHOWN; ++i) snprintf(bytes + 3 * i, 4, " %02x", code[i]);
    snprintf(out, size, "%s, %s: %s%s%s", where,
             fault->set == ISA_EMULATE_MOVBE ? "MOVBE" : fault->set == ISA_EMULATE_BMI1 ? "BMI1" : "no known extension",
             results[fault->result], *bytes ? ", bytes" : "", bytes);
}
