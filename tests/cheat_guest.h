/* Runs a piece of the game's code with registers of the test's choice and tells what it left in them. */
#ifndef TSR_TESTS_CHEAT_GUEST_H
#define TSR_TESTS_CHEAT_GUEST_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* rsp is not among them: the code runs on a stack of its own. */
typedef struct {
    uint64_t rax, rbx, rcx, rdx, rsi, rdi, rbp, r8, r9, r10, r11, r12, r13, r14, r15, rflags;
    uint8_t xmm[16][16];
} GuestState;

/* Starts at `code`; it ends where the code returns, or where it jumps to guest_code_end. `in_function` is the stack inside a
 * function that calls others, otherwise it is that of a function just called. */
void guest_code_run(GuestState *state, const void *code, int in_function);
extern const uint8_t guest_code_end[];

#ifdef __cplusplus
}
#endif

#endif
