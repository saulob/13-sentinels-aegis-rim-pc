#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <sys/uio.h>
#include <unistd.h>
#endif

#include "host_memory.h"

#ifdef _WIN32
int host_memory_readable(uintptr_t at, uintptr_t end) {
    MEMORY_BASIC_INFORMATION info;
    while (at < end) {
        if (!VirtualQuery((const void *)at, &info, sizeof(info)) || info.State != MEM_COMMIT || !info.Protect ||
            info.Protect & (PAGE_NOACCESS | PAGE_GUARD | PAGE_EXECUTE))
            return 0;
        at = (uintptr_t)info.BaseAddress + info.RegionSize;
    }
    return 1;
}
#else
int host_memory_readable(uintptr_t at, uintptr_t end) {
    enum { kPage = 4096 };
    while (at < end) {
        char byte;
        struct iovec to = {&byte, 1}, from = {(void *)at, 1};
        /* A sandbox without the call cannot answer, which is not a refusal. */
        if (process_vm_readv(getpid(), &to, 1, &from, 1, 0) != 1) return errno == ENOSYS || errno == EPERM;
        at = (at | (kPage - 1)) + 1;
    }
    return 1;
}
#endif
