// Optional experimental frame generation: presents 2x or 3x images per game
// frame. Modes 2/3 use a GPU crossfade quad; modes 4/5 add block-based motion
// compensated interpolation (CPU readback, for testing on small resolutions).
// Off unless port/save/framegen.txt is 2, 3, 4 or 5.
#include "d3d9_bridge.h"
#include <SDL2/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <vector>
#include <unistd.h>

extern char g_save_dir[1024];

namespace {
struct Vtx { float x, y, z, rhw; uint32_t color; float u, v; };

int g_mult = -1;
int g_mode;  // file value: 2/3 crossfade, 4/5 motion compensated
IDirect3DDevice9 *g_dev;
IDirect3DTexture9 *g_prev_tex, *g_scratch_tex, *g_out_tex;
IDirect3DSurface9 *g_prev_surf, *g_scratch_surf, *g_out_surf;
IDirect3DSurface9 *g_sys_prev, *g_sys_cur, *g_sys_out;
bool g_mci_ok;
UINT g_w, g_h;
D3DFORMAT g_fmt;
IDirect3DStateBlock9 *g_sb;
bool g_failed;
bool g_have_frame;

int mult() {
    if (g_mult < 0) {
        char path[1100];
        snprintf(path, sizeof path, "%s/framegen.txt", g_save_dir);
        FILE *f = fopen(path, "r");
        g_mult = 0;
        if (f) {
            int v = 0;
            if (fscanf(f, "%d", &v) == 1 && v >= 2 && v <= 5) {
                g_mode = v;
                g_mult = v <= 3 ? v : (v - 2);
            }
            fclose(f);
        }
        if (g_mult) LOG("framegen: %dx %s enabled", g_mult,
                        g_mode >= 4 ? "motion-compensated" : "crossfade");
    }
    return g_mult;
}

void release_frames() {
    if (g_prev_surf) { g_prev_surf->Release(); g_prev_surf = nullptr; }
    if (g_scratch_surf) { g_scratch_surf->Release(); g_scratch_surf = nullptr; }
    if (g_out_surf) { g_out_surf->Release(); g_out_surf = nullptr; }
    if (g_prev_tex) { g_prev_tex->Release(); g_prev_tex = nullptr; }
    if (g_scratch_tex) { g_scratch_tex->Release(); g_scratch_tex = nullptr; }
    if (g_out_tex) { g_out_tex->Release(); g_out_tex = nullptr; }
    if (g_sys_prev) { g_sys_prev->Release(); g_sys_prev = nullptr; }
    if (g_sys_cur) { g_sys_cur->Release(); g_sys_cur = nullptr; }
    if (g_sys_out) { g_sys_out->Release(); g_sys_out = nullptr; }
    if (g_sb) { g_sb->Release(); g_sb = nullptr; }
    g_dev = nullptr;
    g_w = g_h = 0;
    g_have_frame = false;
    g_mci_ok = false;
}

bool fmt32(D3DFORMAT f) {
    return f == D3DFMT_X8R8G8B8 || f == D3DFMT_A8R8G8B8 || f == D3DFMT_A8B8G8R8 ||
           f == D3DFMT_X8B8G8R8;
}

void ensure_mci(IDirect3DDevice9 *d, UINT w, UINT h, D3DFORMAT fmt) {
    g_mci_ok = false;
    if (!fmt32(fmt)) { LOG("framegen: MCI needs a 32-bit back buffer"); return; }
    if (d->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, fmt, D3DPOOL_DEFAULT,
                         &g_out_tex, nullptr) != D3D_OK ||
        g_out_tex->GetSurfaceLevel(0, &g_out_surf) != D3D_OK ||
        d->CreateOffscreenPlainSurface(w, h, fmt, D3DPOOL_SYSTEMMEM, &g_sys_prev, nullptr) != D3D_OK ||
        d->CreateOffscreenPlainSurface(w, h, fmt, D3DPOOL_SYSTEMMEM, &g_sys_cur, nullptr) != D3D_OK ||
        d->CreateOffscreenPlainSurface(w, h, fmt, D3DPOOL_SYSTEMMEM, &g_sys_out, nullptr) != D3D_OK) {
        LOG("framegen: cannot create MCI surfaces");
        return;
    }
    g_mci_ok = true;
}

