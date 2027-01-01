/* Native x86-64 loader: maps the prepared PS4 image and runs the original code on the host CPU. */
#define _GNU_SOURCE
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <inttypes.h>
#include "tsr_sdl_compat.h"
#include "runtime.h"
#include "trophies/trophy_runtime.h"
#include "tsrgpu.h"
#include "tsr_launcher.h"
#include "tsr_mods.h"
#include "tsr_ptbr.h"
#include "text_watch.h"
#include "startup_phase.h"
#include "fault_origin.h"
#include "tsr_resolution.h"
#include "runtime_log.h"
#include "isa_emulate.h"
#include "isa_fault.h"
#include "lzcnt_compat.h"
#include "exit_game.h"
#include "skip_intro.h"
#include "menu_buttons.h"
#include "capture_readback.h"
#include "cheat_sites.h"
#include "cheats.h"
#include "wide_view.h"
#if !defined(__x86_64__) || !defined(__GNUC__)
#error The 13 Sentinels: Aegis Rim PC Port requires x86-64 GCC or Clang (including MinGW).
#endif
#ifdef _WIN32
#include <windows.h>
#include "module_diagnostics.h"
#else
#include <sys/mman.h>
#include <malloc.h>
#include <unistd.h>
#include <signal.h>
#include <ucontext.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#endif

typedef struct { uint64_t address, size, flags; } Segment;
typedef struct { uint64_t target, kind, value, addend; } Reloc;
static char (*names)[128];
static uint64_t import_count;
static unsigned char *image;
static const TsrResolution *render_resolution=&tsr_resolutions[0];
static TsrView picture;
static size_t page_size;
typedef struct { uint64_t base, size, init, tls_address, tls_memsz, tls_filesz, tls_module; } LinkedModule;
static LinkedModule modules[16];
static uint64_t module_count;
static int entered_game;
static int gpu_enabled;
static char crash_build[96]="not a supported build";
static char crash_picture[96]="original 16:9";

static void fail(const char *message) { fprintf(stderr, "ERROR: %s\n", message); exit(1); }
/* For failures after the GPU threads started: exit() would run destructors under them. */
static void fail_running(const char *message) { fprintf(stderr, "ERROR: %s\n", message); runtime_log_flush(); _exit(1); }
static uint64_t read64(FILE *f) {
    unsigned char b[8];
    if (fread(b, 1, 8, f) != 8) fail("truncated boot file");
    uint64_t n = 0;
    for (int i = 7; i >= 0; --i) n = (n << 8) | b[i];
    return n;
}
static size_t round_page(size_t size) { return (size + page_size - 1) & ~(page_size - 1); }
static void *allocate(size_t size) {
    void *low=runtime_low_map(size,PROT_READ|PROT_WRITE);
    if (low) return low;
#ifdef _WIN32
    void *p = VirtualAlloc(NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!p) fail("VirtualAlloc failed");
#else
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) fail("mmap failed");
#endif
    return p;
}
static void protect(void *p, size_t size, unsigned flags) {
#ifdef _WIN32
    DWORD old, mode = PAGE_NOACCESS;
    if (flags & 1) mode = (flags & 2) ? PAGE_EXECUTE_READWRITE : PAGE_EXECUTE_READ;
    else if (flags & 2) mode = PAGE_READWRITE;
    else if (flags & 4) mode = PAGE_READONLY;
    if (!VirtualProtect(p, size, mode, &old)) fail("VirtualProtect failed");
    FlushInstructionCache(GetCurrentProcess(), p, size);
#else
    int mode = ((flags & 4) ? PROT_READ : 0) | ((flags & 2) ? PROT_WRITE : 0) | ((flags & 1) ? PROT_EXEC : 0);
    if (mprotect(p, size, mode)) fail("mprotect failed");
#endif
}
static ABI __attribute__((noreturn)) void unresolved(uint32_t id, uintptr_t argument) {
    if (id >= import_count) fail("bad import trap index");
    printf("STOP: first unsupported PS4 import: %s (index %u)\n", names[id], id);
    printf("API: %s\n", runtime_import_name(names[id]));
    printf("Caller return offset: 0x%" PRIxPTR "; first argument: 0x%" PRIxPTR "\n",
           (uintptr_t)__builtin_return_address(0) - (uintptr_t)image, argument);
    uintptr_t caller=(uintptr_t)__builtin_return_address(0)-(uintptr_t)image;
    for (uint64_t m=0;m<module_count;++m)
        if (caller>=modules[m].base && caller-modules[m].base<modules[m].size)
            printf("Caller in linked module %" PRIu64 " (%s): +0x%" PRIxPTR "\n",m,m==0 ? "libc.prx" : "system module",caller-modules[m].base);
    runtime_report();
    puts(entered_game ? "Original guest entry instructions executed; game initialization is incomplete." :
                        "Native libc initialization is incomplete; game entry has not run.");
    runtime_log_flush();
    _exit(20); /* no destructors: GPU, audio and guest threads are still running */
}
#ifndef _WIN32
/* enter_on_stack(entry, arg0, arg1, stack_top): call entry(arg0,arg1) on a new stack. */
void enter_on_stack(void *entry, void *arg0, void *arg1, void *top);
__asm__(".text\n.globl enter_on_stack\nenter_on_stack:\n"
        " push %rbp\n mov %rsp,%rbp\n and $-16,%rcx\n mov %rcx,%rsp\n"
        " mov %rdi,%rax\n mov %rsi,%rdi\n mov %rdx,%rsi\n call *%rax\n"
        " mov %rbp,%rsp\n pop %rbp\n ret\n");
