#include "gles_bridge.h"
#include "gles_overlay.h"
#include "gles_compat.h"
#include "gles_shader.h"
#include "gles_state.h"
#include "gles_render.h"
#include <d3d9.h>
#include "rt.h"
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <mutex>

extern "C" int gles_backend_make_current(void);
extern "C" int gles_backend_make_current_window(void);
extern "C" void gles_backend_release_window_current(void);
extern "C" int gles_backend_direct_available(void);
extern "C" int gles_backend_swap_buffers(void);
extern "C" void gles_backend_release_window(void);
void *com_host(uint32_t g);
extern bool checkerboard_active(void);
extern "C" bool frame_gen_active(void);
extern "C" int frame_gen_multiplier(void);
extern "C" int frame_gen_mode(void);
extern "C" void frame_gen_mci_compute(const uint8_t *pb, int pp, const uint8_t *cb, int cp,
                                      uint8_t *ob, int op, int w, int h, float u, int first);
extern "C" void gles_overlay_reset_frame(void);
extern "C" unsigned int gles_overlay_texture(void);

namespace {
struct GlesCallLock {
    GlesCallLock() { gles_render_lock(); }
    ~GlesCallLock() { gles_render_unlock(); }
};
int g_enabled = -1;
uint64_t g_frames, g_draws, g_textures, g_shaders, g_shaders_ok, g_decl_count, g_states;
std::set<std::string> g_missing;
int g_logged;
GlesState g_state;
bool g_state_ready;
int g_unknown_states;

struct TexMeta { int id; uint32_t w, h, fmt; int kind = 1; bool flip = false; uint32_t depth = 1; };
struct SurfaceTex { int id; uint32_t w, h, fmt; bool flip = false; };
struct BufMeta { int id; uint32_t size; int index; };
std::map<void *, TexMeta> g_texmap;
std::map<void *, SurfaceTex> g_surf_tex;
struct SurfOwner { void *tex; uint32_t sub; };
std::map<void *, SurfOwner> g_surf_owner;
std::map<void *, BufMeta> g_bufmap;
std::map<void *, int> g_declmap;
std::map<void *, uint32_t> g_shmap;
std::map<int, std::vector<GlesVertexElement>> g_decl_elems;
std::map<int, void *> g_decl_host;
std::map<int, void *> g_bind_tex;
struct StreamInfo { int glid = 0; void *host = nullptr; uint32_t offset = 0, stride = 0; };
std::map<int, StreamInfo> g_stream;
std::map<void *, int> g_surf_targets;
struct LockInfo { int32_t x, y; uint32_t w, h, pitch; bool valid; uint32_t slice = 0; uint32_t depth = 0; int32_t z = 0; };
std::map<std::pair<void *, uint32_t>, LockInfo> g_lockinfo;
int g_next_target = 1000;
void *g_index_host;
int g_index_gl;
void *g_vs_host, *g_ps_host;
std::map<uint64_t, uint32_t> g_progmap;
float g_vs_const[256 * 4];
float g_ps_const[256 * 4];
int32_t g_vs_int[16 * 4];
int32_t g_ps_int[16 * 4];
uint32_t g_fb_w = 1280, g_fb_h = 720, g_fb_fmt = 22;
void *g_device;
IDirect3DSurface9 *g_present_sys, *g_present_rt;
IDirect3DTexture9 *g_present_tex;
int g_active = -1;
bool g_active_failed;
uint64_t g_gles_draws, g_gles_missing;
uint64_t g_frame_draw_expected, g_frame_draw_routed;
bool g_frame_failed;
bool g_frame_direct;
int g_direct_logged;
bool g_fg_have;
uint32_t g_fg_w, g_fg_h, g_fg_fmt;
bool g_fg_mci_bad;
std::vector<uint8_t> g_fg_prev, g_fg_cur, g_fg_out;
int g_next_tex = 1, g_next_buf = 1, g_next_decl = 1;
int g_cur_decl_id;
uint32_t g_fvf;
int g_active_target = 100;
int g_rt_slots[4] = {100, -1, -1, -1};

bool enabled();
bool safe_ptr(uint32_t a, uint32_t n);
void missing(const char *what);
void route_fail(const char *why) {
    missing(why);
    if (g_active == 1) {
        g_active = 0;
        g_active_failed = true;
        g_frame_failed = true;
        g_frame_direct = false;
        if (gles_backend_direct_available()) gles_backend_release_window();
        LOG("gles bridge: active route disabled (%s); automatic DXVK fallback", why);
        setenv("LB_RENDERER", "dxvk", 1);
    }
}

bool active_ready() {
    if (!enabled() || g_active_failed) return false;
    if (g_active < 0) {
        const char *e = getenv("LB_GLES_ACTIVE");
        if (!e || !*e || strcmp(e, "0") == 0) { g_active = 0; return false; }
        if (gles_backend_make_current() != 0 || gles_render_init() != 0) {
            LOG("gles bridge: hidden GLES context unavailable; audit only");
            g_active = 0;
            return false;
        }
        gles_render_create_target(100, g_fb_w, g_fb_h, g_fb_fmt);
        g_active = 1;
        LOG("gles bridge: active GLES resource/state/draw route enabled (%ux%u fmt %u, %s)",
            g_fb_w, g_fb_h, g_fb_fmt,
            gles_backend_direct_available() ? "direct window presentation" : "D3D backbuffer presentation");
    }
    if (g_active == 1 && gles_backend_make_current() != 0) {
        route_fail("GLES thread context lost");
        return false;
    }
    return g_active != 0;
}

void collect_tokens(uint32_t ptr, std::vector<uint32_t> &toks) {
    for (int i = 0; i < 16384; i++) {
        uint32_t a = ptr + (uint32_t)i * 4;
        if (!safe_ptr(a, 4)) break;
        uint32_t t = M32(a);
        toks.push_back(t);
        if (t == 0x0000FFFFu) break;
    }
}

bool enabled() {
    if (g_enabled < 0) {
        const char *e = getenv("LB_GLES_SHADOW");
        g_enabled = e && *e && strcmp(e, "0") != 0;
        if (g_enabled) LOG("gles bridge: shadow audit enabled (renderer stays on DXVK)");
    }
    return g_enabled != 0;
}

bool safe_ptr(uint32_t a, uint32_t n) {
    return a >= 0x10000u && (uint64_t)a + n <= (1ull << 32);
}

void missing(const char *what) {
    if (g_missing.size() < 64) g_missing.insert(what);
}

void note_texture(uint32_t fmt) {
    g_textures++;
    uint32_t a, b, c;
    if (gles::is_compressed(fmt)) {
        uint32_t blk;
        if (!gles::map_compressed_format(fmt, &a, &blk)) {
            char b2[64]; snprintf(b2, sizeof b2, "texture format %08x", fmt); missing(b2);
        }
    } else if (!gles::map_color_format(fmt, &a, &b, &c)) {
        char b2[64]; snprintf(b2, sizeof b2, "texture format %08x", fmt); missing(b2);
    }
}

void note_decl(uint32_t ptr) {
    g_decl_count++;
    if (!safe_ptr(ptr, 8)) { missing("bad vertex declaration pointer"); return; }
    for (int i = 0; i < 32; i++) {
        uint32_t p = ptr + (uint32_t)i * 8;
        if (!safe_ptr(p, 8)) { missing("vertex declaration past end"); return; }
        uint16_t stream = M16(p);
        if (stream == 0xFF) return;
        uint32_t type = M8(p + 4);
        uint32_t usage = M8(p + 6);
        uint32_t glt; int comps; bool norm;
        if (!gles::map_decl_type(type, &glt, &comps, &norm)) {
            char b[96]; snprintf(b, sizeof b, "vertex decl type %u usage %s", type,
                                 gles::decl_usage_name(usage));
            missing(b);
        }
    }
}

void note_shader(uint32_t ptr, bool pixel) {
    g_shaders++;
    if (!safe_ptr(ptr, 4)) { missing("bad shader code pointer"); return; }
    uint32_t ver = M32(ptr);
    std::vector<uint32_t> toks;
    toks.reserve(2048);
    for (int i = 0; i < 16384; i++) {
        uint32_t a = ptr + (uint32_t)i * 4;
        if (!safe_ptr(a, 4)) break;
        uint32_t t = M32(a);
        toks.push_back(t);
        if (t == 0x0000FFFFu) break;
    }
    std::string glsl;
    if (toks.empty() || !gles_shader::translate(toks.data(), toks.size(), pixel, &glsl)) {
        char b[96]; snprintf(b, sizeof b, "%s shader version %08x",
                             pixel ? "pixel" : "vertex", ver);
        missing(b);
    } else {
        g_shaders_ok++;
    }
}

void require_gl_call() { active_ready(); }

void bridge_texture(void *host, uint32_t w, uint32_t h, uint32_t fmt, uint32_t pool, uint32_t levels) {
    if (!active_ready() || !host) return;
    int id = g_next_tex++;
    if (gles_render_create_texture(id, fmt, w, h) != 0) {
        char b[64]; snprintf(b, sizeof b, "active texture create fmt %08x", fmt); route_fail(b);
        return;
    }
    g_texmap[host] = TexMeta{id, w, h, fmt, 1, false, 1};
    (void)pool; (void)levels;
}

void bridge_surface_created(void *host, uint32_t w, uint32_t h, uint32_t fmt, int kind) {
    if (!enabled() || !host || kind == 1) return; /* depth/stencil surfaces use FBO RBO */
    if (!active_ready()) return;
    if (g_surf_tex.count(host)) return;
    uint32_t glint, glfmt, gltype;
    if (!gles::map_color_format(fmt, &glint, &glfmt, &gltype)) {
        char b[64]; snprintf(b, sizeof b, "active surface fmt %08x", fmt); route_fail(b); return;
    }
    int id = g_next_tex++;
    if (gles_render_create_texture(id, fmt, w, h) != 0) { route_fail("active surface create"); return; }
    g_surf_tex[host] = SurfaceTex{id, w, h, fmt, false};
}

void bridge_cube_texture(void *host, uint32_t edge, uint32_t fmt) {
    if (!enabled() || !host) return;
    if (!active_ready()) return;
    int id = g_next_tex++;
    if (gles_render_create_cube_texture(id, fmt, edge) != 0) { route_fail("active cube texture create"); return; }
    g_texmap[host] = TexMeta{id, edge, edge, fmt, 2, false, 1};
}

void bridge_volume_texture(void *host, uint32_t w, uint32_t h, uint32_t depth, uint32_t fmt) {
    if (!enabled() || !host) return;
    if (!active_ready()) return;
    int id = g_next_tex++;
    if (gles_render_create_volume_texture(id, fmt, w, h, depth) != 0) {
        route_fail("active volume texture create"); return;
    }
    g_texmap[host] = TexMeta{id, w, h, fmt, 3, false, depth};
}

// Packs a locked rectangle into a tight upload and sends it to a GLES texture.
// flip is set to false after a full D3D-orientation upload.
bool upload_2d_locked(TexMeta &meta, void *lock_host, uint32_t lock_sub,
                      const uint8_t *data, size_t size, bool *flip_out) {
    LockInfo L{0, 0, meta.w, meta.h, 0, false, 0, 0};
    auto lk = g_lockinfo.find({lock_host, lock_sub});
    if (lk != g_lockinfo.end() && lk->second.valid) L = lk->second;
    if (!L.w) L.w = meta.w;
    if (!L.h) L.h = meta.h;
    size_t need = 0;
    if (!gles::texture_source_bytes(meta.fmt, meta.w, meta.h, &need)) return false;
    bool full = L.x == 0 && L.y == 0 && L.w >= meta.w && L.h >= meta.h;
    if (!full) {
        if (gles::is_compressed(meta.fmt) || meta.flip) return false;
        if (meta.fmt != gles::D3DFMT_A8R8G8B8 && meta.fmt != gles::D3DFMT_X8R8G8B8) return false;
        uint32_t pitch = L.pitch ? L.pitch : L.w * 4;
        std::vector<uint8_t> tmp((size_t)L.w * L.h * 4, 0);
        for (uint32_t row = 0; row < L.h; row++) {
            size_t off = (size_t)row * pitch;
            size_t rowbytes = (size_t)L.w * 4;
            if (off + rowbytes > size) return false;
            memcpy(tmp.data() + (size_t)row * rowbytes, data + off, rowbytes);
        }
        if (gles_render_update_subtexture(meta.id, meta.fmt, (uint32_t)L.x, (uint32_t)L.y,
                                          L.w, L.h, tmp.data()) != 0) return false;
        return true;
    }
    std::vector<uint8_t> conv;
    const uint8_t *src = data;
    size_t bpr = 0;
    if (gles::is_compressed(meta.fmt)) {
        bpr = (size_t)((meta.w + 3) / 4) * (meta.fmt == gles::D3DFMT_DXT1 ? 8 : 16);
        uint32_t rows = (meta.h + 3) / 4;
        if (L.pitch && L.pitch != bpr) {
            if ((size_t)L.pitch * (rows - 1) + bpr > size) return false;
            conv.resize(bpr * rows);
            for (uint32_t r = 0; r < rows; r++)
                memcpy(conv.data() + r * bpr, data + (size_t)r * L.pitch, bpr);
            src = conv.data();
            size = conv.size();
        }
    } else {
        size_t pixels = (size_t)meta.w * meta.h;
        if (!pixels || need % pixels) return false;
        size_t bpp = need / pixels;
        bpr = (size_t)meta.w * bpp;
        if (L.pitch && L.pitch != bpr) {
            if ((size_t)L.pitch * (meta.h - 1) + bpr > size) return false;
            conv.resize(need);
            for (uint32_t r = 0; r < meta.h; r++)
                memcpy(conv.data() + (size_t)r * bpr, data + (size_t)r * L.pitch, bpr);
            src = conv.data();
            size = conv.size();
        }
    }
    if (size < need) return false;
    if (gles_render_upload_texture(meta.id, meta.fmt, meta.w, meta.h, src, size) != 0) return false;
    meta.flip = false;
    return true;
}

void bridge_texture_upload(void *host, uint32_t sub, const uint8_t *data, size_t size) {
    if (!enabled() || !data) return;
    if (!active_ready()) return;
    auto it = g_texmap.find(host);
    if (it != g_texmap.end()) {
        TexMeta &t = it->second;
        if (t.kind == 2) { /* cube face */
            uint32_t face = sub >> 16, level = sub & 0xFFFFu;
            if (level != 0) return; /* GLES samples base level only */
            LockInfo L{0, 0, t.w, t.h, 0, false, 0, 0, 0};
            auto lk = g_lockinfo.find({host, sub});
            if (lk != g_lockinfo.end() && lk->second.valid) L = lk->second;
            if (!L.w) L.w = t.w;
            if (!L.h) L.h = t.h;
            bool full = L.x == 0 && L.y == 0 && L.w >= t.w && L.h >= t.h;
            if (gles::is_compressed(t.fmt)) {
                if (!full) { route_fail("partial cube upload"); return; }
                size_t need = 0;
                if (!gles::texture_source_bytes(t.fmt, t.w, t.h, &need) || size < need ||
                    gles_render_upload_cube_face(t.id, (int)face, t.fmt, t.w, t.h, data, size) != 0)
                    route_fail("cube face upload");
                return;
            }
            size_t need = 0;
            if (!gles::texture_source_bytes(t.fmt, L.w, L.h, &need)) { route_fail("cube format"); return; }
            size_t pixels = (size_t)L.w * L.h;
            if (!pixels || need % pixels) { route_fail("cube format"); return; }
            size_t bpp = need / pixels, bpr = (size_t)L.w * bpp;
            uint32_t pitch = L.pitch ? L.pitch : (uint32_t)bpr;
            std::vector<uint8_t> conv;
            const uint8_t *src = data;
            if (pitch != bpr) {
                if ((size_t)pitch * (L.h - 1) + bpr > size) { route_fail("cube pitch"); return; }
                conv.resize(need);
                for (uint32_t r = 0; r < L.h; r++)
                    memcpy(conv.data() + (size_t)r * bpr, data + (size_t)r * pitch, bpr);
                src = conv.data();
                size = conv.size();
            }
            if (size < need) { route_fail("cube size"); return; }
            if (full) {
                if (gles_render_upload_cube_face(t.id, (int)face, t.fmt, t.w, t.h, src, size) != 0)
                    route_fail("cube face upload");
            } else {
                if (gles_render_update_cube_face(t.id, (int)face, t.fmt, (uint32_t)L.x, (uint32_t)L.y,
                                                 L.w, L.h, src, size) != 0)
                    route_fail("cube face update");
            }
            return;
        }
        if (t.kind == 3) { /* volume */
            if (sub != 0) return; /* GLES samples base level only */
            LockInfo L{0, 0, t.w, t.h, 0, false, 0, t.depth, 0};
            auto lk = g_lockinfo.find({host, sub});
            if (lk != g_lockinfo.end() && lk->second.valid) L = lk->second;
            if (!L.w) L.w = t.w;
            if (!L.h) L.h = t.h;
            if (!L.depth) L.depth = t.depth;
            if (L.x < 0) L.x = 0; if (L.y < 0) L.y = 0; if (L.z < 0) L.z = 0;
            bool full = L.x == 0 && L.y == 0 && L.z == 0 &&
                        L.w >= t.w && L.h >= t.h && L.depth >= t.depth;
            size_t slice_tight = 0;
            if (!gles::texture_source_bytes(t.fmt, L.w, L.h, &slice_tight)) {
                route_fail("volume format"); return;
            }
            size_t pixels = (size_t)L.w * L.h;
            if (!pixels || slice_tight % pixels) { route_fail("volume format"); return; }
            size_t bpp = slice_tight / pixels, row_tight = (size_t)L.w * bpp;
            uint32_t rpitch = L.pitch ? L.pitch : (uint32_t)row_tight;
            uint32_t spitch = L.slice ? L.slice : (uint32_t)(row_tight * L.h);
            std::vector<uint8_t> conv;
            const uint8_t *src = data;
            size_t need = (full ? (size_t)t.w * t.h * bpp * t.depth : slice_tight * L.depth);
            if (rpitch != row_tight || spitch != (uint32_t)(row_tight * L.h)) {
                if ((size_t)spitch * (L.depth - 1) + (size_t)rpitch * (L.h - 1) + row_tight > size) {
                    route_fail("volume pitch"); return;
                }
                conv.resize(slice_tight * L.depth);
                for (uint32_t d = 0; d < L.depth; d++)
                    for (uint32_t r = 0; r < L.h; r++)
                        memcpy(conv.data() + (size_t)d * slice_tight + (size_t)r * row_tight,
                               data + (size_t)d * spitch + (size_t)r * rpitch, row_tight);
                src = conv.data(); size = conv.size();
            }
            if (size < need) { route_fail("volume size"); return; }
            if (full) {
                if (gles_render_upload_volume(t.id, t.fmt, t.w, t.h, t.depth, src, size) != 0)
                    route_fail("volume upload");
            } else {
                if (gles_render_update_volume(t.id, t.fmt, (uint32_t)L.x, (uint32_t)L.y, (uint32_t)L.z,
                                              L.w, L.h, L.depth, src, size) != 0)
                    route_fail("volume update");
            }
            return;
        }
        if (sub != 0) return; /* GLES samples base level only */
        auto lk = g_lockinfo.find({host, sub});
        bool partial = lk != g_lockinfo.end() && lk->second.valid &&
                       !(lk->second.x == 0 && lk->second.y == 0 &&
                         lk->second.w >= t.w && lk->second.h >= t.h);
        if (!upload_2d_locked(t, host, sub, data, size, nullptr))
            route_fail(partial ? "active partial texture upload" : "active texture upload");
        return;
    }
    auto sit = g_surf_tex.find(host);
    if (sit != g_surf_tex.end()) {
        SurfaceTex &st = sit->second;
        TexMeta tmp{st.id, st.w, st.h, st.fmt, 1, st.flip, 1};
        if (!upload_2d_locked(tmp, host, sub, data, size, &st.flip) || tmp.flip) {
            route_fail("active surface upload");
            return;
        }
        st.flip = tmp.flip;
        return;
    }
    auto oit = g_surf_owner.find(host);
    if (oit != g_surf_owner.end()) {
        auto tit = g_texmap.find(oit->second.tex);
        if (tit == g_texmap.end()) return;
        TexMeta &t = tit->second;
        uint32_t ownerSub = oit->second.sub;
        uint32_t level = t.kind == 2 ? (ownerSub & 0xFFFFu) : ownerSub;
        if (level != 0) return; /* GLES samples base mip only; lower levels ignored */
        if (t.kind == 2) {
            int face = (int)(ownerSub >> 16);
            LockInfo L{0, 0, t.w, t.h, 0, false, 0, 0, 0};
            auto lk = g_lockinfo.find({host, 0});
            if (lk != g_lockinfo.end() && lk->second.valid) L = lk->second;
            if (!L.w) L.w = t.w;
            if (!L.h) L.h = t.h;
            bool full = L.x == 0 && L.y == 0 && L.w >= t.w && L.h >= t.h;
            if (gles::is_compressed(t.fmt)) {
                size_t need = 0;
                if (!full || !gles::texture_source_bytes(t.fmt, t.w, t.h, &need) || size < need ||
                    gles_render_upload_cube_face(t.id, face, t.fmt, t.w, t.h, data, size) != 0)
                    route_fail("active cube surface upload");
                return;
            }
            uint32_t uw = full ? t.w : L.w, uh = full ? t.h : L.h;
            size_t need = 0;
            if (!gles::texture_source_bytes(t.fmt, uw, uh, &need)) {
                route_fail("active cube surface upload"); return;
            }
            size_t pixels = (size_t)uw * uh;
            if (!pixels || need % pixels) { route_fail("active cube surface upload"); return; }
            size_t bpp = need / pixels, bpr = (size_t)uw * bpp;
            uint32_t pitch = L.pitch ? L.pitch : (uint32_t)bpr;
            std::vector<uint8_t> conv;
            const uint8_t *src = data;
            if (pitch != bpr) {
                if ((size_t)pitch * (uh - 1) + bpr > size) {
                    route_fail("active cube surface upload"); return;
                }
                conv.resize(need);
                for (uint32_t r = 0; r < uh; r++)
                    memcpy(conv.data() + (size_t)r * bpr, data + (size_t)r * pitch, bpr);
                src = conv.data(); size = conv.size();
            }
            if (size < need) { route_fail("active cube surface upload"); return; }
            int rc = full ? gles_render_upload_cube_face(t.id, face, t.fmt, uw, uh, src, size)
                          : gles_render_update_cube_face(t.id, face, t.fmt, (uint32_t)L.x,
                                                         (uint32_t)L.y, uw, uh, src, size);
            if (rc != 0) route_fail("active cube surface upload");
            return;
        }
        if (!upload_2d_locked(t, host, 0, data, size, nullptr)) {
            char b[128];
            snprintf(b, sizeof b, "active surface upload fmt=%x %ux%u size=%zu", t.fmt, t.w, t.h, size);
            route_fail(b);
        }
        return;
    }
}

void bridge_buffer(void *host, uint32_t size, int index) {
    if (!active_ready() || !host) return;
    auto it = g_bufmap.find(host);
    if (it != g_bufmap.end() && it->second.size == size) return;
    int id = g_next_buf++;
    g_bufmap[host] = BufMeta{id, size, index};
    if (host == g_index_host && index) g_index_gl = id;
    for (auto &kv : g_stream)
        if (kv.second.host == host) kv.second.glid = id;
}

void bridge_buffer_upload(void *host, const uint8_t *data, size_t size) {
    if (!active_ready() || !data) return;
    auto it = g_bufmap.find(host);
    if (it == g_bufmap.end()) return;
    if (gles_render_upload_buffer(it->second.id, it->second.index, data, size) != 0)
        route_fail("active buffer upload");
}

void bridge_created(int kind, void *host, void *data) {
    if (!active_ready() || !host || !data) return;
    if (kind == 0) { // vertex declaration
        std::vector<GlesVertexElement> decl;
        /* Generated bridge passes GPTR(ARG(1)), a host pointer into MEM. */
        uint32_t ptr = (uint32_t)((const uint8_t *)data - MEM);
        for (int i = 0; i < 32; i++) {
            uint32_t p = ptr + (uint32_t)i * 8;
            if (!safe_ptr(p, 8)) { route_fail("vertex decl out of bounds"); return; }
            uint16_t stream = M16(p);
            if (stream == 0xFF) break;
            GlesVertexElement el;
            el.stream = stream; el.offset = M16(p + 2);
            el.type = M8(p + 4); el.method = M8(p + 5);
            el.usage = M8(p + 6); el.usage_index = M8(p + 7);
            uint32_t glt; int comps; bool norm;
            if (!gles::map_decl_type(el.type, &glt, &comps, &norm)) {
                char b[64]; snprintf(b, sizeof b, "active decl type %u", el.type); route_fail(b);
                return;
            }
            decl.push_back(el);
        }
        int id = g_next_decl++;
        g_decl_elems[id] = decl;
        g_declmap[host] = id;
        return;
    }
    // vertex (1) or pixel (2) shader
    uint32_t ptr = (uint32_t)((const uint8_t *)data - MEM);
    if (!safe_ptr(ptr, 4)) { route_fail("shader pointer out of bounds"); return; }
    std::vector<uint32_t> toks;
    collect_tokens(ptr, toks);
    uint32_t sh = gles_render_compile_d3d9_shader(kind == 2, toks.data(), toks.size());
    if (!sh) {
        char path[1200];
        snprintf(path, sizeof path, "%s/gles_failed_%s.txt", g_save_dir,
                 kind == 2 ? "ps" : "vs");
        if (FILE *f = fopen(path, "w")) {
            for (uint32_t t : toks) fprintf(f, "%08x\n", t);
            fclose(f);
        }
        char b[128];
        snprintf(b, sizeof b, "active %s shader compile (ver %08x tokens %zu)",
                 kind == 2 ? "pixel" : "vertex", toks.empty() ? 0u : toks[0], toks.size());
        route_fail(b);
        return;
    }
    g_shmap[host] = sh;
}

bool fvf_to_gles(uint32_t fvf, std::vector<GlesVertexElement> &out, int *stride) {
    gles::FvfDecl f[16];
    int n = gles::fvf_declare(fvf, f, 16);
    if (n <= 0) return false;
    out.clear();
    int st = 0;
    for (int i = 0; i < n; i++) {
        GlesVertexElement e;
        e.stream = 0; e.offset = f[i].offset;
        e.type = f[i].type; e.method = 0;
        e.usage = f[i].usage; e.usage_index = f[i].usage_index;
        out.push_back(e);
    }
    uint8_t maybe_type = gles::DECLTYPE_FLOAT3;
    if (n > 0) maybe_type = out[0].type;
    st = (maybe_type == gles::DECLTYPE_FLOAT4) ? 16 : 12;
    for (int i = 1; i < n; i++) {
        int bytes = 0;
        uint32_t t = out[i].type;
        if (t == gles::DECLTYPE_FLOAT3) bytes = 12;
        else if (t == gles::DECLTYPE_FLOAT4) bytes = 16;
        else if (t == gles::DECLTYPE_FLOAT2) bytes = 8;
        else if (t == gles::DECLTYPE_FLOAT1) bytes = 4;
        else if (t == gles::DECLTYPE_D3DCOLOR) bytes = 4;
        int end = out[i].offset + bytes;
        if (end > st) st = end;
    }
    if (stride) *stride = st;
    return st > 0;
}

void apply_transform(uint32_t type, uint32_t guest_ptr, GlesState *st) {
    if (!safe_ptr(guest_ptr, 64)) { route_fail("transform pointer out of bounds"); return; }
    float m[16];
    for (int i = 0; i < 16; i++) m[i] = MF32(guest_ptr + (uint32_t)i * 4);
    if (type == 2) memcpy(st->view, m, sizeof m);
    else if (type == 3) memcpy(st->proj, m, sizeof m);
    else if (type >= 256 && type < 512) memcpy(st->world, m, sizeof m);
    else return; // texture matrices/others ignored by this subset
    gles_state::compose_mvp(st);
}

uint32_t active_program(bool *ok) {
    *ok = true;
    if (!g_vs_host && !g_ps_host) return 0; /* fixed/default GLES program */
    if (!g_vs_host || !g_ps_host) {
        route_fail("shader stage missing");
        *ok = false;
        return 0;
    }
    auto vit = g_shmap.find(g_vs_host), pit = g_shmap.find(g_ps_host);
    if (vit == g_shmap.end() || pit == g_shmap.end()) {
        route_fail("shader not translated");
        *ok = false;
        return 0;
    }
    uint64_t a = (uint64_t)(uintptr_t)g_vs_host, b = (uint64_t)(uintptr_t)g_ps_host;
    uint64_t key = a ^ (b + 0x9e3779b97f4a7c15ull + (a << 6) + (a >> 2));
    uint32_t prog = 0;
    auto it = g_progmap.find(key);
    if (it != g_progmap.end()) prog = it->second;
    if (!prog) {
        prog = gles_render_link_program(vit->second, pit->second);
        if (!prog) {
            route_fail("shader link");
            *ok = false;
            return 0;
        }
        g_progmap[key] = prog;
    }
    if (gles_render_program_flip_y(prog, g_active_target == 100 ? 1.0f : -1.0f) != 0 ||
        gles_render_program_constants(prog, 0, g_vs_const, 256) != 0 ||
        gles_render_program_constants(prog, 1, g_ps_const, 256) != 0 ||
        gles_render_program_int_constants(prog, 0, g_vs_int, 16) != 0 ||
        gles_render_program_int_constants(prog, 1, g_ps_int, 16) != 0) {
        route_fail("program constants");
        *ok = false;
        return 0;
    }
    (void)gles_render_program_alpha_test(prog, g_state.alpha_test, g_state.alpha_func,
                                         g_state.alpha_ref / 255.0f);
    int texids[16] = {0}, kinds[16] = {0};
    for (int i = 0; i < 16; i++) {
        auto tt = g_bind_tex.find(i);
        if (tt == g_bind_tex.end() || !tt->second) continue;
        auto tm = g_texmap.find(tt->second);
        if (tm != g_texmap.end()) { texids[i] = tm->second.id; kinds[i] = tm->second.kind; }
    }
    if (gles_render_program_samplers(prog, texids, kinds, 16, &g_state) != 0) {
        route_fail("program samplers");
        *ok = false;
        return 0;
    }
    return prog;
}

bool prim_vertex_count(uint32_t type, uint32_t prim_count, uint32_t *verts) {
    switch (type) {
    case 1: *verts = prim_count; return true;                 /* D3DPT_POINTLIST */
    case 2: *verts = prim_count * 2; return true;             /* D3DPT_LINELIST */
    case 3: *verts = prim_count ? prim_count + 1 : 0; return true; /* D3DPT_LINESTRIP */
    case 4: *verts = prim_count * 3; return true;             /* D3DPT_TRIANGLELIST */
    case 5: case 6: *verts = prim_count ? prim_count + 2 : 0; return true; /* STRIP/FAN */
    default: return false;
    }
}

void draw_active_arrays(int vb_id, uint32_t vertex_count, const std::vector<GlesVertexElement> &decl,
                        int stride, int tex, uint32_t program, uint32_t prim_type) {
    if (!active_ready() || !stride || decl.empty() || !vertex_count) {
        route_fail("draw arrays missing resources");
        return;
    }
    gles_render_bind_target(g_active_target);
    if (gles_render_draw_arrays(vb_id, vertex_count, decl.data(), (int)decl.size(),
                                stride, tex, program, prim_type, &g_state) == 0) {
        g_gles_draws++; g_frame_draw_routed++;
    }
    else { g_gles_missing++; route_fail("active draw arrays"); }
}

int texture_for_stage(int stage) {
    auto tt = g_bind_tex.find(stage);
    if (tt == g_bind_tex.end() || !tt->second) return 0;
    auto tm = g_texmap.find(tt->second);
    return tm == g_texmap.end() ? 0 : tm->second.id;
}

int surface_target(void *surf_raw, bool create, uint32_t *out_w, uint32_t *out_h) {
    IDirect3DSurface9 *surf = (IDirect3DSurface9 *)surf_raw;
    if (!surf) return -1;
    IDirect3DDevice9 *d = (IDirect3DDevice9 *)g_device;
    if (d) {
        IDirect3DSurface9 *bb = nullptr;
        if (d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb) == D3D_OK && bb) {
            bool is_bb = bb == surf;
            bb->Release();
            if (is_bb) {
                if (out_w) *out_w = g_fb_w;
                if (out_h) *out_h = g_fb_h;
                return 100;
            }
        }
    }
    auto it = g_surf_targets.find(surf);
    if (it != g_surf_targets.end()) {
        if (out_w || out_h) gles_render_target_size(it->second, out_w, out_h);
        return it->second;
    }
    if (!create) return -1;
    D3DSURFACE_DESC sd;
    if (surf->GetDesc(&sd) != D3D_OK) return -1;
    int tid = g_next_target++;
    auto sit = g_surf_tex.find(surf);
    if (sit != g_surf_tex.end()) {
        if (gles_render_create_target_from_texture(tid, sit->second.id, sd.Width, sd.Height) == 0) {
            g_surf_targets[surf] = tid;
            if (out_w) *out_w = sd.Width;
            if (out_h) *out_h = sd.Height;
            return tid;
        }
    }
    IDirect3DTexture9 *tex = nullptr;
    if (surf->GetContainer(__uuidof(IDirect3DTexture9), (void **)&tex) == D3D_OK && tex) {
        auto tit = g_texmap.find(tex);
        if (tit != g_texmap.end() &&
            gles_render_create_target_from_texture(tid, tit->second.id, sd.Width, sd.Height) == 0) {
            g_surf_targets[surf] = tid;
            tex->Release();
            if (out_w) *out_w = sd.Width;
            if (out_h) *out_h = sd.Height;
            return tid;
        }
        tex->Release();
    }
    if (gles_render_create_target(tid, sd.Width, sd.Height, (uint32_t)sd.Format) == 0) {
        g_surf_targets[surf] = tid;
        if (out_w) *out_w = sd.Width;
        if (out_h) *out_h = sd.Height;
        return tid;
    }
    return -1;
}

