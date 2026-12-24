#include "gles_render.h"
#include "gles_compat.h"
#include "gles_shader.h"
#include "gles_state.h"
#include "rt.h"
#include <map>
#include <cstdio>
#include <string>
#include <vector>
extern "C" int gles_backend_window_size(uint32_t *w, uint32_t *h);
#ifdef __ANDROID__
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <EGL/egl.h>
#endif
#include <mutex>

static std::recursive_mutex g_gles_mutex;
extern "C" void gles_render_lock(void) { g_gles_mutex.lock(); }
extern "C" void gles_render_unlock(void) { g_gles_mutex.unlock(); }

namespace {
#ifdef __ANDROID__
struct Tex { GLuint id = 0; uint32_t w = 0, h = 0, depth = 3, kind = 1; };
struct Target {
    GLuint tex = 0, rbo = 0;
    uint32_t w = 0, h = 0;
    bool owns_tex = true, high_top = false;
    uint32_t gen = 0;
    std::map<uintptr_t, std::pair<GLuint, uint32_t>> fbos; /* per EGL context */
};
struct Buf { GLuint id = 0; size_t bytes = 0; bool index = false; };
GLuint g_prog, g_vbo;
GLuint g_cb_prog;
GLint g_cb_uTex = -1, g_cb_uFrame = -1;
std::map<int, Buf> g_bufs;
GLint g_uMVP, g_uTex, g_uFlipY;
thread_local bool g_bound_high_top;
std::map<int, Tex> g_tex;
std::map<int, Target> g_targets;
std::map<GLuint, std::string> g_shader_src;
std::map<uintptr_t, GLuint> g_vaos;
thread_local int g_cur_target;
thread_local int g_err;

static uintptr_t gl_ctx_key() { return (uintptr_t)eglGetCurrentContext(); }

/* VAOs and FBOs are container objects and are not shared between shared EGL
 * contexts, while textures, buffers and programs are. Each thread/context
 * gets its own VAO and per-target FBO wrapper over the shared attachments. */
static GLuint ctx_vao() {
    uintptr_t k = gl_ctx_key();
    auto it = g_vaos.find(k);
    if (it != g_vaos.end() && it->second) return it->second;
    GLuint v = 0;
    glGenVertexArrays(1, &v);
    g_vaos[k] = v;
    return v;
}

static GLuint target_fbo(Target &t) {
    uintptr_t k = gl_ctx_key();
    auto it = t.fbos.find(k);
    if (it != t.fbos.end() && it->second.first && it->second.second == t.gen) {
        glBindFramebuffer(GL_FRAMEBUFFER, it->second.first);
        return it->second.first;
    }
    if (it != t.fbos.end() && it->second.first)
        glDeleteFramebuffers(1, &it->second.first);
    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0);
    if (t.rbo)
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
                                  GL_RENDERBUFFER, t.rbo);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (st != GL_FRAMEBUFFER_COMPLETE) {
        static int bad_logs;
        if (bad_logs++ < 20)
            fprintf(stderr, "renderer: GLES3 target_fbo incomplete status=0x%x fbo=%u tex=%u rbo=%u ctx=%p\n",
                    (unsigned)st, fbo, t.tex, t.rbo, (void *)k);
    }
    t.fbos[k] = std::make_pair(fbo, t.gen);
    return fbo;
}

static GLenum prim_mode(uint32_t t) {
    switch (t) {
    case 1: return GL_POINTS;
    case 2: return GL_LINES;
    case 3: return GL_LINE_STRIP;
    case 5: return GL_TRIANGLE_STRIP;
    case 6: return GL_TRIANGLE_FAN;
    default: return GL_TRIANGLES;
    }
}

bool g_ready;

const char *VSRC =
    "#version 300 es\n"
    "layout(location=0) in vec3 aPos;\n"
    "layout(location=1) in vec2 aUV;\n"
    "uniform mat4 uMVP;\n"
    "uniform float uFlipY;\n"
    "out vec2 vUV;\n"
    "void main(){ vUV=aUV; gl_Position=uMVP*vec4(aPos,1.0); gl_Position.y *= uFlipY; }\n";
const char *FSRC =
    "#version 300 es\n"
    "precision mediump float;\n"
    "in vec2 vUV; uniform sampler2D uTex; out vec4 o;\n"
    "void main(){ o=texture(uTex,vUV); }\n";

GLuint compile(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint n = 0; glGetShaderiv(s, GL_INFO_LOG_LENGTH, &n);
        std::vector<char> log((size_t)(n > 1 ? n : 1));
        glGetShaderInfoLog(s, (GLsizei)log.size(), nullptr, log.data());
        fprintf(stderr, "renderer: GLES3 shader compile failed: %s\n", log.data());
        glDeleteShader(s);
        return 0;
    }
    g_shader_src[s] = src ? src : "";
    return s;
}
GLuint tex_filter(uint32_t v) {
    switch (v) {
    case 2: return GL_LINEAR;   /* D3DTEXF_LINEAR */
    case 3: return GL_LINEAR;   /* ANISOTROPIC -> linear in GLES subset */
    default: return GL_NEAREST;
    }
}
GLuint depth_cmp(uint32_t v) {
    switch (v) {
    case 1: return GL_NEVER; case 2: return GL_LESS; case 3: return GL_EQUAL;
    case 4: return GL_LEQUAL; case 5: return GL_GREATER; case 6: return GL_NOTEQUAL;
    case 7: return GL_GEQUAL; case 8: return GL_ALWAYS; default: return GL_LEQUAL;
    }
}
GLuint blend_factor(uint32_t v) {
    switch (v) {
    case 1: return GL_ZERO; case 2: return GL_ONE; case 3: return GL_SRC_COLOR;
    case 4: return GL_ONE_MINUS_SRC_COLOR; case 5: return GL_SRC_ALPHA;
    case 6: return GL_ONE_MINUS_SRC_ALPHA; case 7: return GL_DST_ALPHA;
    case 8: return GL_ONE_MINUS_DST_ALPHA; case 9: return GL_DST_COLOR;
    case 10: return GL_ONE_MINUS_DST_COLOR; case 11: return GL_SRC_ALPHA_SATURATE;
    case 14: return GL_CONSTANT_COLOR; case 15: return GL_ONE_MINUS_CONSTANT_COLOR;
    default: return GL_SRC_ALPHA;
    }
}
GLuint blend_op(uint32_t v) {
    switch (v) {
    case 2: return GL_FUNC_SUBTRACT;
    case 3: return GL_FUNC_REVERSE_SUBTRACT;
    case 4: return GL_MIN;
    case 5: return GL_MAX;
    default: return GL_FUNC_ADD;
    }
}
GLuint stencil_op(uint32_t v) {
    switch (v) {
    case 2: return GL_ZERO; case 3: return GL_REPLACE;
    case 4: return GL_INCR; case 5: return GL_DECR;
    case 6: return GL_INVERT; case 7: return GL_INCR_WRAP;
    case 8: return GL_DECR_WRAP; default: return GL_KEEP;
    }
}
GLuint tex_wrap(uint32_t v) {
    switch (v) {
    case 1: return GL_REPEAT;
    case 2: return GL_MIRRORED_REPEAT;
    default: return GL_CLAMP_TO_EDGE;
    }
}
void apply_common_state(const GlesState *st) {
    if (st->depth_test) {
        glEnable(GL_DEPTH_TEST); glDepthFunc(depth_cmp(st->depth_func));
        glDepthMask(st->depth_write ? GL_TRUE : GL_FALSE);
    } else glDisable(GL_DEPTH_TEST);
    if (st->cull) { glEnable(GL_CULL_FACE); glCullFace(GL_BACK); }
    else glDisable(GL_CULL_FACE);
    if (st->alpha_blend) {
        glEnable(GL_BLEND);
        glBlendColor(st->blend_color[0], st->blend_color[1], st->blend_color[2], st->blend_color[3]);
        glBlendFuncSeparate(blend_factor(st->src_blend), blend_factor(st->dst_blend),
                            blend_factor(st->src_blend_alpha), blend_factor(st->dst_blend_alpha));
        glBlendEquationSeparate(blend_op(st->blend_op), blend_op(st->blend_op_alpha));
    } else glDisable(GL_BLEND);
    if (st->stencil_enable) {
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(depth_cmp(st->stencil_func), (GLint)(st->stencil_ref & st->stencil_mask),
                      (GLuint)st->stencil_mask);
        glStencilMask((GLuint)st->stencil_write);
        glStencilOp(stencil_op(st->stencil_fail), stencil_op(st->stencil_zfail),
                    stencil_op(st->stencil_pass));
    } else glDisable(GL_STENCIL_TEST);
#ifdef GL_FRAMEBUFFER_SRGB
    if (st->srgb_write) glEnable(GL_FRAMEBUFFER_SRGB);
    else glDisable(GL_FRAMEBUFFER_SRGB);
#endif
    glColorMask((st->color_write & 1) ? GL_TRUE : GL_FALSE,
                (st->color_write & 2) ? GL_TRUE : GL_FALSE,
                (st->color_write & 4) ? GL_TRUE : GL_FALSE,
                (st->color_write & 8) ? GL_TRUE : GL_FALSE);
}
int tex_for(int id) {
    auto it = g_tex.find(id);
    return it == g_tex.end() ? 0 : (int)it->second.id;
}
#endif
} // namespace

