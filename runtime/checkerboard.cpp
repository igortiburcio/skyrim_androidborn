// Experimental checkerboard presentation pass: keeps even scanlines and
// reconstructs odd scanlines from their even neighbours (vertical half-res
// reconstruction), leaving the engine's own render path untouched. Off by
// default; enabled when save/checkerboard.txt exists.
#include "d3d9_bridge.h"
#include "checker.h"
#include <cstdio>
#include <cstring>
#include <unistd.h>

extern char g_save_dir[1024];

namespace {
int g_on = -1;
IDirect3DDevice9 *g_dev;
IDirect3DTexture9 *g_tex;
IDirect3DSurface9 *g_surf, *g_sys;
UINT g_w, g_h;
D3DFORMAT g_fmt;
bool g_failed;
bool g_viewport_scaled;
D3DVIEWPORT9 g_guest_vp;
RECT g_guest_sc;
bool g_have_vp, g_have_sc;

bool active() {
    if (g_on < 0) {
        char path[1100];
        snprintf(path, sizeof path, "%s/checkerboard.txt", g_save_dir);
        g_on = access(path, F_OK) == 0;
        if (g_on) LOG("checkerboard: per-line reconstruction on");
    }
    return g_on != 0 && !g_failed;
}

void release() {
    if (g_surf) { g_surf->Release(); g_surf = nullptr; }
    if (g_tex) { g_tex->Release(); g_tex = nullptr; }
    if (g_sys) { g_sys->Release(); g_sys = nullptr; }
    g_dev = nullptr; g_w = g_h = 0;
}

bool is_backbuffer(IDirect3DDevice9 *d) {
    IDirect3DSurface9 *rt = nullptr, *bb = nullptr;
    d->GetRenderTarget(0, &rt);
    d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb);
    bool eq = rt && bb && rt == bb;
    if (rt) rt->Release();
    if (bb) bb->Release();
    return eq;
}

bool ensure(IDirect3DDevice9 *d, UINT w, UINT h, D3DFORMAT fmt) {
    if (g_dev == d && g_w == w && g_h == h && g_fmt == fmt && g_tex && g_sys) return true;
    release();
    if (d->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, fmt, D3DPOOL_DEFAULT,
                         &g_tex, nullptr) != D3D_OK ||
        g_tex->GetSurfaceLevel(0, &g_surf) != D3D_OK ||
        d->CreateOffscreenPlainSurface(w, h, fmt, D3DPOOL_SYSTEMMEM, &g_sys, nullptr) != D3D_OK) {
        LOG("checkerboard: cannot create surfaces");
        release();
        g_failed = true;
        return false;
    }
    g_dev = d; g_w = w; g_h = h; g_fmt = fmt;
    return true;
}
} // namespace

