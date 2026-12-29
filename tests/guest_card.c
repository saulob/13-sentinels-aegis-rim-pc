/* What runtime_memory.c wants of the rest of the runtime, for tests that use the guest's memory alone. */
#include "runtime.h"

uintptr_t runtime_lookup(const RuntimeExport *table, size_t count, const char *nid) {
    (void)table, (void)count, (void)nid;
    return 0;
}

void runtime_log_flush(void) {}

int32_t *runtime_errno(void) {
    static int32_t value;
    return &value;
}