extern "C" {

void gles_render_default_state(GlesState *s, uint32_t w, uint32_t h) {
    if (!s) return;
    gles_state::reset_state(s);
    s->width = w; s->height = h;
    s->viewport[0] = 0; s->viewport[1] = 0;
    s->viewport[2] = (float)w; s->viewport[3] = (float)h;
}

int gles_render_init(void) {
#ifdef __ANDROID__
    if (g_ready) return 0;
    GLuint vs = compile(GL_VERTEX_SHADER, VSRC);
    GLuint fs = compile(GL_FRAGMENT_SHADER, FSRC);
    if (!vs || !fs) { g_err = 1; return -1; }
    g_prog = glCreateProgram();
    glAttachShader(g_prog, vs); glAttachShader(g_prog, fs);
    glBindAttribLocation(g_prog, 0, "aPos");
    glBindAttribLocation(g_prog, 1, "aUV");
    glLinkProgram(g_prog);
    GLint ok = 0; glGetProgramiv(g_prog, GL_LINK_STATUS, &ok);
    glDeleteShader(vs); glDeleteShader(fs);
    if (!ok) { g_err = 2; return -1; }
    g_uMVP = glGetUniformLocation(g_prog, "uMVP");
    g_uTex = glGetUniformLocation(g_prog, "uTex");
    g_uFlipY = glGetUniformLocation(g_prog, "uFlipY");
    glGenBuffers(1, &g_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    /* fullscreen quad: pos(3), uv(2); VAO attributes are bound per context at draw time. */
    const float quad[] = {
        -1,-1,0, 0,0,  1,-1,0, 1,0, -1,1,0, 0,1,
        -1, 1,0, 0,1,  1,-1,0, 1,0,  1,1,0, 1,1,
    };
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    g_cur_target = 0;
    g_ready = true;
    return 0;
#else
    g_err = 99; return -1;
#endif
}

void gles_render_shutdown(void) {
#ifdef __ANDROID__
    uintptr_t ck = gl_ctx_key();
    for (auto &kv : g_targets) {
        auto fit = kv.second.fbos.find(ck);
        if (fit != kv.second.fbos.end() && fit->second.first)
            glDeleteFramebuffers(1, &fit->second.first);
        if (kv.second.rbo) glDeleteRenderbuffers(1, &kv.second.rbo);
        if (kv.second.tex && kv.second.owns_tex) glDeleteTextures(1, &kv.second.tex);
    }
    g_targets.clear();
    for (auto &kv : g_bufs) if (kv.second.id) glDeleteBuffers(1, &kv.second.id);
    g_bufs.clear();
    for (auto &kv : g_tex) if (kv.second.id) glDeleteTextures(1, &kv.second.id);
    g_tex.clear();
    for (auto &kv : g_vaos) if (kv.second) glDeleteVertexArrays(1, &kv.second);
    g_vaos.clear();
    if (g_vbo) glDeleteBuffers(1, &g_vbo);
    if (g_prog) glDeleteProgram(g_prog);
    if (g_cb_prog) glDeleteProgram(g_cb_prog);
    g_shader_src.clear();
    g_prog = g_vbo = 0; g_cb_prog = 0; g_cb_uTex = g_cb_uFrame = -1;
    g_uMVP = g_uTex = g_uFlipY = -1; g_bound_high_top = false;
    g_ready = false; g_cur_target = 0;
#endif
}

int gles_render_upload_texture(int id, uint32_t d3dfmt, uint32_t w, uint32_t h,
                               const void *data, size_t bytes) {
#ifdef __ANDROID__
    if (!g_ready || !data) { g_err = 3; return -1; }
    size_t need = 0;
    if (!gles::texture_source_bytes(d3dfmt, w, h, &need)) { g_err = 6; return -1; }
    if (bytes < need) { g_err = 5; return -1; }
    Tex &t = g_tex[id];
    if (!t.id) glGenTextures(1, &t.id);
    glBindTexture(GL_TEXTURE_2D, t.id);
    t.w = w; t.h = h;
    uint32_t glint, glfmt, gltype, block = 0;
    if (gles::is_compressed(d3dfmt)) {
        if (!gles::map_compressed_format(d3dfmt, &glint, &block)) { g_err = 4; return -1; }
        glCompressedTexImage2D(GL_TEXTURE_2D, 0, glint, (GLsizei)w, (GLsizei)h, 0,
                               (GLsizei)need, data);
    } else {
        if (!gles::map_color_format(d3dfmt, &glint, &glfmt, &gltype)) { g_err = 6; return -1; }
        std::vector<uint8_t> conv;
        const void *src = data;
        if (d3dfmt == gles::D3DFMT_L8 || d3dfmt == gles::D3DFMT_A8 ||
            d3dfmt == gles::D3DFMT_A8L8 || d3dfmt == gles::D3DFMT_L16) {
            size_t n = (size_t)w * h * 4;
            conv.resize(n);
            const uint8_t *in = (const uint8_t *)data;
            for (size_t i = 0, p = 0; i < (size_t)w * h; i++, p += 4) {
                if (d3dfmt == gles::D3DFMT_L8) {
                    uint8_t l = in[i];
                    conv[p] = l; conv[p + 1] = l; conv[p + 2] = l; conv[p + 3] = 255;
                } else if (d3dfmt == gles::D3DFMT_A8) {
                    conv[p] = 0; conv[p + 1] = 0; conv[p + 2] = 0; conv[p + 3] = in[i];
                } else if (d3dfmt == gles::D3DFMT_A8L8) {
                    uint8_t l = in[i * 2], a = in[i * 2 + 1];
                    conv[p] = l; conv[p + 1] = l; conv[p + 2] = l; conv[p + 3] = a;
                } else {
                    uint16_t v = (uint16_t)(in[i * 2] | (in[i * 2 + 1] << 8));
                    uint8_t l = (uint8_t)((v * 255u + 32767u) / 65535u);
                    conv[p] = l; conv[p + 1] = l; conv[p + 2] = l; conv[p + 3] = 255;
                }
            }
            src = conv.data();
        } else if (gles::needs_bgra_swizzle(d3dfmt)) {
            size_t n = (size_t)w * h * 4;
            conv.resize(n);
            const uint8_t *in = (const uint8_t *)data;
            for (size_t i = 0; i < n; i += 4) {
                conv[i] = in[i + 2]; conv[i + 1] = in[i + 1];
                conv[i + 2] = in[i]; conv[i + 3] = in[i + 3];
            }
            src = conv.data();
        }
        glTexImage2D(GL_TEXTURE_2D, 0, (GLint)glint, (GLsizei)w, (GLsizei)h, 0,
                     glfmt, gltype, src);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return 0;
#else
    (void)id; (void)d3dfmt; (void)w; (void)h; (void)data; (void)bytes;
    g_err = 99; return -1;
#endif
}

int gles_render_create_texture(int id, uint32_t d3dfmt, uint32_t w, uint32_t h) {
#ifdef __ANDROID__
    if (!g_ready) { g_err = 3; return -1; }
    uint32_t glint, glfmt, gltype;
    Tex &t = g_tex[id];
    if (!t.id) glGenTextures(1, &t.id);
    glBindTexture(GL_TEXTURE_2D, t.id);
    if (gles::is_compressed(d3dfmt)) {
        uint32_t block = 0;
        if (!gles::map_compressed_format(d3dfmt, &glint, &block)) { g_err = 4; return -1; }
        size_t need = (size_t)((w + 3) / 4) * ((h + 3) / 4) * block;
        std::vector<uint8_t> zero(need, 0);
        glCompressedTexImage2D(GL_TEXTURE_2D, 0, glint, (GLsizei)w, (GLsizei)h, 0,
                               (GLsizei)need, zero.data());
    } else {
        if (!gles::map_color_format(d3dfmt, &glint, &glfmt, &gltype)) { g_err = 6; return -1; }
        glTexImage2D(GL_TEXTURE_2D, 0, (GLint)glint, (GLsizei)w, (GLsizei)h, 0,
                     glfmt, gltype, nullptr);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    t.w = w; t.h = h;
    return 0;
#else
    (void)id; (void)d3dfmt; (void)w; (void)h; g_err = 99; return -1;
#endif
}

static bool convert_upload_pixels(uint32_t d3dfmt, uint32_t w, uint32_t h,
                                  const void *data, size_t bytes,
                                  uint32_t *glint, uint32_t *glfmt, uint32_t *gltype,
                                  std::vector<uint8_t> &conv, const void **out) {
    size_t need = 0;
    if (!gles::texture_source_bytes(d3dfmt, w, h, &need) || bytes < need) return false;
    if (gles::is_compressed(d3dfmt)) {
        uint32_t block = 0;
        if (!gles::map_compressed_format(d3dfmt, glint, &block)) return false;
        *glfmt = 0; *gltype = 0; *out = data;
        return true;
    }
    if (!gles::map_color_format(d3dfmt, glint, glfmt, gltype)) return false;
    const uint8_t *in = (const uint8_t *)data;
    if (d3dfmt == gles::D3DFMT_L8 || d3dfmt == gles::D3DFMT_A8 ||
        d3dfmt == gles::D3DFMT_A8L8 || d3dfmt == gles::D3DFMT_L16) {
        conv.resize((size_t)w * h * 4);
        for (size_t i = 0, p = 0; i < (size_t)w * h; i++, p += 4) {
            if (d3dfmt == gles::D3DFMT_L8) {
                uint8_t l = in[i];
                conv[p] = l; conv[p + 1] = l; conv[p + 2] = l; conv[p + 3] = 255;
            } else if (d3dfmt == gles::D3DFMT_A8) {
                conv[p] = 0; conv[p + 1] = 0; conv[p + 2] = 0; conv[p + 3] = in[i];
            } else if (d3dfmt == gles::D3DFMT_A8L8) {
                uint8_t l = in[i * 2], a = in[i * 2 + 1];
                conv[p] = l; conv[p + 1] = l; conv[p + 2] = l; conv[p + 3] = a;
            } else {
                uint16_t v = (uint16_t)(in[i * 2] | (in[i * 2 + 1] << 8));
                uint8_t l = (uint8_t)((v * 255u + 32767u) / 65535u);
                conv[p] = l; conv[p + 1] = l; conv[p + 2] = l; conv[p + 3] = 255;
            }
        }
        *out = conv.data();
        return true;
    }
    if (gles::needs_bgra_swizzle(d3dfmt)) {
        size_t n = (size_t)w * h * 4;
        conv.resize(n);
        for (size_t i = 0; i < n; i += 4) {
            conv[i] = in[i + 2]; conv[i + 1] = in[i + 1];
            conv[i + 2] = in[i]; conv[i + 3] = in[i + 3];
        }
        *out = conv.data();
        return true;
    }
    *out = data;
    return true;
}

int gles_render_create_cube_texture(int id, uint32_t d3dfmt, uint32_t edge) {
#ifdef __ANDROID__
    if (!g_ready || !edge) { g_err = 3; return -1; }
    Tex &t = g_tex[id];
    if (!t.id) glGenTextures(1, &t.id);
    glBindTexture(GL_TEXTURE_CUBE_MAP, t.id);
    uint32_t glint = 0, glfmt = 0, gltype = 0;
    if (gles::is_compressed(d3dfmt)) {
        uint32_t block = 0;
        if (!gles::map_compressed_format(d3dfmt, &glint, &block)) { g_err = 4; return -1; }
        size_t need = (size_t)((edge + 3) / 4) * ((edge + 3) / 4) * block;
        std::vector<uint8_t> zero(need, 0);
        for (int f = 0; f < 6; f++)
            glCompressedTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, (GLint)glint,
                                   (GLsizei)edge, (GLsizei)edge, 0, (GLsizei)need, zero.data());
    } else {
        if (!gles::map_color_format(d3dfmt, &glint, &glfmt, &gltype)) { g_err = 6; return -1; }
        for (int f = 0; f < 6; f++)
            glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, (GLint)glint,
                         (GLsizei)edge, (GLsizei)edge, 0, (GLenum)glfmt, (GLenum)gltype, nullptr);
    }
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    t.w = t.h = edge; t.depth = 1; t.kind = 2;
    return 0;
#else
    (void)id; (void)d3dfmt; (void)edge; g_err = 99; return -1;
#endif
}

int gles_render_upload_cube_face(int id, int face, uint32_t d3dfmt, uint32_t w, uint32_t h,
                                 const void *data, size_t bytes) {
#ifdef __ANDROID__
    if (!g_ready || !data || face < 0 || face > 5) { g_err = 3; return -1; }
    auto it = g_tex.find(id);
    if (it == g_tex.end() || !it->second.id) { g_err = 10; return -1; }
    uint32_t glint = 0, glfmt = 0, gltype = 0;
    std::vector<uint8_t> conv;
    const void *out = nullptr;
    if (!convert_upload_pixels(d3dfmt, w, h, data, bytes, &glint, &glfmt, &gltype, conv, &out)) {
        g_err = 6; return -1;
    }
    glBindTexture(GL_TEXTURE_CUBE_MAP, it->second.id);
    GLenum target = GL_TEXTURE_CUBE_MAP_POSITIVE_X + face;
    if (gles::is_compressed(d3dfmt)) {
        size_t need = 0;
        gles::texture_source_bytes(d3dfmt, w, h, &need);
        glCompressedTexImage2D(target, 0, (GLint)glint, (GLsizei)w, (GLsizei)h, 0,
                               (GLsizei)need, out);
    } else {
        glTexImage2D(target, 0, (GLint)glint, (GLsizei)w, (GLsizei)h, 0,
                     (GLenum)glfmt, (GLenum)gltype, out);
    }
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    return 0;
#else
    (void)id; (void)face; (void)d3dfmt; (void)w; (void)h; (void)data; (void)bytes;
    g_err = 99; return -1;
#endif
}

int gles_render_create_volume_texture(int id, uint32_t d3dfmt, uint32_t w, uint32_t h, uint32_t depth) {
#ifdef __ANDROID__
    if (!g_ready || !w || !h || !depth || gles::is_compressed(d3dfmt)) { g_err = 3; return -1; }
    uint32_t glint, glfmt, gltype;
    if (!gles::map_color_format(d3dfmt, &glint, &glfmt, &gltype)) { g_err = 6; return -1; }
    Tex &t = g_tex[id];
    if (!t.id) glGenTextures(1, &t.id);
    glBindTexture(GL_TEXTURE_3D, t.id);
    glTexImage3D(GL_TEXTURE_3D, 0, (GLint)glint, (GLsizei)w, (GLsizei)h, (GLsizei)depth,
                 0, (GLenum)glfmt, (GLenum)gltype, nullptr);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    t.w = w; t.h = h; t.depth = depth; t.kind = 3;
    return 0;
#else
    (void)id; (void)d3dfmt; (void)w; (void)h; (void)depth; g_err = 99; return -1;
#endif
}

int gles_render_upload_volume(int id, uint32_t d3dfmt, uint32_t w, uint32_t h, uint32_t depth,
                              const void *data, size_t bytes) {
#ifdef __ANDROID__
    if (!g_ready || !data || !depth || gles::is_compressed(d3dfmt)) { g_err = 3; return -1; }
    auto it = g_tex.find(id);
    if (it == g_tex.end() || !it->second.id) { g_err = 10; return -1; }
    uint32_t glint, glfmt, gltype;
    if (!gles::map_color_format(d3dfmt, &glint, &glfmt, &gltype)) { g_err = 6; return -1; }
    size_t slice = 0;
    if (!gles::texture_source_bytes(d3dfmt, w, h, &slice) || bytes < slice * depth) {
        g_err = 5; return -1;
    }
    const uint8_t *in = (const uint8_t *)data;
    std::vector<uint8_t> conv;
    if (gles::needs_bgra_swizzle(d3dfmt)) {
        conv.resize(slice * depth);
        for (size_t i = 0; i < conv.size(); i += 4) {
            conv[i] = in[i + 2]; conv[i + 1] = in[i + 1];
            conv[i + 2] = in[i]; conv[i + 3] = in[i + 3];
        }
        in = conv.data();
    }
    glBindTexture(GL_TEXTURE_3D, it->second.id);
    glTexImage3D(GL_TEXTURE_3D, 0, (GLint)glint, (GLsizei)w, (GLsizei)h, (GLsizei)depth,
                 0, (GLenum)glfmt, (GLenum)gltype, in);
    return 0;
#else
    (void)id; (void)d3dfmt; (void)w; (void)h; (void)depth; (void)data; (void)bytes;
    g_err = 99; return -1;
#endif
}

int gles_render_update_cube_face(int id, int face, uint32_t d3dfmt, uint32_t x, uint32_t y,
                                 uint32_t w, uint32_t h, const void *data, size_t bytes) {
#ifdef __ANDROID__
    if (!g_ready || !data || face < 0 || face > 5 || gles::is_compressed(d3dfmt)) {
        g_err = 3; return -1;
    }
    auto it = g_tex.find(id);
    if (it == g_tex.end() || !it->second.id) { g_err = 10; return -1; }
    uint32_t glint = 0, glfmt = 0, gltype = 0;
    std::vector<uint8_t> conv;
    const void *out = nullptr;
    if (!convert_upload_pixels(d3dfmt, w, h, data, bytes, &glint, &glfmt, &gltype, conv, &out)) {
        g_err = 6; return -1;
    }
    glBindTexture(GL_TEXTURE_CUBE_MAP, it->second.id);
    glTexSubImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, (GLint)x, (GLint)y,
                    (GLsizei)w, (GLsizei)h, (GLenum)glfmt, (GLenum)gltype, out);
    return 0;
#else
    (void)id; (void)face; (void)d3dfmt; (void)x; (void)y; (void)w; (void)h;
    (void)data; (void)bytes; g_err = 99; return -1;
#endif
}

int gles_render_update_volume(int id, uint32_t d3dfmt, uint32_t x, uint32_t y, uint32_t z,
                              uint32_t w, uint32_t h, uint32_t depth, const void *data, size_t bytes) {
#ifdef __ANDROID__
    if (!g_ready || !data || !depth || gles::is_compressed(d3dfmt)) { g_err = 3; return -1; }
    auto it = g_tex.find(id);
    if (it == g_tex.end() || !it->second.id) { g_err = 10; return -1; }
    size_t slice = 0;
    if (!gles::texture_source_bytes(d3dfmt, w, h, &slice) || bytes < slice * depth) {
        g_err = 5; return -1;
    }
    glBindTexture(GL_TEXTURE_3D, it->second.id);
    for (uint32_t dz = 0; dz < depth; dz++) {
        uint32_t glint = 0, glfmt = 0, gltype = 0;
        std::vector<uint8_t> conv;
        const void *out = nullptr;
        if (!convert_upload_pixels(d3dfmt, w, h, (const uint8_t *)data + (size_t)dz * slice,
                                   slice, &glint, &glfmt, &gltype, conv, &out)) {
            g_err = 6; return -1;
        }
        glTexSubImage3D(GL_TEXTURE_3D, 0, (GLint)x, (GLint)y, (GLint)(z + dz),
                        (GLsizei)w, (GLsizei)h, 1, (GLenum)glfmt, (GLenum)gltype, out);
    }
    return 0;
#else
    (void)id; (void)d3dfmt; (void)x; (void)y; (void)z; (void)w; (void)h; (void)depth;
    (void)data; (void)bytes; g_err = 99; return -1;
#endif
}

int gles_render_set_mrt_targets(int primary_id, const int extra[3]) {
#ifdef __ANDROID__
    if (!g_ready) { g_err = 3; return -1; }
    auto pi = g_targets.find(primary_id);
    if (pi == g_targets.end()) { g_err = 9; return -1; }
    target_fbo(pi->second);
    GLenum bufs[4] = { GL_COLOR_ATTACHMENT0, GL_NONE, GL_NONE, GL_NONE };
    bool any = false;
    for (int s = 1; s < 4; s++) {
        int id = extra ? extra[s - 1] : -1;
        if (id < 0) {
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + (GLenum)s,
                                   GL_TEXTURE_2D, 0, 0);
            continue;
        }
        auto ei = g_targets.find(id);
        if (ei == g_targets.end()) { g_err = 9; return -1; }
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + (GLenum)s,
                               GL_TEXTURE_2D, ei->second.tex, 0);
        bufs[s] = GL_COLOR_ATTACHMENT0 + (GLenum)s;
        any = true;
    }
    if (any) glDrawBuffers(4, bufs);
    else { GLenum one = GL_COLOR_ATTACHMENT0; glDrawBuffers(1, &one); }
    int ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok) { g_err = 8; return -1; }
    return 0;
