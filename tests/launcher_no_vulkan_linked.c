// The counterproof of LauncherNoVulkan 103: a program linked against the Vulkan loader has it mapped before main, and
// does not start where there is none. Exits with 3 when the loader is mapped.
#ifdef _WIN32
#include <windows.h>
#else
#define _GNU_SOURCE
#include <link.h>
#include <string.h>
#endif

#include <vulkan/vulkan.h>

#ifndef _WIN32
static int is_loader(struct dl_phdr_info* info, size_t size, void* data) {
    (void)size;
    (void)data;
    return strstr(info->dlpi_name, "libvulkan") != 0;
}
#endif

int main(void) {
    // The reference that makes the loader a load-time dependency; nothing is called.
    volatile PFN_vkGetInstanceProcAddr kept = &vkGetInstanceProcAddr;
    (void)kept;
#ifdef _WIN32
    return GetModuleHandleW(L"vulkan-1.dll") ? 3 : 0;
#else
    return dl_iterate_phdr(is_loader, 0) ? 3 : 0;
#endif
}
