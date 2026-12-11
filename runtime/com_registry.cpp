// Guest COM object registry. See com_registry.h for why the wrapper lifetime
// follows the guest's references instead of the host object's.
#include "com_registry.h"

extern "C" {
#include "rt.h"
}

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <unordered_map>
#include <vector>

void shadow_forget(void *obj);
void bc_forget(void *obj);
void tex_watch_forget(void *obj);

namespace {

/* Slots, not objects: the table is atomic so every D3D9 call can find the
 * host pointer without a lock. 2 MiB of BSS, touched only while in use. */
constexpr uint32_t kMaxSlots = 1u << 18;
constexpr int kMaxIfaces = 64;

struct IfaceInfo {
    const char *name = nullptr;
    uint32_t vtbl = 0;
};

IfaceInfo g_ifaces[kMaxIfaces];

/* One wrapper per (host object, interface): a QueryInterface can hand the
 * same object out as another interface, and freeing the first wrapper then
 * would leave the guest with a dead pointer. */
struct Key {
    void *host;
    int iface;
    bool operator==(const Key &o) const { return host == o.host && iface == o.iface; }
};
struct KeyHash {
    size_t operator()(const Key &k) const {
        uint64_t h = (uint64_t)(uintptr_t)k.host;
        h = ((h >> 4) * 0x9E3779B97F4A7C15ull) ^ ((uint64_t)(uint32_t)k.iface * 0xC2B2AE3D27D4EB4Full);
        return (size_t)(h ^ (h >> 32));
    }
};

std::recursive_mutex g_lock;
std::unordered_map<Key, uint32_t, KeyHash> g_live_wrappers;  // (host, iface) -> guest
std::atomic<void *> g_slots[kMaxSlots] = {};
uint32_t g_next = 1;             // ids are allocated forward, then recycled
std::vector<uint32_t> g_free;    // ids the guest let go of

uint32_t g_live, g_peak, g_created, g_reclaimed, g_forgotten;
uint32_t g_live_iface[kMaxIfaces];
uint32_t g_next_log = 8192;
uint32_t g_limit;                // 0 until the first use reads the override

/* Test builds can shrink the table to see the recycling work: LB_COMLIMIT=256
 * in the environment, or a number in save/comlimit.txt on a device. */
uint32_t limit_override() {
    if (const char *e = getenv("LB_COMLIMIT")) {
        long v = strtol(e, nullptr, 10);
        if (v >= 4 && v <= (long)kMaxSlots) return (uint32_t)v;
    }
    char path[1200];
    snprintf(path, sizeof path, "%s/comlimit.txt", g_save_dir);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    long v = 0;
    if (fscanf(f, "%ld", &v) != 1) v = 0;
    fclose(f);
    return v >= 4 && v <= (long)kMaxSlots ? (uint32_t)v : 0;
}

uint32_t limit() {
    if (!g_limit) {
        uint32_t l = limit_override();
        bool forced = l != 0;
        if (!l) l = kMaxSlots;
        uint32_t first = l / 32;
        g_next_log = first > 64 ? first : 64;
        g_limit = l;
        LOG("COM: table of %u objects%s", l, forced ? " (comlimit.txt)" : "");
    }
    return g_limit;
}

const char *iface_name(int iface) {
    if (iface < 0 || iface >= kMaxIfaces || !g_ifaces[iface].name) return "?";
    return g_ifaces[iface].name;
}

int append(char *out, size_t n, int at, const char *fmt, ...) {
    if (at < 0 || (size_t)at >= n) return at;
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(out + at, n - (size_t)at, fmt, ap);
    va_end(ap);
    return k < 0 ? at : at + k;
}

/* Caller holds g_lock. */
void summary_locked(char *out, size_t n) {
    int at = snprintf(out, n, "live %u/%u peak %u created %u reclaimed %u forgotten %u", g_live, limit(),
                      g_peak, g_created, g_reclaimed, g_forgotten);
    bool first = true;
    for (int i = 0; i < kMaxIfaces && at >= 0 && (size_t)at < n; i++) {
        if (!g_live_iface[i]) continue;
        at = append(out, n, at, "%s%s %u", first ? " by iface:" : ",", iface_name(i), g_live_iface[i]);
        first = false;
    }
}

/* Caller holds g_lock. */
void evict_locked(uint32_t g, bool host_gone, int iface) {
    uint32_t id = M32(g + 4);
    void *h = g_slots[id].load(std::memory_order_acquire);
    if (!h) return;  /* already evicted: never free the same slot twice */
    if (host_gone) {
        shadow_forget(h);
        bc_forget(h);
        tex_watch_forget(h);
    }
    auto it = g_live_wrappers.find(Key{h, iface});
    if (it != g_live_wrappers.end() && it->second == g) g_live_wrappers.erase(it);
    g_slots[id].store(nullptr, std::memory_order_release);
    if (g_live) g_live--;
    if (iface >= 0 && iface < kMaxIfaces && g_live_iface[iface]) g_live_iface[iface]--;
    if (host_gone) g_forgotten++;
    else g_reclaimed++;
    g_free.push_back(id);
    M32(g + 12) = 0;
    M32(g) = 0xDEAD0000u;
    gfree(g);
}

/* Caller holds g_lock. Out of slots: leave a full census in the log and in
 * comdump.txt before the abort message shows up on screen. */
uint32_t alloc_locked() {
    if (!g_free.empty()) {
        uint32_t id = g_free.back();
        g_free.pop_back();
        return id;
    }
    if (g_next < limit()) return g_next++;
    char s[1024];
    summary_locked(s, sizeof s);
    com_reg_dump("out of COM objects");
    rt_fatal("out of COM objects: %s", s);
}

} // namespace