#else
    (void)primary_id; (void)extra; g_err = 99; return -1;
#endif
}

int gles_render_copy_texture_rect(int dst_id, int src_id,
                                  int32_t sx0, int32_t sy0, int32_t sx1, int32_t sy1,
                                  int32_t dx0, int32_t dy0, int32_t dx1, int32_t dy1,
                                  int src_flip, int dst_flip) {
#ifdef __ANDROID__
    if (!g_ready) { g_err = 3; return -1; }
    auto si = g_tex.find(src_id), di = g_tex.find(dst_id);
    if (si == g_tex.end() || di == g_tex.end() || !si->second.id || !di->second.id) {
        g_err = 10; return -1;
    }
    const Tex &s = si->second, &d = di->second;
    int32_t sw = (int32_t)s.w, sh = (int32_t)s.h, dw = (int32_t)d.w, dh = (int32_t)d.h;
    if (sx1 <= sx0) { sx0 = 0; sx1 = sw; }
    if (sy1 <= sy0) { sy0 = 0; sy1 = sh; }
    if (dx1 <= dx0) { dx1 = dx0 + (sx1 - sx0); }
    if (dy1 <= dy0) { dy1 = dy0 + (sy1 - sy0); }
    if (sx0 < 0) { dx0 -= sx0; sx0 = 0; }
    if (sy0 < 0) { dy0 -= sy0; sy0 = 0; }
    if (sx1 > sw) { dx1 -= sx1 - sw; sx1 = sw; }
    if (sy1 > sh) { dy1 -= sy1 - sh; sy1 = sh; }
    if (dx0 < 0) { sx0 -= dx0; dx0 = 0; }
    if (dy0 < 0) { sy0 -= dy0; dy0 = 0; }
    if (dx1 > dw) { sx1 -= dx1 - dw; dx1 = dw; }
    if (dy1 > dh) { sy1 -= dy1 - dh; dy1 = dh; }
    if (sx1 <= sx0 || sy1 <= sy0 || dx1 <= dx0 || dy1 <= dy0) return 0;
    GLuint rf = 0, df = 0;
    glGenFramebuffers(1, &rf); glGenFramebuffers(1, &df);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, rf);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s.id, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, df);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, d.id, 0);
    int ok = glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE &&
             glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (ok) {
        int32_t gsy0 = src_flip ? sh - sy1 : sy0;
        int32_t gsy1 = src_flip ? sh - sy0 : sy1;
        int32_t gdy0 = dst_flip ? dh - dy1 : dy0;
        int32_t gdy1 = dst_flip ? dh - dy0 : dy1;
        glDisable(GL_SCISSOR_TEST);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glBlitFramebuffer(sx0, gsy0, sx1, gsy1, dx0, gdy0, dx1, gdy1,
                          GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &rf); glDeleteFramebuffers(1, &df);
    if (!ok) { g_err = 8; return -1; }
    return 0;
#else
    (void)dst_id; (void)src_id; (void)sx0; (void)sy0; (void)sx1; (void)sy1;
    (void)dx0; (void)dy0; (void)dx1; (void)dy1; (void)src_flip; (void)dst_flip;
    g_err = 99; return -1;
#endif
}

