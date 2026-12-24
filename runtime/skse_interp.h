// Small 32-bit x86 interpreter used as the safe foundation for SKSE plugins.
// It covers the integer instruction subset a plugin needs to start and call
// simple exported routines; unsupported instructions stop that plugin with a
// clean error instead of touching the host process.
#pragma once
#include "x86.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct SkseVm SkseVm;

struct SkseVm {
    CPU *c;
    Flags f;
    uint32_t eip;
    uint32_t image_lo, image_hi;  // calls inside stay in the interpreted image
    uint64_t mem_limit;            // 4 GiB in the game, smaller in host tests
    int fault;
    int steps;
    /* Called when a CALL target is outside the image (an import thunk or a
     * host callback). Should execute the target as a normal guest call with
     * the return address already on the stack; returns 0 on success. */
    int (*host_call)(SkseVm *vm, uint32_t target);
    uint32_t result;
};

/* Runs until the entry returns to the zero return address or a supported
 * instruction is missing. Returns 0 on success, -1 on fault/unsupported. */
int skse_interp_run(SkseVm *vm, uint32_t entry, uint32_t stack_top);
const char *skse_interp_error(void);

#ifdef __cplusplus
}
#endif
