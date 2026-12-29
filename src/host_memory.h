/* What the operating system says about the process's memory. */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Whether every byte from `at` up to `end` can be read now. */
int host_memory_readable(uintptr_t at, uintptr_t end);

#ifdef __cplusplus
}
#endif