int gles_render_create_target(int id, uint32_t w, uint32_t h, uint32_t d3dfmt) {
#ifdef __ANDROID__
    if (!g_ready) { g_err = 3; return -1; }
    uint32_t glint, glfmt, gltype;
    if (!gles::map_color_format(d3dfmt, &glint, &glfmt, &gltype)) { g_err = 6; return -1; }
    Target &t = g_targets[id];
    uintptr_t ck = gl_ctx_key();
    auto fit = t.fbos.find(ck);
    if (fit != t.fbos.end()) {
        if (fit->second.first) glDeleteFramebuffers(1, &fit->second.first);
        t.fbos.erase(fit);
    }
    if (t.tex && t.owns_tex) glDeleteTextures(1, &t.tex);
    if (t.rbo) glDeleteRenderbuffers(1, &t.rbo);
    t.tex = 0; t.rbo = 0; t.gen++;
    glGenTextures(1, &t.tex);
    glBindTexture(GL_TEXTURE_2D, t.tex);
    glTexImage2D(GL_TEXTURE_2D, 0, (GLint)glint, (GLsizei)w, (GLsizei)h, 0,
                 glfmt, gltype, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glGenRenderbuffers(1, &t.rbo);
    glBindRenderbuffer(GL_RENDERBUFFER, t.rbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, (GLsizei)w, (GLsizei)h);
    t.w = w; t.h = h; t.high_top = (id == 100); t.owns_tex = true;
    target_fbo(t);
    int ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok) { g_err = 8; return -1; }
    return 0;
#else
    (void)id; (void)w; (void)h; (void)d3dfmt; g_err = 99; return -1;
#endif
}

int gles_render_bind_target(int id) {
#ifdef __ANDROID__
    if (!g_ready) { g_err = 3; return -1; }
    if (id == 0) { glBindFramebuffer(GL_FRAMEBUFFER, 0); g_cur_target = 0; g_bound_high_top = true; glFrontFace(GL_CCW); return 0; }
    auto it = g_targets.find(id);
    if (it == g_targets.end()) { g_err = 9; return -1; }
    target_fbo(it->second);
    g_cur_target = id;
    g_bound_high_top = it->second.high_top;
    glFrontFace(it->second.high_top ? GL_CCW : GL_CW);
    return 0;
#else
    (void)id; return -1;
#endif
}

int gles_render_clear(uint32_t color, int depth) {
#ifdef __ANDROID__
    if (!g_ready) { g_err = 3; return -1; }
    float r = ((color >> 16) & 0xFF) / 255.0f;
    float g = ((color >> 8) & 0xFF) / 255.0f;
    float b = (color & 0xFF) / 255.0f;
    float a = ((color >> 24) & 0xFF) / 255.0f;
    glClearColor(r, g, b, a);
    glClear((depth ? GL_DEPTH_BUFFER_BIT : 0) | GL_COLOR_BUFFER_BIT);
    return 0;
#else
    (void)color; (void)depth; return -1;
#endif
}

int gles_render_clear_flags(uint32_t color, uint32_t flags, float depth, uint32_t stencil) {
#ifdef __ANDROID__
    if (!g_ready) { g_err = 3; return -1; }
    GLbitfield bits = 0;
    if (flags & 1u) {
        bits |= GL_COLOR_BUFFER_BIT;
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(((color >> 16) & 0xFF) / 255.0f, ((color >> 8) & 0xFF) / 255.0f,
                     (color & 0xFF) / 255.0f, ((color >> 24) & 0xFF) / 255.0f);
    }
    if (flags & 2u) {
        bits |= GL_DEPTH_BUFFER_BIT;
        glDepthMask(GL_TRUE);
        glClearDepthf(depth);
    }
    if (flags & 4u) {
        bits |= GL_STENCIL_BUFFER_BIT;
        glClearStencil((GLint)stencil);
    }
    glDisable(GL_SCISSOR_TEST);
    if (bits) glClear(bits);
    return 0;
#else
    (void)color; (void)flags; (void)depth; (void)stencil; g_err = 99; return -1;
#endif
}

int gles_render_clear_region(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color,
                             uint32_t flags, float depth, uint32_t stencil) {
#ifdef __ANDROID__
    if (!g_ready || w <= 0 || h <= 0) { g_err = 3; return -1; }
    GLbitfield bits = 0;
    if (flags & 1u) {
        bits |= GL_COLOR_BUFFER_BIT;
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(((color >> 16) & 0xFF) / 255.0f, ((color >> 8) & 0xFF) / 255.0f,
                     (color & 0xFF) / 255.0f, ((color >> 24) & 0xFF) / 255.0f);
    }
    if (flags & 2u) { bits |= GL_DEPTH_BUFFER_BIT; glDepthMask(GL_TRUE); glClearDepthf(depth); }
    if (flags & 4u) { bits |= GL_STENCIL_BUFFER_BIT; glClearStencil((GLint)stencil); }
    if (!bits) return 0;
    glEnable(GL_SCISSOR_TEST);
    glScissor(x, y, w, h);
    glClear(bits);
    glDisable(GL_SCISSOR_TEST);
    return 0;
#else
    (void)x; (void)y; (void)w; (void)h; (void)color; (void)flags; (void)depth; (void)stencil;
    g_err = 99; return -1;
#endif
}

