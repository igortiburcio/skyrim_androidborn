// D3D9 state -> GlesState translation (pure, tested on the host).
#pragma once
#include "gles_render.h"
#include <stdint.h>
#include <string.h>

namespace gles_state {

enum : uint32_t {
    RS_ZENABLE = 7, RS_ZWRITEENABLE = 14, RS_SRCBLEND = 19, RS_DESTBLEND = 20,
    RS_CULLMODE = 22, RS_ZFUNC = 23, RS_ALPHABLENDENABLE = 27,
    RS_SCISSORTESTENABLE = 174, RS_COLORWRITEENABLE = 168,
    RS_SEPARATEALPHABLENDENABLE = 206, RS_SRCBLENDALPHA = 207,
    RS_DESTBLENDALPHA = 208, RS_BLENDOP = 171, RS_BLENDOPALPHA = 209,
    RS_BLENDFACTOR = 193, RS_SRGBWRITEENABLE = 194,
    RS_ALPHATESTENABLE = 15, RS_ALPHAREF = 24, RS_ALPHAFUNC = 25,
    RS_STENCILENABLE = 52, RS_STENCILFAIL = 53, RS_STENCILZFAIL = 54,
    RS_STENCILPASS = 55, RS_STENCILFUNC = 56, RS_STENCILREF = 57,
    RS_STENCILMASK = 58, RS_STENCILWRITEMASK = 59,
    SAMP_ADDRESSU = 1, SAMP_ADDRESSV = 2, SAMP_ADDRESSW = 3,
    SAMP_MAGFILTER = 5, SAMP_MINFILTER = 6, SAMP_MIPFILTER = 7,
};

inline void reset_state(GlesState *s) {
    if (!s) return;
    memset(s, 0, sizeof *s);
    s->clear_color = 0xFF000000u;
    s->alpha_blend = 1; s->depth_test = 1; s->scissor_test = 0;
    s->min_filter = 2; s->mag_filter = 2; s->wrap_s = 1; s->wrap_t = 1;
    s->depth_write = 1; s->depth_func = 4;
    s->src_blend = 5; s->dst_blend = 6;
    s->src_blend_alpha = 5; s->dst_blend_alpha = 6;
    s->separate_alpha_blend = 0; s->color_write = 0xF;
    s->blend_op = s->blend_op_alpha = 1; /* D3DBLENDOP_ADD */
    s->blend_color[0] = s->blend_color[1] = s->blend_color[2] = s->blend_color[3] = 1.0f;
    s->alpha_test = 0; s->alpha_func = 8; s->alpha_ref = 0;
    s->stencil_enable = 0; s->stencil_func = 8; s->stencil_ref = 0;
    s->stencil_mask = 0xFFFFFFFFu; s->stencil_write = 0xFFFFFFFFu;
    s->stencil_fail = s->stencil_zfail = s->stencil_pass = 1; /* KEEP */
    s->srgb_write = 0;
    for (int i = 0; i < 16; i++) s->mvp[i] = s->world[i] = s->view[i] = s->proj[i] = 0.0f;
    s->mvp[0] = s->mvp[5] = s->mvp[10] = s->mvp[15] = 1.0f;
    s->world[0] = s->world[5] = s->world[10] = s->world[15] = 1.0f;
    s->view[0] = s->view[5] = s->view[10] = s->view[15] = 1.0f;
    s->proj[0] = s->proj[5] = s->proj[10] = s->proj[15] = 1.0f;
}

inline void mat4_mul(float out[16], const float a[16], const float b[16]) {
    float t[16];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) {
            float v = 0;
            for (int k = 0; k < 4; k++) v += a[r * 4 + k] * b[k * 4 + c];
            t[r * 4 + c] = v;
        }
    memcpy(out, t, sizeof t);
}

inline void compose_mvp(GlesState *s) {
    if (!s) return;
    float wv[16];
    mat4_mul(wv, s->world, s->view);
    mat4_mul(s->mvp, wv, s->proj);
}