bool checkerboard_apply(IDirect3DDevice9 *d) {
    if (!active()) return false;
    IDirect3DSurface9 *bb = nullptr;
    if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return false;
    D3DSURFACE_DESC desc;
    bb->GetDesc(&desc);
    if ((desc.Format != D3DFMT_X8R8G8B8 && desc.Format != D3DFMT_A8R8G8B8) ||
        !ensure(d, desc.Width, desc.Height, desc.Format)) {
        bb->Release();
        return false;
    }
    HRESULT hr = d->StretchRect(bb, nullptr, g_surf, nullptr, D3DTEXF_NONE);
    if (SUCCEEDED(hr)) hr = d->GetRenderTargetData(g_surf, g_sys);
    D3DLOCKED_RECT lr;
    if (SUCCEEDED(hr)) hr = g_sys->LockRect(&lr, nullptr, 0);
    if (SUCCEEDED(hr)) {
        uint8_t *bits = (uint8_t *)lr.pBits;
        int pitch = lr.Pitch;
        if (g_viewport_scaled) {
            /* The game rendered at half viewport height into the top half;
             * rebuild the full frame with vertical bilinear reconstruction. */
            UINT half = desc.Height / 2;
            if (half < 1) half = 1;
            for (int y = (int)desc.Height - 1; y >= 0; y--) {
                int s = y / 2;
                if (s >= (int)half) s = (int)half - 1;
                const uint8_t *r0 = bits + (size_t)s * pitch;
                uint8_t *dst = bits + (size_t)y * pitch;
                if ((y & 1) == 0) {
                    memcpy(dst, r0, (size_t)desc.Width * 4);
                } else {
                    int s2 = s + 1 < (int)half ? s + 1 : s;
                    const uint8_t *r1 = bits + (size_t)s2 * pitch;
                    for (UINT i = 0; i < desc.Width * 4; i++)
                        dst[i] = (uint8_t)(((int)r0[i] + (int)r1[i] + 1) >> 1);
                }
            }
        } else {
            for (UINT y = 1; y < desc.Height; y += 2) {
                const uint8_t *above = bits + (size_t)(y - 1) * pitch;
                UINT by = y + 1 < desc.Height ? y + 1 : y - 1;
                const uint8_t *below = bits + (size_t)by * pitch;
                uint8_t *dst = bits + (size_t)y * pitch;
                checker::reconstruct_row(dst, above, below, (int)desc.Width, 4, pitch);
            }
        }
        g_sys->UnlockRect();
        hr = d->UpdateSurface(g_sys, nullptr, g_surf, nullptr);
    }
    if (SUCCEEDED(hr)) hr = d->StretchRect(g_surf, nullptr, bb, nullptr, D3DTEXF_NONE);
    if (FAILED(hr)) {
        LOG("checkerboard: pass failed %08x; off", (unsigned)hr);
        g_failed = true;
        bb->Release();
        return false;
    }
    bb->Release();
    return true;
}

void checkerboard_reset(void) {
    release();
    g_failed = false;
    g_viewport_scaled = false;
    g_have_vp = g_have_sc = false;
}

bool checkerboard_active(void) { return active(); }

// Viewport/scissor hooks called by the hand-written bridge methods.
bool checkerboard_scale_viewport(IDirect3DDevice9 *d, const D3DVIEWPORT9 *in, D3DVIEWPORT9 *out) {
    if (!active() || !in || !is_backbuffer(d)) return false;
    g_guest_vp = *in; g_have_vp = true;
    *out = *in;
    out->Y = in->Y / 2;
    out->Height = in->Height / 2 > 0 ? in->Height / 2 : 1;
    g_viewport_scaled = true;
    return true;
}
bool checkerboard_restore_viewport(IDirect3DDevice9 *d, D3DVIEWPORT9 *out) {
    if (!active() || !g_viewport_scaled || !out) return false;
    if (!is_backbuffer(d)) return false;
    if (g_have_vp) { *out = g_guest_vp; return true; }
    return false;
}
bool checkerboard_scale_scissor(IDirect3DDevice9 *d, const RECT *in, RECT *out) {
    if (!active() || !in || !is_backbuffer(d)) return false;
    g_guest_sc = *in; g_have_sc = true;
    *out = *in;
    out->top = in->top / 2;
    out->bottom = (in->bottom + 1) / 2;
    if (out->bottom <= out->top) out->bottom = out->top + 1;
    return true;
}
bool checkerboard_restore_scissor(IDirect3DDevice9 *d, RECT *out) {
    if (!active() || !g_viewport_scaled || !out) return false;
    if (!is_backbuffer(d)) return false;
    if (g_have_sc) { *out = g_guest_sc; return true; }
    return false;
}
unsigned checkerboard_scale_clear_rects(IDirect3DDevice9 *d, const D3DRECT *in, unsigned n,
                                        D3DRECT *out, unsigned cap) {
    if (!active() || !in || !out || !is_backbuffer(d)) return 0;
    unsigned k = n < cap ? n : cap;
    for (unsigned i = 0; i < k; i++) {
        out[i] = in[i];
        out[i].y1 = in[i].y1 / 2;
        out[i].y2 = (in[i].y2 + 1) / 2;
        if (out[i].y2 <= out[i].y1) out[i].y2 = out[i].y1 + 1;
    }
    return k;
}