int gles_render_draw_quad(int tex_id, const GlesState *st) {
#ifdef __ANDROID__
    if (!g_ready || !st) { g_err = 3; return -1; }
    int tx = tex_for(tex_id);
    if (!tx) { g_err = 10; return -1; }
    glUseProgram(g_prog);
    if (g_uFlipY >= 0) glUniform1f(g_uFlipY, g_bound_high_top ? 1.0f : -1.0f);
    glBindVertexArray(ctx_vao());
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 20, (void *)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 20, (void *)12);
    glViewport((GLint)st->viewport[0], (GLint)st->viewport[1],
               (GLsizei)st->viewport[2], (GLsizei)st->viewport[3]);
    if (st->scissor_test) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(st->scissor[0], st->scissor[1], st->scissor[2], st->scissor[3]);
    } else glDisable(GL_SCISSOR_TEST);
    apply_common_state(st);
    glUniformMatrix4fv(g_uMVP, 1, GL_FALSE, st->mvp);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, (GLuint)tx);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)tex_filter(st->min_filter));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)tex_filter(st->mag_filter));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)tex_wrap(st->wrap_s));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)tex_wrap(st->wrap_t));
    glUniform1i(g_uTex, 0);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return 0;
#else
    (void)tex_id; (void)st; g_err = 99; return -1;
#endif
}

int gles_render_upload_buffer(int id, int index_buffer, const void *data, size_t bytes) {
#ifdef __ANDROID__
    if (!g_ready || !data || !bytes) { g_err = 3; return -1; }
    Buf &b = g_bufs[id];
    if (!b.id) glGenBuffers(1, &b.id);
    b.index = index_buffer != 0; b.bytes = bytes;
    glBindBuffer(b.index ? GL_ELEMENT_ARRAY_BUFFER : GL_ARRAY_BUFFER, b.id);
    glBufferData(b.index ? GL_ELEMENT_ARRAY_BUFFER : GL_ARRAY_BUFFER, (GLsizeiptr)bytes,
                 data, GL_STATIC_DRAW);
    return 0;
#else
    (void)id; (void)index_buffer; (void)data; (void)bytes; g_err = 99; return -1;
#endif
}

int gles_render_draw_indexed(int vb_id, int ib_id, uint32_t index_count,
                             uint32_t index_offset_bytes,
                             const GlesVertexElement *decl, int ndecl, int stride,
                             int tex_id, uint32_t program, uint32_t prim_type,
                             const GlesState *st) {
#ifdef __ANDROID__
    if (!g_ready || !st || !decl || ndecl <= 0 || !index_count) { g_err = 3; return -1; }
    auto vb = g_bufs.find(vb_id), ib = g_bufs.find(ib_id);
    if (vb == g_bufs.end() || ib == g_bufs.end()) { g_err = 14; return -1; }
    int tx = program ? 0 : tex_for(tex_id);
    if (!program && !tx) { g_err = 10; return -1; }
    GLuint prog = program ? program : g_prog;
    glUseProgram(prog);
    glBindVertexArray(ctx_vao());  /* keeps the VAO declared in init, attributes rebound below */
    glBindBuffer(GL_ARRAY_BUFFER, vb->second.id);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib->second.id);
    int used[16] = {0};
    for (int i = 0; i < ndecl && i < 16; i++) {
        uint32_t glt; int comps; bool norm;
        if (!gles::map_decl_type(decl[i].type, &glt, &comps, &norm)) { g_err = 15; break; }
        int loc = gles::decl_attrib_location(decl[i].usage, decl[i].usage_index);
        if (loc < 0 || loc >= 16) continue;
        glEnableVertexAttribArray((GLuint)loc);
        glVertexAttribPointer((GLuint)loc, comps, (GLenum)glt, norm ? GL_TRUE : GL_FALSE,
                              stride, (const void *)(uintptr_t)decl[i].offset);
        used[loc] = 1;
    }
    if (g_err == 15) return -1;
    glViewport((GLint)st->viewport[0], (GLint)st->viewport[1],
               (GLsizei)st->viewport[2], (GLsizei)st->viewport[3]);
    if (st->scissor_test) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(st->scissor[0], st->scissor[1], st->scissor[2], st->scissor[3]);
    } else glDisable(GL_SCISSOR_TEST);
    apply_common_state(st);
    glUniformMatrix4fv(g_uMVP, 1, GL_FALSE, st->mvp);
    if (g_uFlipY >= 0) glUniform1f(g_uFlipY, g_bound_high_top ? 1.0f : -1.0f);
    glUniform1i(g_uTex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, (GLuint)tx);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)tex_filter(st->min_filter));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)tex_filter(st->mag_filter));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)tex_wrap(st->wrap_s));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)tex_wrap(st->wrap_t));
    glDrawElements(prim_mode(prim_type), (GLsizei)index_count, GL_UNSIGNED_SHORT,
                   (const void *)(uintptr_t)index_offset_bytes);
    for (int i = 0; i < 16; i++) if (used[i]) glDisableVertexAttribArray((GLuint)i);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    return 0;
#else
    (void)vb_id; (void)ib_id; (void)index_count; (void)index_offset_bytes;
    (void)decl; (void)ndecl; (void)stride; (void)tex_id; (void)program; (void)st;
    g_err = 99; return -1;
#endif
}

int gles_render_draw_arrays(int vb_id, uint32_t vertex_count,
                            const GlesVertexElement *decl, int ndecl, int stride,
                            int tex_id, uint32_t program, uint32_t prim_type,
                            const GlesState *st) {
#ifdef __ANDROID__
    if (!g_ready || !st || !decl || ndecl <= 0 || !vertex_count) { g_err = 3; return -1; }
    auto vb = g_bufs.find(vb_id);
    if (vb == g_bufs.end()) { g_err = 14; return -1; }
    int tx = program ? 0 : tex_for(tex_id);
    if (!program && !tx) { g_err = 10; return -1; }
    GLuint prog = program ? program : g_prog;
    glUseProgram(prog);
    glBindVertexArray(ctx_vao());
    glBindBuffer(GL_ARRAY_BUFFER, vb->second.id);
    int used[16] = {0};
    for (int i = 0; i < ndecl && i < 16; i++) {
        uint32_t glt; int comps; bool norm;
        if (!gles::map_decl_type(decl[i].type, &glt, &comps, &norm)) { g_err = 15; break; }
        int loc = gles::decl_attrib_location(decl[i].usage, decl[i].usage_index);
        if (loc < 0 || loc >= 16) continue;
        glEnableVertexAttribArray((GLuint)loc);
        glVertexAttribPointer((GLuint)loc, comps, (GLenum)glt, norm ? GL_TRUE : GL_FALSE,
                              stride, (const void *)(uintptr_t)decl[i].offset);
        used[loc] = 1;
    }
    if (g_err == 15) return -1;
    glViewport((GLint)st->viewport[0], (GLint)st->viewport[1],
               (GLsizei)st->viewport[2], (GLsizei)st->viewport[3]);
    if (st->scissor_test) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(st->scissor[0], st->scissor[1], st->scissor[2], st->scissor[3]);
    } else glDisable(GL_SCISSOR_TEST);
    apply_common_state(st);
    if (!program) {
        glUniformMatrix4fv(g_uMVP, 1, GL_FALSE, st->mvp);
        if (g_uFlipY >= 0) glUniform1f(g_uFlipY, g_bound_high_top ? 1.0f : -1.0f);
        glUniform1i(g_uTex, 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, (GLuint)tx);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)tex_filter(st->min_filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)tex_filter(st->mag_filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)tex_wrap(st->wrap_s));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)tex_wrap(st->wrap_t));
    }
    glDrawArrays(prim_mode(prim_type), 0, (GLsizei)vertex_count);
    for (int i = 0; i < 16; i++) if (used[i]) glDisableVertexAttribArray((GLuint)i);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return 0;
#else
    (void)vb_id; (void)vertex_count; (void)decl; (void)ndecl; (void)stride;
    (void)tex_id; (void)program; (void)st; g_err = 99; return -1;
#endif
}

int gles_render_create_target_from_texture(int id, int tex_id, uint32_t w, uint32_t h) {
#ifdef __ANDROID__
    if (!g_ready) { g_err = 3; return -1; }
    auto ti = g_tex.find(tex_id);
    if (ti == g_tex.end() || !ti->second.id) { g_err = 10; return -1; }
    Target &t = g_targets[id];
    uintptr_t ck = gl_ctx_key();
    auto fit = t.fbos.find(ck);
    if (fit != t.fbos.end()) {
        if (fit->second.first) glDeleteFramebuffers(1, &fit->second.first);
        t.fbos.erase(fit);
    }
    if (t.tex && t.owns_tex) glDeleteTextures(1, &t.tex);
    if (t.rbo) glDeleteRenderbuffers(1, &t.rbo);
    t.gen++;
    t.tex = ti->second.id;
    t.w = w; t.h = h;
    t.owns_tex = false;
    t.high_top = false;
    glGenRenderbuffers(1, &t.rbo);
    glBindRenderbuffer(GL_RENDERBUFFER, t.rbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, (GLsizei)w, (GLsizei)h);
    target_fbo(t);
    int ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok) { g_err = 8; return -1; }
    return 0;
#else
    (void)id; (void)tex_id; (void)w; (void)h; g_err = 99; return -1;
#endif
}

