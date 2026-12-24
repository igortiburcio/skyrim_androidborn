// OpenGL ES 3 backend capability probe, direct window presentation and DXVK
// fallback. The renderer choice comes from port/save/renderer.txt ("dxvk" or
// "gles"). The early probe creates a temporary hidden SDL GLES 3 context and
// runs the real translation-layer self-test. On Android, once the game window
// exists we attach a real EGL window surface directly to its ANativeWindow so
// the GLES-rendered frame is presented by eglSwapBuffers without DXVK. If the
// probe/attach/self-test fails, the DXVK/Vulkan path stays active; on a later
// runtime failure the EGL surface is released so DXVK can take the window.
#include "rt.h"
#include <SDL2/SDL.h>
#include <cstring>
#include <cstdio>
#include <unistd.h>
#include <sys/syscall.h>
#include <pthread.h>
#ifdef __ANDROID__
#include <GLES3/gl3.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <SDL2/SDL_syswm.h>
#include <android/native_window.h>
#include "gles_compat.h"
#include "gles_render.h"
#endif

extern char g_save_dir[1024];
static int g_renderer = -1;  // 0 dxvk, 1 gles (probed)

int renderer_choice(void) {
    if (g_renderer >= 0) return g_renderer;
    g_renderer = 0;
    char path[1100];
    snprintf(path, sizeof path, "%s/renderer.txt", g_save_dir);
    FILE *f = fopen(path, "r");
    if (f) {
        char name[32] = "";
        if (fscanf(f, "%31s", name) == 1 && !strcasecmp(name, "gles")) g_renderer = 1;
        fclose(f);
    }
    return g_renderer;
}

#ifdef __ANDROID__
static EGLDisplay g_egl_dpy = EGL_NO_DISPLAY;
static EGLContext g_egl_ctx = EGL_NO_CONTEXT;
static EGLSurface g_egl_surf = EGL_NO_SURFACE;
static EGLConfig g_egl_cfg = nullptr;
static EGLConfig g_egl_pbuf_cfg = nullptr;
static ANativeWindow *g_egl_win;
static bool g_gles_direct_ok;
/* The EGL window surface belongs to the single thread that presents. Other
 * threads (asset loading, worker draws) use contexts sharing GL objects with
 * the window context and drawing into a 1x1 pbuffer. */
static bool g_egl_window_owner_set;
static pthread_t g_egl_window_owner;

struct ThreadGles {
    EGLContext worker_ctx = EGL_NO_CONTEXT;
    EGLSurface worker_surf = EGL_NO_SURFACE;
    bool worker_created = false;
    bool window_current = false;
};
static thread_local ThreadGles t_gles;

static void disable_gles_env(void) {
    setenv("LB_GLES_AVAILABLE", "0", 1);
    setenv("LB_GLES_SHADOW", "0", 1);
    setenv("LB_GLES_ACTIVE", "0", 1);
    setenv("LB_RENDERER", "dxvk", 1);
}

