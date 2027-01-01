// What a test says when it dies: the scenario and its last check, the fault, its module, the registers and the stack.
#pragma once

#include "install_fixture.h"

#include <cinttypes>

#ifndef _WIN32
#include <csignal>
#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/uio.h>
#include <ucontext.h>
#endif

namespace fixture::crash {

struct Module {
    uintptr_t start = 0;
    char name[64] = "";
};
#ifdef _WIN32
inline Module ModuleOf(uintptr_t address) {
    Module found;
    HMODULE module = nullptr;
    char path[MAX_PATH] = "";
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCSTR>(address), &module)) return found;
    const DWORD length = GetModuleFileNameA(module, path, MAX_PATH - 1);
    const char* name = path + length;
    while (name > path && name[-1] != '\\') --name;
    found.start = reinterpret_cast<uintptr_t>(module);
    std::snprintf(found.name, sizeof(found.name), "%s", name);
    return found;
}
inline bool Word(uintptr_t address, uint64_t& value) {
    SIZE_T read = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), &value, sizeof(value), &read) && read == sizeof(value);
}
#else
// Read once per crash: the handler may not allocate.
inline char maps[1 << 18];
inline void ReadMaps() {
    const int file = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    size_t size = 0;
    for (ssize_t n; file >= 0 && size < sizeof(maps) - 1 && (n = read(file, maps + size, sizeof(maps) - 1 - size)) > 0;) size += size_t(n);
    maps[size] = 0;
    if (file >= 0) close(file);
}
inline Module ModuleOf(uintptr_t address) {
    Module first;
    for (const char* line = maps; *line;) {
        const char* const end = std::strchr(line, '\n');
        uintptr_t from = 0, to = 0;
        int name_at = 0;
        char name[64] = "";
        if (std::sscanf(line, "%" SCNxPTR "-%" SCNxPTR " %*s %*s %*s %*s %n", &from, &to, &name_at) == 2 && name_at && end) {
            const char* tail = end;
            while (tail > line + name_at && tail[-1] != '/') --tail;
            std::snprintf(name, sizeof(name), "%.*s", int(end - tail), tail);
            if (std::strcmp(first.name, name)) {
                first.start = from;
                std::memcpy(first.name, name, sizeof(name));
            }
            if (address >= from && address < to) return *name ? first : Module{};
        }
        if (!end) break;
        line = end + 1;
    }
    return {};
}
inline bool Word(uintptr_t address, uint64_t& value) {
    const iovec here{&value, sizeof(value)}, there{reinterpret_cast<void*>(address), sizeof(value)};
    return process_vm_readv(getpid(), &here, 1, &there, 1, 0) == ssize_t(sizeof(value));
}
#endif

struct Register {
    const char* name;
    uint64_t value;
};
inline void (*tell_more)(uintptr_t at, uintptr_t stack) = nullptr; // of the program itself
inline void Tell(unsigned long code, const char* access, uintptr_t address, uintptr_t at, uintptr_t stack, std::span<const Register> registers) {
    std::printf("\nCRASH code 0x%08lX, %s 0x%" PRIxPTR "\n  in ", code, access, address);
    for (const Surrounding& outer : surroundings) std::printf("%s > ", outer.what.c_str());
    std::printf("after check %d at line %d\n", checks, last_line);
    const Module module = ModuleOf(at);
    std::printf("  at 0x%" PRIxPTR " %s+0x%" PRIxPTR "\n ", at, *module.name ? module.name : "no module", at - module.start);
    for (const Register& each : registers) std::printf(" %s=%" PRIx64, each.name, each.value);
    std::printf("\n  stack:");
    int told = 0;
    for (uintptr_t place = stack & ~uintptr_t(7); place < stack + 0x2000 && told < 24; place += 8) {
        uint64_t word = 0;
        if (!Word(place, word)) break;
        const Module from = ModuleOf(uintptr_t(word));
        if (*from.name) std::printf("%s %s+0x%" PRIx64, told++ % 4 ? "," : "\n   ", from.name, word - from.start);
    }
    std::printf("\n");
    if (tell_more) tell_more(at, stack);
    std::fflush(stdout);
}

