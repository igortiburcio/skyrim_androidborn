/* SKSE plugin discovery and opt-in loading.
 *
 * The scanner always finds Data/SKSE/Plugins case-insensitively, classifies
 * each DLL as 32-bit x86, 64-bit Special Edition or damaged, and records what
 * would be skipped in the port log. A bad plugin can never stop the game.
 * With port/save/skse.txt present, 32-bit plugins whose imports resolve are
 * mapped into guest memory and their SKSEPlugin_Load is run through the
 * compact x86 interpreter; unsupported code or missing imports skip just
 * that plugin. The opt-in keeps the default path unchanged. */
#include "rt.h"
#include "skse_pe.h"
#include "skse_interp.h"
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>
#include <strings.h>
#include <string>
#include <vector>
#include <algorithm>
#include <cstdio>
#include <cstring>

extern "C" const char *rt_thunk_name(uint32_t a);

namespace {

#ifdef GAME_SKYRIM
bool ci_eq(const char *a, const char *b) { return strcasecmp(a, b) == 0; }

std::string find_dir_ci(const std::string &start, const char *name) {
    DIR *d = opendir(start.c_str());
    if (!d) return "";
    std::string found;
    while (struct dirent *de = readdir(d)) {
        if (de->d_name[0] == '.') continue;
        if (!ci_eq(de->d_name, name)) continue;
        std::string p = start + "/" + de->d_name;
        struct stat st;
        if (stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) { found = p; break; }
    }
    closedir(d);
    return found;
}

bool read_head(const std::string &path, uint8_t *buf, size_t want, size_t *got) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    size_t n = fread(buf, 1, want, f);
    fclose(f);
    *got = n;
    return n > 0;
}

void scan_one(const std::string &dir, const char *name) {
    std::string path = dir + "/" + name;
    uint8_t head[4096];
    size_t n = 0;
    if (!read_head(path, head, sizeof head, &n)) {
        LOG("skse: %s skipped (cannot read)", name);
        return;
    }
    int kind = skse_pe_machine(head, n);
    if (kind == SKSE_PE_X86_64) {
        LOG("skse: %s skipped (64-bit Special Edition DLL)", name);
    } else if (kind == SKSE_PE_X86_32) {
        if (ci_eq(name, "hdtSkyrimMemPatch.dll"))
            LOG("skse: %s not loaded (memory hooks are replaced by the port)", name);
        else
            LOG("skse: %s found (32-bit x86 DLL)", name);
    } else {
        LOG("skse: %s skipped (not a 32-bit Windows PE DLL)", name);
    }
}

// ---- opt-in plugin loader (save/skse.txt) ----
CPU *g_skse_cpu;

std::vector<uint8_t> read_file(const std::string &path) {
    std::vector<uint8_t> v;
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return v;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n > 0 && n < (64 << 20)) {
        v.resize((size_t)n);
        if (fread(v.data(), 1, (size_t)n, f) != (size_t)n) v.clear();
    }
    fclose(f);
    return v;
}

uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
void put32(uint32_t a, uint32_t v) { if (a) M32(a) = v; }

struct LoadedPlugin {
    uint32_t base = 0, size = 0;
    uint32_t entry = 0, query = 0;
    std::string name;
};

uint32_t find_export(uint32_t base, uint32_t exp_rva, const char *want) {
    if (!exp_rva) return 0;
    uint32_t ed = base + exp_rva;
    uint32_t nnames = M32(ed + 24), funcs = base + M32(ed + 28), names = base + M32(ed + 32),
             ords = base + M32(ed + 36);
    for (uint32_t i = 0; i < nnames; i++) {
        const char *nm = (const char *)(MEM + base + M32(names + 4 * i));
        if (!strcmp(nm, want)) {
            uint16_t o = M16(ords + 2 * i);
            return base + M32(funcs + 4 * o);
        }
    }
    return 0;
}