// Real GLES 3 translation-layer check: the active gles_render layer compiles
// shaders, uploads a D3D9-formatted texture (with ARGB/BGRA swizzle), creates
// an FBO target, applies D3D9-style state and draws a quad, then reads back.
static bool gles_selftest(void) {
    if (gles_render_init() != 0) {
        LOG("renderer: GLES3 render layer init failed (%d)", gles_render_last_error());
        return false;
    }
    const uint8_t red[4] = {0, 0, 255, 255};  // D3DFMT_A8R8G8B8 bytes are B,G,R,A
    int urc = gles_render_upload_texture(1, gles::D3DFMT_A8R8G8B8, 1, 1, red, sizeof red);
    int trc = gles_render_create_target(1, 8, 8, gles::D3DFMT_X8R8G8B8);
    int brc = gles_render_bind_target(1);
    if (urc != 0 || trc != 0 || brc != 0) {
        LOG("renderer: GLES3 render layer setup failed (upload=%d target=%d bind=%d err=%d)",
            urc, trc, brc, gles_render_last_error());
        gles_render_shutdown();
        return false;
    }
    /* D3D9 shader bytecode -> GLSL ES 3.00 -> GLES compile/link check. */
    auto ptok = [](int type, int num, uint32_t extra) -> uint32_t {
        return (((uint32_t)type & 7u) << 28) | (((uint32_t)type & 0x18u) << 8) |
               (uint32_t)num | extra;
    };
    const uint32_t vs_tok[] = {
        0xFFFE0300u,
        1u, ptok(4, 0, 0xF0000), ptok(2, 0, 0xE40000), /* gl_Position = c0 */
        0x0000FFFFu
    };
    const uint32_t ps_tok[] = {
        0xFFFF0300u,
        1u, ptok(0, 0, 0xF0000), ptok(0, 1, 0xE40000),
        6u, ptok(8, 0, 0xF0000), ptok(2, 0, 0xE40000),
        0x0000FFFFu
    };
    uint32_t gvs = gles_render_compile_d3d9_shader(0, vs_tok, sizeof vs_tok / sizeof vs_tok[0]);
    uint32_t gfs = gles_render_compile_d3d9_shader(1, ps_tok, sizeof ps_tok / sizeof ps_tok[0]);
    uint32_t gprog = gles_render_link_program(gvs, gfs);
    LOG("renderer: GLES3 translated D3D9 shaders %s (vs=%u fs=%u prog=%u err=%d)",
        gprog ? "linked" : "failed", gvs, gfs, gprog, gles_render_last_error());
    bool shader_ok = gprog != 0;
    GlesState st;
    gles_render_default_state(&st, 8, 8);
    /* Indexed D3D9-style draw with vertex declaration and node buffers. */
    const float verts[] = {
        -1,-1,0, 0,0,  1,-1,0, 1,0,  -1,1,0, 0,1,  1,1,0, 1,1,
    };
    const uint16_t idxs[] = {0,1,2, 2,1,3};
    GlesVertexElement decl[2] = {
        {0, 0, 2, 0, 0, 0},    /* stream, offset, FLOAT3, method, POSITION0 */
        {0, 12, 1, 0, 5, 0},   /* FLOAT2 TEXCOORD0 */
    };
    int b1 = gles_render_upload_buffer(1, 0, verts, sizeof verts);
    int b2 = gles_render_upload_buffer(2, 1, idxs, sizeof idxs);
    bool layout_ok = b1 == 0 && b2 == 0;
    int glerr0 = (int)glGetError();
    int clr = layout_ok ? gles_render_clear(0xFF000000u, 1) : -1;
    int glerr1 = (int)glGetError();
    int drw = (layout_ok && shader_ok) ? gles_render_draw_indexed(1, 2, 6, 0, decl, 2, 20, 1, 0, 4, &st) : -1;
    int glerr2 = (int)glGetError();
    uint8_t px[4] = {0, 0, 0, 0};
    int rdc = (drw == 0) ? gles_render_read_pixel(4, 4, px) : -1;
    int err = gles_render_last_error();
    bool ok = shader_ok && layout_ok && clr == 0 && drw == 0 && rdc == 0 &&
              px[0] > 240 && px[1] < 15 && px[2] < 15 && px[3] > 240;
    uint8_t px2[4] = {0, 0, 0, 0};
    int q = gles_render_draw_quad(1, &st);
    int glerr3 = (int)glGetError();
    int rd2 = gles_render_read_pixel(4, 4, px2);
    gles_render_bind_target(0);
    gles_render_shutdown();
    gles_render_init();
    LOG("renderer: GLES3 self-test %s (buf=%d/%d clear=%d draw=%d read=%d px=%u,%u,%u,%u err=%d gl=%d/%d/%d/%d quad=%d rd=%d px2=%u,%u,%u,%u)",
        ok ? "passed" : "failed", b1, b2, clr, drw, rdc, px[0], px[1], px[2], px[3], err,
        glerr0, glerr1, glerr2, glerr3, q, rd2, px2[0], px2[1], px2[2], px2[3]);
    gles_render_shutdown();
    return ok;
}
#endif