void sync_mrt_slots(void) {
    if (g_rt_slots[0] < 0) return;
    int extra[3] = { g_rt_slots[1], g_rt_slots[2], g_rt_slots[3] };
    if (gles_render_set_mrt_targets(g_rt_slots[0], extra) != 0)
        route_fail("render target MRT setup");
}

bool surface_tex_info(IDirect3DSurface9 *surf, int *id, uint32_t *w, uint32_t *h,
                      uint32_t *fmt, bool *flip) {
    if (!surf) return false;
    auto sit = g_surf_tex.find(surf);
    if (sit != g_surf_tex.end()) {
        if (id) *id = sit->second.id;
        if (w) *w = sit->second.w;
        if (h) *h = sit->second.h;
        if (fmt) *fmt = sit->second.fmt;
        if (flip) *flip = sit->second.flip;
        return true;
    }
    IDirect3DTexture9 *tex = nullptr;
    if (surf->GetContainer(__uuidof(IDirect3DTexture9), (void **)&tex) == D3D_OK && tex) {
        auto tit = g_texmap.find(tex);
        if (tit != g_texmap.end()) {
            if (id) *id = tit->second.id;
            if (w) *w = tit->second.w;
            if (h) *h = tit->second.h;
            if (fmt) *fmt = tit->second.fmt;
            if (flip) *flip = tit->second.flip;
            tex->Release();
            return true;
        }
        tex->Release();
    }
    return false;
}