#ifdef _WIN32
inline LONG WINAPI Seen(EXCEPTION_POINTERS* pointers) {
    const EXCEPTION_RECORD& record = *pointers->ExceptionRecord;
    const CONTEXT& c = *pointers->ContextRecord;
    const bool access = record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2;
    const char* const kind = !access ? "no address" : record.ExceptionInformation[0] == 1 ? "writing" : record.ExceptionInformation[0] ? "running" : "reading";
    const Register registers[] = {{"rax", c.Rax}, {"rbx", c.Rbx}, {"rcx", c.Rcx}, {"rdx", c.Rdx}, {"rsi", c.Rsi}, {"rdi", c.Rdi},
                                  {"rbp", c.Rbp}, {"rsp", c.Rsp}, {"r8", c.R8},   {"r9", c.R9},   {"r10", c.R10}, {"r11", c.R11},
                                  {"r12", c.R12}, {"r13", c.R13}, {"r14", c.R14}, {"r15", c.R15}};
    Tell(record.ExceptionCode, kind, access ? record.ExceptionInformation[1] : 0, c.Rip, c.Rsp, registers);
    return EXCEPTION_CONTINUE_SEARCH;
}
inline bool watching = false;
inline void Watch() {
    watching = true;
    SetUnhandledExceptionFilter(Seen);
}
// Before any frame is looked for: guest code has no unwind data, and a crash in it may never reach the filter above.
inline LONG WINAPI SeenFirst(EXCEPTION_POINTERS* pointers) {
    const DWORD code = pointers->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION && code != EXCEPTION_PRIV_INSTRUCTION) return EXCEPTION_CONTINUE_SEARCH;
    Seen(pointers);
    TerminateProcess(GetCurrentProcess(), code);
    return EXCEPTION_CONTINUE_SEARCH;
}
inline void WatchFirst() { AddVectoredExceptionHandler(1, SeenFirst); }
#else
inline void Seen(int number, siginfo_t* info, void* context) {
    const greg_t* const r = static_cast<const ucontext_t*>(context)->uc_mcontext.gregs;
    const auto of = [r](int which) { return uint64_t(r[which]); };
    const Register registers[] = {{"rax", of(REG_RAX)}, {"rbx", of(REG_RBX)}, {"rcx", of(REG_RCX)}, {"rdx", of(REG_RDX)},
                                  {"rsi", of(REG_RSI)}, {"rdi", of(REG_RDI)}, {"rbp", of(REG_RBP)}, {"rsp", of(REG_RSP)},
                                  {"r8", of(REG_R8)},   {"r9", of(REG_R9)},   {"r10", of(REG_R10)}, {"r11", of(REG_R11)},
                                  {"r12", of(REG_R12)}, {"r13", of(REG_R13)}, {"r14", of(REG_R14)}, {"r15", of(REG_R15)}};
    ReadMaps();
    // An address that is no valid one at all comes without it.
    const bool known = info->si_code != SI_KERNEL;
    Tell(static_cast<unsigned long>(number), !known ? "no address" : of(REG_ERR) & 2 ? "writing" : "reading",
         known ? reinterpret_cast<uintptr_t>(info->si_addr) : 0, uintptr_t(r[REG_RIP]), uintptr_t(r[REG_RSP]), registers);
    // The report stands for the dump, which would hold the guest's whole memory: gigabytes.
    prctl(PR_SET_DUMPABLE, 0);
    std::signal(number, SIG_DFL);
    raise(number);
}
// Once: a program that answers faults of its own puts its handler over this one and hands on what it leaves.
inline bool watching = false;
inline void Watch() {
    if (watching) return;
    watching = true;
    static char stack[1 << 16];
    const stack_t own{.ss_sp = stack, .ss_flags = 0, .ss_size = sizeof(stack)};
    sigaltstack(&own, nullptr);
    struct sigaction action {};
    action.sa_sigaction = Seen;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
    for (const int number : {SIGSEGV, SIGBUS, SIGILL, SIGFPE}) sigaction(number, &action, nullptr);
}
inline void WatchFirst() { Watch(); }
#endif

} // namespace fixture::crash