void com_reg_register(int iface, const char *name, uint32_t vtbl) {
    if (iface < 0 || iface >= kMaxIfaces) return;
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_ifaces[iface].name = name;
    g_ifaces[iface].vtbl = vtbl;
}

uint32_t com_reg_wrap(void *host, int iface) {
    if (!host) return 0;
    if (iface < 0 || iface >= kMaxIfaces) rt_fatal("bad COM interface %d for %p", iface, host);
    std::lock_guard<std::recursive_mutex> l(g_lock);
    auto it = g_live_wrappers.find(Key{host, iface});
    if (it != g_live_wrappers.end()) {
        uint32_t g = it->second;
        /* Only a wrapper the guest still owns may come back: a resource the
         * device keeps alive after the guest released it (a bound buffer, a
         * render target) would otherwise be handed out as a dead pointer. */
        if (M32(g + 12) > 0) {
            M32(g + 12) += 1;
            return g;
        }
        evict_locked(g, false, iface);
    }
    uint32_t id = alloc_locked();
    uint32_t g = gmalloc(16);
    if (!g) {
        g_free.push_back(id);
        rt_fatal("out of guest memory for a COM object");
    }
    M32(g) = g_ifaces[iface].vtbl;
    M32(g + 4) = id;
    M32(g + 8) = (uint32_t)iface;
    M32(g + 12) = 1;
    g_slots[id].store(host, std::memory_order_release);
    g_live_wrappers[Key{host, iface}] = g;
    g_live++;
    g_created++;
    if (iface >= 0 && iface < kMaxIfaces) g_live_iface[iface]++;
    if (g_live > g_peak) g_peak = g_live;
    if (g_live >= g_next_log) {
        char s[1024];
        summary_locked(s, sizeof s);
        LOG("COM: %s", s);
        g_next_log = g_next_log <= limit() / 2 ? g_next_log * 2 : 0xFFFFFFFFu;
    }
    return g;
}

void com_reg_addref(uint32_t guest) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    M32(guest + 12) += 1;
}

bool com_reg_release(uint32_t guest, bool host_gone) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    int iface = (int)M32(guest + 8);
    uint32_t refs = M32(guest + 12);
    if (refs) refs--;
    M32(guest + 12) = refs;
    if (refs && !host_gone) return false;
    evict_locked(guest, host_gone, iface);
    return true;
}

void *com_reg_host(uint32_t guest) {
    if (!guest) return nullptr;
    uint32_t id = M32(guest + 4);
    if (!id || id >= kMaxSlots) rt_fatal("bad guest COM object %08x", guest);
    void *h = g_slots[id].load(std::memory_order_acquire);
    if (!h) rt_fatal("guest COM object %08x was already released", guest);
    return h;
}

void com_reg_set_limit(uint32_t n) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (n >= 4 && n <= kMaxSlots) g_limit = n;
    g_next_log = g_limit + 1;
}

uint32_t com_reg_limit(void) { return limit(); }

uint32_t com_reg_live(void) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    return g_live;
}

uint32_t com_reg_peak(void) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    return g_peak;
}

void com_reg_summary(char *out, size_t n) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    summary_locked(out, n);
}

void com_reg_dump(const char *why) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    char path[1200];
    snprintf(path, sizeof path, "%s/comdump.txt", g_save_dir);
    FILE *f = fopen(path, "w");
    if (!f) return;
    char s[1024];
    summary_locked(s, sizeof s);
    fprintf(f, "# Androidborn COM objects: %s\n%s\n\n# guest host iface refs\n", why, s);
    uint32_t shown = 0;
    for (auto &kv : g_live_wrappers) {
        if (shown == 20000) {
            fprintf(f, "# list truncated at 20000 objects\n");
            break;
        }
        uint32_t g = kv.second;
        fprintf(f, "%08x %p %s %u\n", g, kv.first.host, iface_name(kv.first.iface), M32(g + 12));
        shown++;
    }
    fclose(f);
    LOG("COM: dump written to %s", path);
}

void com_reg_reset(void) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    for (uint32_t i = 0; i < kMaxSlots; i++) g_slots[i].store(nullptr, std::memory_order_release);
    g_live_wrappers.clear();
    g_free.clear();
    g_next = 1;
    g_live = g_peak = g_created = g_reclaimed = g_forgotten = 0;
    for (int i = 0; i < kMaxIfaces; i++) g_live_iface[i] = 0;
    g_next_log = 8192;
    g_limit = 0;
}