void bridge_draw_indexed(CPU *c) {
    if (!active_ready()) return;
    uint32_t prim = ARG(1);
    int32_t baseVertex = (int32_t)ARG(2);
    uint32_t primCount = ARG(6), startIndex = ARG(5);
    if (!g_index_gl && g_index_host) {
        auto iit = g_bufmap.find(g_index_host);
        if (iit != g_bufmap.end()) g_index_gl = iit->second.id;
    }
    uint32_t verts = 0;
    if (!prim_vertex_count(prim, primCount, &verts) || !g_index_gl || !g_cur_decl_id) {
        g_gles_missing++;
        char b[192];
        snprintf(b, sizeof b,
                 "draw stream subset type=%u base=%d prim=%u start=%u verts=%u idx=%d decl=%d host=%p frame=%llu",
                 prim, baseVertex, primCount, startIndex, verts, g_index_gl, g_cur_decl_id,
                 g_index_host, (unsigned long long)g_frames);
        route_fail(b);
        return;
    }
    auto dit = g_decl_elems.find(g_cur_decl_id);
    if (dit == g_decl_elems.end() || dit->second.empty()) { route_fail("draw declaration"); return; }
    std::vector<GlesVertexElement> decl = dit->second;
    uint32_t max_stream = 0;
    for (auto &el : decl) if (el.stream > max_stream) max_stream = el.stream;
    if (max_stream > 15) { route_fail("too many vertex streams"); return; }
    GlesStreamBinding sb[16] = {};
    for (uint32_t ss = 0; ss <= max_stream; ss++) {
        auto sit = g_stream.find((int)ss);
        if (sit != g_stream.end() && !sit->second.glid && sit->second.host) {
            auto bit = g_bufmap.find(sit->second.host);
            if (bit != g_bufmap.end()) sit->second.glid = bit->second.id;
        }
        if (sit == g_stream.end() || !sit->second.glid || !sit->second.stride) {
            route_fail("missing vertex stream"); return;
        }
        sb[ss].vb_id = sit->second.glid;
        sb[ss].stride = sit->second.stride;
        sb[ss].offset = (uint32_t)((int64_t)sit->second.offset +
                                   (int64_t)baseVertex * (int64_t)sit->second.stride);
    }
    bool prog_ok = true;
    uint32_t prog = active_program(&prog_ok);
    if (!prog_ok) return;
    int tex = prog ? 0 : texture_for_stage(0);
    if (!prog && !tex) { route_fail("draw texture 0"); return; }
    gles_render_bind_target(g_active_target);
    if (gles_render_draw_indexed_streams(g_index_gl, verts, startIndex * 2,
                                         decl.data(), (int)decl.size(), sb,
                                         (int)max_stream + 1, tex, prog, prim, &g_state) == 0) {
        g_gles_draws++; g_frame_draw_routed++;
    } else {
        g_gles_missing++;
        route_fail("active draw call");
    }
}

