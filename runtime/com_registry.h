/* Guest<->host COM object table: one 16-byte guest wrapper per host object.
 *
 * A wrapper lives exactly as long as the guest's own references to it, not as
 * long as the host object. The D3D9 device keeps references of its own to
 * bound vertex/index buffers, render targets, depth stencils and shaders
 * (Com<T> in the DXVK state), so a resource the game released while it was
 * still bound outlives the guest's last Release: freeing the slot only when
 * the host refcount reached zero lost those slots one by one until the table
 * ran out ("out of COM objects" after a long session). */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* Register the vtable thunks of an interface (com_register_iface builds
 * them). Names are static strings and end up in the census. */
void com_reg_register(int iface, const char *name, uint32_t vtbl);

/* Wrap a host object, taking one guest reference on it. */
uint32_t com_reg_wrap(void *host, int iface);

/* Drop one guest reference; `host_gone` when the host itself reached zero, so
 * its host-keyed caches (shadow, BC, tint watch) can be dropped too. */
bool com_reg_release(uint32_t guest, bool host_gone);

void com_reg_addref(uint32_t guest);

/* The host pointer for a guest wrapper; aborts when the wrapper is dead. */
void *com_reg_host(uint32_t guest);

/* Table size (LB_COMLIMIT for test builds) and live object count. */
void com_reg_set_limit(uint32_t n);
uint32_t com_reg_limit(void);
uint32_t com_reg_live(void);
uint32_t com_reg_peak(void);
/* One line: live/peak/created/reclaimed and the live count per interface. */
void com_reg_summary(char *out, size_t n);

/* Writes <save>/comdump.txt: the census plus every live wrapper. */
void com_reg_dump(const char *why);

/* Drop the whole table without touching host objects. Native tests only. */
void com_reg_reset(void);
