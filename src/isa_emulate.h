#ifndef TSR_ISA_EMULATE_H
#define TSR_ISA_EMULATE_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* gpr uses x86 register numbering (rax, rcx, rdx, rbx, rsp, rbp, rsi, rdi, r8-r15). Executes the MOVBE at
 * code (15 readable bytes), whose address is rip, and returns its length; 0 leaves gpr and memory untouched. */
size_t isa_emulate_movbe(const uint8_t *code, uint64_t rip, uint64_t gpr[16]);
/* The same for MOVBE and the BMI1 instructions (ANDN, BEXTR, BLSI, BLSMSK, BLSR), which also update rflags. */
size_t isa_emulate(const uint8_t *code, uint64_t rip, uint64_t gpr[16], uint64_t *rflags);
/* The same with only `available` readable bytes: an instruction that needs more is not executed. */
size_t isa_emulate_within(const uint8_t *code, size_t available, uint64_t rip, uint64_t gpr[16], uint64_t *rflags);

enum { ISA_EMULATE_MOVBE = 1, ISA_EMULATE_BMI1 = 2 };
/* The ISA_EMULATE_* set the instruction at code belongs to, 0 for any other instruction. Executes nothing. */
unsigned isa_emulated_set(const uint8_t *code, size_t available);

/* CPUID leaf 1 ECX, leaf 7 EBX and leaf 0x80000001 ECX; AVX counts only when the system saves its state. */
typedef struct { uint32_t leaf1_ecx, leaf7_ebx, ext1_ecx; } IsaHostFeatures;
IsaHostFeatures isa_features(uint32_t leaf1_ecx, uint32_t leaf7_ebx, uint32_t ext1_ecx, uint64_t xcr0);
IsaHostFeatures isa_host_features(void);
/* The ISA_EMULATE_* sets the host lacks. */
unsigned isa_emulation_needed(IsaHostFeatures host);

typedef enum { ISA_AVX_READY, ISA_AVX_NOT_IN_PROCESSOR, ISA_AVX_OFF_IN_SYSTEM } IsaAvxState;
/* From CPUID leaf 1 ECX as the processor gives it, and XCR0 (0 without OSXSAVE). */
IsaAvxState isa_avx_state(uint32_t leaf1_ecx, uint64_t xcr0);
IsaAvxState isa_host_avx_state(void);
/* The Jaguar instruction sets the host lacks, comma separated in out: the ones the loader works around (isa_emulate,
 * or lzcnt_compat for LZCNT) when emulated is nonzero, otherwise the ones the game cannot run without. Returns how
 * many. */
int isa_missing_sets(IsaHostFeatures host, int emulated, char *out, size_t size);
/* The sets of the above the host has, comma separated in out. Returns how many. */
int isa_present_sets(IsaHostFeatures host, char *out, size_t size);
/* The CPUID brand string. */
void isa_host_name(char *out, size_t size);

#ifdef __cplusplus
}
#endif

#endif