// Maps a 32-bit PE into guest memory, applies relocations and imports.
// Returns false (with a reason) if the plugin cannot be loaded safely.
bool map_plugin(const std::vector<uint8_t> &buf, const std::string &name, LoadedPlugin &out,
                std::string &why) {
    size_t n = buf.size();
    if (n < 0x40 || skse_pe_machine(buf.data(), n) != SKSE_PE_X86_32) {
        why = "not a 32-bit PE";
        return false;
    }
    uint32_t pe = le32(buf.data() + 0x3C);
    if ((size_t)pe + 24 + 96 > n || le32(buf.data() + pe) != 0x00004550u) {
        why = "damaged PE header";
        return false;
    }
    const uint8_t *opt = buf.data() + pe + 24;
    if ((opt[0] | opt[1] << 8) != 0x10B) {
        why = "not PE32";
        return false;
    }
    uint16_t nsec = (uint16_t)(buf[pe + 6] | buf[pe + 7] << 8);
    uint16_t optsz = (uint16_t)(buf[pe + 20] | buf[pe + 21] << 8);
    uint32_t image_size = le32(opt + 56), hdr_size = le32(opt + 60);
    uint32_t pref = le32(opt + 28);
    if (!image_size || image_size > (64u << 20) || hdr_size > n) {
        why = "bad image size";
        return false;
    }
    uint32_t base = gvalloc(0, image_size);
    if (!base) {
        why = "out of guest memory";
        return false;
    }
    memcpy(MEM + base, buf.data(), hdr_size);
    const uint8_t *sec = opt + optsz;
    for (int i = 0; i < nsec; i++, sec += 40) {
        uint32_t vsz = le32(sec + 8), va = le32(sec + 12), rawsz = le32(sec + 16),
                 raw = le32(sec + 20);
        if ((uint64_t)va + (vsz ? vsz : rawsz) > image_size) {
            why = "section outside image";
            gvfree(base);
            return false;
        }
        uint32_t cp = rawsz < vsz ? rawsz : vsz;
        if ((size_t)raw + cp > n) {
            why = "section data past file";
            gvfree(base);
            return false;
        }
        if (cp) memcpy(MEM + base + va, buf.data() + raw, cp);
    }
    // relocations (HIGHLOW)
    if (base != pref) {
        uint32_t delta = base - pref;
        uint32_t rva = le32(opt + 136), size = le32(opt + 140);
        if (rva && rva + size <= image_size) {
            for (uint32_t p = base + rva; p < base + rva + size;) {
                uint32_t page = M32(p), bsz = M32(p + 4);
                if (!bsz || p + bsz > base + rva + size) break;
                for (uint32_t e = p + 8; e < p + bsz; e += 2) {
                    uint16_t ent = M16(e);
                    if ((ent >> 12) == 3) M32(base + page + (ent & 0xFFF)) += delta;
                }
                p += bsz;
            }
        }
    }
    // imports
    uint32_t imp_rva = le32(opt + 104);
    if (imp_rva) {
        uint32_t d = base + imp_rva;
        for (int guard = 0; guard < 512 && M32(d + 12); guard++, d += 20) {
            const char *dll = (const char *)(MEM + base + M32(d + 12));
            uint32_t ilt = M32(d) ? base + M32(d) : base + M32(d + 16);
            uint32_t iat = base + M32(d + 16);
            for (uint32_t k = 0; M32(ilt); k++, ilt += 4, iat += 4) {
                uint32_t e = M32(ilt);
                if (e & 0x80000000u) {
                    why = std::string("ordinal import from ") + dll;
                    gvfree(base);
                    return false;
                }
                const char *fn = (const char *)(MEM + base + e + 2);
                uint32_t addr = rt_import_opt(dll, fn);
                if (!addr) {
                    why = std::string("missing import ") + dll + "!" + fn;
                    gvfree(base);
                    return false;
                }
                M32(iat) = addr;
            }
        }
    }
    uint32_t exp_rva = le32(opt + 96);
    uint32_t entry = find_export(base, exp_rva, "SKSEPlugin_Load");
    uint32_t query = find_export(base, exp_rva, "SKSEPlugin_Query");
    if (!entry) {
        why = "no SKSEPlugin_Load export";
        gvfree(base);
        return false;
    }
    out.base = base;
    out.size = image_size;
    out.entry = entry;
    out.query = query;
    out.name = name;
    return true;
}