void summary() {
    if (g_logged) return;
    g_logged = 1;
    LOG("gles bridge: %llu frames, %llu draws, %llu textures, %llu/%llu shaders translated, %llu decls, %llu states (%d unknown)",
        (unsigned long long)g_frames, (unsigned long long)g_draws,
        (unsigned long long)g_textures, (unsigned long long)g_shaders_ok,
        (unsigned long long)g_shaders, (unsigned long long)g_decl_count,
        (unsigned long long)g_states, g_unknown_states);
    LOG("gles bridge: active GLES mirrored %llu draws (%llu skipped)%s",
        (unsigned long long)g_gles_draws, (unsigned long long)g_gles_missing,
        g_active_failed ? "; fell back to DXVK" : "");
    if (g_missing.empty()) LOG("gles bridge: stream supported by translator tables");
    else {
        LOG("gles bridge: %u feature(s) still need translation; DXVK fallback active",
            (unsigned)g_missing.size());
        int n = 0;
        for (const auto &s : g_missing) {
            LOG("gles bridge: missing %s", s.c_str());
            if (++n >= 12) { LOG("gles bridge: ... %u more", (unsigned)g_missing.size() - 12); break; }
        }
    }
}
} // namespace

extern "C" int gles_bridge_enabled(void) { return enabled(); }