bool ensure(IDirect3DDevice9 *d, UINT w, UINT h, D3DFORMAT fmt) {
    if (g_failed) return false;
    if (g_dev != d || g_w != w || g_h != h || g_fmt != fmt) {
        release_frames();
        HRESULT a = d->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, fmt,
                                     D3DPOOL_DEFAULT, &g_prev_tex, nullptr);
        HRESULT b = a == D3D_OK ? d->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, fmt,
                                                   D3DPOOL_DEFAULT, &g_scratch_tex, nullptr)
                                : a;
        if (a != D3D_OK || b != D3D_OK ||
            g_prev_tex->GetSurfaceLevel(0, &g_prev_surf) != D3D_OK ||
            g_scratch_tex->GetSurfaceLevel(0, &g_scratch_surf) != D3D_OK) {
            LOG("framegen: cannot create render targets (%08x/%08x)", (unsigned)a, (unsigned)b);
            release_frames();
            g_failed = true;
            return false;
        }
        g_dev = d;
        g_w = w; g_h = h; g_fmt = fmt;
        LOG("framegen: targets %ux%u fmt %u", w, h, (unsigned)fmt);
        if (g_mode >= 4) ensure_mci(d, w, h, fmt);
    }
    return true;
}

inline uint8_t luma(uint32_t p) {
    return (uint8_t)(((p >> 16) & 0xFF) * 2 + ((p >> 8) & 0xFF) * 5 + (p & 0xFF)) >> 3;
}

/* Block-motion interpolation of prev and cur into out at progress u (0..1).
 * 16x16 blocks, a 5x5 search around zero, sampled every second pixel. */
void mci_core(const uint8_t *pb, int pp, const uint8_t *cb, int cp,
              uint8_t *ob, int op, int w, int h, float u, bool first) {
    const int bw = (w + 15) / 16, bh = (h + 15) / 16;
    std::vector<int8_t> mvx((size_t)bw * bh, 0), mvy((size_t)bw * bh, 0);
    auto px = [](const uint8_t *b, int pitch, int x, int y) -> uint32_t {
        return *(const uint32_t *)(b + (size_t)y * pitch + (size_t)x * 4);
    };
    if (!first) {
        for (int by = 0; by < bh; by++) {
            for (int bx = 0; bx < bw; bx++) {
                int x0 = bx * 16, y0 = by * 16;
                int best = 0x7FFFFFFF, bdx = 0, bdy = 0;
                for (int dy = -8; dy <= 8; dy += 4) {
                    for (int dx = -8; dx <= 8; dx += 4) {
                        int sad = 0, n = 0;
                        for (int y = 0; y < 16 && y0 + y < h; y += 2) {
                            for (int x = 0; x < 16 && x0 + x < w; x += 2) {
                                int px0 = x0 + x, py0 = y0 + y;
                                int px1 = px0 + dx, py1 = py0 + dy;
                                if (px1 < 0 || py1 < 0 || px1 >= w || py1 >= h) { sad += 255; n++; continue; }
                                uint8_t a = luma(px(cb, cp, px0, py0));
                                uint8_t b = luma(px(pb, pp, px1, py1));
                                sad += a > b ? a - b : b - a;
                                n++;
                            }
                        }
                        if (n && sad < best) { best = sad; bdx = dx; bdy = dy; }
                    }
                }
                size_t idx = (size_t)by * bw + bx;
                mvx[idx] = (int8_t)-bdx;
                mvy[idx] = (int8_t)-bdy;
            }
        }
    }
    auto sample = [&](const uint8_t *b, int pitch, int x, int y) -> uint32_t {
        if (x < 0) x = 0; else if (x >= w) x = w - 1;
        if (y < 0) y = 0; else if (y >= h) y = h - 1;
        return px(b, pitch, x, y);
    };
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint32_t pv, cv;
            if (first) {
                pv = cv = px(cb, cp, x, y);
            } else {
                size_t bi = (size_t)(y / 16) * bw + (x / 16);
                float vx = mvx[bi], vy = mvy[bi];
                int xp = (int)lrintf(x - u * vx), yp = (int)lrintf(y - u * vy);
                int xc = (int)lrintf(x + (1.0f - u) * vx), yc = (int)lrintf(y + (1.0f - u) * vy);
                pv = sample(pb, pp, xp, yp);
                cv = sample(cb, cp, xc, yc);
            }
            uint32_t r = (uint32_t)(((pv >> 16) & 0xFF) * (1 - u) + ((cv >> 16) & 0xFF) * u);
            uint32_t g = (uint32_t)(((pv >> 8) & 0xFF) * (1 - u) + ((cv >> 8) & 0xFF) * u);
            uint32_t b = (uint32_t)((pv & 0xFF) * (1 - u) + (cv & 0xFF) * u);
            uint32_t out = 0xFF000000u | ((r & 0xFF) << 16) | ((g & 0xFF) << 8) | (b & 0xFF);
            *(uint32_t *)(ob + (size_t)y * op + (size_t)x * 4) = out;
        }
    }
}