int gles_render_update_subtexture(int id, uint32_t d3dfmt, uint32_t x, uint32_t y,
                                  uint32_t w, uint32_t h, const uint8_t *data) {
#ifdef __ANDROID__
    if (!g_ready || !data) { g_err = 3; return -1; }
    if (d3dfmt != gles::D3DFMT_A8R8G8B8 && d3dfmt != gles::D3DFMT_X8R8G8B8) {
        g_err = 16; return -1;
    }
    auto it = g_tex.find(id);
    if (it == g_tex.end() || !it->second.id) { g_err = 10; return -1; }
    std::vector<uint8_t> conv;
    const uint8_t *src = data;
    if (gles::needs_bgra_swizzle(d3dfmt)) {
        conv.resize((size_t)w * h * 4);
        for (size_t i = 0; i < (size_t)w * h * 4; i += 4) {
            conv[i] = data[i + 2]; conv[i + 1] = data[i + 1];
            conv[i + 2] = data[i]; conv[i + 3] = data[i + 3];
        }
        src = conv.data();
    }
    glBindTexture(GL_TEXTURE_2D, it->second.id);
    glTexSubImage2D(GL_TEXTURE_2D, 0, (GLint)x, (GLint)y, (GLsizei)w, (GLsizei)h,
                    GL_RGBA, GL_UNSIGNED_BYTE, src);
    return 0;
#else
    (void)id; (void)d3dfmt; (void)x; (void)y; (void)w; (void)h; (void)data;
    g_err = 99; return -1;
#endif
}

// Helper for multi-stream draws: binds each declaration attribute from its stream buffer.
bool bind_decl_streams(const GlesVertexElement *decl, int ndecl,
                       const GlesStreamBinding *streams, int nstreams, int *used) {
#ifdef __ANDROID__
    for (int i = 0; i < 16; i++) used[i] = 0;
    for (int i = 0; i < ndecl && i < 32; i++) {
        int s = decl[i].stream;
        if (s < 0 || s >= nstreams) return false;
        auto vb = g_bufs.find(streams[s].vb_id);
        if (vb == g_bufs.end()) return false;
        uint32_t glt; int comps; bool norm;
        if (!gles::map_decl_type(decl[i].type, &glt, &comps, &norm)) return false;
        int loc = gles::decl_attrib_location(decl[i].usage, decl[i].usage_index);
        if (loc < 0 || loc >= 16) continue;
        glBindBuffer(GL_ARRAY_BUFFER, vb->second.id);
        glEnableVertexAttribArray((GLuint)loc);
        glVertexAttribPointer((GLuint)loc, comps, (GLenum)glt, norm ? GL_TRUE : GL_FALSE,
                              (GLsizei)streams[s].stride,
                              (const void *)(uintptr_t)(streams[s].offset + decl[i].offset));
        used[loc] = 1;
    }
    return true;
#endif
    (void)decl; (void)ndecl; (void)streams; (void)nstreams; (void)used;
    return false;
}

int gles_render_draw_indexed_streams(int ib_id, uint32_t index_count,
                                     uint32_t index_offset_bytes,
                                     const GlesVertexElement *decl, int ndecl,
                                     const GlesStreamBinding *streams, int nstreams,
                                     int tex_id, uint32_t program, uint32_t prim_type,
                                     const GlesState *st) {
#ifdef __ANDROID__
    if (!g_ready || !st || !decl || !streams || ndecl <= 0 || nstreams <= 0 || !index_count) {
        g_err = 3; return -1;
    }
    auto ib = g_bufs.find(ib_id);
    if (ib == g_bufs.end()) { g_err = 14; return -1; }
    int tx = program ? 0 : tex_for(tex_id);
    if (!program && !tx) { g_err = 10; return -1; }
    GLuint prog = program ? program : g_prog;
    glUseProgram(prog);
    glBindVertexArray(ctx_vao());
    int used[16];
    if (!bind_decl_streams(decl, ndecl, streams, nstreams, used)) { g_err = 15; return -1; }
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib->second.id);
    glViewport((GLint)st->viewport[0], (GLint)st->viewport[1],
               (GLsizei)st->viewport[2], (GLsizei)st->viewport[3]);
    if (st->scissor_test) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(st->scissor[0], st->scissor[1], st->scissor[2], st->scissor[3]);
    } else glDisable(GL_SCISSOR_TEST);
    apply_common_state(st);
    if (!program) {
        glUniformMatrix4fv(g_uMVP, 1, GL_FALSE, st->mvp);
        if (g_uFlipY >= 0) glUniform1f(g_uFlipY, g_bound_high_top ? 1.0f : -1.0f);
        glUniform1i(g_uTex, 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, (GLuint)tx);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)tex_filter(st->min_filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)tex_filter(st->mag_filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)tex_wrap(st->wrap_s));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)tex_wrap(st->wrap_t));
    }
    glDrawElements(prim_mode(prim_type), (GLsizei)index_count, GL_UNSIGNED_SHORT,
                   (const void *)(uintptr_t)index_offset_bytes);
    for (int i = 0; i < 16; i++) if (used[i]) glDisableVertexAttribArray((GLuint)i);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    return 0;
#else
    (void)ib_id; (void)index_count; (void)index_offset_bytes; (void)decl; (void)ndecl;
    (void)streams; (void)nstreams; (void)tex_id; (void)program; (void)st;
    g_err = 99; return -1;
#endif
}

int gles_render_draw_arrays_streams(uint32_t vertex_count,
                                    const GlesVertexElement *decl, int ndecl,
                                    const GlesStreamBinding *streams, int nstreams,
                                    int tex_id, uint32_t program, uint32_t prim_type,
                                    const GlesState *st) {
#ifdef __ANDROID__
    if (!g_ready || !st || !decl || !streams || ndecl <= 0 || nstreams <= 0 || !vertex_count) {
        g_err = 3; return -1;
    }
    int tx = program ? 0 : tex_for(tex_id);
    if (!program && !tx) { g_err = 10; return -1; }
    GLuint prog = program ? program : g_prog;
    glUseProgram(prog);
    glBindVertexArray(ctx_vao());
    int used[16];
    if (!bind_decl_streams(decl, ndecl, streams, nstreams, used)) { g_err = 15; return -1; }
    glViewport((GLint)st->viewport[0], (GLint)st->viewport[1],
               (GLsizei)st->viewport[2], (GLsizei)st->viewport[3]);
    if (st->scissor_test) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(st->scissor[0], st->scissor[1], st->scissor[2], st->scissor[3]);
    } else glDisable(GL_SCISSOR_TEST);
    apply_common_state(st);
    if (!program) {
        glUniformMatrix4fv(g_uMVP, 1, GL_FALSE, st->mvp);
        if (g_uFlipY >= 0) glUniform1f(g_uFlipY, g_bound_high_top ? 1.0f : -1.0f);
        glUniform1i(g_uTex, 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, (GLuint)tx);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)tex_filter(st->min_filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)tex_filter(st->mag_filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)tex_wrap(st->wrap_s));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)tex_wrap(st->wrap_t));
    }
    glDrawArrays(prim_mode(prim_type), 0, (GLsizei)vertex_count);
    for (int i = 0; i < 16; i++) if (used[i]) glDisableVertexAttribArray((GLuint)i);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return 0;
#else
    (void)vertex_count; (void)decl; (void)ndecl; (void)streams; (void)nstreams;
    (void)tex_id; (void)program; (void)st; g_err = 99; return -1;
#endif
}

static int uniform_array_count(GLuint program, const char *name) {
    GLint n = 0;
    glGetProgramiv(program, GL_ACTIVE_UNIFORMS, &n);
    char uname[128];
    for (GLint i = 0; i < n; i++) {
        GLsizei len = 0; GLint size = 0; GLenum type = 0;
        glGetActiveUniform(program, (GLuint)i, sizeof uname, &len, &size, &type, uname);
        size_t nl = strlen(name);
        if (strcmp(uname, name) == 0 ||
            (strncmp(uname, name, nl) == 0 && uname[nl] == '['))
            return size;
    }
    return 0;
}

int gles_render_program_constants(uint32_t program, int pixel,
                                  const float *vec4_data, int count) {
#ifdef __ANDROID__
    if (!g_ready || !program || !vec4_data || count <= 0) { g_err = 3; return -1; }
    glUseProgram((GLuint)program);
    const char *name = pixel ? "pc" : "c";
    GLint loc = glGetUniformLocation((GLuint)program, name);
    if (loc < 0) {
        char first[8];
        snprintf(first, sizeof first, "%s[0]", name);
        loc = glGetUniformLocation((GLuint)program, first);
    }
    int active = uniform_array_count((GLuint)program, name);
    if (active > 0 && count > active) count = active;
    if (loc >= 0) glUniform4fv(loc, count, vec4_data);
    return 0;
#else
    (void)program; (void)pixel; (void)vec4_data; (void)count; g_err = 99; return -1;
#endif
}

int gles_render_program_int_constants(uint32_t program, int pixel,
                                      const int32_t *ivec4_data, int count) {
#ifdef __ANDROID__
    if (!g_ready || !program || !ivec4_data || count <= 0) { g_err = 3; return -1; }
    glUseProgram((GLuint)program);
    const char *name = pixel ? "pi" : "i";
    GLint loc = glGetUniformLocation((GLuint)program, name);
    if (loc < 0) {
        char first[8];
        snprintf(first, sizeof first, "%s[0]", name);
        loc = glGetUniformLocation((GLuint)program, first);
    }
    int active = uniform_array_count((GLuint)program, name);
    if (active > 0 && count > active) count = active;
    if (loc >= 0) glUniform4iv(loc, count, ivec4_data);
    return 0;
#else
    (void)program; (void)pixel; (void)ivec4_data; (void)count; g_err = 99; return -1;
#endif
}

