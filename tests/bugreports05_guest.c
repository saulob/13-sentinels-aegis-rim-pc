/* Made-up game functions for tests/bugreports05_lab.h, copied from here into an image: System V code around the
 * instructions a processor without MOVBE and BMI1 refuses. Arguments: rdi the input, rsi the output, both of 64-bit words. */
#include "bugreports05_guest.h"

#define CODE(name, body)                                                                                                    \
    __asm__(".text\n.p2align 4, 0xcc\n.globl g05_" #name "\ng05_" #name ":\n.intel_syntax noprefix\n" body                  \
            "\n.att_syntax\n.globl g05_" #name "_end\ng05_" #name "_end:\n.p2align 4, 0xcc\n");                              \
    extern const uint8_t g05_##name[], g05_##name##_end[];
#define EACH16(m) m(1) m(2) m(3) m(4) m(5) m(6) m(7) m(8) m(9) m(10) m(11) m(12) m(13) m(14) m(15) m(16)
#define KEEP(n) "lea rcx, [rax + " #n "]\nmov [rsp - 8*" #n "], rcx\n"
#define GIVE(n) "mov rcx, [rsp - 8*" #n "]\nmov [rsi + 8*" #n " - 8], rcx\n"

/* All 128 bytes of the red zone are in use. */
CODE(whole, "movabs rax, 0x0101010101010101\n" EACH16(KEEP) "movbe r8, [rdi]\nandn r9, r8, rax\n" EACH16(GIVE)
     "mov [rsi + 128], r8\nmov [rsi + 136], r9\nret")
/* Emulated instructions that touch no memory. */
CODE(registers, "mov rax, [rdi]\nmov rcx, [rdi + 8]\nmov [rsp - 8], rax\nmov [rsp - 16], rcx\n"
     "andn r8, rax, rcx\nmov [rsi], r8\nbextr r8d, eax, ecx\nmov [rsi + 8], r8\nblsi r8, rax\nmov [rsi + 16], r8\n"
     "blsmsk r8d, ecx\nmov [rsi + 24], r8\nblsr r8, rcx\nmov [rsi + 32], r8\n"
     "mov r8, [rsp - 8]\nmov [rsi + 40], r8\nmov r8, [rsp - 16]\nmov [rsi + 48], r8\nret")
CODE(memory, "mov rax, [rdi]\nmov [rsp - 8], rax\nandn r8, rax, [rdi + 8]\nmov [rsi], r8\nmov r8, [rsp - 8]\nmov [rsi + 8], r8\nret")
CODE(pair, "mov rax, [rdi + 16]\nmov [rsp - 8], rax\nmovbe ecx, [rdi]\nmovbe eax, [rdi]\nmovbe edx, [rdi + 4]\n"
     "mov r8, [rsp - 8]\nmov [rsi], rax\nmov [rsi + 8], rdx\nmov [rsi + 16], r8\nmov [rsi + 24], rcx\nret")
CODE(sequence, "mov rax, [rdi]\nmov [rsp - 120], rax\nmovbe rax, [rdi + 8]\nblsr rax, rax\nandn rax, rax, [rdi + 16]\n"
     "movbe [rsi + 8], rax\nblsi rcx, rax\nmovbe rdx, [rsi + 8]\nmov [rsi], rax\nmov [rsi + 16], rcx\nmov [rsi + 24], rdx\n"
     "mov rax, [rsp - 120]\nmov [rsi + 32], rax\nret")
CODE(conditional, "mov rax, [rdi + 8]\nmov [rsp - 8], rax\ntest rax, rax\nmovbe eax, [rdi]\njne .Ltaken05\nadd rax, 5\n.Ltaken05:\n"
     "mov [rsi], rax\nmov rax, [rsp - 8]\nmov [rsi + 8], rax\nret")
CODE(unconditional, "mov rax, [rdi + 8]\nmov [rsp - 8], rax\nmovbe eax, [rdi]\njmp .Lover05\nxor eax, eax\n.Lover05:\n"
     "mov [rsi], rax\nmov rax, [rsp - 8]\nmov [rsi + 8], rax\nret")
CODE(loop, "xor ecx, ecx\nmov [rsp - 8], rcx\n.Lagain05:\nmovbe eax, [rdi + 4*rcx]\nadd [rsp - 8], rax\ninc rcx\ncmp rcx, 16\n"
     "jne .Lagain05\nmov rax, [rsp - 8]\nmov [rsi], rax\nret")
/* The operand is the displacement of the nop after it. */
CODE(relative, "mov rax, [rdi]\nmov [rsp - 8], rax\nmovbe eax, dword ptr [rip + .Ldata05 + 3]\nmov [rsi], rax\nmov rax, [rsp - 8]\n"
     "mov [rsi + 8], rax\nret\n.Ldata05:\nnop dword ptr [rax + 0x12345678]")
CODE(stack, "mov rax, [rdi]\nmovbe [rsp - 16], rax\nmovbe rcx, [rsp - 16]\nmov rdx, [rsp - 16]\nmov [rsi], rcx\nmov [rsi + 8], rdx\nret")
CODE(flags, "mov rcx, [rdi + 16]\nmov [rsp - 8], rcx\nmov r8, [rdi]\nadd r8, [rdi + 8]\nmovbe r9, [rdi]\nmov eax, 0\nlahf\nseto al\n"
     "mov [rsi], rax\nmov [rsi + 8], r9\nmov rcx, [rsp - 8]\nmov [rsi + 16], rcx\nret")
#define LOAD(n) "movdqu xmm" #n ", [rdi + 16*" #n "]\n"
#define SAVE(n) "movdqu [rsi + 16*" #n "], xmm" #n "\n"
#define EACH_XMM(m) m(0) m(1) m(2) m(3) m(4) m(5) m(6) m(7) m(8) m(9) m(10) m(11) m(12) m(13) m(14) m(15)
CODE(vectors, "mov [rsp - 8], rdi\n" EACH_XMM(LOAD) "movbe rax, [rdi]\nblsr rax, rax\n" EACH_XMM(SAVE) "mov [rsi + 256], rax\nret")
CODE(framed, "push rbp\nmov rbp, rsp\nsub rsp, 32\nmov rax, [rdi]\nmov [rsp + 8], rax\nmovbe rcx, [rdi + 8]\nandn rdx, rcx, rax\n"
     "mov rax, [rsp + 8]\nmov [rsi], rax\nmov [rsi + 8], rcx\nmov [rsi + 16], rdx\nleave\nret")
/* A jump table: nothing knows where the jump leads. */
CODE(table, "mov rax, [rdi]\nmov [rsp - 8], rax\nmov rcx, [rdi + 8]\nlea rdx, [rip + .Lfirst05]\nlea r8, [rip + .Lsecond05]\n"
     "test rcx, rcx\ncmove rdx, r8\nandn r9, rax, rcx\njmp rdx\n.Lfirst05:\nandn r9, r9, rax\n.Lsecond05:\nandn r9, r9, rcx\n"
     "mov [rsi], r9\nmov rax, [rsp - 8]\nmov [rsi + 8], rax\nret")
CODE(pointer, "mov rax, rsp\nmov [rsp - 8], rax\nmovbe ecx, [rdi]\nmov rdx, rsp\nsub rdx, rax\nmov [rsi], rdx\nand eax, 15\nmov [rsi + 8], rax\n"
     "mov rax, [rsp - 8]\nsub rax, rsp\nmov [rsi + 16], rax\nmov [rsi + 24], rcx\nret")
CODE(upper, "push r15\npush r12\nmov rax, [rdi]\nmov [rsp - 8], rax\nmovbe r15, [rdi]\nandn r12, r15, rax\nblsi r11, r12\nmov [rsi], r15\n"
     "mov [rsi + 8], r12\nmov [rsi + 16], r11\nmov rax, [rsp - 8]\nmov [rsi + 24], rax\npop r12\npop r15\nret")
CODE(store, "mov rax, [rdi]\nmov [rsp - 8], rax\nmovbe [rsi], rax\nmov rcx, [rsp - 8]\nmov [rsi + 8], rcx\nret")
CODE(undefined, "mov [rsp - 8], rdi\nud2\nret")
CODE(plain, "lea rax, [rdi + rsi]\nret")

#define GIVEN(name) {#name, g05_##name, g05_##name##_end}
const GuestFunction05 g05_functions[] = {
    GIVEN(whole), GIVEN(registers), GIVEN(memory), GIVEN(pair), GIVEN(sequence), GIVEN(conditional), GIVEN(unconditional),
    GIVEN(loop), GIVEN(relative), GIVEN(stack), GIVEN(flags), GIVEN(vectors), GIVEN(framed), GIVEN(table), GIVEN(pointer),
    GIVEN(upper), GIVEN(store), GIVEN(undefined), GIVEN(plain),
};
const size_t g05_function_count = sizeof(g05_functions) / sizeof(*g05_functions);

/* One instruction each, run by g05_run. rbx and r13 are in the middle of a buffer, rcx and r14 small, rsi and r9 values. */
#define FORM(name, text) CODE(form_##name, text "\nret")
FORM(movbe16_load, "movbe ax, [rbx]")
FORM(movbe16_store, "movbe [rbx], si")
FORM(movbe32_load, "movbe eax, [rbx]")
FORM(movbe32_store, "movbe [rbx], esi")
FORM(movbe64_load, "movbe rax, [rbx]")
FORM(movbe64_store, "movbe [rbx], rsi")
FORM(movbe_upper, "movbe r15, [r13]")
FORM(movbe_upper_store, "movbe [r13 + 8], r9")
FORM(movbe_sib, "movbe edx, [rbx + 4*rcx]")
FORM(movbe_sib_upper, "movbe r10, [r13 + 8*r14 + 16]")
FORM(movbe_negative, "movbe rax, [rbx - 24]")
FORM(movbe_negative_far, "movbe [rbx - 0x100], esi")
FORM(movbe_relative, "movbe rax, qword ptr [rip + g05_whole]")
FORM(andn32, "andn eax, esi, r9d")
FORM(andn64, "andn r10, rsi, r9")
FORM(andn_memory, "andn rax, rsi, [rbx + 8*rcx]")
FORM(bextr32, "bextr eax, esi, edx")
FORM(bextr64, "bextr rax, r9, rdx")
FORM(bextr_memory, "bextr r11, [r13 - 8], rdx")
FORM(blsi32, "blsi eax, esi")
FORM(blsi64, "blsi r15, r9")
FORM(blsmsk32, "blsmsk eax, esi")
FORM(blsmsk64, "blsmsk rax, r9")
FORM(blsr32, "blsr eax, esi")
FORM(blsr64, "blsr rax, [rbx]")
FORM(tzcnt64, "tzcnt rax, rsi")
FORM(bsf64, "bsf rax, rsi")
FORM(lzcnt32, "lzcnt eax, esi\nnop")
FORM(lzcnt64, "lzcnt rax, rsi")
#undef GIVEN
#define GIVEN(name) {#name, g05_form_##name, g05_form_##name##_end}
const GuestFunction05 g05_forms[] = {
    GIVEN(movbe16_load), GIVEN(movbe16_store), GIVEN(movbe32_load), GIVEN(movbe32_store), GIVEN(movbe64_load), GIVEN(movbe64_store),
    GIVEN(movbe_upper), GIVEN(movbe_upper_store), GIVEN(movbe_sib), GIVEN(movbe_sib_upper), GIVEN(movbe_negative),
    GIVEN(movbe_negative_far), GIVEN(movbe_relative), GIVEN(andn32), GIVEN(andn64), GIVEN(andn_memory), GIVEN(bextr32), GIVEN(bextr64),
    GIVEN(bextr_memory), GIVEN(blsi32), GIVEN(blsi64), GIVEN(blsmsk32), GIVEN(blsmsk64), GIVEN(blsr32), GIVEN(blsr64), GIVEN(tzcnt64),
    GIVEN(bsf64), GIVEN(lzcnt32), GIVEN(lzcnt64),
};
const size_t g05_form_count = sizeof(g05_forms) / sizeof(*g05_forms);

/* System V: rdi the registers and flags (x86 order), rsi the code, which ends in a ret. rsp is not taken over. */
__asm__(".text\n.globl g05_run\ng05_run:\n.intel_syntax noprefix\n"
        "push rbx\npush rbp\npush r12\npush r13\npush r14\npush r15\npush rdi\npush rsi\n"
        "push qword ptr [rdi + 128]\npopfq\n"
        "mov rax, [rdi]\nmov rcx, [rdi + 8]\nmov rdx, [rdi + 16]\nmov rbx, [rdi + 24]\nmov rbp, [rdi + 40]\nmov rsi, [rdi + 48]\n"
        "mov r8, [rdi + 64]\nmov r9, [rdi + 72]\nmov r10, [rdi + 80]\nmov r11, [rdi + 88]\nmov r12, [rdi + 96]\nmov r13, [rdi + 104]\n"
        "mov r14, [rdi + 112]\nmov r15, [rdi + 120]\nmov rdi, [rdi + 56]\ncall qword ptr [rsp]\n"
        "pushfq\npush rdi\nmov rdi, [rsp + 24]\n"
        "mov [rdi], rax\nmov [rdi + 8], rcx\nmov [rdi + 16], rdx\nmov [rdi + 24], rbx\nmov [rdi + 40], rbp\nmov [rdi + 48], rsi\n"
        "mov [rdi + 64], r8\nmov [rdi + 72], r9\nmov [rdi + 80], r10\nmov [rdi + 88], r11\nmov [rdi + 96], r12\nmov [rdi + 104], r13\n"
        "mov [rdi + 112], r14\nmov [rdi + 120], r15\npop rax\nmov [rdi + 56], rax\npop rax\nmov [rdi + 128], rax\nadd rsp, 16\n"
        "pop r15\npop r14\npop r13\npop r12\npop rbp\npop rbx\ncld\nret\n.att_syntax\n");