static bool probe_gles3(void) {
#if defined(SDL_VIDEO_OPENGL_ES2) && defined(__ANDROID__)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_Window *w = SDL_CreateWindow("gles-probe", 0, 0, 16, 16,
                                     SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (!w) { LOG("renderer: GLES probe window failed (%s)", SDL_GetError()); return false; }
    SDL_GLContext ctx = SDL_GL_CreateContext(w);
    if (!ctx) {
        LOG("renderer: GLES 3 context failed (%s)", SDL_GetError());
        SDL_DestroyWindow(w);
        return false;
    }
    typedef const unsigned char *(*getstr_fn)(unsigned);
    getstr_fn getstr = (getstr_fn)SDL_GL_GetProcAddress("glGetString");
    bool ok = false;
    if (getstr) {
        const char *ver = (const char *)getstr(0x1F02); /* GL_VERSION */
        if (ver && strstr(ver, "OpenGL ES 3")) ok = true;
        LOG("renderer: GLES probe version=%s", ver ? ver : "(null)");
    }
    if (ok) ok = gles_selftest();
    SDL_GL_DeleteContext(ctx);
    SDL_DestroyWindow(w);
    return ok;
#else
    return false;
#endif
}

static bool gles_make_worker_current(void) {
#ifdef __ANDROID__
    if (!g_gles_direct_ok || g_egl_dpy == EGL_NO_DISPLAY || g_egl_ctx == EGL_NO_CONTEXT)
        return false;
    if (!t_gles.worker_created) {
        EGLint cattr[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
        EGLConfig cfg = g_egl_pbuf_cfg ? g_egl_pbuf_cfg : g_egl_cfg;
        EGLContext c = eglCreateContext(g_egl_dpy, cfg, g_egl_ctx, cattr);
        if (c == EGL_NO_CONTEXT) return false;
        EGLint pattrs[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
        EGLSurface s = eglCreatePbufferSurface(g_egl_dpy, cfg, pattrs);
        if (s == EGL_NO_SURFACE) {
            s = EGL_NO_SURFACE;
        }
        t_gles.worker_ctx = c;
        t_gles.worker_surf = s;
        t_gles.worker_created = true;
    }
    EGLContext cur = eglGetCurrentContext();
    if (cur != t_gles.worker_ctx) {
        if (cur == g_egl_ctx && t_gles.window_current) {
            if (g_egl_window_owner_set && pthread_equal(pthread_self(), g_egl_window_owner))
                g_egl_window_owner_set = false;
            t_gles.window_current = false;
        }
        if (!eglMakeCurrent(g_egl_dpy, t_gles.worker_surf, t_gles.worker_surf,
                            t_gles.worker_ctx))
            return false;
    }
    return true;
#else
    return false;
#endif
}

extern "C" int gles_backend_make_current(void) {
    return gles_make_worker_current() ? 0 : -1;
}

/* Presentation (default framebuffer 0) must run on the single EGL window
 * surface context; the first thread that presents becomes its owner. */
extern "C" int gles_backend_make_current_window(void) {
#ifdef __ANDROID__
    if (!g_gles_direct_ok || g_egl_dpy == EGL_NO_DISPLAY || g_egl_ctx == EGL_NO_CONTEXT ||
        g_egl_surf == EGL_NO_SURFACE)
        return -1;
    if (g_egl_window_owner_set) {
        if (!pthread_equal(pthread_self(), g_egl_window_owner)) {
            LOG("renderer: GLES present called from non-owner thread tid %ld",
                (long)syscall(__NR_gettid));
            return -1;
        }
    } else {
        g_egl_window_owner = pthread_self();
        g_egl_window_owner_set = true;
    }
    if (eglGetCurrentContext() != g_egl_ctx) {
        if (!eglMakeCurrent(g_egl_dpy, g_egl_surf, g_egl_surf, g_egl_ctx)) {
            LOG("renderer: EGL window context make current failed (%x)", (unsigned)eglGetError());
            if (pthread_equal(pthread_self(), g_egl_window_owner)) g_egl_window_owner_set = false;
            return -1;
        }
    }
    t_gles.window_current = true;
    return 0;
#else
    return -1;
#endif
}

extern "C" void gles_backend_release_window_current(void) {
#ifdef __ANDROID__
    if (!g_gles_direct_ok || g_egl_dpy == EGL_NO_DISPLAY) return;
    if (g_egl_window_owner_set && pthread_equal(pthread_self(), g_egl_window_owner)) {
        if (eglGetCurrentContext() == g_egl_ctx)
            eglMakeCurrent(g_egl_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        g_egl_window_owner_set = false;
        t_gles.window_current = false;
    }
#endif
}

extern "C" int gles_backend_attach_window(void *sdl_window) {
#ifdef __ANDROID__
    const char *avail = getenv("LB_GLES_AVAILABLE");
    if (!sdl_window || !avail || strcmp(avail, "1") != 0) return -1;
    if (g_gles_direct_ok) return 0;
    SDL_Window *win = (SDL_Window *)sdl_window;
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(win, &info) || info.subsystem != SDL_SYSWM_ANDROID ||
        !info.info.android.window) {
        LOG("renderer: GLES direct presentation could not get the Android window; falling back to DXVK/Vulkan");
        disable_gles_env();
        return -1;
    }
    ANativeWindow *nw = info.info.android.window;
    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, nullptr, nullptr)) {
        LOG("renderer: EGL display init failed (%x); falling back to DXVK/Vulkan", (unsigned)eglGetError());
        disable_gles_env();
        return -1;
    }
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLint attrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8,
        EGL_NONE
    };
    EGLConfig cfg = nullptr;
    EGLint n = 0;
    if (!eglChooseConfig(dpy, attrs, &cfg, 1, &n) || n < 1) {
        LOG("renderer: EGL ES3 config unavailable (%x); falling back to DXVK/Vulkan", (unsigned)eglGetError());
        eglTerminate(dpy);
        disable_gles_env();
        return -1;
    }
    EGLint visual = 0;
    if (eglGetConfigAttrib(dpy, cfg, EGL_NATIVE_VISUAL_ID, &visual) && visual > 0)
        ANativeWindow_setBuffersGeometry(nw, 0, 0, visual);
    EGLConfig pcfg = cfg;
    {
        EGLint pattrs[] = {
            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
            EGL_NONE
        };
        EGLConfig cand = nullptr;
        EGLint pn = 0;
        if (eglChooseConfig(dpy, pattrs, &cand, 1, &pn) && pn > 0) pcfg = cand;
    }
    EGLint cattr[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, cattr);
    if (ctx == EGL_NO_CONTEXT) {
        LOG("renderer: EGL ES3 context failed (%x); falling back to DXVK/Vulkan", (unsigned)eglGetError());
        eglTerminate(dpy);
        disable_gles_env();
        return -1;
    }
    EGLSurface surf = eglCreateWindowSurface(dpy, cfg, nw, nullptr);
    if (surf == EGL_NO_SURFACE) {
        LOG("renderer: EGL window surface failed (%x); falling back to DXVK/Vulkan", (unsigned)eglGetError());
        eglDestroyContext(dpy, ctx);
        eglTerminate(dpy);
        disable_gles_env();
        return -1;
    }
    if (!eglMakeCurrent(dpy, surf, surf, ctx)) {
        LOG("renderer: EGL make current failed (%x); falling back to DXVK/Vulkan", (unsigned)eglGetError());
        eglDestroySurface(dpy, surf);
        eglDestroyContext(dpy, ctx);
        eglTerminate(dpy);
        disable_gles_env();
        return -1;
    }
    eglSwapInterval(dpy, 0);
    const char *ver = (const char *)glGetString(GL_VERSION);
    bool ok = ver && strncmp(ver, "OpenGL ES 3", 11) == 0 && gles_selftest();
    if (!ok) {
        LOG("renderer: direct GLES window self-test failed; falling back to DXVK/Vulkan");
        eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroySurface(dpy, surf);
        eglDestroyContext(dpy, ctx);
        eglTerminate(dpy);
        disable_gles_env();
        return -1;
    }
    /* Release the window context from the init thread; the presenting thread
     * claims it later and all other threads use shared worker contexts. */
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    t_gles = ThreadGles{};
    g_egl_dpy = dpy;
    g_egl_cfg = cfg;
    g_egl_pbuf_cfg = pcfg;
    g_egl_ctx = ctx;
    g_egl_surf = surf;
    g_egl_win = nw;
    g_egl_window_owner_set = false;
    g_gles_direct_ok = true;
    LOG("renderer: GLES3 direct window presentation attached (%s, %dx%d, tid %ld)",
        ver, ANativeWindow_getWidth(nw), ANativeWindow_getHeight(nw), (long)syscall(__NR_gettid));
    return 0;