extern "C" void gles_bridge_note(const char *method, CPU *c) {
    GlesCallLock lock;
    if (!enabled() || !method) return;
    if (gles_overlay_active()) return; /* touch overlay is mirrored by gles_overlay */
    if (g_active == 1 && !active_ready()) return;
    if (strstr(method, "DrawRectPatch") || strstr(method, "DrawTriPatch")) return; /* host DXVK returns invalidcall */
    if (strstr(method, "UpdateTexture")) {
        if (!active_ready()) return;
        void *src = com_host(ARG(1)), *dst = com_host(ARG(2));
        auto si = g_texmap.find(src), di = g_texmap.find(dst);
        if (si == g_texmap.end() || di == g_texmap.end() ||
            si->second.kind != 1 || di->second.kind != 1 ||
            si->second.w != di->second.w || si->second.h != di->second.h ||
            gles::is_compressed(si->second.fmt) || gles::is_compressed(di->second.fmt)) {
            route_fail("UpdateTexture resource"); return;
        }
        if (gles_render_copy_texture_rect(di->second.id, si->second.id,
                                          0, 0, (int32_t)si->second.w, (int32_t)si->second.h,
                                          0, 0, (int32_t)di->second.w, (int32_t)di->second.h,
                                          si->second.flip ? 1 : 0, di->second.flip ? 1 : 0) != 0)
            route_fail("UpdateTexture copy");
        return;
    }
    if (strstr(method, "UpdateSurface")) {
        if (!active_ready()) return;
        IDirect3DSurface9 *src = (IDirect3DSurface9 *)com_host(ARG(1));
        IDirect3DSurface9 *dst = (IDirect3DSurface9 *)com_host(ARG(3));
        int sid = 0, did = 0; uint32_t sw = 0, sh = 0, dw = 0, dh = 0, sf = 0, df = 0;
        bool sflip = false, dflip = false;
        if (!surface_tex_info(src, &sid, &sw, &sh, &sf, &sflip) ||
            !surface_tex_info(dst, &did, &dw, &dh, &df, &dflip)) {
            route_fail("UpdateSurface resource"); return;
        }
        int32_t sx0 = 0, sy0 = 0, sx1 = (int32_t)sw, sy1 = (int32_t)sh;
        int32_t dx0 = 0, dy0 = 0;
        uint32_t srp = ARG(2), dpp = ARG(4);
        if (srp && safe_ptr(srp, 16)) {
            sx0 = (int32_t)M32(srp); sy0 = (int32_t)M32(srp + 4);
            sx1 = (int32_t)M32(srp + 8); sy1 = (int32_t)M32(srp + 12);
        }
        if (dpp && safe_ptr(dpp, 8)) { dx0 = (int32_t)M32(dpp); dy0 = (int32_t)M32(dpp + 4); }
        int32_t dx1 = dx0 + (sx1 - sx0), dy1 = dy0 + (sy1 - sy0);
        if (gles_render_copy_texture_rect(did, sid, sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1,
                                          sflip ? 1 : 0, dflip ? 1 : 0) != 0)
            route_fail("UpdateSurface copy");
        return;
    }
    if (strstr(method, "GetRenderTargetData")) {
        if (!active_ready()) return;
        IDirect3DSurface9 *src = (IDirect3DSurface9 *)com_host(ARG(1));
        IDirect3DSurface9 *dst = (IDirect3DSurface9 *)com_host(ARG(2));
        int sid = 0, did = 0; uint32_t sw = 0, sh = 0, dw = 0, dh = 0, sf = 0, df = 0;
        bool sflip = true, dflip = false;
        bool have_src = surface_tex_info(src, &sid, &sw, &sh, &sf, &sflip);
        int tid = surface_target(src, true, &sw, &sh);
        if (tid < 0 || !surface_tex_info(dst, &did, &dw, &dh, &df, &dflip)) {
            route_fail("GetRenderTargetData surfaces"); return;
        }
        if (!have_src) sflip = true;
        if (dw != sw || dh != sh || (df != gles::D3DFMT_A8R8G8B8 && df != gles::D3DFMT_X8R8G8B8)) {
            route_fail("GetRenderTargetData format"); return;
        }
        std::vector<uint8_t> rgba((size_t)sw * sh * 4);
        if (gles_render_read_target(tid, rgba.data()) != 0) {
            route_fail("GetRenderTargetData read"); return;
        }
        std::vector<uint8_t> bgra((size_t)sw * sh * 4);
        for (uint32_t y = 0; y < sh; y++) {
            uint32_t sry = sflip ? (sh - 1 - y) : y;
            const uint8_t *srow = rgba.data() + (size_t)sry * sw * 4;
            uint8_t *drow = bgra.data() + (size_t)y * sw * 4;
            for (uint32_t x = 0; x < sw; x++) {
                drow[x * 4 + 0] = srow[x * 4 + 2];
                drow[x * 4 + 1] = srow[x * 4 + 1];
                drow[x * 4 + 2] = srow[x * 4 + 0];
                drow[x * 4 + 3] = df == gles::D3DFMT_X8R8G8B8 ? 0xFF : srow[x * 4 + 3];
            }
        }
        if (gles_render_upload_texture(did, df, dw, dh, bgra.data(), bgra.size()) != 0) {
            route_fail("GetRenderTargetData upload"); return;
        }
        auto sit = g_surf_tex.find(dst);
        if (sit != g_surf_tex.end()) sit->second.flip = false;
        else {
            for (auto &kv : g_texmap) if (kv.second.id == did) kv.second.flip = false;
        }
        return;
    }
    if (strstr(method, "StretchRect")) {
        if (!active_ready()) return;
        IDirect3DSurface9 *src = (IDirect3DSurface9 *)com_host(ARG(1));
        IDirect3DSurface9 *dst = (IDirect3DSurface9 *)com_host(ARG(3));
        uint32_t sw = 0, sh = 0, dw = 0, dh = 0;
        int sid = surface_target(src, true, &sw, &sh);
        int did = surface_target(dst, true, &dw, &dh);
        if (sid < 0 || did < 0) { route_fail("StretchRect surface"); return; }
        int32_t sx0 = 0, sy0 = 0, sx1 = (int32_t)sw, sy1 = (int32_t)sh;
        int32_t dx0 = 0, dy0 = 0, dx1 = (int32_t)dw, dy1 = (int32_t)dh;
        uint32_t srp = ARG(2), drp = ARG(4);
        if (srp && safe_ptr(srp, 16)) {
            sx0 = (int32_t)M32(srp); sy0 = (int32_t)M32(srp + 4);
            sx1 = (int32_t)M32(srp + 8); sy1 = (int32_t)M32(srp + 12);
        }
        if (drp && safe_ptr(drp, 16)) {
            dx0 = (int32_t)M32(drp); dy0 = (int32_t)M32(drp + 4);
            dx1 = (int32_t)M32(drp + 8); dy1 = (int32_t)M32(drp + 12);
        }
        int linear = ARG(5) != 1; /* D3DTEXF_POINT = 1 */
        bool mrt_dst = (did == g_rt_slots[0]);
        if (mrt_dst) gles_render_set_mrt_targets(did, nullptr);
        if (gles_render_blit_rect(sid, sx0, sy0, sx1, sy1, did, dx0, dy0, dx1, dy1, linear) != 0)
            route_fail("StretchRect blit");
        if (mrt_dst) sync_mrt_slots();
        return;
    }
    if (strstr(method, "ColorFill")) {
        if (!active_ready()) return;
        IDirect3DSurface9 *dst = (IDirect3DSurface9 *)com_host(ARG(1));
        uint32_t dw = 0, dh = 0;
        int did = surface_target(dst, true, &dw, &dh);
        if (did < 0) { route_fail("ColorFill surface"); return; }
        int32_t x0 = 0, y0 = 0, x1 = (int32_t)dw, y1 = (int32_t)dh;
        uint32_t rp = ARG(2);
        if (rp && safe_ptr(rp, 16)) {
            x0 = (int32_t)M32(rp); y0 = (int32_t)M32(rp + 4);
            x1 = (int32_t)M32(rp + 8); y1 = (int32_t)M32(rp + 12);
        }
        bool mrt_dst = (did == g_rt_slots[0]);
        if (mrt_dst) gles_render_set_mrt_targets(did, nullptr);
        if (gles_render_color_fill(did, x0, y0, x1, y1, ARG(3)) != 0)
            route_fail("ColorFill");
        if (mrt_dst) sync_mrt_slots();
        return;
    }
    if (strstr(method, "Present")) { gles_bridge_present(); return; }
    if (strstr(method, "DrawIndexedPrimitive") && !strstr(method, "DrawIndexedPrimitiveUP")) {
        g_draws++; g_frame_draw_expected++;
        bridge_draw_indexed(c);
        return;
    }
    if (strstr(method, "SetFVF")) {
        g_fvf = ARG(1);
        return;
    }
    if (strstr(method, "SetTransform")) {
        if (g_active == 1) apply_transform(ARG(1), ARG(2), &g_state);
        return;
    }
    if (strstr(method, "DrawPrimitiveUP")) {
        g_draws++; g_frame_draw_expected++;
        if (g_active != 1) return;
        const char *m = method;
        if (strstr(m, "DrawIndexedPrimitiveUP")) {
            uint32_t type = ARG(1), numVerts = ARG(3), primCount = ARG(4),
                     idxPtr = ARG(5), idxFmt = ARG(6), vtxPtr = ARG(7), stride = ARG(8);
            uint32_t verts = 0;
            std::vector<GlesVertexElement> decl; int fstride = 0;
            bool fvfok = fvf_to_gles(g_fvf, decl, &fstride);
            if (!prim_vertex_count(type, primCount, &verts) || idxFmt != 101 || !fvfok ||
                stride != (uint32_t)fstride || !safe_ptr(vtxPtr, numVerts * stride) ||
                !safe_ptr(idxPtr, verts * 2)) {
                char b[192];
                snprintf(b, sizeof b,
                         "DrawIndexedPrimitiveUP subset type=%u prim=%u verts=%u idxfmt=%u fvf=%x fvfok=%d fstride=%d stride=%u",
                         type, primCount, verts, idxFmt, g_fvf, fvfok ? 1 : 0, fstride, stride);
                route_fail(b);
                return;
            }
            if (gles_render_upload_buffer(900001, 0, MEM + vtxPtr, (size_t)numVerts * stride) != 0 ||
                gles_render_upload_buffer(900002, 1, MEM + idxPtr, (size_t)verts * 2) != 0) {
                route_fail("PrimitiveUP upload"); return;
            }
            bool prog_ok = true;
            uint32_t prog = active_program(&prog_ok);
            if (!prog_ok) return;
            int tex = prog ? 0 : texture_for_stage(0);
            if (!prog && !tex) { route_fail("PrimitiveUP texture"); return; }
            gles_render_bind_target(g_active_target);
            if (gles_render_draw_indexed(900001, 900002, verts, 0, decl.data(),
                                          (int)decl.size(), (int)stride, tex, prog, type, &g_state) == 0) {
                g_gles_draws++; g_frame_draw_routed++;
            }
            else { g_gles_missing++; route_fail("DrawIndexedPrimitiveUP draw"); }
            return;
        }
        uint32_t type = ARG(1), primCount = ARG(2), vtxPtr = ARG(3), stride = ARG(4);
        uint32_t verts = 0;
        std::vector<GlesVertexElement> decl; int fstride = 0;
        bool fvfok = fvf_to_gles(g_fvf, decl, &fstride);
        if (!prim_vertex_count(type, primCount, &verts) || !fvfok ||
            stride != (uint32_t)fstride || !safe_ptr(vtxPtr, verts * stride)) {
            char b[192];
            snprintf(b, sizeof b,
                     "DrawPrimitiveUP subset type=%u prim=%u verts=%u vtx=%x stride=%u fvf=%x fvfok=%d fstride=%d decl=%zu",
                     type, primCount, verts, vtxPtr, stride, g_fvf, fvfok ? 1 : 0, fstride, decl.size());
            route_fail(b);
            return;
        }
        if (gles_render_upload_buffer(900001, 0, MEM + vtxPtr, (size_t)verts * stride) != 0) {
            route_fail("DrawPrimitiveUP upload"); return;
        }
        bool prog_ok = true;
        uint32_t prog = active_program(&prog_ok);
        if (!prog_ok) return;
        int tex = prog ? 0 : texture_for_stage(0);
        if (!prog && !tex) { route_fail("PrimitiveUP texture"); return; }
        draw_active_arrays(900001, verts, decl, (int)stride, tex, prog, type);
        return;
    }
    if (strstr(method, "DrawPrimitive")) {
        g_draws++; g_frame_draw_expected++;
        if (g_active != 1) return;
        uint32_t type = ARG(1), startVertex = ARG(2), primCount = ARG(3), verts = 0;
        auto st = g_stream.find(0);
        if (st != g_stream.end() && !st->second.glid && st->second.host) {
            auto bit = g_bufmap.find(st->second.host);
            if (bit != g_bufmap.end()) st->second.glid = bit->second.id;
        }
        if (!prim_vertex_count(type, primCount, &verts) || st == g_stream.end() || !st->second.glid ||
            g_cur_decl_id == 0 || !verts) {
            route_fail("DrawPrimitive subset"); return;
        }
        auto dit = g_decl_elems.find(g_cur_decl_id);
        if (dit == g_decl_elems.end()) { route_fail("DrawPrimitive decl"); return; }
        std::vector<GlesVertexElement> decl = dit->second;
        uint32_t stride = st->second.stride;
        for (auto &el : decl) el.offset = (uint16_t)(el.offset + st->second.offset +
                                                      startVertex * stride);
        bool prog_ok = true;
        uint32_t prog = active_program(&prog_ok);
        if (!prog_ok) return;
        int tex = prog ? 0 : texture_for_stage(0);
        if (!prog && !tex) { route_fail("DrawPrimitive texture"); return; }
        draw_active_arrays(st->second.glid, verts, decl, (int)stride, tex, prog, type);
        return;
    }
    if (strstr(method, "Clear")) {
        if (g_active == 1) {
            gles_render_bind_target(g_active_target);
            uint32_t n = ARG(1), ptr = ARG(2);
            if (!n) {
                gles_render_clear_flags(ARG(4), ARG(3), ARGF(5), ARG(6));
                return;
            }
            if (!safe_ptr(ptr, n * 16)) { route_fail("clear rects pointer"); return; }
            uint32_t tw = 0, th = 0;
            if (gles_render_target_size(g_active_target, &tw, &th) != 0) {
                tw = g_fb_w; th = g_fb_h;
            }
            for (uint32_t i = 0; i < n; i++) {
                uint32_t p = ptr + i * 16;
                int32_t x1 = (int32_t)M32(p), y1 = (int32_t)M32(p + 4),
                        x2 = (int32_t)M32(p + 8), y2 = (int32_t)M32(p + 12);
                if (checkerboard_active() && g_active_target == 100) {
                    y1 /= 2;
                    y2 = (y2 + 1) / 2;
                    if (y2 <= y1) y2 = y1 + 1;
                }
                if (x1 < 0) x1 = 0;
                if (y1 < 0) y1 = 0;
                if (x2 > (int32_t)tw) x2 = (int32_t)tw;
                if (y2 > (int32_t)th) y2 = (int32_t)th;
                if (x2 <= x1 || y2 <= y1) continue;
                int32_t gy = (g_active_target == 100) ? (int32_t)th - y2 : y1;
                if (gles_render_clear_region(x1, gy, x2 - x1, y2 - y1, ARG(4), ARG(3),
                                             ARGF(5), ARG(6)) != 0) {
                    route_fail("clear region"); return;
                }
            }
        }
        return;
    }
    if (strstr(method, "SetRenderTarget")) {
        if (g_active != 1) return;
        uint32_t idx = ARG(1);
        if (idx > 3) { route_fail("render target index"); return; }
        IDirect3DSurface9 *surf = (IDirect3DSurface9 *)com_host(ARG(2));
        if (!surf) {
            if (idx == 0) { route_fail("null render target"); return; }
            g_rt_slots[idx] = -1;
            sync_mrt_slots();
            return;
        }
        uint32_t w = 0, h = 0;
        int tid = surface_target(surf, true, &w, &h);
        if (tid < 0) { route_fail("render target create"); return; }
        g_rt_slots[idx] = tid;
        if (idx == 0) g_active_target = tid;
        sync_mrt_slots();
        return;
    }
    if (strstr(method, "CreateTexture")) {
        note_texture(ARG(5));
        return;
    }
    if (strstr(method, "CreateVertexDeclaration")) {
        note_decl(ARG(1));
        return;
    }
    if (strstr(method, "CreateVertexShader")) {
        note_shader(ARG(1), false);
        return;
    }
    if (strstr(method, "CreatePixelShader")) {
        note_shader(ARG(1), true);
        return;
    }
    if (!g_state_ready) { gles_state::reset_state(&g_state); g_state_ready = true; }
    if (strstr(method, "SetVertexDeclaration")) {
        g_states++;
        void *host = com_host(ARG(1));
        auto it = g_declmap.find(host);
        g_cur_decl_id = it == g_declmap.end() ? 0 : it->second;
        return;
    }
    if (strstr(method, "SetStreamSourceFreq")) {
        /* D3D9 instancing flag (bits 30/31) is not translated yet; plain
         * divisors are a no-op for the single-instance path. Must be checked
         * before SetStreamSource because the names share a prefix. */
        if (ARG(2) & 0xC0000000u) { route_fail("SetStreamSourceFreq instancing"); return; }
        g_states++; return;
    }
    if (strstr(method, "SetStreamSource")) {
        g_states++;
        int s = (int)ARG(1);
        void *host = com_host(ARG(2));
        StreamInfo si;
        si.host = host;
        auto it = host ? g_bufmap.find(host) : g_bufmap.end();
        if (it != g_bufmap.end()) si.glid = it->second.id;
        si.offset = ARG(3); si.stride = ARG(4);
        g_stream[s] = si;
        return;
    }
    if (strstr(method, "SetIndices")) {
        g_states++;
        g_index_host = com_host(ARG(1));
        auto it = g_index_host ? g_bufmap.find(g_index_host) : g_bufmap.end();
        g_index_gl = it == g_bufmap.end() ? 0 : it->second.id;
        return;
    }
    if (strstr(method, "SetVertexShaderConstantF")) {
        uint32_t start = ARG(1), ptr = ARG(2), n = ARG(3);
        if (start < 256 && n && safe_ptr(ptr, n * 16)) {
            if (start + n > 256) n = 256 - start;
            for (uint32_t k = 0; k < n; k++)
                for (int j = 0; j < 4; j++)
                    g_vs_const[(start + k) * 4 + j] = MF32(ptr + k * 16 + (uint32_t)j * 4);
        }
        g_states++; return;
    }
    if (strstr(method, "SetPixelShaderConstantF")) {
        uint32_t start = ARG(1), ptr = ARG(2), n = ARG(3);
        if (start < 256 && n && safe_ptr(ptr, n * 16)) {
            if (start + n > 256) n = 256 - start;
            for (uint32_t k = 0; k < n; k++)
                for (int j = 0; j < 4; j++)
                    g_ps_const[(start + k) * 4 + j] = MF32(ptr + k * 16 + (uint32_t)j * 4);
        }
        g_states++; return;
    }
    if (strstr(method, "SetVertexShaderConstantI")) {
        uint32_t start = ARG(1), ptr = ARG(2), n = ARG(3);
        if (start < 16 && n && safe_ptr(ptr, n * 16)) {
            if (start + n > 16) n = 16 - start;
            for (uint32_t k = 0; k < n; k++)
                for (int j = 0; j < 4; j++)
                    g_vs_int[(start + k) * 4 + j] = (int32_t)M32(ptr + k * 16 + (uint32_t)j * 4);
        }
        g_states++; return;
    }
    if (strstr(method, "SetPixelShaderConstantI")) {
        uint32_t start = ARG(1), ptr = ARG(2), n = ARG(3);
        if (start < 16 && n && safe_ptr(ptr, n * 16)) {
            if (start + n > 16) n = 16 - start;
            for (uint32_t k = 0; k < n; k++)
                for (int j = 0; j < 4; j++)
                    g_ps_int[(start + k) * 4 + j] = (int32_t)M32(ptr + k * 16 + (uint32_t)j * 4);
        }
        g_states++; return;
    }
    if (strstr(method, "SetVertexShaderConstantB") || strstr(method, "SetPixelShaderConstantB")) {
        g_states++; return;
    }
    if (strstr(method, "SetViewport")) {
        uint32_t p = ARG(1);
        if (safe_ptr(p, 24)) {
            uint32_t x = M32(p), y = M32(p + 4), w = M32(p + 8), h = M32(p + 12);
            if (checkerboard_active() && g_active_target == 100) {
                y /= 2;
                h = h / 2 ? h / 2 : 1;
            }
            g_state.viewport[0] = (float)x;
            g_state.viewport[1] = (g_active_target == 100)
                ? (float)(g_fb_h > y + h ? g_fb_h - y - h : 0)
                : (float)y;
            g_state.viewport[2] = (float)w;
            g_state.viewport[3] = (float)h;
        }
        g_states++; return;
    }
    if (strstr(method, "SetScissorRect")) {
        uint32_t p = ARG(1);
        if (safe_ptr(p, 16)) {
            int32_t x1 = (int32_t)M32(p), y1 = (int32_t)M32(p + 4),
                    x2 = (int32_t)M32(p + 8), y2 = (int32_t)M32(p + 12);
            if (checkerboard_active() && g_active_target == 100) {
                y1 /= 2;
                y2 = (y2 + 1) / 2;
                if (y2 <= y1) y2 = y1 + 1;
            }
            uint32_t sh = g_fb_h;
            if (g_active_target != 100) gles_render_target_size(g_active_target, nullptr, &sh);
            g_state.scissor[0] = x1;
            g_state.scissor[1] = (g_active_target == 100)
                ? (int32_t)((int32_t)sh - y2) : y1;
            g_state.scissor[2] = x2 - x1;
            g_state.scissor[3] = y2 - y1;
        }
        g_states++; return;
    }
    if (strstr(method, "SetVertexShader")) {
        g_vs_host = com_host(ARG(1)); g_states++; return;
    }
    if (strstr(method, "SetPixelShader")) {
        g_ps_host = com_host(ARG(1)); g_states++; return;
    }
    if (strstr(method, "SetTexture") && !strstr(method, "SetTextureStageState")) {
        int stage = (int)ARG(1);
        g_bind_tex[stage] = com_host(ARG(2)); g_states++; return;
    }
    if (strstr(method, "SetRenderState")) {
        g_states++;
        if (!gles_state::apply_render_state(ARG(1), ARG(2), &g_state) &&
            !gles_state::render_state_is_shader_controlled(ARG(1))) {
            g_unknown_states++;
            char b[64]; snprintf(b, sizeof b, "render state %u", ARG(1)); missing(b);
        }
        return;
    }
    if (strstr(method, "SetSamplerState")) {
        g_states++;
        if (!gles_state::apply_sampler_state(ARG(2), ARG(3), &g_state)) {
            g_unknown_states++;
            char b[64]; snprintf(b, sizeof b, "sampler state %u", ARG(2)); missing(b);
        }
        return;
    }
    if (strstr(method, "SetVertexDeclaration") || strstr(method, "SetTexture") ||
        strstr(method, "SetTransform") || strstr(method, "SetStreamSource") ||
        strstr(method, "SetIndices") || strstr(method, "SetVertexShader") ||
        strstr(method, "SetPixelShader") || strstr(method, "SetRenderTarget"))
        g_states++;
    (void)c;
}