int gles_render_program_samplers(uint32_t program, const int *tex_ids, const int *kinds,
                                 int count, const GlesState *st) {
#ifdef __ANDROID__
    if (!g_ready || !program || !tex_ids || count <= 0) { g_err = 3; return -1; }
    glUseProgram((GLuint)program);
    if (count > 16) count = 16;
    for (int i = 0; i < count; i++) {
        int kind = kinds ? kinds[i] : 1;
        GLenum target = kind == 2 ? GL_TEXTURE_CUBE_MAP : kind == 3 ? GL_TEXTURE_3D : GL_TEXTURE_2D;
        GLuint tid = 0;
        if (tex_ids[i] > 0) {
            auto ti = g_tex.find(tex_ids[i]);
            if (ti != g_tex.end()) tid = ti->second.id;
        }
        glActiveTexture(GL_TEXTURE0 + (GLenum)i);
        glBindTexture(target, tid);
        if (tid && st) {
            glTexParameteri(target, GL_TEXTURE_MIN_FILTER, (GLint)tex_filter(st->min_filter));
            glTexParameteri(target, GL_TEXTURE_MAG_FILTER, (GLint)tex_filter(st->mag_filter));
            glTexParameteri(target, GL_TEXTURE_WRAP_S, (GLint)tex_wrap(st->wrap_s));
            glTexParameteri(target, GL_TEXTURE_WRAP_T, (GLint)tex_wrap(st->wrap_t));
        }
        char name[16];
        snprintf(name, sizeof name, "uTex%d", i);
        GLint loc = glGetUniformLocation((GLuint)program, name);
        if (loc >= 0) glUniform1i(loc, i);
    }
    return 0;
#else
    (void)program; (void)tex_ids; (void)kinds; (void)count; (void)st; g_err = 99; return -1;
#endif
}

int gles_render_program_alpha_test(uint32_t program, int enabled, int func, float ref) {
#ifdef __ANDROID__
    if (!g_ready || !program) { g_err = 3; return -1; }
    glUseProgram((GLuint)program);
    GLint loc = glGetUniformLocation((GLuint)program, "uAlphaTest");
    if (loc >= 0) glUniform1i(loc, enabled != 0);
    loc = glGetUniformLocation((GLuint)program, "uAlphaFunc");
    if (loc >= 0) glUniform1i(loc, func);
    loc = glGetUniformLocation((GLuint)program, "uAlphaRef");
    if (loc >= 0) glUniform1f(loc, ref);
    return 0;
#else
    (void)program; (void)enabled; (void)func; (void)ref; g_err = 99; return -1;
#endif
}

int gles_render_target_size(int id, uint32_t *w, uint32_t *h) {
    auto it = g_targets.find(id);
    if (it == g_targets.end()) return -1;
    if (w) *w = it->second.w;
    if (h) *h = it->second.h;
    return 0;
}

int gles_render_blit_rect(int src_id, int32_t sx0, int32_t sy0, int32_t sx1, int32_t sy1,
                          int dst_id, int32_t dx0, int32_t dy0, int32_t dx1, int32_t dy1,
                          int linear) {
#ifdef __ANDROID__
    if (!g_ready) { g_err = 3; return -1; }
    if (src_id == dst_id) return 0;
    auto si = g_targets.find(src_id), di = g_targets.find(dst_id);
    if (si == g_targets.end() || di == g_targets.end()) { g_err = 9; return -1; }
    const Target &s = si->second, &d = di->second;
    int32_t sw = (int32_t)s.w, sh = (int32_t)s.h, dw = (int32_t)d.w, dh = (int32_t)d.h;
    if (sx1 <= sx0) { sx0 = 0; sx1 = sw; }
    if (sy1 <= sy0) { sy0 = 0; sy1 = sh; }
    if (dx1 <= dx0) { dx0 = 0; dx1 = dw; }
    if (dy1 <= dy0) { dy0 = 0; dy1 = dh; }
    if (sx0 < 0) sx0 = 0; if (sy0 < 0) sy0 = 0;
    if (sx1 > sw) sx1 = sw; if (sy1 > sh) sy1 = sh;
    if (dx0 < 0) dx0 = 0; if (dy0 < 0) dy0 = 0;
    if (dx1 > dw) dx1 = dw; if (dy1 > dh) dy1 = dh;
    if (sx1 <= sx0 || sy1 <= sy0 || dx1 <= dx0 || dy1 <= dy0) return 0;
    /* Map D3D top-left rectangles according to each target's storage orientation. */
    int32_t gsx0 = sx0, gsy0 = s.high_top ? sh - sy1 : sy0,
            gsx1 = sx1, gsy1 = s.high_top ? sh - sy0 : sy1;
    int32_t gdx0 = dx0, gdy0 = d.high_top ? dh - dy1 : dy0,
            gdx1 = dx1, gdy1 = d.high_top ? dh - dy0 : dy1;
    while (glGetError() != GL_NO_ERROR) {}
    GLuint sf = target_fbo(si->second), df = target_fbo(di->second);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, sf);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, df);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBlitFramebuffer(gsx0, gsy0, gsx1, gsy1, gdx0, gdy0, gdx1, gdy1,
                      GL_COLOR_BUFFER_BIT, linear ? GL_LINEAR : GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return glGetError() == GL_NO_ERROR ? 0 : -1;
#else
    (void)src_id; (void)sx0; (void)sy0; (void)sx1; (void)sy1;
    (void)dst_id; (void)dx0; (void)dy0; (void)dx1; (void)dy1; (void)linear;
    g_err = 99; return -1;
#endif
}

int gles_render_color_fill(int target_id, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                           uint32_t argb) {
#ifdef __ANDROID__
    if (!g_ready) { g_err = 3; return -1; }
    auto it = g_targets.find(target_id);
    if (it == g_targets.end()) { g_err = 9; return -1; }
    const Target &t = it->second;
    target_fbo(it->second);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_BLEND);
    glClearColor(((argb >> 16) & 0xFF) / 255.0f, ((argb >> 8) & 0xFF) / 255.0f,
                 (argb & 0xFF) / 255.0f, ((argb >> 24) & 0xFF) / 255.0f);
    if (x1 > x0 && y1 > y0) {
        glEnable(GL_SCISSOR_TEST);
        GLint gy = t.high_top ? (GLint)t.h - y1 : y0;
        glScissor(x0, gy, x1 - x0, y1 - y0);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    return 0;
#else
    (void)target_id; (void)x0; (void)y0; (void)x1; (void)y1; (void)argb;
    g_err = 99; return -1;
#endif
}

static const char *kCompVS =
    "#version 300 es\n"
    "out vec2 vUV;\n"
    "void main() {\n"
    "  vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);\n"
    "  vUV = p * 0.5 + 0.5; gl_Position = vec4(p, 0.0, 1.0);\n"
    "}\n";
static const char *kCompFS =
    "#version 300 es\n"
    "precision highp float;\n"
    "uniform sampler2D uCur; uniform sampler2D uPrev; uniform sampler2D uOverride; uniform sampler2D uOverlay;\n"
    "uniform vec2 uFrame; uniform float uPrevW;\n"
    "uniform int uUsePrev; uniform int uUseOverride; uniform int uUseOverlay; uniform int uCheck;\n"
    "in vec2 vUV; out vec4 o;\n"
    "vec4 sampleFrame(sampler2D s, vec2 uv) {\n"
    "  if (uCheck == 0) return texture(s, uv);\n"
    "  float yTop = (1.0 - uv.y) * uFrame.y;\n"
    "  float row = floor(yTop);\n"
    "  float maxS = max(uFrame.y * 0.5 - 1.0, 0.0);\n"
    "  float s0 = min(floor(row * 0.5), maxS);\n"
    "  float s1 = min(s0 + 1.0, maxS);\n"
    "  vec2 uv0 = vec2(uv.x, 1.0 - (s0 + 0.5) / uFrame.y);\n"
    "  vec2 uv1 = vec2(uv.x, 1.0 - (s1 + 0.5) / uFrame.y);\n"
    "  vec4 c0 = texture(s, uv0); vec4 c1 = texture(s, uv1);\n"
    "  return mix(c0, 0.5 * (c0 + c1), mod(row, 2.0));\n"
    "}\n"
    "void main() {\n"
    "  vec4 base;\n"
    "  if (uUseOverride != 0) base = sampleFrame(uOverride, vUV);\n"
    "  else if (uUsePrev != 0) {\n"
    "    vec4 c = sampleFrame(uCur, vUV); vec4 p = sampleFrame(uPrev, vUV);\n"
    "    base = p * uPrevW + c * (1.0 - uPrevW);\n"
    "  } else base = sampleFrame(uCur, vUV);\n"
    "  if (uUseOverlay != 0) {\n"
    "    vec4 ov = texture(uOverlay, vUV);\n"
    "    base.rgb = ov.rgb + base.rgb * (1.0 - ov.a);\n"
    "  }\n"
    "  o = vec4(base.rgb, 1.0);\n"
    "}\n";

static bool ensure_comp_program(void) {
    if (g_cb_prog) return true;
    GLuint vs = compile(GL_VERTEX_SHADER, kCompVS);
    GLuint fs = compile(GL_FRAGMENT_SHADER, kCompFS);
    if (!vs || !fs) { if (vs) glDeleteShader(vs); if (fs) glDeleteShader(fs); return false; }
    GLuint p = glCreateProgram();
    glAttachShader(p, vs); glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs); glDeleteShader(fs);
    GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { glDeleteProgram(p); return false; }
    g_cb_prog = p;
    return true;
}

int gles_render_target_set_high_top(int id, int high_top) {
    auto it = g_targets.find(id);
    if (it == g_targets.end()) return -1;
    it->second.high_top = high_top != 0;
    return 0;
}