inline bool apply_render_state(uint32_t state, uint32_t value, GlesState *st) {
    if (!st) return false;
    switch (state) {
    case RS_ZENABLE: st->depth_test = value != 0; return true;
    case RS_ZWRITEENABLE: st->depth_write = value != 0; return true;
    case RS_ZFUNC: st->depth_func = (uint8_t)value; return true;
    case RS_ALPHABLENDENABLE: st->alpha_blend = value != 0; return true;
    case RS_SRCBLEND: st->src_blend = value; return true;
    case RS_DESTBLEND: st->dst_blend = value; return true;
    case RS_CULLMODE: st->cull = value != 1; return true; /* 1 = CULL_NONE */
    case RS_SCISSORTESTENABLE: st->scissor_test = value != 0; return true;
    case RS_COLORWRITEENABLE: st->color_write = (uint8_t)(value & 0xF); return true;
    case RS_SEPARATEALPHABLENDENABLE: st->separate_alpha_blend = value != 0; return true;
    case RS_SRCBLENDALPHA: st->src_blend_alpha = value; return true;
    case RS_DESTBLENDALPHA: st->dst_blend_alpha = value; return true;
    case RS_BLENDOP: st->blend_op = value; return true;
    case RS_BLENDOPALPHA: st->blend_op_alpha = value; return true;
    case RS_BLENDFACTOR: {
        uint32_t c = value;
        st->blend_color[0] = ((c >> 16) & 0xFF) / 255.0f;
        st->blend_color[1] = ((c >> 8) & 0xFF) / 255.0f;
        st->blend_color[2] = (c & 0xFF) / 255.0f;
        st->blend_color[3] = ((c >> 24) & 0xFF) / 255.0f;
        return true;
    }
    case RS_SRGBWRITEENABLE: st->srgb_write = value != 0; return true;
    case RS_ALPHATESTENABLE: st->alpha_test = value != 0; return true;
    case RS_ALPHAREF: st->alpha_ref = value & 0xFF; return true;
    case RS_ALPHAFUNC: st->alpha_func = (uint8_t)value; return true;
    case RS_STENCILENABLE: st->stencil_enable = value != 0; return true;
    case RS_STENCILFUNC: st->stencil_func = (uint8_t)value; return true;
    case RS_STENCILFAIL: st->stencil_fail = (uint8_t)value; return true;
    case RS_STENCILZFAIL: st->stencil_zfail = (uint8_t)value; return true;
    case RS_STENCILPASS: st->stencil_pass = (uint8_t)value; return true;
    case RS_STENCILREF: st->stencil_ref = value & 0xFF; return true;
    case RS_STENCILMASK: st->stencil_mask = value; return true;
    case RS_STENCILWRITEMASK: st->stencil_write = value; return true;
    default: return false;
    }
}

inline bool render_state_is_shader_controlled(uint32_t state) {
    switch (state) {
    case 8: case 9: case 16: case 26: case 28: case 29: /* fill/shade/lastpixel/dither/fog/spec */
    case 34: case 35: case 36: case 37: case 38: case 48: /* fog params */
    case 128: case 129: case 130: case 131: case 132: case 133: case 134: case 135:
    case 136: case 137: case 139: case 140: case 141: case 142: case 143:
    case 145: case 146: case 147: case 148: case 151: case 152:
    case 154: case 155: case 156: case 157: case 158: case 159: case 160:
    case 161: case 162: case 163: case 165: case 166: case 167:
    case 170: case 172: case 173: case 175: case 176:
    case 178: case 179: case 180: case 181: case 182: case 183: case 184:
    case 185: case 186: case 187: case 188: case 189:
    case 190: case 191: case 192: /* MRT color masks: RT0 mask handled by COLORWRITEENABLE */
    case 195: case 198: case 199: case 200: case 201: case 202: case 203: case 204: case 205:
        return true;
    default: return false;
    }
}

inline bool apply_sampler_state(uint32_t state, uint32_t value, GlesState *st) {
    if (!st) return false;
    switch (state) {
    case SAMP_ADDRESSU: st->wrap_s = value; return true;
    case SAMP_ADDRESSV: st->wrap_t = value; return true;
    case SAMP_MAGFILTER: st->mag_filter = value; return true;
    case SAMP_MINFILTER: st->min_filter = value; return true;
    case SAMP_MIPFILTER: return true;  /* accepted; scalar GLES path uses min/mag */
    case SAMP_ADDRESSW: return true;
    default: return false;
    }
}

} // namespace gles_state