extern "C" void gles_bridge_present(void) {
    GlesCallLock lock;
    if (!enabled()) return;
    g_frames++;
    if (g_frames == 60 || g_frames == 300) summary();
}

extern "C" void gles_bridge_device(void *device, uint32_t w, uint32_t h, uint32_t fmt) {
    GlesCallLock lock;
    g_device = device;
    g_fg_have = false; g_fg_mci_bad = false; g_fg_w = 0;
    g_fg_prev.clear(); g_fg_cur.clear(); g_fg_out.clear();
    g_rt_slots[0] = 100; g_rt_slots[1] = g_rt_slots[2] = g_rt_slots[3] = -1;
    g_active_target = 100;
    g_fb_w = w ? w : 1280; g_fb_h = h ? h : 720; g_fb_fmt = fmt ? fmt : 22;
    if (!g_state_ready) { gles_state::reset_state(&g_state); g_state_ready = true; }
    g_state.width = g_fb_w; g_state.height = g_fb_h;
    g_state.viewport[2] = (float)g_fb_w; g_state.viewport[3] = (float)g_fb_h;
    if (g_present_sys) { g_present_sys->Release(); g_present_sys = nullptr; }
    if (g_present_rt) { g_present_rt->Release(); g_present_rt = nullptr; }
    if (g_present_tex) { g_present_tex->Release(); g_present_tex = nullptr; }
    if (active_ready()) gles_render_create_target(100, g_fb_w, g_fb_h, g_fb_fmt);
}