// Host callback page: interpreter sees CALLs here as SKSE interface functions.
const uint32_t kCbPage = 0x6F000000u;
const uint32_t kCbSize = 0x1000u;
uint32_t g_cb_next;
uint32_t g_plugin_info_ptr;
uint32_t g_msg_iface_ptr;
uint32_t g_event_name_ptr;

uint32_t guest_string(const char *s) {
    uint32_t p = gmalloc((uint32_t)strlen(s) + 1);
    memcpy(MEM + p, s, strlen(s) + 1);
    return p;
}

int plugin_host_call(SkseVm *vm, uint32_t target) {
    CPU *c = vm->c;
    if (target >= kCbPage && target < kCbPage + kCbSize) {
        uint32_t idx = (target - kCbPage) / 4;
        uint32_t ret = M32(c->r[4]);
        c->r[4] += 4;  // callbacks use cdecl: caller cleans arguments
        switch (idx) {
        case 0: c->r[0] = 0; break;           // GetPluginHandle
        case 1: c->r[0] = 0; break;           // GetReleaseIndex
        case 2: { /* QueryInterface(id): messaging interface for id 1 */
            uint32_t id = M32(c->r[4]);
            c->r[0] = (id == 1 && g_msg_iface_ptr) ? g_msg_iface_ptr : 0;
            break;
        }
        case 3: c->r[0] = g_plugin_info_ptr; break;
        case 4: /* Messaging::RegisterListener(sender, handler, event) */
            c->r[0] = 1;
            break;
        case 5: /* Messaging::Dispatch(event, data, size, receiver) */
            c->r[0] = 1;
            break;
        case 6: /* Messaging::GetEventName(event) */
            c->r[0] = g_event_name_ptr;
            break;
        case 7: /* Messaging::GetVersion */
            c->r[0] = 1;
            break;
        default: c->r[0] = 0; break;
        }
        vm->eip = ret;
        return 0;
    }
    if (rt_thunk_name(target)) {
        rt_call(c, target);
        return 0;
    }
    return -1;
}

