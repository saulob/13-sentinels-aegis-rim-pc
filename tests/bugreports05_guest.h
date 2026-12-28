#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;
    const uint8_t *begin, *end;
} GuestFunction05;
extern const GuestFunction05 g05_functions[], g05_forms[];
extern const size_t g05_function_count, g05_form_count;

typedef struct {
    uint64_t gpr[16], flags;
} GuestRegisters05;
__attribute__((sysv_abi)) void g05_run(GuestRegisters05 *registers, const uint8_t *code);

#ifdef __cplusplus
}
#endif