static void reset_frame_state(void) {
    g_frame_draw_expected = g_frame_draw_routed = 0;
    g_frame_failed = false;
}

static int copy_frame_to_d3d(void *device) {
    if (!enabled() || g_active != 1 || !device || !g_device) {
        reset_frame_state();
        return 0;
    }
    IDirect3DDevice9 *d = (IDirect3DDevice9 *)device;
    if (gles_backend_make_current() != 0) { route_fail("present context lost"); return 0; }
    std::vector<uint8_t> rgba((size_t)g_fb_w * g_fb_h * 4);
    if (gles_render_read_target(100, rgba.data()) != 0) { route_fail("present readback"); return 0; }
    if (!g_present_sys) {
        if (d->CreateOffscreenPlainSurface(g_fb_w, g_fb_h, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM,
                                           &g_present_sys, nullptr) != D3D_OK ||
            d->CreateTexture(g_fb_w, g_fb_h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8,
                             D3DPOOL_DEFAULT, &g_present_tex, nullptr) != D3D_OK ||
            g_present_tex->GetSurfaceLevel(0, &g_present_rt) != D3D_OK) {
            route_fail("present surfaces");
            return 0;
        }
    }
    D3DLOCKED_RECT lr;
    if (g_present_sys->LockRect(&lr, nullptr, 0) != D3D_OK) { route_fail("present lock"); return 0; }
    for (uint32_t y = 0; y < g_fb_h; y++) {
        uint8_t *dst = (uint8_t *)lr.pBits + (size_t)y * lr.Pitch;
        const uint8_t *src = rgba.data() + (size_t)(g_fb_h - 1 - y) * g_fb_w * 4;
        for (uint32_t x = 0; x < g_fb_w; x++) {
            dst[x * 4 + 0] = src[x * 4 + 2];
            dst[x * 4 + 1] = src[x * 4 + 1];
            dst[x * 4 + 2] = src[x * 4 + 0];
            dst[x * 4 + 3] = 0xFF;
        }
    }
    g_present_sys->UnlockRect();
    if (d->UpdateSurface(g_present_sys, nullptr, g_present_rt, nullptr) != D3D_OK) {
        route_fail("present upload"); return 0;
    }
    IDirect3DSurface9 *bb = nullptr;
    if (d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb) != D3D_OK) return 0;
    bool ok = d->StretchRect(g_present_rt, nullptr, bb, nullptr, D3DTEXF_NONE) == D3D_OK;
    bb->Release();
    if (!ok) route_fail("present blit");
    reset_frame_state();
    return ok ? 1 : 0;
}

static bool ensure_fg_targets(void) {
    if (g_fg_w == g_fb_w && g_fg_h == g_fb_h && g_fg_fmt == g_fb_fmt) {
        uint32_t w = 0, h = 0;
        if (gles_render_target_size(101, &w, &h) == 0 && w == g_fb_w && h == g_fb_h &&
            gles_render_target_size(102, &w, &h) == 0 && w == g_fb_w && h == g_fb_h)
            return true;
    }
    if (gles_render_create_target(101, g_fb_w, g_fb_h, g_fb_fmt) != 0 ||
        gles_render_create_target(102, g_fb_w, g_fb_h, g_fb_fmt) != 0) return false;
    gles_render_target_set_high_top(101, 1);
    gles_render_target_set_high_top(102, 1);
    g_fg_w = g_fb_w; g_fg_h = g_fb_h; g_fg_fmt = g_fb_fmt;
    g_fg_have = false; g_fg_mci_bad = false;
    g_fg_prev.clear(); g_fg_cur.clear(); g_fg_out.clear();
    return true;
}