#else
    (void)sdl_window;
    return -1;
#endif
}

extern "C" int gles_backend_direct_available(void) {
#ifdef __ANDROID__
    return g_gles_direct_ok ? 1 : 0;
#else
    return 0;
#endif
}

extern "C" int gles_backend_window_size(uint32_t *w, uint32_t *h) {
#ifdef __ANDROID__
    if (!g_gles_direct_ok || !g_egl_win || !w || !h) return -1;
    int ww = ANativeWindow_getWidth(g_egl_win), hh = ANativeWindow_getHeight(g_egl_win);
    if (ww <= 0 || hh <= 0) return -1;
    *w = (uint32_t)ww;
    *h = (uint32_t)hh;
    return 0;
#else
    (void)w; (void)h;
    return -1;
#endif
}

extern "C" int gles_backend_swap_buffers(void) {
#ifdef __ANDROID__
    if (!g_gles_direct_ok || g_egl_dpy == EGL_NO_DISPLAY || g_egl_surf == EGL_NO_SURFACE)
        return -1;
    if (gles_backend_make_current_window() != 0) return -1;
    if (eglSwapBuffers(g_egl_dpy, g_egl_surf) != EGL_TRUE) {
        LOG("renderer: EGL swap failed (%x)", (unsigned)eglGetError());
        return -1;
    }
    return 0;
#else
    return -1;
#endif
}