int gles_render_copy_target(int dst_id, int src_id) {
#ifdef __ANDROID__
    if (!g_ready) { g_err = 3; return -1; }
    auto si = g_targets.find(src_id), di = g_targets.find(dst_id);
    if (si == g_targets.end() || di == g_targets.end()) { g_err = 9; return -1; }
    while (glGetError() != GL_NO_ERROR) {}
    GLuint sf = target_fbo(si->second), df = target_fbo(di->second);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, sf);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, df);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBlitFramebuffer(0, 0, (GLint)si->second.w, (GLint)si->second.h,
                      0, 0, (GLint)di->second.w, (GLint)di->second.h,
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return glGetError() == GL_NO_ERROR ? 0 : -1;
#else
    (void)dst_id; (void)src_id; g_err = 99; return -1;
#endif
}

int gles_render_upload_target_bgra_high_top(int id, const uint8_t *bgra_topdown,
                                            uint32_t w, uint32_t h) {
#ifdef __ANDROID__
    if (!g_ready || !bgra_topdown) { g_err = 3; return -1; }
    auto it = g_targets.find(id);
    if (it == g_targets.end() || it->second.w != w || it->second.h != h) { g_err = 9; return -1; }
    std::vector<uint8_t> rgba((size_t)w * h * 4);
    for (uint32_t r = 0; r < h; r++) {
        const uint8_t *src = bgra_topdown + (size_t)(h - 1 - r) * w * 4;
        uint8_t *dst = rgba.data() + (size_t)r * w * 4;
        for (uint32_t x = 0; x < w; x++) {
            dst[x * 4 + 0] = src[x * 4 + 2];
            dst[x * 4 + 1] = src[x * 4 + 1];
            dst[x * 4 + 2] = src[x * 4 + 0];
            dst[x * 4 + 3] = src[x * 4 + 3];
        }
    }
    glBindTexture(GL_TEXTURE_2D, it->second.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)w, (GLsizei)h, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    it->second.high_top = true;
    return 0;
#else
    (void)id; (void)bgra_topdown; (void)w; (void)h; g_err = 99; return -1;
#endif
}

int gles_render_present_composite(int cur_id, int prev_id, float prev_weight, int override_id,
                                  int checkerboard, uint32_t overlay_tex) {
#ifdef __ANDROID__
    if (!g_ready) { g_err = 3; return -1; }
    auto ci = g_targets.find(cur_id);
    if (ci == g_targets.end()) { g_err = 9; return -1; }
    GLuint prev_tex = ci->second.tex, over_tex = ci->second.tex;
    if (prev_id >= 0) {
        auto pi = g_targets.find(prev_id);
        if (pi == g_targets.end()) { g_err = 9; return -1; }
        prev_tex = pi->second.tex;
    }
    if (override_id >= 0) {
        auto oi = g_targets.find(override_id);
        if (oi == g_targets.end()) { g_err = 9; return -1; }
        over_tex = oi->second.tex;
    }
    if (!ensure_comp_program()) { g_err = 12; return -1; }
    uint32_t ww = 0, wh = 0;
    if (gles_backend_window_size(&ww, &wh) != 0 || !ww || !wh) {
        ww = ci->second.w; wh = ci->second.h;
    }
    while (glGetError() != GL_NO_ERROR) {}
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, (GLsizei)ww, (GLsizei)wh);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glUseProgram(g_cb_prog);
    GLuint texs[4] = { ci->second.tex, prev_tex, over_tex,
                       overlay_tex ? overlay_tex : ci->second.tex };
    const char *names[4] = { "uCur", "uPrev", "uOverride", "uOverlay" };
    for (int i = 0; i < 4; i++) {
        glActiveTexture(GL_TEXTURE0 + (GLenum)i);
        glBindTexture(GL_TEXTURE_2D, texs[i]);
        GLint loc = glGetUniformLocation(g_cb_prog, names[i]);
        if (loc >= 0) glUniform1i(loc, i);
    }
    GLint loc = glGetUniformLocation(g_cb_prog, "uFrame");
    if (loc >= 0) glUniform2f(loc, (float)ci->second.w, (float)ci->second.h);
    loc = glGetUniformLocation(g_cb_prog, "uPrevW");
    if (loc >= 0) glUniform1f(loc, prev_weight);
    if (glGetUniformLocation(g_cb_prog, "uUsePrev") >= 0)
        glUniform1i(glGetUniformLocation(g_cb_prog, "uUsePrev"), prev_id >= 0 ? 1 : 0);
    if (glGetUniformLocation(g_cb_prog, "uUseOverride") >= 0)
        glUniform1i(glGetUniformLocation(g_cb_prog, "uUseOverride"), override_id >= 0 ? 1 : 0);
    if (glGetUniformLocation(g_cb_prog, "uUseOverlay") >= 0)
        glUniform1i(glGetUniformLocation(g_cb_prog, "uUseOverlay"), overlay_tex ? 1 : 0);
    if (glGetUniformLocation(g_cb_prog, "uCheck") >= 0)
        glUniform1i(glGetUniformLocation(g_cb_prog, "uCheck"), checkerboard ? 1 : 0);
    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glDeleteVertexArrays(1, &vao);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    GLenum pe = glGetError();
    if (pe != GL_NO_ERROR) {
        static int pbad;
        if (pbad++ < 10)
            fprintf(stderr, "renderer: GLES3 present composite error 0x%x cur=%d tex=%u ov=%u check=%d\n",
                    (unsigned)pe, cur_id, ci->second.tex, overlay_tex, checkerboard);
        return -1;
    }
    return 0;
#else
    (void)cur_id; (void)prev_id; (void)prev_weight; (void)override_id;
    (void)checkerboard; (void)overlay_tex; g_err = 99; return -1;
#endif
}

int gles_render_blit_to_window(int src_id) {
    return gles_render_present_composite(src_id, -1, 0.0f, -1, 0, 0);
}

int gles_render_present_window(int src_id, int checkerboard) {
    return gles_render_present_composite(src_id, -1, 0.0f, -1, checkerboard, 0);
}

uint32_t gles_render_compile_d3d9_shader(int pixel, const uint32_t *tokens, size_t count) {
#ifdef __ANDROID__
    if (!g_ready) { g_err = 3; return 0; }
    std::string glsl;
    if (!gles_shader::translate(tokens, count, pixel != 0, &glsl)) { g_err = 11; return 0; }
    GLuint s = compile(pixel ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER, glsl.c_str());
    if (!s) { g_err = 12; return 0; }
    return (uint32_t)s;
#else
    (void)pixel; (void)tokens; (void)count; g_err = 99; return 0;
#endif
}

uint32_t gles_render_link_program(uint32_t vs, uint32_t fs) {
#ifdef __ANDROID__
    if (!g_ready || !vs || !fs) { g_err = 3; return -1; }
    GLuint p = glCreateProgram();
    glAttachShader(p, (GLuint)vs); glAttachShader(p, (GLuint)fs);
    glLinkProgram(p);
    GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint n = 0; glGetProgramiv(p, GL_INFO_LOG_LENGTH, &n);
        std::vector<char> log((size_t)(n > 1 ? n : 1));
        glGetProgramInfoLog(p, (GLsizei)log.size(), nullptr, log.data());
        fprintf(stderr, "renderer: GLES3 program link failed: %s\n", log.data());
        char path[1200];
        if (auto vi = g_shader_src.find((GLuint)vs); vi != g_shader_src.end()) {
            snprintf(path, sizeof path, "%s/gles_failed_vs.glsl", g_save_dir);
            if (FILE *f = fopen(path, "w")) { fputs(vi->second.c_str(), f); fclose(f); }
        }
        if (auto pi = g_shader_src.find((GLuint)fs); pi != g_shader_src.end()) {
            snprintf(path, sizeof path, "%s/gles_failed_ps.glsl", g_save_dir);
            if (FILE *f = fopen(path, "w")) { fputs(pi->second.c_str(), f); fclose(f); }
        }
        glDeleteProgram(p); g_err = 13; return 0;
    }
    return (uint32_t)p;
#else
    (void)vs; (void)fs; g_err = 99; return 0;
#endif
}

int gles_render_use_program(uint32_t program) {
#ifdef __ANDROID__
    if (!g_ready || !program) { g_err = 3; return -1; }
    glUseProgram((GLuint)program);
    return 0;
#else
    (void)program; g_err = 99; return -1;
#endif
}

int gles_render_read_pixel(int x, int y, uint8_t out[4]) {
#ifdef __ANDROID__
    if (!g_ready || !out) { g_err = 3; return -1; }
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out);
    return 0;
#else
    (void)x; (void)y; (void)out; g_err = 99; return -1;
#endif
}

int gles_render_program_flip_y(uint32_t program, float flip_y) {
#ifdef __ANDROID__
    if (!g_ready || !program) { g_err = 3; return -1; }
    glUseProgram((GLuint)program);
    GLint loc = glGetUniformLocation((GLuint)program, "uFlipY");
    if (loc >= 0) glUniform1f(loc, flip_y);
    return 0;
#else
    (void)program; (void)flip_y; g_err = 99; return -1;
#endif
}

int gles_render_read_target(int id, uint8_t *rgba) {
#ifdef __ANDROID__
    if (!g_ready || !rgba) { g_err = 3; return -1; }
    auto it = g_targets.find(id);
    if (it == g_targets.end()) { g_err = 9; return -1; }
    target_fbo(it->second);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glFinish();
    glReadPixels(0, 0, (GLsizei)it->second.w, (GLsizei)it->second.h,
                 GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    if (g_cur_target == 0) glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return 0;
#else
    (void)id; (void)rgba; g_err = 99; return -1;
#endif
}


int gles_render_last_error(void) {
#ifdef __ANDROID__
    return g_err;
#else
    return 99;
#endif
}

} // extern "C"