bool mci_frame(IDirect3DDevice9 *d, float u, int w, int h, bool first) {
    if (!g_mci_ok) return false;
    D3DLOCKED_RECT lp, lc, lo;
    RECT all = {0, 0, w, h};
    if (FAILED(g_sys_prev->LockRect(&lp, &all, D3DLOCK_READONLY))) return false;
    if (FAILED(g_sys_cur->LockRect(&lc, &all, D3DLOCK_READONLY))) { g_sys_prev->UnlockRect(); return false; }
    if (FAILED(g_sys_out->LockRect(&lo, &all, 0))) {
        g_sys_prev->UnlockRect(); g_sys_cur->UnlockRect(); return false;
    }
    mci_core((const uint8_t *)lp.pBits, lp.Pitch, (const uint8_t *)lc.pBits, lc.Pitch,
             (uint8_t *)lo.pBits, lo.Pitch, w, h, u, first);
    g_sys_prev->UnlockRect(); g_sys_cur->UnlockRect(); g_sys_out->UnlockRect();
    (void)d;
    return true;
}

void draw_prev(IDirect3DDevice9 *d, IDirect3DTexture9 *tex, float alpha, UINT w, UINT h) {
    if (!g_sb) d->CreateStateBlock(D3DSBT_ALL, &g_sb);
    if (!g_sb) return;
    g_sb->Capture();
    IDirect3DSurface9 *old = nullptr;
    d->GetRenderTarget(0, &old);
    IDirect3DSurface9 *bb = nullptr;
    if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return;
    d->SetRenderTarget(0, bb);
    D3DVIEWPORT9 vp = {0, 0, w, h, 0, 1};
    d->SetViewport(&vp);
    d->BeginScene();
    d->SetVertexShader(nullptr);
    d->SetPixelShader(nullptr);
    d->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    d->SetTexture(0, tex);
    for (int s = 1; s < 8; s++) d->SetTexture(s, nullptr);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetRenderState(D3DRS_FOGENABLE, FALSE);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    d->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    d->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    d->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    d->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    d->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    d->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    uint32_t c = ((uint32_t)(alpha < 0 ? 0 : alpha > 1 ? 255 : (int)(alpha * 255 + 0.5f)) << 24) |
                 0x00FFFFFFu;
    float fw = (float)w, fh = (float)h;
    Vtx q[6] = {
        {0, 0, 0, 1, c, 0, 0}, {fw, 0, 0, 1, c, 1, 0}, {0, fh, 0, 1, c, 0, 1},
        {0, fh, 0, 1, c, 0, 1}, {fw, 0, 0, 1, c, 1, 0}, {fw, fh, 0, 1, c, 1, 1},
    };
    d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, q, sizeof(Vtx));
    d->EndScene();
    d->SetRenderTarget(0, old);
    if (old) old->Release();
    bb->Release();
    g_sb->Apply();
}
} // namespace

extern "C" void frame_gen_mci_compute(const uint8_t *pb, int pp, const uint8_t *cb, int cp,
                                      uint8_t *ob, int op, int w, int h, float u, int first) {
    mci_core(pb, pp, cb, cp, ob, op, w, h, u, first != 0);
}