#endif
static ABI void guest_exit(void) { puts("Runtime: process finalizer callback reached"); }
static const char *avx_state_text(void) {
    switch (isa_host_avx_state()) {
    case ISA_AVX_READY: return "enabled by the system";
    case ISA_AVX_OFF_IN_SYSTEM: return "in the processor but not enabled by the system";
    default: return "not in the processor";
    }
}
static void log_cpu(void) {
    char name[64], sets[96];
    const IsaHostFeatures host=isa_host_features();
    isa_host_name(name,sizeof(name));
    printf("CPU: %s\n",name);
    isa_present_sets(host,sets,sizeof(sets));
    printf("CPU: has %s; AVX %s\n",*sets ? sets : "none of the game's extensions",avx_state_text());
    if (isa_missing_sets(host,1,sets,sizeof(sets))) printf("CPU: emulating %s\n",sets);
    if (isa_missing_sets(host,0,sets,sizeof(sets))) printf("CPU: missing %s, which cannot be emulated\n",sets);
}
/* The crash report's lines about an illegal instruction, whose readable bytes are at code. */
static void illegal_instruction_text(char *out, size_t size, uint64_t rip, const uint8_t *code, size_t readable) {
    char text[320], name[64], sets[96], counts[192];
    IsaFault fault={ISA_FAULT_UNKNOWN,{0},0,0};
    if (!isa_fault_place((uintptr_t)rip,&fault.place)) fault.result=ISA_FAULT_FOREIGN;
    else if (!fault.place.available) fault.result=ISA_FAULT_NO_INSTRUCTION;
    else fault.set=isa_emulated_set(code,fault.place.available<readable ? fault.place.available : readable);
    isa_fault_describe(text,sizeof(text),&fault,code,readable);
    isa_host_name(name,sizeof(name));
    isa_present_sets(isa_host_features(),sets,sizeof(sets));
    isa_fault_describe_counts(counts,sizeof(counts));
    snprintf(out,size,"Crash: illegal instruction %s\nCrash: CPU %s, has %s, AVX %s\nCrash: %s before it\n",text,name,
             *sets ? sets : "none of the game's extensions",avx_state_text(),counts);
}
/* The crash report's lines that tell a fault of the port's hooks from one of the game. */
static void fault_details_text(char *out, size_t size, const uint8_t *code, size_t readable, int without_address) {
    char bytes[3*16+1]="";
    for (size_t i=0; i<readable && i<16; ++i) snprintf(bytes+3*i,4," %02x",code[i]);
    static const char wide[]="Crash: wide hooks ";
    snprintf(out,size,"Crash: picture %s\nCrash: code at RIP%s\n%s",crash_picture,*bytes ? bytes : " not readable",
             without_address ? "Crash: the processor gives no address: most likely a pointer that is none, see the registers\n" : "");
    const size_t used=strlen(out);
    if (picture.kind!=TSR_ASPECT_NONE && used+sizeof(wide)+1<size) {
        memcpy(out+used,wide,sizeof(wide));
        wide_view_hook_text(out+used+sizeof(wide)-1,size-used-sizeof(wide));
        strcat(out,"\n");
    }
}
/* A TsrGraphicsCheck for the processor, which runs the game's PS4 (Jaguar) code directly. */
static int cpu_usable(char *cause, size_t cause_size, char *advice, size_t advice_size) {
    char missing[96];
    if (!isa_missing_sets(isa_host_features(),0,missing,sizeof(missing))) return 1;
    if (isa_host_avx_state()==ISA_AVX_OFF_IN_SYSTEM) {
        snprintf(cause,cause_size,"The system does not enable AVX, which this processor has and the game's PS4 code needs.");
        snprintf(advice,advice_size,"Turn AVX on in the system or in the settings of the virtual machine.");
        return 0;
    }
    snprintf(cause,cause_size,"This processor lacks %s, which the game's PS4 code needs.",missing);
    snprintf(advice,advice_size,"The game needs an Intel Core 2nd generation (Sandy Bridge), AMD FX or newer processor.");
    return 0;
}
#ifdef _WIN32
static int annotate_address(char *out, size_t size, uintptr_t address) {
    if (image && address-(uintptr_t)image<0x20000000) { snprintf(out,size,"guest offset 0x%" PRIxPTR,address-(uintptr_t)image); return 1; }
    uint64_t site=0;
    if (runtime_redzone_site(address,&site)) { snprintf(out,size,"guest offset 0x%" PRIx64 " (moved access)",site); return 1; }
    return module_diagnostics_describe(out,size,address);
}
static void describe_address(char *out, size_t size, uintptr_t address) {
    if (!annotate_address(out,size,address)) snprintf(out,size,"%p",(void *)address);
}
static int fatal_reported;
static DWORD fatal_thread;
static char fatal_line[768];
static LONG fatal_exception(EXCEPTION_POINTERS *info) {
    if (__atomic_exchange_n(&fatal_reported,1,__ATOMIC_ACQ_REL)) {
        /* A fault inside the report itself ends the process instead of waiting for itself. */
        if (__atomic_load_n(&fatal_thread,__ATOMIC_ACQUIRE)==GetCurrentThreadId()) {
            if (fatal_line[0]) runtime_log_write_direct(fatal_line);
            TerminateProcess(GetCurrentProcess(),3);
        }
        Sleep(INFINITE);
    }
    __atomic_store_n(&fatal_thread,GetCurrentThreadId(),__ATOMIC_RELEASE);
    runtime_log_mark_crash();
    const EXCEPTION_RECORD *record=info->ExceptionRecord;
    const CONTEXT *c=info->ContextRecord;
    char where[MAX_PATH+64];
    describe_address(where,sizeof(where),(uintptr_t)c->Rip);
    snprintf(fatal_line,sizeof(fatal_line),"FATAL exception 0x%08lx at %p (%s) thread %lu\n",
             record->ExceptionCode,(void *)c->Rip,where,GetCurrentThreadId());
    if (record->ExceptionCode==EXCEPTION_ACCESS_VIOLATION && record->NumberParameters>=2)
        fprintf(stderr,"Fault: %s access to %p at %s (thread %lu)\n",
                record->ExceptionInformation[0]==1 ? "write" : record->ExceptionInformation[0]==8 ? "execute" : "read",
                (void *)record->ExceptionInformation[1],where,GetCurrentThreadId());
    else
        fprintf(stderr,"Fault: exception 0x%08lx at %s (thread %lu)\n",record->ExceptionCode,where,GetCurrentThreadId());
    /* A moved instruction is reported where the game has it, with the stack the game's function sees. */
    CONTEXT game=*c;
    GuestPlace place;
    if (isa_fault_place((uintptr_t)c->Rip,&place) && place.kind==GUEST_PLACE_MOVED) {
        fprintf(stderr,"Crash: RIP %p is +%u in the stub of guest offset 0x%" PRIx64 "\n",(void *)c->Rip,(unsigned)place.into_stub,place.offset);
        game.Rip=(DWORD64)(uintptr_t)image+place.offset;
        if (place.lowered) game.Rsp+=128;
    }
    module_diagnostics_report_crash((uintptr_t)game.Rip,
        record->ExceptionCode==EXCEPTION_ACCESS_VIOLATION && record->NumberParameters>=2 ? (uintptr_t)record->ExceptionInformation[1] : (uintptr_t)game.Rip,
        (uintptr_t)image,0x20000000);
    fprintf(stderr,"Crash: game build %s\n",crash_build);
    unsigned char code[16];
    char text[1024];
    SIZE_T readable=0;
    if (!ReadProcessMemory(GetCurrentProcess(),(void *)c->Rip,code,sizeof(code),&readable)) readable=0;
    fault_details_text(text,sizeof(text),code,readable,record->ExceptionCode==EXCEPTION_ACCESS_VIOLATION && record->NumberParameters>=2 &&
                       record->ExceptionInformation[0]==0 && record->ExceptionInformation[1]==UINTPTR_MAX);
    fputs(text,stderr);
    if (record->ExceptionCode==EXCEPTION_ILLEGAL_INSTRUCTION) {
        illegal_instruction_text(text,sizeof(text),c->Rip,code,readable);
        fputs(text,stderr);
    }
    module_diagnostics_report_backtrace(&game,(uintptr_t)image,0x20000000);
    fprintf(stderr,"  rax=%016llx rbx=%016llx rcx=%016llx rdx=%016llx\n  rsi=%016llx rdi=%016llx rbp=%016llx rsp=%016llx\n",
            c->Rax,c->Rbx,c->Rcx,c->Rdx,c->Rsi,c->Rdi,c->Rbp,c->Rsp);
    fprintf(stderr,"  r8=%016llx r9=%016llx r10=%016llx r11=%016llx\n  r12=%016llx r13=%016llx r14=%016llx r15=%016llx\n",
            c->R8,c->R9,c->R10,c->R11,c->R12,c->R13,c->R14,c->R15);
    if (gpu_enabled) tsrgpu_dump_guest_writes(info);
    /* Top stack words: after a call through a null pointer [rsp] is the caller's return address. */
    uintptr_t words[8];
    SIZE_T read=0;
    if (ReadProcessMemory(GetCurrentProcess(),(void *)game.Rsp,words,sizeof(words),&read) && read==sizeof(words))
        for (int i=0;i<8;++i) {
            if (annotate_address(where,sizeof(where),words[i])) fprintf(stderr,"  [rsp+%02x] %016llx %s\n",i*8,(unsigned long long)words[i],where);
            else fprintf(stderr,"  [rsp+%02x] %016llx\n",i*8,(unsigned long long)words[i]);
        }
    /* rbp chain (guest and host code keep frame pointers). */
    uintptr_t rbp=(uintptr_t)c->Rbp;
    for (int depth=0; depth<24 && rbp; ++depth) {
        uintptr_t frame[2];
        SIZE_T got=0;
        if (!ReadProcessMemory(GetCurrentProcess(),(void *)rbp,frame,sizeof(frame),&got) || got!=sizeof(frame) || frame[0]<=rbp) break;
        describe_address(where,sizeof(where),frame[1]);
        fprintf(stderr,"  #%d %s\n",depth,where);
        rbp=frame[0];
    }
    runtime_log_flush();
    runtime_log_write_direct(fatal_line);
    TerminateProcess(GetCurrentProcess(),3);
    return EXCEPTION_CONTINUE_SEARCH;
}
static FaultAddress classify_fault_address(uintptr_t address, HMODULE self) {
    HMODULE module=NULL;
    if ((image && address-(uintptr_t)image<0x20000000) || runtime_redzone_site(address,NULL)) return FAULT_ADDRESS_GUEST;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,(LPCSTR)address,&module) || !module)
        return FAULT_ADDRESS_UNLISTED;
    return module==self ? FAULT_ADDRESS_SELF : FAULT_ADDRESS_OTHER_MODULE;
}
static FaultAddress classify_caller(const CONTEXT *c, HMODULE self) {
    uintptr_t caller=0;
    SIZE_T got=0;
    if (!ReadProcessMemory(GetCurrentProcess(),(void *)c->Rsp,&caller,sizeof(caller),&got) || got!=sizeof(caller)) return FAULT_ADDRESS_UNLISTED;
    return classify_fault_address(caller,self);
}
static LONG CALLBACK vectored_fault(EXCEPTION_POINTERS *info) {
    const EXCEPTION_RECORD *record=info->ExceptionRecord;
    DWORD code=record->ExceptionCode;
    if (code==EXCEPTION_ACCESS_VIOLATION && record->NumberParameters>=2) {
        /* GPU page tracking (write-protected guest pages) is resolved first. */
        if (gpu_enabled && tsrgpu_handle_fault(info,(void *)record->ExceptionInformation[1])) {
            runtime_redzone_after_fault(info->ContextRecord);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        if (runtime_fault_recover) {
            /* A speculative guest memory read (GPU draw preparation) faulted: the thread resumes
             * in tsr_longjmp, outside the exception dispatcher, back at its recovery point. */
            unsigned long long *buffer=*runtime_fault_recover;
            runtime_fault_recover=NULL;
            CONTEXT *c=info->ContextRecord;
            c->Rsp=((c->Rsp-128)&~(DWORD64)15)-40;
            c->Rcx=(DWORD64)(uintptr_t)buffer;
            c->Rdx=1;
            c->Rip=(DWORD64)(uintptr_t)tsr_longjmp;
            return EXCEPTION_CONTINUE_EXECUTION;
        }
    }
    if (code==EXCEPTION_ILLEGAL_INSTRUCTION) {
        /* Jaguar's MOVBE and BMI1 trap on hosts without them; LZCNT does not, so it is rewritten at load. */
        CONTEXT *c=info->ContextRecord;
        IsaFault refused;
        if (isa_fault_resume(c,(const uint8_t *)(uintptr_t)c->Rip,&refused)) return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (code==EXCEPTION_ACCESS_VIOLATION || code==EXCEPTION_ILLEGAL_INSTRUCTION || code==EXCEPTION_PRIV_INSTRUCTION ||
        code==EXCEPTION_STACK_OVERFLOW || code==EXCEPTION_INT_DIVIDE_BY_ZERO || code==EXCEPTION_DATATYPE_MISALIGNMENT) {
        /* Faults in guest code, the loader or the runtime end the process with a report; drivers
         * and system libraries may handle their own exceptions. */
        HMODULE self=GetModuleHandleA(NULL);
        const FaultAddress at=classify_fault_address((uintptr_t)info->ContextRecord->Rip,self);
        if (fault_is_ours(at,at==FAULT_ADDRESS_UNLISTED ? classify_caller(info->ContextRecord,self) : at))
            return fatal_exception(info);
    }
    /* TSR_STRICT_HANDLES=1: a closed or invalid handle used anywhere is reported (diagnostics). */
    if (code==0xC0000008 /* STATUS_INVALID_HANDLE */) return fatal_exception(info);
    return EXCEPTION_CONTINUE_SEARCH;
}
static LONG WINAPI unhandled_fault(EXCEPTION_POINTERS *info) { return fatal_exception(info); }
/* Guest code reads its TCB with `mov rax, gs:[0]` (the boot image builder rewrote fs:[0]); on Windows
 * the displacement becomes the TEB TLS slot that holds the guest TCB (runtime_thread.c). */
uint32_t runtime_thread_tcb_offset(void);
static uint64_t patch_tcb_loads(const Segment *segments, uint64_t count) {
    static const unsigned char load[]={0x65,0x48,0x8b,0x04,0x25,0,0,0,0};
    uint32_t displacement=runtime_thread_tcb_offset();
    uint64_t patched=0;
    for (uint64_t s=0;s<count;++s) {
        if (!(segments[s].flags&1) || segments[s].size<sizeof(load)) continue;
        unsigned char *at=image+segments[s].address, *end=at+segments[s].size-sizeof(load);
        for (; at<=end; ++at)
            if (at[0]==0x65 && !memcmp(at,load,sizeof(load))) { memcpy(at+5,&displacement,4); ++patched; at+=sizeof(load)-1; }
    }
    return patched;
}
#endif
#ifndef _WIN32
static void fault(int sig, siginfo_t *info, void *context) {
    /* GPU page tracking (write-protected guest pages) is resolved first. */
    if (gpu_enabled && sig == SIGSEGV && tsrgpu_handle_fault(context, info->si_addr)) return;
    /* A speculative guest memory read (runtime_memory.c) failed: resume its recovery point. */
    if ((sig == SIGSEGV || sig == SIGBUS) && runtime_fault_recover) {
        sigjmp_buf *recover = runtime_fault_recover;
        runtime_fault_recover = NULL;
        sigset_t unblock;
        sigemptyset(&unblock);
        sigaddset(&unblock, sig);
        pthread_sigmask(SIG_UNBLOCK, &unblock, NULL);
        siglongjmp(*recover, 1);
    }
    if (sig == SIGILL) {
        IsaFault refused;
        const uint8_t *code = (const uint8_t *)(uintptr_t)((ucontext_t *)context)->uc_mcontext.gregs[REG_RIP];
        if (isa_fault_resume(context, code, &refused)) return;
    }
    runtime_log_mark_crash();
    /* The process is terminating: dladdr/snprintf are acceptable here. */
    ucontext_t *uc = context;
    uintptr_t rip = (uintptr_t)uc->uc_mcontext.gregs[REG_RIP];
    char line[512];
    Dl_info where;
    snprintf(line, sizeof(line), "Crash: startup phase: %s\n", tsr_startup_phase_current());
    { ssize_t written_=write(2, line, strlen(line)); (void)written_; }
    if (rip - (uintptr_t)image < 0x10000000)
        snprintf(line, sizeof(line), "Guest fault (signal %d) at guest offset 0x%lx, address %p\n",
                 sig, (unsigned long)(rip - (uintptr_t)image), info->si_addr);
    else if (dladdr((void *)rip, &where) && where.dli_fname)
        snprintf(line, sizeof(line), "Host fault (signal %d) in %s+0x%lx (%s), address %p\n", sig, where.dli_fname,
                 (unsigned long)(rip - (uintptr_t)where.dli_fbase), where.dli_sname ? where.dli_sname : "?", info->si_addr);
    else
        snprintf(line, sizeof(line), "Fault (signal %d) at RIP %p, address %p\n", sig, (void *)rip, info->si_addr);
    { ssize_t written_=write(2, line, strlen(line)); (void)written_; }
    snprintf(line, sizeof(line), "Crash: game build %s\n", crash_build);
    { ssize_t written_=write(2, line, strlen(line)); (void)written_; }
    unsigned char code[16];
    char text[1024], hook[320];
    struct iovec local={code,sizeof(code)}, remote={(void *)rip,sizeof(code)};
    const ssize_t readable=process_vm_readv(getpid(),&local,1,&remote,1,0);
    fault_details_text(text, sizeof(text), code, readable>0 ? (size_t)readable : 0, sig == SIGSEGV && info->si_code == SI_KERNEL);
    { ssize_t written_=write(2, text, strlen(text)); (void)written_; }
    if (guest_hook_describe(hook, sizeof(hook), rip)) {
        snprintf(line, sizeof(line), "Crash: RIP is in the port's code, %s\n", hook);
        ssize_t written_=write(2, line, strlen(line)); (void)written_;
    }
    static const struct { const char *name; int index; } registers[16]={
        {"rax",REG_RAX},{"rbx",REG_RBX},{"rcx",REG_RCX},{"rdx",REG_RDX},{"rsi",REG_RSI},{"rdi",REG_RDI},{"rbp",REG_RBP},{"rsp",REG_RSP},
        {"r8",REG_R8},{"r9",REG_R9},{"r10",REG_R10},{"r11",REG_R11},{"r12",REG_R12},{"r13",REG_R13},{"r14",REG_R14},{"r15",REG_R15}};
    for (int i = 0; i < 16; ++i) {
        snprintf(line, sizeof(line), "%s%s=%016llx%s", i % 4 ? " " : "  ", registers[i].name,
                 (unsigned long long)uc->uc_mcontext.gregs[registers[i].index], i % 4 == 3 ? "\n" : "");
        ssize_t written_=write(2, line, strlen(line)); (void)written_;
    }
    if (sig == SIGILL) {
        illegal_instruction_text(text, sizeof(text), rip, code, readable>0 ? (size_t)readable : 0);
        { ssize_t written_=write(2, text, strlen(text)); (void)written_; }
    }
    if (gpu_enabled) tsrgpu_dump_guest_writes(context);
    /* Host call chain (frames with unwind info; guest frames end it). */
    void *frames[32];
    int depth = backtrace(frames, 32);
    for (int i = 2; i < depth; ++i) {
        if (dladdr(frames[i], &where) && where.dli_fname)
            snprintf(line, sizeof(line), "  #%d %s+0x%lx (%s)\n", i, where.dli_fname,
                     (unsigned long)((uintptr_t)frames[i] - (uintptr_t)where.dli_fbase), where.dli_sname ? where.dli_sname : "?");
        else
            snprintf(line, sizeof(line), "  #%d %p\n", i, frames[i]);
        ssize_t written_=write(2, line, strlen(line)); (void)written_;
        if (guest_hook_describe(hook, sizeof(hook), (uintptr_t)frames[i])) {
            snprintf(line, sizeof(line), "Crash: #%d is in the port's code, %s\n", i, hook);
            written_=write(2, line, strlen(line));
        }
    }
    runtime_log_flush();
    _exit(128 + sig);
}
#endif
#ifndef _WIN32
/* Watchdog: dump RIP and the rbp frame chain of every thread (guest offsets
 * when inside the image). Reads use process_vm_readv so bad frames cannot fault. */
static uintptr_t exe_base;
static void write_hex(char *out, uint64_t v) {
    const char digits[] = "0123456789abcdef";
    for (int i = 0; i < 16; ++i) out[i] = digits[(v >> (60 - i * 4)) & 15];
}
static void dump_frames(ucontext_t *uc) {
    char line[] = "  tid=0000000000000000 rip=0000000000000000 image-relative=0000000000000000 host-relative=0000000000000000\n";
    uintptr_t rip=(uintptr_t)uc->uc_mcontext.gregs[REG_RIP], rbp=(uintptr_t)uc->uc_mcontext.gregs[REG_RBP];
    uint64_t tid=(uint64_t)gettid();
    /* First argument register: the lock address when a thread waits on a futex. */
    char arg[]="  tid=0000000000000000 rdi=0000000000000000\n";
    write_hex(arg+6,tid); write_hex(arg+27,(uint64_t)uc->uc_mcontext.gregs[REG_RDI]);
    { ssize_t written_=write(2,arg,sizeof(arg)-1); (void)written_; }
    for (int depth=0; depth<24; ++depth) {
        write_hex(line+6,tid); write_hex(line+27,rip); write_hex(line+59,rip-(uintptr_t)image); write_hex(line+90,rip-exe_base);
        { ssize_t written_=write(2,line,sizeof(line)-1); (void)written_; }
        uintptr_t frame[2];
        struct iovec local={frame,sizeof(frame)}, remote={(void *)rbp,sizeof(frame)};
        if (!rbp || process_vm_readv(getpid(),&local,1,&remote,1,0)!=(ssize_t)sizeof(frame)) break;
        if (frame[0]<=rbp) break;
        rbp=frame[0]; rip=frame[1];
    }
}
static void thread_dump(int sig, siginfo_t *info, void *context) { (void)sig; (void)info; dump_frames(context); }
static void watchdog(int sig, siginfo_t *info, void *context) {
    (void)info;
    runtime_log_mark_crash();
    const char head[]="STOP: watchdog timeout; thread stacks:\n";
    { ssize_t written_=write(2,head,sizeof(head)-1); (void)written_; }
    dump_frames(context);
    int dir=open("/proc/self/task",O_RDONLY|O_DIRECTORY);
    char buffer[4096];
    long n;
    pid_t self=gettid();
    while (dir>=0 && (n=syscall(SYS_getdents64,dir,buffer,sizeof(buffer)))>0)
        for (long at=0; at<n;) {
            struct { uint64_t ino; int64_t off; unsigned short reclen; unsigned char type; char name[]; } *d=(void *)(buffer+at);
            pid_t tid=(pid_t)strtol(d->name,NULL,10);
            if (tid>0 && tid!=self) { syscall(SYS_tgkill,getpid(),tid,SIGUSR2); usleep(20000); }
            at+=d->reclen;
        }
    usleep(100000);
    runtime_log_flush();
    _exit(128 + sig);
}
#endif
/* param.sfo lookup: string or integer value of key, 0 when absent. */
static int sfo_value(const char *path, const char *key, char *text, size_t text_size, uint32_t *number) {
    FILE *f=fopen(path,"rb");
    if (!f) return 0;
    unsigned char data[65536];
    size_t n=fread(data,1,sizeof(data),f); fclose(f);
    if (n<20 || memcmp(data,"\0PSF",4)) return 0;
    uint32_t keys, values, count;
    memcpy(&keys,data+8,4); memcpy(&values,data+12,4); memcpy(&count,data+16,4);
    for (uint32_t i=0;i<count && 20+i*16+16<=n;++i) {
        const unsigned char *e=data+20+i*16;
        uint16_t key_offset, format; uint32_t length, offset;
        memcpy(&key_offset,e,2); memcpy(&format,e+2,2); memcpy(&length,e+4,4); memcpy(&offset,e+12,4);
        if (keys+key_offset>=n || values+offset+length>n || strcmp((const char *)data+keys+key_offset,key)) continue;
        if (format==0x0404 && number && length>=4) { memcpy(number,data+values+offset,4); return 1; }
        if (text && text_size) {
            size_t copy=length<text_size-1 ? length : text_size-1;
            memcpy(text,data+values+offset,copy); text[copy]=0;
        }
        return 1;
    }
    return 0;
}
static int mapped(Segment *segments, uint64_t count, uint64_t address, uint64_t bytes) {
    for (uint64_t i = 0; i < count; ++i)
        if (address >= segments[i].address && bytes <= segments[i].size &&
            address - segments[i].address <= segments[i].size - bytes) return 1;
    return 0;
}
static const char *command_line(int argc, char **argv) {
#ifdef _WIN32
    (void)argc; (void)argv;
    return GetCommandLineA();
#else
    static char line[4096];
    size_t used=0;
    for (int i=0;i<argc && used<sizeof(line)-1;++i)
        used+=(size_t)snprintf(line+used,sizeof(line)-used,"%s%s",i ? " " : "",argv[i]);
    return line;
#endif
}
/* Sets every place True Ultrawide or True Aspect Ratio needs, or none. 0: the original 16:9 picture, for picture.reason. */
static int start_wide_view(const TsrViewChoice *choice,const TsrGameBuild *build,uint64_t size,uint64_t entry,
                           const char *code_key,uint8_t *stubs) {
    static TsrResolution wide_resolution;
    static char problem[320];
    TsrSize display={0,0}, window={0,0};
    if (gpu_enabled) tsrgpu_display_size(&display.width,&display.height,&window.width,&window.height);
    picture=tsr_view_select(choice,render_resolution,display,window);
    printf("Aspect Ratio: %s, True Ultrawide %s, True Aspect Ratio %s; display %dx%d, window %dx%d%s\n",
           tsr_aspects[choice->aspect].name,choice->true_ultrawide ? "on" : "off",choice->true_aspect_ratio ? "on" : "off",
           display.width,display.height,window.width,window.height,window.width ? "" : " (covers the display)");
    if (picture.kind!=TSR_ASPECT_NONE) {
        wide_resolution=*render_resolution;
        wide_resolution.width=picture.target.width;
        wide_resolution.height=picture.target.height;
        wide_resolution.pro_memory=picture.pro_memory;
        if (!build) snprintf(problem,sizeof(problem),"the game build is not a supported one");
        else if (!build->resolution_site_count) snprintf(problem,sizeof(problem),"no verified render size sites for %s",build->label);
        else if (wide_view_install(image,size,entry,code_key,wide_resolution.width,wide_resolution.height,stubs,
                                   wide_view_stub_bytes(),problem,sizeof(problem)) &&
                 !tsr_apply_resolution(image,size,build->resolution_sites,build->resolution_site_count,&wide_resolution,
                                       problem,sizeof(problem)))
            wide_view_remove(image);
        if (problem[0]) {
            picture.kind=TSR_ASPECT_NONE;
            picture.reason=problem;
        }
    }
    if (picture.kind==TSR_ASPECT_NONE) {
        printf("Aspect Ratio: original 16:9 picture: %s\n",picture.reason);
        return 0;
    }
    snprintf(crash_picture,sizeof(crash_picture),"%s, render target %dx%d, code of %.24s",picture.kind==TSR_ASPECT_WIDER ? "True Ultrawide" : "True Aspect Ratio",
             picture.target.width,picture.target.height,code_key);
    const TsrFrame original=tsr_original_frame(picture.target.width,picture.target.height);
    printf("Aspect Ratio: %s in effect, shape %d:%d of the %s, %d places of %s set, render target %dx%d%s, "
           "16:9 part %dx%d\n",picture.kind==TSR_ASPECT_WIDER ? "True Ultrawide" : "True Aspect Ratio",
           picture.shape.width,picture.shape.height,picture.source,wide_view_site_count(code_key),code_key,
           picture.target.width,picture.target.height,picture.reduced ? " (reduced to fit the game's memory)" : "",
           original.width,original.height);
    if (gpu_enabled) {
        tsrgpu_set_picture_size((uint32_t)picture.target.width,(uint32_t)picture.target.height);
        wide_view_set_memory_map(runtime_memory_is_mapped);
        wide_view_set_card_memory(runtime_memory_port_map,runtime_memory_port_reads);
        wide_view_set_cover_handler(tsrgpu_cover_outside);
        tsrgpu_cover_outside(16.0f/9.0f);
    }
    render_resolution=&wide_resolution;
    return 1;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    /* First: the launcher's Vulkan detection runs this program again, and that process does nothing else. */
    const int probe=tsr_gpu_probe_child(argc,argv);
    if (probe>=0) tsr_end_probe_process(probe);
    /* tools\build.ps1: the launcher's boot image builder on a prepared game folder, without starting anything. */
    if (argc == 4 && !strcmp(argv[1], "--prepare-image")) {
        char error[1024];
        if (tsr_build_boot_image(argv[2], argv[3], error, sizeof(error))) {
            fprintf(stderr, "Boot image failed: %s\n", error);
            return 1;
        }
        printf("Boot image written to %s\n", argv[3]);
        return 0;
    }
#ifndef _WIN32
    /* Keep host heap objects handed to the guest (thread handles, TLS) in the
       non-PIE brk heap, i.e. below 1 TiB: the guest packs pointers into 40 bits. */
    mallopt(M_ARENA_MAX,1);
    mallopt(M_MMAP_THRESHOLD,32*1024*1024);
    tsr_hide_mount_from_children();
#endif
    /* The PS4 user range must stay free of host allocations (GPU driver, heaps). */
    runtime_memory_reserve();
#ifdef _WIN32
    /* The guest TCB needs one of the 64 TEB TLS slots before DLLs (Vulkan drivers) take them. */
    runtime_thread_tcb_offset();
    module_diagnostics_baseline();
#endif
    int cpu_only = 0, strict_imports = 0, check_imports = 0;
    unsigned timeout_seconds = 0;
    int skip_launcher = 0, force_launcher = 0, game_child = 0;
    const char *boot=NULL, *content_profile=NULL, *app0=NULL, *user_dir=NULL, *logs_dir=NULL, *log_file=NULL;
    int first_option = 1;
    if (argc > 1 && strncmp(argv[1], "--", 2)) { boot = argv[1]; first_option = 2; }
    for (int i = first_option; i < argc; ++i) {
        if (!strcmp(argv[i], "--cpu-only")) cpu_only = 1;
        else if (!strcmp(argv[i], "--strict-imports")) strict_imports = 1;
        else if (!strcmp(argv[i], "--check-imports")) check_imports = 1;
        else if (!strcmp(argv[i], "--content-profile") && i+1<argc) content_profile=argv[++i];
        else if (!strcmp(argv[i], "--app0") && i+1<argc) app0=argv[++i];
        else if (!strcmp(argv[i], "--user") && i+1<argc) user_dir=argv[++i];
        else if (!strcmp(argv[i], "--logs") && i+1<argc) logs_dir=argv[++i];
        else if (!strcmp(argv[i], "--log") && i+1<argc) log_file=argv[++i];
        else if (!strcmp(argv[i], "--tsr-skip-launcher")) skip_launcher = 1;
        else if (!strcmp(argv[i], "--launcher")) force_launcher = 1;
        else if (!strcmp(argv[i], "--tsr-game")) game_child = 1;
        else if (!strcmp(argv[i], "--timeout") && i+1<argc) timeout_seconds=(unsigned)strtoul(argv[++i],NULL,10);
        else {
            fprintf(stderr, "Unknown option: %s\nUsage: %s [boot.bin] [--cpu-only] [--strict-imports] [--check-imports] [--content-profile file] [--app0 dir] [--user dir] [--logs dir] [--log file] [--tsr-skip-launcher] [--launcher] [--timeout seconds]\n", argv[i], argv[0]);
            return 1;
        }
    }
    static TsrPaths paths;
    const TsrPathRequest request={boot,content_profile,app0,user_dir,logs_dir};
    if (!tsr_resolve_paths(&request,&paths)) fail(paths.error[0] ? paths.error : "cannot locate the game folders");
    boot=paths.boot; content_profile=paths.content_profile; app0=paths.app0; user_dir=paths.user_dir;
    static char settings_file[4200];
    snprintf(settings_file,sizeof(settings_file),"%s/tsr.ini",user_dir);
    char log_path[4200];
    static char log_folder[4200];
    snprintf(log_folder,sizeof(log_folder),"%s",paths.logs_dir);
    int log_started=0;
#ifdef _WIN32
    if (game_child) log_started=runtime_log_continue(log_file,log_path,sizeof(log_path));
#endif
    if (!log_started) log_started=runtime_log_start(paths.logs_dir,log_file,log_path,sizeof(log_path));
    if (log_started) {
        time_t now=time(NULL);
        char stamp[32];
        strftime(stamp,sizeof(stamp),"%Y-%m-%dT%H:%M:%S",localtime(&now));
        printf("[run] %s\n[run] %s\n[run] log %s\n[run] prepared root %s\n",stamp,command_line(argc,argv),log_path,app0);
        runtime_log_report(log_path);
        atexit(runtime_log_flush);
        runtime_log_set_detailed(tsr_detailed_logging(settings_file));
        runtime_log_install_cleanup();
        if (!tsr_logs_directory(paths.logs_dir,log_path,log_folder,sizeof(log_folder)))
            snprintf(log_folder,sizeof(log_folder),"%s",paths.logs_dir);
    } else fprintf(stderr,"Cannot create the log %s\n",log_file ? log_file : paths.logs_dir);
#ifdef _WIN32
    AddVectoredExceptionHandler(1, vectored_fault);
    SetUnhandledExceptionFilter(unhandled_fault);
#endif
    if (game_child) {
        puts("Startup: game-only child process");
#ifdef _WIN32
        module_diagnostics_report_startup();
#endif
    } else log_cpu();
    if (!cpu_only && !check_imports && !game_child) {
        int game_process=0;
#ifdef _WIN32
        game_process=1;
#endif
        TsrLauncherConfig launcher={app0,paths.image_dir,user_dir,settings_file,log_folder,skip_launcher,force_launcher,cpu_usable,
                                    game_process,log_started ? log_path : NULL};
        tsr_startup_phase("launcher handoff");
        TsrLauncherResult launched=tsr_launcher_run(&launcher);
        tsr_startup_phase("launcher returned");
        runtime_log_set_detailed(tsr_detailed_logging(settings_file));
        if (launched==TSR_LAUNCHER_QUIT) { runtime_log_mark_clean_exit(); exit(0); }
        if (launched==TSR_LAUNCHER_BLOCKED) exit(1);
#ifdef _WIN32
        if (launched==TSR_LAUNCHER_GAME_STARTED) {
            /* The game process appends to this log: nothing here may write to it once it runs. */
            puts("Launcher: the game process continues this log");
            runtime_log_flush();
            runtime_log_release();
            if (!tsr_resume_game_process()) {
                runtime_log_write_direct("Launcher: could not start the game process\n");
                exit(1);
            }
            exit(0);
        }
#endif
    }
    if (!check_imports) {
        char cause[160], advice[160], message[330];
        if (!cpu_usable(cause,sizeof(cause),advice,sizeof(advice))) {
            snprintf(message,sizeof(message),"%s %s",cause,advice);
            fail(message);
        }
    }
    if (!tsr_hold_game(&request,&paths)) fail(paths.error[0] ? paths.error : "cannot locate the game folders");
    boot=paths.boot; content_profile=paths.content_profile; app0=paths.app0;
    tsr_prepare_sdl_gamepad();
    TsrGameBuild game_build;
    const int known_build=tsr_game_build(paths.image_dir,&game_build);
    printf("TSR: game build %s\n",known_build ? game_build.label : "not a supported build");
    if (!known_build) {
        char problem[512];
        tsr_game_build_problem(paths.image_dir,problem,sizeof(problem));
        printf("TSR: %s; Render resolution, True Ultrawide, True Aspect Ratio, Skip Intro, Exit Game, Japanese Menu Buttons and cheats stay off and the game code is unchanged\n",problem);
    }
    char build_key[64]="", code_key[64]="";
    if (known_build) {
        snprintf(build_key,sizeof(build_key),"%s-%s%s%s",game_build.title_id,game_build.version,
                 *game_build.edition ? "-" : "",game_build.edition);
        snprintf(code_key,sizeof(code_key),"%s",game_build.code_key && *game_build.code_key ? game_build.code_key : build_key);
        printf("TSR: region %s, %s, executable code of %s\n",game_build.region,build_key,code_key);
        snprintf(crash_build,sizeof(crash_build),"%s",game_build.label);
    }
    const char *pinned_build=getenv("TSR_GAME_BUILD");
    if (pinned_build && *pinned_build) {
        if (strcmp(pinned_build,build_key)) {
            char message[256];
            snprintf(message,sizeof(message),"TSR_GAME_BUILD is %s but the game image is %s",pinned_build,
                     known_build ? build_key : "not a supported build");
            fail(message);
        }
        printf("TSR: game build pinned by TSR_GAME_BUILD\n");
    }
    render_resolution=&tsr_resolutions[tsr_render_resolution(settings_file,paths.image_dir)];
    runtime_set_language(tsr_text_language(settings_file,paths.image_dir,app0));
    tsr_ui_language_start(settings_file);
    TsrViewChoice view_choice;
    tsr_view_choice(settings_file,&view_choice);
    const int skip_intro_wanted=tsr_skip_intro(settings_file);
    const int japanese_menu_buttons_wanted=tsr_japanese_menu_buttons(settings_file);
    int cheats[CHEAT_COUNT];
    tsr_cheats(settings_file,cheats);
    cheats_start(cheats);
    runtime_pad_set_settings(settings_file);
    printf("Overlay compatibility: %s game process\n",game_child ? "separate" : "original");
    if (content_profile) {
        FILE *profile=fopen(content_profile,"rb");
        unsigned char data[28];
        if (!profile) fail("cannot open content profile");
        if (fread(data,1,sizeof(data),profile)!=sizeof(data) || fgetc(profile)!=EOF || memcmp(data,"TSRCONT1",8)) fail("invalid content profile");
        fclose(profile);
        uint32_t values[5];
        for (unsigned i=0;i<5;++i) {
            unsigned char *p=data+8+i*4;
            values[i]=(uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
        }
        runtime_content_configure(values);
    }
    if (app0) {
        runtime_file_configure(app0, user_dir ? user_dir : "user");
        char sfo[4096], id[16]="";
        snprintf(sfo,sizeof(sfo),"%s/sce_sys/param.sfo",app0);
        if (sfo_value(sfo,"INSTALL_DIR_SAVEDATA",id,sizeof(id),NULL) || sfo_value(sfo,"TITLE_ID",id,sizeof(id),NULL)) {
            runtime_savedata_configure(id);
            printf("Save data: title %s (each region keeps its own saves)\n",id);
        }
        trophy_runtime_configure(app0, user_dir ? user_dir : "user");
    }
    tsrgpu_register_kernel();
#ifdef _WIN32
    SYSTEM_INFO system_info; GetSystemInfo(&system_info); page_size = system_info.dwPageSize;
    if (getenv("TSR_STRICT_HANDLES")) {
        PROCESS_MITIGATION_STRICT_HANDLE_CHECK_POLICY strict={0};
        strict.RaiseExceptionOnInvalidHandleReference=1;
        strict.HandleExceptionsPermanentlyEnabled=1;
        if (!SetProcessMitigationPolicy(ProcessStrictHandleCheckPolicy,&strict,sizeof(strict)))
            fprintf(stderr,"TSR_STRICT_HANDLES: policy not set (%lu)\n",GetLastError());
    }
    (void)timeout_seconds; /* no watchdog on Windows */
#else
    page_size = (size_t)sysconf(_SC_PAGESIZE);
    struct sigaction sa = {0}; sa.sa_sigaction = fault; sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, NULL); sigaction(SIGILL, &sa, NULL); sigaction(SIGBUS, &sa, NULL);
    Dl_info self_info;
    if (dladdr((void *)main,&self_info)) exe_base=(uintptr_t)self_info.dli_fbase;
    struct sigaction dump = {0}; dump.sa_sigaction = thread_dump; dump.sa_flags = SA_SIGINFO|SA_RESTART;
    sigemptyset(&dump.sa_mask); sigaction(SIGUSR2, &dump, NULL);
    struct sigaction alarm_action = {0}; alarm_action.sa_sigaction = watchdog; alarm_action.sa_flags = SA_SIGINFO;
    sigemptyset(&alarm_action.sa_mask); sigaction(SIGALRM, &alarm_action, NULL);
    alarm(timeout_seconds); /* 0 disables the watchdog */
#endif
    FILE *f = fopen(boot, "rb");
    if (!f) fail("cannot open boot file; install the game from the launcher first");
    char magic[8];
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, "TSRBOOT1", 8)) fail("bad boot file signature");
    uint64_t size = read64(f), entry = read64(f), ns = read64(f), nr = read64(f);
    import_count = read64(f);
    uint64_t capabilities = read64(f);
    if (capabilities & ~UINT64_C(1)) fail("unknown runtime capabilities");
    tsr_startup_phase("runtime initialization");
    runtime_start(strict_imports ? 0 : capabilities);
    if (!size || size > 512*1024*1024 || entry >= size || !ns || ns > 64 || nr > 1000000 || import_count > 100000)
        fail("boot file limits exceeded");
    int native_libc=!strict_imports && (capabilities&1);
    uint64_t main_tls[4]={0};
    uint64_t nb=0,procparam=0;
    uint64_t *bindings=calloc(import_count ? import_count : 1,sizeof(*bindings));
    uint64_t *binding_kinds=calloc(import_count ? import_count : 1,sizeof(*binding_kinds));
    if (!bindings || !binding_kinds) fail("allocation failed");
    procparam=read64(f);
    for (int i=0;i<4;++i) main_tls[i]=read64(f);
    module_count=read64(f);
    if (!module_count || module_count>sizeof(modules)/sizeof(*modules)) fail("invalid module count");
    for (uint64_t m=0;m<module_count;++m) {
        LinkedModule *x=&modules[m];
        x->base=read64(f); x->size=read64(f); x->init=read64(f); x->tls_address=read64(f);
        x->tls_memsz=read64(f); x->tls_filesz=read64(f); x->tls_module=read64(f);
    }
    nb=read64(f);
    if (main_tls[1]>main_tls[2] || main_tls[2]>1024*1024 || main_tls[0]>size ||
        main_tls[1]>size-main_tls[0] || (main_tls[3] & (main_tls[3]-1)) || main_tls[3]>4096)
        fail("invalid eboot TLS metadata");
    for (uint64_t m=0;m<module_count;++m) {
        LinkedModule *x=&modules[m];
        if (x->base>=size || !x->size || x->size>size-x->base || x->init<x->base || x->init-x->base>=x->size ||
            (x->tls_module && (x->tls_address>=size || x->tls_memsz>size-x->tls_address || x->tls_memsz>1024*1024 ||
                               x->tls_filesz>x->tls_memsz || x->tls_module<2 || x->tls_module>7)))
            fail("invalid linked module metadata");
    }
    if (nb>import_count) fail("invalid binding count");
    for (uint64_t i=0;i<nb;++i) {
        uint64_t index=read64(f),address=read64(f),kind=read64(f);
        int inside=0;
        for (uint64_t m=0;m<module_count;++m)
            if (address>=modules[m].base && address-modules[m].base<modules[m].size) inside=1;
        if (index>=import_count || !inside || (kind!=1 && kind!=2) || bindings[index]) fail("invalid native binding");
        bindings[index]=address; binding_kinds[index]=kind;
    }
    Segment *segments = calloc(ns, sizeof(*segments));
    Reloc *relocs = calloc(nr ? nr : 1, sizeof(*relocs));
    names = calloc(import_count ? import_count : 1, sizeof(*names));
    if (!segments || !relocs || !names) fail("allocation failed");
    for (uint64_t i = 0; i < ns; ++i) {
        segments[i].address = read64(f);
        segments[i].size = read64(f);
        segments[i].flags = read64(f);
        if (segments[i].address > size || segments[i].size > size - segments[i].address ||
            segments[i].address % page_size || segments[i].flags > 7) fail("bad segment");
    }
    if (fread(names, 128, import_count, f) != import_count) fail("truncated import names");
    for (uint64_t i = 0; i < import_count; ++i)
        if (!memchr(names[i], 0, 128)) fail("unterminated import name");
    for (uint64_t i = 0; i < nr; ++i) {
        relocs[i].target = read64(f);
        relocs[i].kind = read64(f);
        relocs[i].value = read64(f);
        relocs[i].addend = read64(f);
        if (!mapped(segments, ns, relocs[i].target, 8) || relocs[i].kind > 2 ||
            (relocs[i].kind && relocs[i].value >= import_count) ||
            (relocs[i].kind != 2 && relocs[i].addend) || relocs[i].addend >= page_size) fail("bad relocation");
    }
    for (uint64_t m=0;m<module_count;++m)
        if (!mapped(segments,ns,modules[m].init,1) || (modules[m].tls_module && !mapped(segments,ns,modules[m].tls_address,modules[m].tls_memsz)))
            fail("unmapped module metadata");
    if (module_count && !mapped(segments,ns,procparam,64)) fail("unmapped procparam");
    for (uint64_t i=0;i<import_count;++i) {
        if (!bindings[i]) continue;
        if (!mapped(segments,ns,bindings[i],1)) fail("unmapped native export");
        if (binding_kinds[i]==1) {
            int executable=0;
            for (uint64_t s=0;s<ns;++s)
                if ((segments[s].flags&1) && bindings[i]>=segments[s].address &&
                    bindings[i]-segments[s].address<segments[s].size) executable=1;
            if (!executable) fail("native function is not executable");
        }
    }
    /* The hook stubs follow the image, within a jump of it. */
    const int lzcnt_rewrite = lzcnt_compat_needed(isa_host_features()) || getenv("TSR_EMULATE_LZCNT");
    const size_t lzcnt_stub_bytes = lzcnt_rewrite ? lzcnt_compat_stub_bytes() : 0;
    const size_t hook_bytes = round_page(skip_intro_stub_bytes() + exit_game_stub_bytes() + lzcnt_stub_bytes +
                                         capture_readback_stub_bytes() + cheat_sites_stub_bytes() + wide_view_stub_bytes() + text_watch_stub_bytes());
    image = allocate(round_page(size) + hook_bytes);
    uint8_t *const hook_stubs = image + round_page(size);
    if (fread(image, 1, size, f) != size || fgetc(f) != EOF) fail("incorrect memory image size");
    fclose(f);
    const char *verified_build=known_build ? code_key : NULL;
    const int circle_confirms=menu_buttons_select(image,size,verified_build,japanese_menu_buttons_wanted);
    runtime_set_enter_button(circle_confirms);
    if (app0) {
        const TsrModsStart mods={settings_file,app0,paths.image_dir,image,size,runtime_file_overlay,runtime_file_clear_overlays};
        const int translated=tsr_mods_start(&mods);
        if (translated>=0) runtime_set_language(translated);
        tsr_ptbr_watch(runtime_file_set_read_observer);
        runtime_file_set_report_hook(tsr_ptbr_report);
    }
    if (runtime_memory_prepare()) {
#ifdef _WIN32
        MessageBoxW(NULL,L"13 Sentinels: Aegis Rim could not reserve or commit guest memory. Freeing virtual memory or disk space for the page file may help. Your saved data has not been opened.",
                    L"13 Sentinels: Aegis Rim - memory unavailable",MB_OK|MB_ICONERROR);
#endif
        fail("guest memory unavailable before starting GPU or game threads");
    }
    if (!cpu_only && !tsrgpu_available()) puts("GPU: no video core in this build; running CPU-side only");
    else if (!cpu_only) {
        char serial[16]="UNKNOWN", sfo[4096];
        uint32_t attributes=0;
        snprintf(sfo,sizeof(sfo),"%s/sce_sys/param.sfo",app0 ? app0 : ".");
        sfo_value(sfo,"TITLE_ID",serial,sizeof(serial),NULL);
        sfo_value(sfo,"ATTRIBUTE",NULL,0,&attributes);
        uint64_t sdk=0;
        if (procparam) memcpy(&sdk,image+procparam+16,8); /* procparam: size, magic, count, sdk_version */
        uint32_t features=0;
        if (known_build && game_build.resolution_site_count) features|=TSR_GPU_FEATURE_RENDER_RESOLUTION;
        char running[48], app_ver[16]="";
        if (known_build) snprintf(running,sizeof(running),"%s %s",game_build.title_id,game_build.version);
        else {
            sfo_value(sfo,"APP_VER",app_ver,sizeof(app_ver),NULL);
            snprintf(running,sizeof(running),"%s %s",serial,app_ver[0]=='0' && app_ver[1] ? app_ver+1 : app_ver);
        }
        TsrGpuConfig gpu={TSR_WINDOW_TITLE,running,serial,user_dir,settings_file,(uint32_t)sdk,attributes,1920,1080,features,circle_confirms};
        gpu_enabled=1; /* page tracking starts while the rasterizer registers guest memory */
        if (tsrgpu_init(&gpu)) fail("GPU initialization failed");
        printf("GPU: window and presenter ready; SDK 0x%08x, %u HLE symbols\n",(unsigned)sdk,tsrgpu_symbol_count());
#ifdef _WIN32
        module_diagnostics_report();
#endif
    }
    unsigned char *traps = allocate(round_page((import_count + 1) * 32));
    unsigned char *data_traps = allocate((import_count + 1) * page_size);
    protect(data_traps, (import_count + 1) * page_size, 0);
    for (uint64_t i = 0; i < import_count; ++i) {
        unsigned char *t = traps + i * 32;
        /* SysV: mov edi, index; movabs rax, handler; jmp rax. No fake return values. */
        uint32_t index = (uint32_t)i;
        uintptr_t handler = (uintptr_t)unresolved;
        t[0] = 0x48; t[1] = 0x89; t[2] = 0xfe; /* mov rsi,rdi: preserve arg0 */
        t[3] = 0xbf; memcpy(t + 4, &index, 4);
        t[8] = 0x48; t[9] = 0xb8; memcpy(t + 10, &handler, 8);
        t[18] = 0xff; t[19] = 0xe0;
    }
    for (uint64_t i = 0; i < nr; ++i) {
        uintptr_t value = relocs[i].kind == 2 ? (uintptr_t)(data_traps + page_size * relocs[i].value + relocs[i].addend)
                        : relocs[i].kind == 1 ? (uintptr_t)(traps + 32 * relocs[i].value)
                        : (uintptr_t)image + relocs[i].value;
        if (relocs[i].kind) {
            uintptr_t resolved = runtime_resolve(names[relocs[i].value], relocs[i].kind == 2);
            if (resolved) value = resolved + relocs[i].addend;
            else if (native_libc && bindings[relocs[i].value]) {
                uint64_t address=bindings[relocs[i].value];
                if (binding_kinds[relocs[i].value]!=relocs[i].kind || !mapped(segments,ns,address,relocs[i].addend+1)) fail("native export kind/range mismatch");
                value=(uintptr_t)image+address+relocs[i].addend;
            }
        }
        memcpy(image + relocs[i].target, &value, 8);
    }
    tsr_startup_phase("imports resolved");
    if (check_imports) {
        /* Lists every import the game would stop at, without running it (needs the GPU
         * library: without --cpu-only its symbols are registered above). */
        unsigned char *checked=calloc(import_count ? import_count : 1,1);
        if (!checked) fail("allocation failed");
        uint64_t missing=0;
        for (uint64_t i=0;i<nr;++i) {
            uint64_t index=relocs[i].value;
            if (!relocs[i].kind || checked[index]) continue;
            checked[index]=1;
            if (runtime_resolve(names[index],relocs[i].kind==2) || (native_libc && bindings[index])) continue;
            printf("MISSING: %s (%s)\n",names[index],runtime_import_name(names[index]));
            ++missing;
        }
        printf("Imports: %" PRIu64 " missing\n",missing);
        runtime_log_flush();
        _exit(missing ? 1 : 0); /* no destructors: GPU threads are running */
    }
    const TsrResolution *requested_resolution=render_resolution;
    if (start_wide_view(&view_choice,known_build ? &game_build : NULL,size,entry,verified_build,
                        hook_stubs+skip_intro_stub_bytes()+exit_game_stub_bytes()+lzcnt_stub_bytes+capture_readback_stub_bytes()+
                            cheat_sites_stub_bytes())) {
        printf("Render resolution: %zu render size sites of %s set to %dx%d\n",game_build.resolution_site_count,
               game_build.label,render_resolution->width,render_resolution->height);
    } else if (render_resolution!=&tsr_resolutions[0]) {
        char error[320]="";
        if (!known_build) snprintf(error,sizeof(error),"the game build is not a supported one");
        else if (!game_build.resolution_site_count) snprintf(error,sizeof(error),"no verified render size sites for %s",game_build.label);
        else tsr_apply_resolution(image,size,game_build.resolution_sites,game_build.resolution_site_count,
                                  render_resolution,error,sizeof(error));
        if (error[0]) {
            printf("Render resolution: fallback to Native 1920x1080, the game code is unchanged: %s\n",error);
            render_resolution=&tsr_resolutions[0];
        } else {
            printf("Render resolution: %zu render size sites of %s set to %dx%d\n",game_build.resolution_site_count,
                   game_build.label,render_resolution->width,render_resolution->height);
        }
    }
    runtime_tsr_set_neo_mode(render_resolution->pro_memory);
    printf("Render resolution: requested %s (%dx%d), effective %s, main render target %dx%d%s\n",
           requested_resolution->key,requested_resolution->width,requested_resolution->height,render_resolution->key,
           render_resolution->width,render_resolution->height,render_resolution->pro_memory ? ", PS4 Pro path" : "");
    RedzonePatch lzcnt_patches[LZCNT_SITE_MAX];
    size_t lzcnt_patch_count=0;
    if (lzcnt_rewrite) {
        const LzcntBuild *rewritten=NULL;
        const LzcntCompatStatus status=lzcnt_compat_install(image,size,entry,
            hook_stubs+skip_intro_stub_bytes()+exit_game_stub_bytes(),lzcnt_stub_bytes,&rewritten);
        if (status!=LZCNT_COMPAT_OK) {
            char message[330];
            snprintf(message,sizeof(message),"This processor lacks LZCNT, and this game executable cannot be adapted to it: %s.",
                     lzcnt_compat_status_text(status));
            fail_running(message);
        }
        printf("LZCNT: rewritten at %zu sites (executable code of %s)\n",rewritten->count,rewritten->build);
        lzcnt_patch_count=lzcnt_compat_returns(rewritten,lzcnt_patches,LZCNT_SITE_MAX);
    }
    if (skip_intro_wanted)
        skip_intro_install(image,size,entry,verified_build,hook_stubs,skip_intro_stub_bytes());
    else puts("Skip Intro: off");
    if (gpu_enabled) exit_game_set_handler(tsrgpu_request_close);
    exit_game_install(image,size,entry,verified_build,hook_stubs+skip_intro_stub_bytes(),exit_game_stub_bytes());
    if (gpu_enabled) {
        capture_readback_set_handler(tsrgpu_read_back_surface);
        capture_readback_install(image,size,entry,verified_build,
            hook_stubs+skip_intro_stub_bytes()+exit_game_stub_bytes()+lzcnt_stub_bytes,capture_readback_stub_bytes());
    }
    cheat_sites_install(image,size,entry,verified_build,
        hook_stubs+skip_intro_stub_bytes()+exit_game_stub_bytes()+lzcnt_stub_bytes+capture_readback_stub_bytes(),
        cheat_sites_stub_bytes());
    const TextWatchList *watched_texts=tsr_ptbr_texts();
    if (watched_texts && gpu_enabled) text_watch_count_frames(tsrgpu_presented_frames());
    if (watched_texts)
        tsr_ptbr_texts_watched(text_watch_install(image,size,entry,verified_build,
            hook_stubs+hook_bytes-text_watch_stub_bytes(),text_watch_stub_bytes(),watched_texts));
    for (int id=0;id<CHEAT_COUNT;++id) cheats[id]=cheat_value((CheatId)id);
    const TsrRunSettings run_settings={known_build ? game_build.label : NULL,render_resolution->width,render_resolution->height,
                                       render_resolution->key,circle_confirms,cheats,&picture};
    tsr_startup_phase("patches installed");
    tsr_log_settings_summary(settings_file,paths.image_dir,app0,&run_settings);
#ifdef _WIN32
    printf("Guest TCB loads redirected to the TEB TLS slot: %" PRIu64 "\n", patch_tcb_loads(segments, ns));
#endif
    uint64_t *triples=calloc(ns*3,sizeof(*triples));
    if (!triples) fail_running("allocation failed");
    for (uint64_t i=0;i<ns;++i) {
        triples[3*i]=segments[i].address; triples[3*i+1]=segments[i].size; triples[3*i+2]=segments[i].flags;
    }
    /* After every other change to guest code. Only GPU page tracking and the emulation resume faulting guest code. */
    const unsigned emulated=isa_emulation_needed(isa_host_features());
    if (gpu_enabled || emulated)
        runtime_redzone_install(image,size,triples,ns,emulated,lzcnt_patches,lzcnt_patch_count);
    const GuestCode guest_code={image,size,triples,ns,hook_stubs,hook_bytes};
    if (!isa_fault_publish(&guest_code)) fail_running("the image's code segments do not fit it");
    free(triples);
    protect(traps, round_page((import_count + 1) * 32), 5);
    protect(image, round_page(size), 0);
    int executable_entry = 0;
    for (uint64_t i = 0; i < ns; ++i) {
        protect(image + segments[i].address, round_page(segments[i].size), (unsigned)segments[i].flags);
        if ((segments[i].flags & 1) && entry >= segments[i].address && entry - segments[i].address < segments[i].size)
            executable_entry = 1;
    }
    if (!executable_entry) fail("entry is not executable");
    protect(hook_stubs, hook_bytes, 5);
    printf("Mapped %" PRIu64 " bytes, %" PRIu64 " segments; applied %" PRIu64 " relocations\n", size, ns, nr);
    tsr_startup_phase("guest image mapped");
    if (native_libc) {
        for (uint64_t m=0;m<module_count;++m) {
            int init_executable=0;
            for (uint64_t i=0;i<ns;++i)
                if ((segments[i].flags&1) && modules[m].init>=segments[i].address && modules[m].init-segments[i].address<segments[i].size) init_executable=1;
            if (!init_executable) fail("module init is not executable");
            if (modules[m].tls_module)
                runtime_set_module_tls(modules[m].tls_module,image+modules[m].tls_address,modules[m].tls_filesz,modules[m].tls_memsz);
        }
        runtime_set_main_tls(image+main_tls[0],main_tls[1],main_tls[2],main_tls[3]);
        runtime_thread_attach_main();
        runtime_set_procparam(image+procparam);
        /* Dependencies start in link order (libc first), as the PS4 dynamic linker does. */
        tsr_startup_phase("linked modules initialization");
        for (uint64_t m=0;m<module_count;++m) {
            printf("Starting linked module %" PRIu64 " at image offset 0x%" PRIx64 "; native bindings=%" PRIu64 "\n",m,modules[m].init,nb);
            typedef int (ABI *ModuleInit)(uint64_t,void *,void *);
            int result=((ModuleInit)(image+modules[m].init))(0,NULL,NULL);
            printf("Module %" PRIu64 " initializer returned %d\n",m,result);
            if (result) fail("module initializer failed");
        }
    }
    tsr_startup_phase("guest entry");
    printf("Entering original x86-64 code at guest offset 0x%" PRIx64 "\n", entry);
    entered_game=1;
    struct { uint64_t argc; const char *argv[2]; } params = {1, {"/app0/eboot.bin", NULL}};
#ifdef _WIN32
    typedef void (ABI *Entry)(void *, void (ABI *)(void));
    ((Entry)(image + entry))(&params, guest_exit);
#else
    /* The guest main thread runs on a stack below 1 TiB like PS4 stacks. */
    enum { MAIN_STACK=8*1024*1024 };
    unsigned char *stack=runtime_low_map(MAIN_STACK,PROT_READ|PROT_WRITE);
    if (!stack) fail("cannot allocate guest main stack");
    enter_on_stack(image+entry,&params,(void *)guest_exit,stack+MAIN_STACK-64);
#endif
    fail("entry unexpectedly returned");
}