extern "C" void gles_backend_release_window(void) {
#ifdef __ANDROID__
    if (!g_gles_direct_ok) return;
    if (g_egl_dpy != EGL_NO_DISPLAY)
        eglMakeCurrent(g_egl_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (g_egl_surf != EGL_NO_SURFACE) eglDestroySurface(g_egl_dpy, g_egl_surf);
    if (g_egl_ctx != EGL_NO_CONTEXT) eglDestroyContext(g_egl_dpy, g_egl_ctx);
    if (g_egl_dpy != EGL_NO_DISPLAY) eglTerminate(g_egl_dpy);
    g_egl_surf = EGL_NO_SURFACE;
    g_egl_ctx = EGL_NO_CONTEXT;
    g_egl_dpy = EGL_NO_DISPLAY;
    g_egl_win = nullptr;
    g_egl_cfg = nullptr;
    g_egl_pbuf_cfg = nullptr;
    g_egl_window_owner_set = false;
    t_gles = ThreadGles{};
    g_gles_direct_ok = false;
    LOG("renderer: GLES3 direct presentation released; DXVK can present to the game window");
#endif
}

// Keep DXVK from creating its Vulkan swap chain at D3D9 device creation while
// the GLES EGL surface owns the Android window. If the GLES route falls back,
// DXVK creates its presenter lazily on the first Present after we release EGL.
static void configure_deferred_dxvk_surface(void) {
    char path[1100];
    snprintf(path, sizeof path, "%s/dxvk_gles.conf", g_save_dir);
    FILE *out = fopen(path, "w");
    if (!out) {
        LOG("renderer: cannot write %s for deferred DXVK surface; direct GLES attach may fall back", path);
        return;
    }
    fprintf(out, "d3d9.deferSurfaceCreation = True\n");
    const char *user = getenv("DXVK_CONFIG_FILE");
    if (user && *user) {
        FILE *in = fopen(user, "r");
        if (in) {
            char buf[4096];
            size_t n;
            while ((n = fread(buf, 1, sizeof buf, in)) > 0) fwrite(buf, 1, n, out);
            fclose(in);
        }
    }
    fclose(out);
    setenv("DXVK_CONFIG_FILE", path, 1);
    LOG("renderer: DXVK surface creation deferred (%s)", path);
}

// Called once before platform_init creates the game window.
extern "C" void renderer_init(void) {
    if (renderer_choice() != 1) {
        LOG("renderer: DXVK/Vulkan");
        return;
    }
    if (probe_gles3()) {
        LOG("renderer: OpenGL ES 3 probe available; direct window presentation enabled, DXVK fallback kept");
        setenv("LB_GLES_AVAILABLE", "1", 1);
        setenv("LB_GLES_SHADOW", "1", 1);
        setenv("LB_GLES_ACTIVE", "1", 1);
        configure_deferred_dxvk_surface();
    } else {
        LOG("renderer: OpenGL ES 3 unavailable; falling back to DXVK/Vulkan");
    }
    setenv("LB_RENDERER", "dxvk", 1);
}
