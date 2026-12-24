// Direct GLES 3 touch-overlay renderer. It draws the same XYZRHW vertices the
// D3D9 host path draws (pixel coordinates, ARGB diffuse, one RGBA texture) into
// an off-screen GLES FBO texture that the presentation pass composites over
// the game frame. FBO/VAO state is per EGL context; GL objects are shared.
#include "gles_overlay.h"
#include "gles_render.h"
#include <map>
#include <vector>
#include <cstring>
#include <cstdio>

extern "C" int gles_backend_make_current(void);
extern "C" int gles_backend_direct_available(void);
extern "C" int gles_bridge_direct_presenting(void);

#ifdef __ANDROID__
#include <GLES3/gl3.h>
#include <EGL/egl.h>

namespace {
const char *kVS =
    "#version 300 es\n"
    "layout(location=0) in vec2 aPos;\n"
    "layout(location=1) in vec4 aColor;\n"
    "layout(location=2) in vec2 aUV;\n"
    "uniform vec2 uScreen;\n"
    "out vec4 vColor; out vec2 vUV;\n"
    "void main() {\n"
    "  vColor = aColor; vUV = aUV;\n"
    "  gl_Position = vec4(aPos.x / uScreen.x * 2.0 - 1.0,\n"
    "                     1.0 - aPos.y / uScreen.y * 2.0, 0.0, 1.0);\n"
    "}\n";
const char *kFS =
    "#version 300 es\n"
    "precision mediump float;\n"
    "in vec4 vColor; in vec2 vUV; uniform sampler2D uTex;\n"
    "out vec4 oColor;\n"
    "void main() { vec4 c = texture(uTex, vUV) * vColor; oColor = vec4(c.rgb * c.a, c.a); }\n";

struct OverlayCtx {
    GLuint vao = 0;
    GLuint fbo = 0;
    uint32_t fbo_w = 0, fbo_h = 0, fbo_gen = 0;
};

std::map<void *, GLuint> g_tex;
std::map<uintptr_t, OverlayCtx> g_ctxs;
GLuint g_prog, g_vbo, g_white, g_fb_tex;
uint32_t g_fb_w, g_fb_h, g_tex_w, g_tex_h, g_fb_gen;
thread_local uint32_t g_cur_tex;
thread_local bool g_active;
bool g_frame_drawn;

GLuint compile_shader(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { glDeleteShader(s); return 0; }
    return s;
}

bool ensure_program() {
    if (!g_prog) {
        GLuint vs = compile_shader(GL_VERTEX_SHADER, kVS);
        GLuint fs = compile_shader(GL_FRAGMENT_SHADER, kFS);
        if (!vs || !fs) { if (vs) glDeleteShader(vs); if (fs) glDeleteShader(fs); return false; }
        GLuint p = glCreateProgram();
        glAttachShader(p, vs);
        glAttachShader(p, fs);
        glLinkProgram(p);
        GLint ok = 0;
        glGetProgramiv(p, GL_LINK_STATUS, &ok);
        glDeleteShader(vs);
        glDeleteShader(fs);
        if (!ok) { glDeleteProgram(p); return false; }
        g_prog = p;
    }
    if (!g_vbo) glGenBuffers(1, &g_vbo);
    return g_vbo != 0;
}

bool ensure_white() {
    if (g_white) return true;
    glGenTextures(1, &g_white);
    glBindTexture(GL_TEXTURE_2D, g_white);
    const uint8_t px[4] = {255, 255, 255, 255};
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return true;
}

OverlayCtx &overlay_ctx() {
    uintptr_t k = (uintptr_t)eglGetCurrentContext();
    OverlayCtx &c = g_ctxs[k];
    if (!c.vao) {
        glGenVertexArrays(1, &c.vao);
        glBindVertexArray(c.vao);
        glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 32, (const void *)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 32, (const void *)8);
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 32, (const void *)24);
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }
    return c;
}

bool ensure_fbo(OverlayCtx &c) {
    if (c.fbo && (c.fbo_w != g_fb_w || c.fbo_h != g_fb_h || c.fbo_gen != g_fb_gen)) {
        glDeleteFramebuffers(1, &c.fbo);
        c.fbo = 0;
    }
    if (c.fbo) {
        glBindFramebuffer(GL_FRAMEBUFFER, c.fbo);
        return true;
    }
    glGenFramebuffers(1, &c.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, c.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_fb_tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &c.fbo);
        c.fbo = 0;
        return false;
    }
    c.fbo_w = g_fb_w; c.fbo_h = g_fb_h; c.fbo_gen = g_fb_gen;
    return true;
}
} // namespace
#endif

struct GlesOverlayLock {
    GlesOverlayLock() { gles_render_lock(); }
    ~GlesOverlayLock() { gles_render_unlock(); }
};

extern "C" int gles_overlay_active(void) {
#ifdef __ANDROID__
    return g_active ? 1 : 0;
#else
    return 0;
#endif
}