void try_load_one(const std::string &path, const std::string &name) {
    if (ci_eq(name.c_str(), "hdtSkyrimMemPatch.dll")) return;
    std::vector<uint8_t> buf = read_file(path);
    LoadedPlugin p;
    std::string why;
    if (!map_plugin(buf, name, p, why)) {
        LOG("skse: %s skipped (%s)", name.c_str(), why.c_str());
        return;
    }
    uint32_t info = gmalloc(24);
    memset(MEM + info, 0, 24);
    M32(info + 0) = 1;  // PluginInfo.infoVersion
    M32(info + 4) = guest_string(name.c_str());
    M32(info + 8) = guest_string("Androidborn");
    M32(info + 12) = guest_string("");
    M32(info + 16) = guest_string("1.0");
    M32(info + 20) = 1;
    g_plugin_info_ptr = info;

    uint32_t iface = gmalloc(128);
    memset(MEM + iface, 0, 128);
    M32(iface + 0) = 0x01070000u;  // skseVersion
    M32(iface + 4) = 0x01090008u;  // runtimeVersion (1.9.32.0.8)
    M32(iface + 8) = 0;
    M32(iface + 12) = 0;           // isEditor
    g_cb_next = 0;
    auto cb = [&](uint32_t slot) {
        M32(iface + 16 + 4 * slot) = kCbPage + 4 * slot;
        g_cb_next++;
    };
    for (int i = 0; i < 12; i++) cb((uint32_t)i);
    /* Minimal SKSE messaging interface (id 1): version + callback slots. */
    g_msg_iface_ptr = gmalloc(64);
    if (g_msg_iface_ptr) {
        memset(MEM + g_msg_iface_ptr, 0, 64);
        M32(g_msg_iface_ptr) = 1;
        for (int i = 0; i < 4; i++)
            M32(g_msg_iface_ptr + 4 + 4 * i) = kCbPage + 4 * (uint32_t)(4 + i);
    }
    if (!g_event_name_ptr) g_event_name_ptr = guest_string("event");

    CPU *c = g_skse_cpu;
    if (!c) { gvfree(p.base); return; }
    CPU saved = *c;
    uint32_t stack = gmalloc(128 * 1024);
    if (!stack) { *c = saved; gvfree(p.base); return; }
    memset(c->r, 0, sizeof c->r);
    c->fs_base = saved.fs_base;
    uint32_t top = stack + 128 * 1024;
    // entry sees [esp] = 0 return sentinel, [esp+4] = SKSEInterface*
    uint32_t e = top - 16;
    M32(e + 4) = iface;
    SkseVm vm;
    memset(&vm, 0, sizeof vm);
    vm.c = c;
    vm.image_lo = p.base;
    vm.image_hi = p.base + p.size;
    vm.mem_limit = 1ull << 32;
    vm.host_call = plugin_host_call;
    if (p.query) {
        M32(e + 4) = iface;
        M32(e + 8) = info;
        int qrc = skse_interp_run(&vm, p.query, e + 4);
        if (qrc != 0 || c->r[0] == 0) {
            LOG("skse: %s Query failed; skipped", name.c_str());
            *c = saved;
            gfree(stack);
            gvfree(p.base);
            return;
        }
        *c = saved;
        memset(c->r, 0, sizeof c->r);
        c->fs_base = saved.fs_base;
        M32(e + 4) = iface;
        memset(&vm, 0, sizeof vm);
        vm.c = c;
        vm.image_lo = p.base;
        vm.image_hi = p.base + p.size;
        vm.mem_limit = 1ull << 32;
        vm.host_call = plugin_host_call;
    }
    int rc = skse_interp_run(&vm, p.entry, e + 4);
    int ok = rc == 0 && c->r[0] != 0;
    LOG("skse: %s %s%s", name.c_str(), ok ? "loaded" : "skipped",
        ok ? "" : (rc ? vm.eip ? " (unsupported instruction)" : " (failed)" : " (Load returned false)"));
    *c = saved;
    gfree(stack);
    if (!ok) gvfree(p.base);
}
#endif

} // namespace

extern "C" void skse_scan_plugins(void) {
#ifdef GAME_SKYRIM
    char sw[1100];
    snprintf(sw, sizeof sw, "%s/noskse.txt", g_save_dir);
    if (access(sw, F_OK) == 0) {
        LOG("skse: plugin scan disabled by save/noskse.txt");
        return;
    }
    std::string data = find_dir_ci(".", "Data");
    if (data.empty()) return;
    std::string skse = find_dir_ci(data, "SKSE");
    if (skse.empty()) return;
    std::string plugins = find_dir_ci(skse, "Plugins");
    if (plugins.empty()) {
        LOG("skse: no Data/SKSE/Plugins folder");
        return;
    }
    DIR *d = opendir(plugins.c_str());
    if (!d) return;
    std::vector<std::string> names;
    while (struct dirent *de = readdir(d)) {
        if (de->d_name[0] == '.') continue;
        size_t len = strlen(de->d_name);
        if (len > 4 && strcasecmp(de->d_name + len - 4, ".dll") == 0)
            names.emplace_back(de->d_name);
    }
    closedir(d);
    std::sort(names.begin(), names.end());
    for (const std::string &n : names) scan_one(plugins, n.c_str());
    if (!names.empty()) LOG("skse: scanned %u plugin DLL(s)", (unsigned)names.size());
    snprintf(sw, sizeof sw, "%s/skse.txt", g_save_dir);
    if (access(sw, F_OK) != 0 || !g_skse_cpu) return;
    g_cb_next = 0;
    for (const std::string &n : names) {
        int kind = SKSE_PE_X86_32;
        std::string path = plugins + "/" + n;
        std::vector<uint8_t> head = read_file(path);
        if (head.empty()) continue;
        kind = skse_pe_machine(head.data(), head.size());
        if (kind != SKSE_PE_X86_32) continue;
        try_load_one(path, n);
    }
#else
    (void)0;
#endif
}

extern "C" void skse_set_cpu(CPU *c) { g_skse_cpu = c; }