extern "C" int frame_gen_multiplier(void) { return mult(); }
extern "C" int frame_gen_mode(void) { return g_mode; }

extern "C" void frame_gen_reset(void) {
    release_frames();
    g_failed = false;
}

extern "C" bool frame_gen_active(void) { return mult() >= 2; }

extern "C" HRESULT frame_gen_present(IDirect3DDevice9 *d, const RECT *src, const RECT *dst,
                                     const RECT *dirty, HWND hwnd, const RGNDATA *rgndata,
                                     DWORD flags) {
    (void)hwnd;
    if (mult() < 2) return d->Present(src, dst, nullptr, rgndata);
    IDirect3DSurface9 *bb = nullptr;
    if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) {
        return d->Present(src, dst, nullptr, rgndata);
    }
    D3DSURFACE_DESC desc;
    bb->GetDesc(&desc);
    if (!ensure(d, desc.Width, desc.Height, desc.Format)) {
        bb->Release();
        return d->Present(src, dst, nullptr, rgndata);
    }
    HRESULT hr = D3D_OK;
    /* Save the current frame so we can restore it between blended presents. */
    hr = d->StretchRect(bb, nullptr, g_scratch_surf, nullptr, D3DTEXF_NONE);
    if (FAILED(hr)) {
        LOG("framegen: StretchRect capture failed %08x; off", (unsigned)hr);
        g_failed = true;
        bb->Release();
        return d->Present(src, dst, nullptr, rgndata);
    }
    if (!g_have_frame) {
        d->StretchRect(bb, nullptr, g_prev_surf, nullptr, D3DTEXF_NONE);
        if (g_mode >= 4 && g_mci_ok && g_sys_cur) {
            if (FAILED(d->GetRenderTargetData(g_scratch_surf, g_sys_cur))) g_mci_ok = false;
            else std::swap(g_sys_prev, g_sys_cur);
        }
        hr = d->Present(src, dst, nullptr, rgndata);
        g_have_frame = true;
        bb->Release();
        return hr;
    }
    int m = mult();
    if (g_mode >= 4) {
        if (g_mci_ok) {
            if (FAILED(d->GetRenderTargetData(g_scratch_surf, g_sys_cur))) {
                LOG("framegen: MCI readback failed; using crossfade");
                g_mci_ok = false;
            }
        }
        if (g_mci_ok) {
            for (int k = 1; k < m; k++) {
                float u = (float)k / (float)m;
                if (mci_frame(d, u, (int)g_w, (int)g_h, false) &&
                    SUCCEEDED(d->UpdateSurface(g_sys_out, nullptr, g_out_surf, nullptr))) {
                    d->StretchRect(g_out_surf, nullptr, bb, nullptr, D3DTEXF_NONE);
                } else {
                    d->StretchRect(g_scratch_surf, nullptr, bb, nullptr, D3DTEXF_NONE);
                    draw_prev(d, g_prev_tex, 1.0f - u, g_w, g_h);
                }
                hr = d->Present(src, dst, nullptr, rgndata);
            }
            d->StretchRect(g_scratch_surf, nullptr, bb, nullptr, D3DTEXF_NONE);
            hr = d->Present(src, dst, nullptr, rgndata);
            std::swap(g_prev_tex, g_scratch_tex);
            std::swap(g_prev_surf, g_scratch_surf);
            if (g_sys_prev && g_sys_cur) std::swap(g_sys_prev, g_sys_cur);
            bb->Release();
            return hr;
        }
    }
    for (int k = 1; k < m; k++) {
        d->StretchRect(g_scratch_surf, nullptr, bb, nullptr, D3DTEXF_NONE);
        float t = 1.0f - (float)k / (float)m;
        draw_prev(d, g_prev_tex, t, g_w, g_h);
        hr = d->Present(src, dst, nullptr, rgndata);
    }
    d->StretchRect(g_scratch_surf, nullptr, bb, nullptr, D3DTEXF_NONE);
    hr = d->Present(src, dst, nullptr, rgndata);
    std::swap(g_prev_tex, g_scratch_tex);
    std::swap(g_prev_surf, g_scratch_surf);
    bb->Release();
    return hr;
}