static bool read_target_bgra_topdown(int tid, uint32_t w, uint32_t h, std::vector<uint8_t> &out) {
    std::vector<uint8_t> rgba((size_t)w * h * 4);
    if (gles_render_read_target(tid, rgba.data()) != 0) return false;
    out.resize((size_t)w * h * 4);
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *src = rgba.data() + (size_t)(h - 1 - y) * w * 4;
        uint8_t *dst = out.data() + (size_t)y * w * 4;
        for (uint32_t x = 0; x < w; x++) {
            dst[x * 4 + 0] = src[x * 4 + 2];
            dst[x * 4 + 1] = src[x * 4 + 1];
            dst[x * 4 + 2] = src[x * 4 + 0];
            dst[x * 4 + 3] = 0xFF;
        }
    }
    return true;
}

extern "C" int gles_bridge_prepare_frame(void *device) {
    GlesCallLock lock;
    g_frame_direct = false;
    if (!enabled() || g_active != 1 || !device || !g_device) {
        reset_frame_state();
        return 0;
    }
    if (g_frame_failed || g_frame_draw_routed != g_frame_draw_expected) {
        route_fail("frame draw coverage incomplete");
        reset_frame_state();
        return 0;
    }
    if (gles_backend_direct_available()) {
        if (gles_backend_make_current_window() != 0) {
            route_fail("direct present context lost");
            reset_frame_state();
            return 0;
        }
        if (frame_gen_active() && !ensure_fg_targets()) {
            route_fail("framegen GLES targets");
            reset_frame_state();
            return 0;
        }
        gles_overlay_reset_frame();
        if (!g_direct_logged) {
            g_direct_logged = 1;
            LOG("gles bridge: direct GLES window presentation active (eglSwapBuffers)");
        }
        g_frame_direct = true;
        return 1;
    }
    return copy_frame_to_d3d(device) ? 2 : 0;
}

extern "C" int gles_bridge_finish_present(int mode) {
    GlesCallLock lock;
    if (mode != 1 || !g_frame_direct) return 0;
    if (gles_backend_make_current_window() != 0) return 0;
    bool ok = true;
    int check = checkerboard_active() ? 1 : 0;
    uint32_t ov = (uint32_t)gles_overlay_texture();
    if (!frame_gen_active()) {
        if (gles_render_present_composite(100, -1, 0.0f, -1, check, ov) != 0 ||
            gles_backend_swap_buffers() != 0)
            ok = false;
    } else {
        int mult = frame_gen_multiplier();
        int modefg = frame_gen_mode();
        if (mult < 2 || !ensure_fg_targets()) {
            ok = false;
        } else if (!g_fg_have) {
            if (gles_render_copy_target(101, 100) != 0) ok = false;
            if (ok && modefg >= 4) {
                if (read_target_bgra_topdown(100, g_fb_w, g_fb_h, g_fg_cur))
                    g_fg_prev.swap(g_fg_cur);
                else
                    g_fg_mci_bad = true;
            }
            if (ok && (gles_render_present_composite(100, -1, 0.0f, -1, check, ov) != 0 ||
                       gles_backend_swap_buffers() != 0))
                ok = false;
            if (ok) g_fg_have = true;
        } else {
            bool use_mci = modefg >= 4 && !g_fg_mci_bad && !check &&
                           g_fg_prev.size() == (size_t)g_fb_w * g_fb_h * 4;
            if (use_mci) {
                if (!read_target_bgra_topdown(100, g_fb_w, g_fb_h, g_fg_cur)) {
                    use_mci = false;
                } else {
                    g_fg_out.resize(g_fg_prev.size());
                    for (int k = 1; k < mult && ok; k++) {
                        float u = (float)k / (float)mult;
                        frame_gen_mci_compute(g_fg_prev.data(), (int)(g_fb_w * 4),
                                              g_fg_cur.data(), (int)(g_fb_w * 4),
                                              g_fg_out.data(), (int)(g_fb_w * 4),
                                              (int)g_fb_w, (int)g_fb_h, u, 0);
                        if (gles_render_upload_target_bgra_high_top(102, g_fg_out.data(),
                                                                    g_fb_w, g_fb_h) != 0 ||
                            gles_render_present_composite(100, -1, 0.0f, 102, check, ov) != 0 ||
                            gles_backend_swap_buffers() != 0)
                            ok = false;
                    }
                }
            }
            if (ok && !use_mci) {
                for (int k = 1; k < mult && ok; k++) {
                    float t = 1.0f - (float)k / (float)mult;
                    if (gles_render_present_composite(100, 101, t, -1, check, ov) != 0 ||
                        gles_backend_swap_buffers() != 0)
                        ok = false;
                }
            }
            if (ok && (gles_render_present_composite(100, -1, 0.0f, -1, check, ov) != 0 ||
                       gles_backend_swap_buffers() != 0))
                ok = false;
            if (ok) {
                if (gles_render_copy_target(101, 100) != 0) ok = false;
                if (use_mci) g_fg_prev.swap(g_fg_cur);
            }
        }
    }
    g_frame_direct = false;
    reset_frame_state();
    gles_backend_release_window_current();
    if (!ok) {
        route_fail("direct present composite");
        return 0;
    }
    return 1;
}

extern "C" int gles_bridge_direct_presenting(void) {
    return g_frame_direct ? 1 : 0;
}

extern "C" void gles_bridge_created(int kind, void *host, void *data) {
    GlesCallLock lock;
    bridge_created(kind, host, data);
}
extern "C" void gles_bridge_texture(void *host, uint32_t w, uint32_t h, uint32_t fmt,
                                    uint32_t pool, uint32_t levels) {    GlesCallLock lock;

    bridge_texture(host, w, h, fmt, pool, levels);
}
extern "C" void gles_bridge_texture_upload(void *host, uint32_t sub, const uint8_t *data,
                                           size_t size) {    GlesCallLock lock;

    bridge_texture_upload(host, sub, data, size);
}
extern "C" void gles_bridge_buffer(void *host, uint32_t size, int index) {
    GlesCallLock lock;
    bridge_buffer(host, size, index);
}
extern "C" void gles_bridge_buffer_upload(void *host, const uint8_t *data, size_t size) {
    GlesCallLock lock;
    bridge_buffer_upload(host, data, size);
}
extern "C" void gles_bridge_texture_lock(void *host, uint32_t sub, int32_t x, int32_t y,
                                         uint32_t w, uint32_t h, uint32_t pitch) {    GlesCallLock lock;

    if (!enabled() || !host) return;
    g_lockinfo[{host, sub}] = LockInfo{x, y, w, h, pitch, true};
}

extern "C" void gles_bridge_surface_created(void *host, uint32_t w, uint32_t h, uint32_t fmt, int kind) {
    GlesCallLock lock;
    bridge_surface_created(host, w, h, fmt, kind);
}
extern "C" void gles_bridge_cube_texture(void *host, uint32_t edge, uint32_t fmt) {
    GlesCallLock lock;
    bridge_cube_texture(host, edge, fmt);
}
extern "C" void gles_bridge_volume_texture(void *host, uint32_t w, uint32_t h, uint32_t depth, uint32_t fmt) {
    GlesCallLock lock;
    bridge_volume_texture(host, w, h, depth, fmt);
}
extern "C" void gles_bridge_surface_owner(void *surf, void *tex, uint32_t sub) {
    GlesCallLock lock;
    if (!enabled() || !surf || !tex) return;
    g_surf_owner[surf] = SurfOwner{tex, sub};
}
extern "C" void gles_bridge_surface_lock(void *surf, int32_t x, int32_t y, uint32_t w, uint32_t h,
                                         uint32_t pitch) {    GlesCallLock lock;

    if (!enabled() || !surf) return;
    g_lockinfo[{surf, 0}] = LockInfo{x, y, w, h, pitch, true, 0, 0};
    if (!g_surf_tex.count(surf) && !g_surf_owner.count(surf)) {
        IDirect3DSurface9 *s = (IDirect3DSurface9 *)surf;
        IDirect3DTexture9 *tex = nullptr;
        if (s->GetContainer(__uuidof(IDirect3DTexture9), (void **)&tex) == D3D_OK && tex) {
            if (g_texmap.count(tex)) g_surf_owner[surf] = SurfOwner{tex, 0};
            tex->Release();
        }
    }
}
extern "C" void gles_bridge_volume_lock(void *host, uint32_t sub, int32_t x, int32_t y, int32_t z,
                                        uint32_t w, uint32_t h, uint32_t depth,
                                        uint32_t row_pitch, uint32_t slice_pitch) {    GlesCallLock lock;

    if (!enabled() || !host) return;
    g_lockinfo[{host, sub}] = LockInfo{x, y, w, h, row_pitch, true, slice_pitch, depth, z};
}

extern "C" void gles_bridge_buffer_readback(void *host, const uint8_t *data, size_t size) {
    GlesCallLock lock;
    if (!enabled() || !host) return;
    if (!active_ready()) return;
    if (!data || !size) { route_fail("buffer readback missing"); return; }
    auto it = g_bufmap.find(host);
    if (it == g_bufmap.end()) {
        int id = g_next_buf++;
        it = g_bufmap.insert({host, BufMeta{id, (uint32_t)size, 0}}).first;
    }
    if (gles_render_upload_buffer(it->second.id, it->second.index, data, size) != 0)
        route_fail("buffer readback upload");
}