extern "C" int gles_overlay_begin(uint32_t fb_width, uint32_t fb_height) {
    GlesOverlayLock lock;
#ifdef __ANDROID__
    if (!gles_bridge_direct_presenting() || !gles_backend_direct_available()) return 0;
    if (gles_backend_make_current() != 0) return 0;
    if (!ensure_program() || !ensure_white()) return 0;
    g_fb_w = fb_width ? fb_width : 1;
    g_fb_h = fb_height ? fb_height : 1;
    if (!g_fb_tex || g_tex_w != g_fb_w || g_tex_h != g_fb_h) {
        if (g_fb_tex) glDeleteTextures(1, &g_fb_tex);
        glGenTextures(1, &g_fb_tex);
        glBindTexture(GL_TEXTURE_2D, g_fb_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)g_fb_w, (GLsizei)g_fb_h,
                     0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        g_tex_w = g_fb_w; g_tex_h = g_fb_h;
        g_fb_gen++;
    }
    OverlayCtx &c = overlay_ctx();
    if (!ensure_fbo(c)) return 0;
    glViewport(0, 0, (GLsizei)g_fb_w, (GLsizei)g_fb_h);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(g_prog);
    GLint loc = glGetUniformLocation(g_prog, "uScreen");
    if (loc >= 0) glUniform2f(loc, (float)g_fb_w, (float)g_fb_h);
    loc = glGetUniformLocation(g_prog, "uTex");
    if (loc >= 0) glUniform1i(loc, 0);
    g_cur_tex = g_white;
    g_active = true;
    g_frame_drawn = true;
    return 1;
#else
    (void)fb_width; (void)fb_height;
    return 0;
#endif
}

extern "C" void gles_overlay_register_texture(void *key, const void *pixels,
                                              uint32_t width, uint32_t height,
                                              uint32_t pitch) {
    GlesOverlayLock lock;
#ifdef __ANDROID__
    if (!key || !pixels || !width || !height) return;
    if (!gles_backend_direct_available()) return;
    if (gles_backend_make_current() != 0) return;
    if (!pitch) pitch = width * 4;
    std::vector<uint8_t> rgba((size_t)width * height * 4);
    const bool bgra = pitch >= width * 4;
    for (uint32_t y = 0; y < height; y++) {
        const uint8_t *src = (const uint8_t *)pixels + (size_t)y * pitch;
        uint8_t *dst = rgba.data() + (size_t)y * width * 4;
        if (bgra) {
            for (uint32_t x = 0; x < width; x++) {
                dst[x * 4 + 0] = src[x * 4 + 2];
                dst[x * 4 + 1] = src[x * 4 + 1];
                dst[x * 4 + 2] = src[x * 4 + 0];
                dst[x * 4 + 3] = src[x * 4 + 3];
            }
        } else {
            for (uint32_t x = 0; x < width * 4; x++) dst[x] = src[x];
        }
    }
    GLuint id = 0;
    auto it = g_tex.find(key);
    if (it != g_tex.end()) id = it->second;
    if (!id) glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)width, (GLsizei)height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    g_tex[key] = id;
    if (g_active) g_cur_tex = id;
#else
    (void)key; (void)pixels; (void)width; (void)height; (void)pitch;
#endif
}

extern "C" void gles_overlay_set_texture(void *key) {
    GlesOverlayLock lock;
#ifdef __ANDROID__
    if (!g_active) return;
    auto it = key ? g_tex.find(key) : g_tex.end();
    g_cur_tex = (it != g_tex.end()) ? it->second : g_white;
#else
    (void)key;
#endif
}

extern "C" void gles_overlay_draw_xyzrhw(const void *verts, uint32_t vertex_count, size_t stride) {
    GlesOverlayLock lock;
#ifdef __ANDROID__
    if (!g_active || !verts || !vertex_count || !g_prog) return;
    if (!stride) stride = 28;
    std::vector<float> buf((size_t)vertex_count * 8);
    const uint8_t *base = (const uint8_t *)verts;
    for (uint32_t i = 0; i < vertex_count; i++) {
        const uint8_t *v = base + (size_t)i * stride;
        float x, y, u, vv;
        uint32_t color;
        memcpy(&x, v + 0, 4);
        memcpy(&y, v + 4, 4);
        memcpy(&color, v + 16, 4);
        memcpy(&u, v + 20, 4);
        memcpy(&vv, v + 24, 4);
        float *o = buf.data() + (size_t)i * 8;
        o[0] = x; o[1] = y;
        o[2] = ((color >> 16) & 0xFF) / 255.0f;
        o[3] = ((color >> 8) & 0xFF) / 255.0f;
        o[4] = (color & 0xFF) / 255.0f;
        o[5] = ((color >> 24) & 0xFF) / 255.0f;
        o[6] = u; o[7] = vv;
    }
    OverlayCtx &c = overlay_ctx();
    if (!ensure_fbo(c)) return;
    glViewport(0, 0, (GLsizei)g_fb_w, (GLsizei)g_fb_h);
    glUseProgram(g_prog);
    GLint sloc = glGetUniformLocation(g_prog, "uScreen");
    if (sloc >= 0) glUniform2f(sloc, (float)g_fb_w, (float)g_fb_h);
    GLint tloc = glGetUniformLocation(g_prog, "uTex");
    if (tloc >= 0) glUniform1i(tloc, 0);
    glBindVertexArray(c.vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(buf.size() * sizeof(float)),
                 buf.data(), GL_STREAM_DRAW);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_cur_tex ? g_cur_tex : g_white);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)vertex_count);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
#else
    (void)verts; (void)vertex_count; (void)stride;
#endif
}

extern "C" void gles_overlay_end(void) {
    GlesOverlayLock lock;
#ifdef __ANDROID__
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindVertexArray(0);
    g_active = false;
#else
#endif
}

extern "C" void gles_overlay_reset_frame(void) {
    GlesOverlayLock lock;
    g_frame_drawn = false;
}

extern "C" unsigned int gles_overlay_texture(void) {
    GlesOverlayLock lock;
    return g_frame_drawn ? (unsigned int)g_fb_tex : 0u;
}
