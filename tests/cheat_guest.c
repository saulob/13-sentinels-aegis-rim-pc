#include "cheat_guest.h"

#include <stddef.h>
#include <string.h>

_Static_assert(offsetof(GuestState, rflags) == 120 && offsetof(GuestState, xmm) == 128, "the offsets below");

GuestState *guest_code_state;
uint64_t guest_code_entry, guest_code_host_stack, guest_code_scratch;
static _Alignas(16) uint8_t stack[64 * 1024];

void __attribute__((sysv_abi)) guest_code_enter(void *guest_stack);

/* rax goes last on the way in and first on the way out; pushfq and popfq use the guest's stack. */
#define GPRS(op) op(rbx, 8) op(rcx, 16) op(rdx, 24) op(rsi, 32) op(rdi, 40) op(rbp, 48) op(r8, 56) op(r9, 64) op(r10, 72) \
    op(r11, 80) op(r12, 88) op(r13, 96) op(r14, 104) op(r15, 112)
#define XMMS(op) op(0) op(1) op(2) op(3) op(4) op(5) op(6) op(7) op(8) op(9) op(10) op(11) op(12) op(13) op(14) op(15)
#define LOAD(r, at) "movq " #at "(%rax), %" #r "\n"
#define SAVE(r, at) "movq %" #r ", " #at "(%rax)\n"
#define LOAD_XMM(n) "movups 128+16*" #n "(%rax), %xmm" #n "\n"
#define SAVE_XMM(n) "movups %xmm" #n ", 128+16*" #n "(%rax)\n"

__asm__(".text\n"
        ".globl guest_code_enter\n"
        "guest_code_enter:\n"
        "pushq %rbx\npushq %rbp\npushq %r12\npushq %r13\npushq %r14\npushq %r15\n"
        "movq %rsp, guest_code_host_stack(%rip)\n"
        "movq %rdi, %rsp\n"
        "movq guest_code_state(%rip), %rax\n"
        XMMS(LOAD_XMM)
        "pushq 120(%rax)\n"
        "popfq\n"
        GPRS(LOAD)
        "movq (%rax), %rax\n"
        "jmpq *guest_code_entry(%rip)\n"
        ".globl guest_code_end\n"
        "guest_code_end:\n"
        "movq %rax, guest_code_scratch(%rip)\n"
        "movq guest_code_state(%rip), %rax\n"
        "pushfq\n"
        "popq 120(%rax)\n"
        GPRS(SAVE)
        XMMS(SAVE_XMM)
        "movq guest_code_scratch(%rip), %rcx\n"
        "movq %rcx, (%rax)\n"
        "movq guest_code_host_stack(%rip), %rsp\n"
        "cld\n"
        "popq %r15\npopq %r14\npopq %r13\npopq %r12\npopq %rbp\npopq %rbx\n"
        "retq\n");

void guest_code_run(GuestState *state, const void *code, int in_function) {
    uint8_t *top = stack + sizeof(stack) - 1024 - (in_function ? 0 : 8);
    const uint64_t end = (uint64_t)(uintptr_t)guest_code_end;
    memcpy(top, &end, sizeof(end));
    guest_code_state = state;
    guest_code_entry = (uint64_t)(uintptr_t)code;
    guest_code_enter(top);
}
