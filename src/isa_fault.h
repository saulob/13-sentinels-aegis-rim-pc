/* What the port does when the processor refuses an instruction (#UD) of the game's code: MOVBE and BMI1 are emulated
 * where the instruction is the game's own, in the image, in the port's changes to it or moved out of it
 * (runtime_redzone.c). Everything else is left to the caller as a real fault. No allocation, lock or stdio. */
#ifndef TSR_ISA_FAULT_H
#define TSR_ISA_FAULT_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The code the game runs: `segments` are {address, size, flags} triples of the image, flag 1 = executable; `patches` the
 * stubs of the port's changes. */
typedef struct {
    const uint8_t *image;
    uint64_t size;
    const uint64_t *segments;
    uint64_t segment_count;
    const uint8_t *patches;
    size_t patch_bytes;
} GuestCode;

/* Copies where the code is, before any of it runs. 0, and nothing is emulated, when the segments do not fit the image. */
int isa_fault_publish(const GuestCode *code);

typedef enum { GUEST_PLACE_NONE, GUEST_PLACE_IMAGE, GUEST_PLACE_PATCH, GUEST_PLACE_MOVED } GuestPlaceKind;
typedef struct {
    GuestPlaceKind kind;
    uint64_t offset;    /* in the image, for a moved instruction where it was; in the port's stubs for PATCH */
    uint32_t into_stub; /* MOVED */
    uint8_t lowered;    /* MOVED: rsp is 128 lower than the game's */
    size_t available;   /* bytes of code from the address on, 0 when no instruction starts there */
} GuestPlace;
/* 0 for an address outside the game's code, padding and unused stub space included. */
int isa_fault_place(uintptr_t address, GuestPlace *place);

typedef enum { ISA_FAULT_EMULATED, ISA_FAULT_FOREIGN, ISA_FAULT_NO_INSTRUCTION, ISA_FAULT_UNKNOWN } IsaFaultResult;
typedef struct {
    IsaFaultResult result;
    GuestPlace place;
    unsigned set;   /* ISA_EMULATE_* */
    size_t length;
} IsaFault;

/* For the thread's CONTEXT (Windows) or ucontext_t (Linux) at the fault, whose instruction is readable at `code`: executes
 * it and moves rip past it. Returns 0 with the context unchanged when it is not one to emulate. */
int isa_fault_resume(void *context, const uint8_t *code, IsaFault *fault);

typedef struct { uint64_t movbe, bmi1, moved, first; } IsaFaultCounts; /* first: guest offset, when any */
IsaFaultCounts isa_fault_counts(void);
/* How many of each set, how many of them moved, and where the first one was. */
void isa_fault_describe_counts(char *out, size_t size);
/* Where the instruction is, the set it belongs to and why it was not emulated, for the crash report. */
void isa_fault_describe(char *out, size_t size, const IsaFault *fault, const uint8_t *code, size_t readable);

#ifdef __cplusplus
}
#endif

#endif
