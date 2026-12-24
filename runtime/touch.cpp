// On-screen touch controls: a virtual Xbox pad (left stick, camera area,
// A/B/X/Y, LT/RT, shoulders, Start/Back, Sneak/L3 and Toggle POV/R3) that
// feeds the game's XInput input, drawn over each frame with D3D9 just before
// Present. Every button is labelled. The camera is either a fixed-base analog
// stick (the old behaviour) or a drag-anywhere surface, chosen in the
// launcher's "Camera control" row and stored as touch.cfg's third field; in
// drag mode a finger on a button can also drag the camera.
//
// Available on Android; on desktop enable with LB_TOUCH=1 (mouse clicks
// then act as touches for testing). Where available, the PC-only "Vertical
// Sync" item in Options > Video Settings becomes "Touch Controls" and shows
// or hides the overlay (vsync itself is then always on, see d3d9_bridge.cpp).
#include "d3d9_bridge.h"
#include "touch_math.h"
#include "gles_overlay.h"
#include <SDL2/SDL.h>
#include <sys/stat.h>
#include <dirent.h>
#include <errno.h>
#include <strings.h>
#include <cmath>
#include <string>
#include <vector>
#include <map>
extern "C" {
#include <libavcodec/avcodec.h>
}

extern "C" void input_set_virtual(uint16_t buttons, int16_t lx, int16_t ly, int16_t rx, int16_t ry,
                                  uint8_t lt, uint8_t rt);
extern "C" void platform_hotkey(int index, int down);
extern "C" int hud_screen_activate_visible(void);
extern "C" int hud_screen_shout_visible(void);

namespace {
// The layout table and the stick/camera math live in touch_math.h so the host
// tests can exercise them without SDL or D3D.
using touch::Button;
const int NB = touch::kButtonCount;
Button g_btn[NB];
const Button k_hot_defaults[8] = {
    {"H1", 0, 0.5f, 0.02f, -0.266f, 0.0f, 0.035f, 0xFF8A8A8A, 0, "1", 0xF0FFFFFF},
    {"H2", 0, 0.5f, 0.02f, -0.190f, 0.0f, 0.035f, 0xFF8A8A8A, 0, "2", 0xF0FFFFFF},
    {"H3", 0, 0.5f, 0.02f, -0.114f, 0.0f, 0.035f, 0xFF8A8A8A, 0, "3", 0xF0FFFFFF},
    {"H4", 0, 0.5f, 0.02f, -0.038f, 0.0f, 0.035f, 0xFF8A8A8A, 0, "4", 0xF0FFFFFF},
    {"H5", 0, 0.5f, 0.02f,  0.038f, 0.0f, 0.035f, 0xFF8A8A8A, 0, "5", 0xF0FFFFFF},
    {"H6", 0, 0.5f, 0.02f,  0.114f, 0.0f, 0.035f, 0xFF8A8A8A, 0, "6", 0xF0FFFFFF},
    {"H7", 0, 0.5f, 0.02f,  0.190f, 0.0f, 0.035f, 0xFF8A8A8A, 0, "7", 0xF0FFFFFF},
    {"H8", 0, 0.5f, 0.02f,  0.266f, 0.0f, 0.035f, 0xFF8A8A8A, 0, "8", 0xF0FFFFFF},
};
Button g_hotkeys[8];
bool g_layout_ready, g_hot_on;
uint8_t g_hot_active[8];
const float STICK_X = touch::kStickX, STICK_Y = touch::kStickY, STICK_R = touch::kStickR;
const float LOOK_R = touch::kLookR;
const float LOOK_X = touch::kLookX, LOOK_Y = touch::kLookY;
const float LOOK_GAIN = touch::kLookGain;
const float BUTTON_DRAG_START = 0.012f;  // height units before a held button also turns the camera
// Keyboard button, top-left: shows or hides the phone's keyboard. It stays
// on screen when the touch controls are switched off.
const Button k_kbd = {"Keyboard", 0, 0, 0, 0.08f, 0.07f, 0.045f, 0xFFE0E0E0, 0, nullptr, 0};

enum { F_NONE, F_BUTTON, F_MOVE, F_LOOK, F_KBD, F_HOTKEY };
struct Finger {
    SDL_FingerID id; int role; int button;
    float x, y, last_x, last_y, down_x, down_y;
    bool dragging; bool used;
};
Finger g_fingers[10];
float g_stick_x, g_stick_y;      // left knob offset, -1..1
float g_stick_rx, g_stick_ry;    // right output offset, -1..1
float g_pending_x, g_pending_y;  // drag camera still to send, stick units
bool g_look_active;
bool g_available, g_decided, g_seen, g_was_on;
bool g_touch_on = true;       // the player's choice, kept in <save>/touch.cfg
bool g_camera_drag = false;   // drag camera instead of the fixed-base stick
bool g_touch_labels = true;   // draw the labels inside the touch buttons
bool g_touch_colored = true;  // Xbox colours instead of white buttons
int g_camera_sens = 1;        // 0 low, 1 normal, 2 high
bool g_touch_contextual;      // hide A without an activation target and RB without a shout
uint16_t g_buttons;
uint8_t g_lt, g_rt;
float g_aspect = 16.f / 9.f;  // width / height of the screen

void button_pos_ui(const Button &b, float aspect, float *x, float *y) {
    touch::button_pos(b, aspect, x, y);
}

bool button_visible(const Button &b);

int hit_button_ui(float x, float y, float aspect) {
    for (int i = 0; i < NB; i++) {
        if (!button_visible(g_btn[i])) continue;
        float bx, by;
        button_pos_ui(g_btn[i], aspect, &bx, &by);
        float dx = (x - bx) * aspect, dy = y - by, r = g_btn[i].r * 1.3f;
        if (dx * dx + dy * dy < r * r) return i;
    }
    return -1;
}

int hit_hotkey(float x, float y, float aspect) {
    if (!g_hot_on) return -1;
    for (int i = 0; i < 8; i++) {
        float bx, by;
        touch::button_pos(g_hotkeys[i], aspect, &bx, &by);
        float dx = (x - bx) * aspect, dy = y - by, r = g_hotkeys[i].r * 1.4f;
        if (dx * dx + dy * dy < r * r) return i;
    }
    return -1;
}

bool button_visible(const Button &b) {
    if (!g_touch_contextual) return true;
    if (!strcmp(b.name, "A")) return hud_screen_activate_visible() != 0;
    if (!strcmp(b.name, "RB")) return hud_screen_shout_visible() != 0;
    return true;
}

void load_layout(void) {
    if (g_layout_ready) return;
    g_layout_ready = true;
    for (int i = 0; i < NB; i++) g_btn[i] = touch::kButtons[i];
    for (int i = 0; i < 8; i++) g_hotkeys[i] = k_hot_defaults[i];
    char path[1100];
    snprintf(path, sizeof path, "%s/touch_layout.cfg", g_save_dir);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[256];
    int changes = 0;
    while (fgets(line, sizeof line, f)) {
        char name[32];
        float ax, ay, dx, dy, r;
        if (sscanf(line, "%31s %f %f %f %f %f", name, &ax, &ay, &dx, &dy, &r) != 6) continue;
        if (r < 0.015f) r = 0.015f;
        if (r > 0.20f) r = 0.20f;
        Button *dst = nullptr;
        for (int i = 0; i < NB; i++) if (!strcmp(g_btn[i].name, name)) dst = &g_btn[i];
        for (int i = 0; i < 8; i++) if (!strcmp(g_hotkeys[i].name, name)) dst = &g_hotkeys[i];
        if (!dst) continue;
        dst->ax = ax; dst->ay = ay; dst->dx = dx; dst->dy = dy; dst->r = r;
        changes++;
    }
    fclose(f);
    if (changes) LOG("touch: loaded %d layout controls from %s", changes, path);
}

// The game's VSync option byte, which the menu toggles and the settings save.
const uint32_t G_VSYNC_OPTION = 0x9D0F3C;
// Aspect ratio: the setting (pcconfig "Widescreen") and the menu's copy of it.
// Its menu row is Skip Cutscenes now, so it stays at 3, "From Screen-Res"
// (0 = 4:3, the game's default, 1 = 16:9, 2 = 16:10).
const uint32_t G_ASPECT = 0x94C070, G_ASPECT_MENU = 0xAD7294, ASPECT_FROM_RES = 3;

bool available() {
    if (!g_decided) {
        g_decided = true;
#ifdef __ANDROID__
        g_available = true;
#else
        const char *e = getenv("LB_TOUCH");
        g_available = e && atoi(e);
#endif
    }
    return g_available;
}

bool enabled() {
    if (!available()) return false;
    // The game loads and resets its own VSync value; ours always wins, and only
    // the menu changes it (f_6C42C0 below).
#ifdef GAME_BATMAN
    M8(G_VSYNC_OPTION) = g_touch_on;
    M32(G_ASPECT_MENU) = ASPECT_FROM_RES;
#endif
    bool on = g_touch_on;
    if (g_was_on && !on) {
        // Switched off in the menu: release everything the overlay was holding.
        for (auto &g : g_fingers) g.used = false;
        g_stick_x = g_stick_y = g_stick_rx = g_stick_ry = 0;
        g_pending_x = g_pending_y = 0;
        g_look_active = false;
        g_buttons = 0;
        g_lt = g_rt = 0;
        for (int i = 0; i < 8; i++) {
            if (g_hot_active[i]) {
                g_hot_active[i] = 0;
                platform_hotkey(i, 0);
            }
        }
        input_set_virtual(0, 0, 0, 0, 0, 0, 0);
    }
    g_was_on = on;
    return on;
}

// Centre of a button, stick base and hit testing are in touch_math.h.

void push_input() {
    input_set_virtual(g_buttons, (int16_t)(g_stick_x * 32767), (int16_t)(-g_stick_y * 32767),
                      (int16_t)(g_stick_rx * 32767), (int16_t)(g_stick_ry * 32767), g_lt, g_rt);
}

// Drag travel since the last event, in normalised screen coordinates; up is
// +1 (the game's forward).
void add_look_travel(float dx, float dy) {
    static const float kSens[] = {0.7f, 1.0f, 1.4f};
    int si = g_camera_sens < 0 ? 0 : g_camera_sens > 2 ? 2 : g_camera_sens;
    float gain = LOOK_GAIN * kSens[si];
    g_pending_x += dx * g_aspect * gain;
    g_pending_y += -dy * gain;
    // keep a flick from spinning the camera for long after the finger lifts
    if (g_pending_x > 8) g_pending_x = 8;
    if (g_pending_x < -8) g_pending_x = -8;
    if (g_pending_y > 8) g_pending_y = 8;
    if (g_pending_y < -8) g_pending_y = -8;
}

void update() {
    uint16_t b = 0;
    float sx = 0, sy = 0, rx = 0, ry = 0;
    uint8_t lt = 0, rt = 0;
    uint8_t hot[8] = {0};
    bool look_used = false;
    g_look_active = false;
    for (auto &f : g_fingers) {
        if (!f.used) continue;
        if (f.role == F_MOVE) {
            touch::move_stick(f.x, f.y, g_aspect, &sx, &sy);
        } else if (f.role == F_LOOK) {
            if (g_camera_drag || look_used) continue;
            // fixed-base analog stick, the old camera control
            look_used = true;
            g_look_active = true;
            touch::look_stick(f.x, f.y, g_aspect, &rx, &ry);
        } else if (f.role == F_BUTTON) {
            // Slide between buttons; leaving every button releases the press,
            // even when the same finger is also dragging the camera.
            f.button = hit_button_ui(f.x, f.y, g_aspect);
            if (f.button >= 0 && button_visible(g_btn[f.button])) {
                const Button &btn = g_btn[f.button];
                if (btn.trig == 1) lt = 255;
                else if (btn.trig == 2) rt = 255;
                else b |= btn.bit;
            }
        } else if (f.role == F_HOTKEY) {
            int hk = hit_hotkey(f.x, f.y, g_aspect);
            if (hk >= 0) hot[hk] = 1;
        }
    }
    if (g_hot_on) {
        for (int i = 0; i < 8; i++)
            if (hot[i] != g_hot_active[i]) {
                g_hot_active[i] = hot[i];
                platform_hotkey(i, hot[i]);
            }
    }
    g_buttons = b;
    g_stick_x = sx;
    g_stick_y = sy;
    g_lt = lt;
    g_rt = rt;
    if (!g_camera_drag) {
        g_stick_rx = rx;
        g_stick_ry = ry;
    }
    push_input();
}

// Drag camera: turn the travel collected since the last frame into stick
// pulses. A full stick is emitted per frame at most; the rest stays for the
// next frames and fades, so a flick keeps turning briefly after the finger
// lifts instead of spinning while it rests.
void camera_frame() {
    if (!g_camera_drag) return;
    float rx, ry;
    touch::camera_step(&g_pending_x, &g_pending_y, &rx, &ry);
    if (rx == g_stick_rx && ry == g_stick_ry) return;  // stopped: nothing to send
    g_stick_rx = rx;
    g_stick_ry = ry;
    push_input();
}
} // namespace

extern "C" int hud_screen_crosshair(void);
extern "C" void bridge_view_rect(float *x0, float *y0, float *x1, float *y1);
extern "C" int platform_text_input(int toggle);

extern "C" void touch_handle_event(const SDL_Event *e) {
    if (!available()) return;
    bool on = enabled();
    float x, y;
    SDL_FingerID id;
    bool down = false, up = false;
    switch (e->type) {
    case SDL_FINGERDOWN: down = true; /* fallthrough */
    case SDL_FINGERMOTION:
        x = e->tfinger.x; y = e->tfinger.y; id = e->tfinger.fingerId; break;
    case SDL_FINGERUP:
        up = true; x = e->tfinger.x; y = e->tfinger.y; id = e->tfinger.fingerId; break;
#ifndef __ANDROID__
    case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP: case SDL_MOUSEMOTION: {
        int w, h;
        SDL_GetWindowSize(SDL_GetWindowFromID(e->button.windowID), &w, &h);
        if (e->type == SDL_MOUSEMOTION && !(e->motion.state & SDL_BUTTON_LMASK)) return;
        x = (float)(e->type == SDL_MOUSEMOTION ? e->motion.x : e->button.x) / w;
        y = (float)(e->type == SDL_MOUSEMOTION ? e->motion.y : e->button.y) / h;
        id = 1;
        down = e->type == SDL_MOUSEBUTTONDOWN;
        up = e->type == SDL_MOUSEBUTTONUP;
        break;
    }
#endif
    default:
        return;
    }
    // The overlay stays visible while touch controls are on, so every touch
    // acts immediately (there is no wake-up touch to consume).
    // window -> back buffer coordinates (the picture may be letterboxed)
    float vx0, vy0, vx1, vy1;
    bridge_view_rect(&vx0, &vy0, &vx1, &vy1);
    x = (x - vx0) / (vx1 - vx0);
    y = (y - vy0) / (vy1 - vy0);
    g_seen = true;
    Finger *f = nullptr;
    for (auto &g : g_fingers) if (g.used && g.id == id) f = &g;
    if (down && !f) {
        float kx, ky;
        touch::button_pos(k_kbd, g_aspect, &kx, &ky);
        float dx = (x - kx) * g_aspect, dy = y - ky, r = k_kbd.r * 1.4f;
        bool kbd = dx * dx + dy * dy < r * r;
        if (!kbd && !on) return;
        for (auto &g : g_fingers) if (!g.used) { f = &g; break; }
        if (!f) return;
        f->used = true;
        f->id = id;
        f->button = -1;
        f->x = f->last_x = f->down_x = x;
        f->y = f->last_y = f->down_y = y;
        f->dragging = false;
        if (kbd) {
            f->role = F_KBD;
            platform_text_input(1);
            return;
        }
        int h = hit_button_ui(x, y, g_aspect);
        int hk = h < 0 ? hit_hotkey(x, y, g_aspect) : -1;
        if (h >= 0) {
            f->role = F_BUTTON;
            f->button = h;
        } else if (hk >= 0) {
            f->role = F_HOTKEY;
            f->button = hk;
        } else if (g_camera_drag) {
            // movement only from the visible stick; the rest drags the camera
            float cx, cy;
            touch::stick_pos(g_aspect, &cx, &cy);
            float sdx = (x - cx) * g_aspect, sdy = y - cy, sr = STICK_R * 1.15f;
            f->role = sdx * sdx + sdy * sdy < sr * sr ? F_MOVE : F_LOOK;
        } else {
            // fixed-base camera: left half moves, right half looks (old control)
            f->role = x < 0.5f ? F_MOVE : F_LOOK;
        }
    }
    if (!f) return;
    if (!down && !up && g_camera_drag) {
        if (f->role == F_LOOK) {
            add_look_travel(x - f->last_x, y - f->last_y);
        } else if (f->role == F_BUTTON) {
            if (!f->dragging) {
                float dx = (x - f->down_x) * g_aspect, dy = y - f->down_y;
                if (dx * dx + dy * dy >= BUTTON_DRAG_START * BUTTON_DRAG_START) f->dragging = true;
            }
            if (f->dragging) add_look_travel(x - f->last_x, y - f->last_y);
        }
    }
    f->x = x;
    f->y = y;
    f->last_x = x;
    f->last_y = y;
    if (up) f->used = false;
    if (f->role != F_KBD && on) update();
}

// ---------------------------------------------------------------- drawing
namespace {
IDirect3DTexture9 *g_tex;      // soft-edged disc
IDirect3DStateBlock9 *g_state;
std::map<std::string, IDirect3DTexture9 *> g_icons;
IDirect3DDevice9 *g_icon_dev;

bool decode_png(const uint8_t *data, size_t len, std::vector<uint8_t> &rgba, int *w, int *h) {
    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_PNG);
    if (!codec) return false;
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    if (!ctx) return false;
    if (avcodec_open2(ctx, codec, nullptr) < 0) { avcodec_free_context(&ctx); return false; }
    AVPacket *pkt = av_packet_alloc();
    AVFrame *fr = av_frame_alloc();
    bool ok = false;
    if (pkt && fr && av_new_packet(pkt, (int)len) == 0) {
        memcpy(pkt->data, data, len);
        if (avcodec_send_packet(ctx, pkt) == 0 && avcodec_receive_frame(ctx, fr) == 0 && fr->width > 0 && fr->height > 0) {
            int W = fr->width, H = fr->height;
            rgba.assign((size_t)W * H * 4, 0);
            bool fit = false;
            for (int y = 0; y < H && !fit; y++) {
                const uint8_t *src = fr->data[0] + y * fr->linesize[0];
                uint8_t *dst = rgba.data() + (size_t)y * W * 4;
                switch (fr->format) {
                case AV_PIX_FMT_RGBA:
                    memcpy(dst, src, (size_t)W * 4); fit = true; break;
                case AV_PIX_FMT_BGRA:
                    for (int x = 0; x < W; x++) {
                        dst[x * 4 + 0] = src[x * 4 + 2];
                        dst[x * 4 + 1] = src[x * 4 + 1];
                        dst[x * 4 + 2] = src[x * 4 + 0];
                        dst[x * 4 + 3] = src[x * 4 + 3];
                    }
                    fit = true; break;
                case AV_PIX_FMT_RGB24:
                    for (int x = 0; x < W; x++) {
                        dst[x * 4 + 0] = src[x * 3 + 0];
                        dst[x * 4 + 1] = src[x * 3 + 1];
                        dst[x * 4 + 2] = src[x * 3 + 2];
                        dst[x * 4 + 3] = 255;
                    }
                    fit = true; break;
                case AV_PIX_FMT_GRAY8:
                    for (int x = 0; x < W; x++) {
                        uint8_t g = src[x];
                        dst[x * 4] = dst[x * 4 + 1] = dst[x * 4 + 2] = g;
                        dst[x * 4 + 3] = 255;
                    }
                    fit = true; break;
                default:
                    fit = false;
                }
            }
            if (fit) { *w = W; *h = H; ok = true; }
        }
    }
    av_packet_free(&pkt);
    av_frame_free(&fr);
    avcodec_free_context(&ctx);
    return ok;
}

IDirect3DTexture9 *load_icon(IDirect3DDevice9 *d, const std::string &name) {
    if (g_icon_dev != d) {
        for (auto &kv : g_icons) if (kv.second) kv.second->Release();
        g_icons.clear();
        g_icon_dev = d;
    }
    auto it = g_icons.find(name);
    if (it != g_icons.end()) return it->second;
    std::string path = std::string(g_game_dir) + "/port/icons/" + name + ".png";
    FILE *f = fopen(path.c_str(), "rb");
    IDirect3DTexture9 *tex = nullptr;
    if (f) {
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (n > 0 && n < (8 << 20)) {
            std::vector<uint8_t> file((size_t)n);
            if (fread(file.data(), 1, (size_t)n, f) == (size_t)n) {
                std::vector<uint8_t> px;
                int w = 0, h = 0;
                if (decode_png(file.data(), file.size(), px, &w, &h) &&
                    SUCCEEDED(d->CreateTexture((UINT)w, (UINT)h, 1, 0, D3DFMT_A8R8G8B8,
                                              D3DPOOL_MANAGED, &tex, nullptr))) {
                    D3DLOCKED_RECT lr;
                    if (SUCCEEDED(tex->LockRect(0, &lr, nullptr, 0))) {
                        for (int y = 0; y < h; y++) {
                            uint32_t *row = (uint32_t *)((uint8_t *)lr.pBits + y * lr.Pitch);
                            const uint8_t *src = px.data() + (size_t)y * w * 4;
                            for (int x = 0; x < w; x++)
                                row[x] = ((uint32_t)src[x * 4 + 3] << 24) |
                                         ((uint32_t)src[x * 4 + 2] << 16) |
                                         ((uint32_t)src[x * 4 + 1] << 8) |
                                         src[x * 4 + 0];
                        }
                        gles_overlay_register_texture(tex, lr.pBits, (uint32_t)w,
                                                      (uint32_t)h, (uint32_t)lr.Pitch);
                        tex->UnlockRect(0);
                        LOG("touch: loaded icon %s (%dx%d)", name.c_str(), w, h);
                    } else {
                        tex->Release();
                        tex = nullptr;
                    }
                }
            }
        }
        fclose(f);
    }
    g_icons[name] = tex;
    return tex;
}

struct Vtx { float x, y, z, rhw; uint32_t color; float u, v; };

void touch_set_tex(IDirect3DDevice9 *d, IDirect3DTexture9 *tex) {
    d->SetTexture(0, tex);
    gles_overlay_set_texture((void *)tex);
}
void touch_draw_up(IDirect3DDevice9 *d, UINT prims, const Vtx *v) {
    d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, prims, v, sizeof(Vtx));
    gles_overlay_draw_xyzrhw(v, (uint32_t)prims * 3, sizeof(Vtx));
}

void make_texture(IDirect3DDevice9 *d) {
    const int N = 64;
    if (FAILED(d->CreateTexture(N, N, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_tex, nullptr))) return;
    D3DLOCKED_RECT lr;
    if (FAILED(g_tex->LockRect(0, &lr, nullptr, 0))) return;
    for (int y = 0; y < N; y++) {
        uint32_t *row = (uint32_t *)((uint8_t *)lr.pBits + y * lr.Pitch);
        for (int x = 0; x < N; x++) {
            float dx = (x + 0.5f) / N * 2 - 1, dy = (y + 0.5f) / N * 2 - 1;
            float r = std::sqrt(dx * dx + dy * dy);
            // translucent fill with a brighter rim
            float a = r > 1 ? 0 : r > 0.86f ? 1 - (r - 0.86f) / 0.14f * 0.3f : 0.45f;
            if (r > 0.97f) a *= (1 - r) / 0.03f;
            row[x] = (uint32_t)(a * 255) << 24 | 0xFFFFFF;
        }
    }
    gles_overlay_register_texture(g_tex, lr.pBits, N, N, (uint32_t)lr.Pitch);
    g_tex->UnlockRect(0);
}

// Tiny 5x7 font for the button labels. Each glyph lives in an 8x8 cell of a
// 128x8 atlas; the last cell is solid white and draws the Start symbol.
const int FONT_W = 128, FONT_H = 8;
const int GLYPH_COUNT = 15, SOLID_CELL = 15;
const char k_font_chars[] = "ABXYLRTCKSNEPOV";
const uint8_t k_font_bits[GLYPH_COUNT][7] = {
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},  // A
    {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E},  // B
    {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},  // X
    {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04},  // Y
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},  // L
    {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},  // R
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},  // T
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E},  // C
    {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11},  // K
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E},  // S
    {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11},  // N
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F},  // E
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},  // P
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},  // O
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04},  // V
};
IDirect3DTexture9 *g_font;

void make_font_texture(IDirect3DDevice9 *d) {
    if (FAILED(d->CreateTexture(FONT_W, FONT_H, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_font, nullptr)))
        return;
    D3DLOCKED_RECT lr;
    if (FAILED(g_font->LockRect(0, &lr, nullptr, 0))) return;
    for (int y = 0; y < FONT_H; y++) {
        uint32_t *row = (uint32_t *)((uint8_t *)lr.pBits + y * lr.Pitch);
        for (int x = 0; x < FONT_W; x++) row[x] = 0;
    }
    for (int c = 0; c < GLYPH_COUNT; c++)
        for (int y = 0; y < 7; y++) {
            uint32_t *row = (uint32_t *)((uint8_t *)lr.pBits + y * lr.Pitch);
            for (int x = 0; x < 5; x++)
                if (k_font_bits[c][y] & (0x10 >> x)) row[c * 8 + 1 + x] = 0xFFFFFFFF;
        }
    for (int y = 0; y < FONT_H; y++) {  // solid cell
        uint32_t *row = (uint32_t *)((uint8_t *)lr.pBits + y * lr.Pitch);
        for (int x = SOLID_CELL * 8; x < FONT_W; x++) row[x] = 0xFFFFFFFF;
    }
    gles_overlay_register_texture(g_font, lr.pBits, FONT_W, FONT_H, (uint32_t)lr.Pitch);
    g_font->UnlockRect(0);
}

int glyph_index(char c) {
    for (int i = 0; i < GLYPH_COUNT; i++)
        if (k_font_chars[i] == c) return i;
    return -1;
}

// A textured quad in pixels; SOLID_CELL is the solid fill used for the symbols.
void cell_quad(Vtx *v, int cell, float x0, float y0, float x1, float y1, uint32_t color) {
    bool solid = cell == SOLID_CELL;
    // sample texel centres so the 5x7 glyph keeps its shape when stretched
    float u0 = (cell * 8 + (solid ? 0.5f : 1.5f)) / FONT_W;
    float u1 = (cell * 8 + (solid ? 7.5f : 5.5f)) / FONT_W;
    float v0 = (solid ? 0.5f : 0.5f) / FONT_H, v1 = (solid ? 7.5f : 6.5f) / FONT_H;
    Vtx q[4] = {{x0, y0, 0, 1, color, u0, v0}, {x1, y0, 0, 1, color, u1, v0},
                {x0, y1, 0, 1, color, u0, v1}, {x1, y1, 0, 1, color, u1, v1}};
    v[0] = q[0]; v[1] = q[1]; v[2] = q[2];
    v[3] = q[2]; v[4] = q[1]; v[5] = q[3];
}

void text_px(Vtx *v, int *n, const char *s, float cx, float cy, float size, float w, float h,
             uint32_t color) {
    int len = (int)strlen(s);
    float gw = size * 5.f / 7.f, adv = size * 6.4f / 7.f;
    float off = size > 24 ? 1.5f : 1.f;
    // centre the visible ink, not the advance width (which has trailing space)
    float span = len > 0 ? (len - 1) * adv + gw : 0;
    float x = cx * w - span / 2, y = cy * h - size / 2;
    for (int i = 0; i < len; i++) {
        int gi = glyph_index(s[i]);
        if (gi >= 0) {
            // drop shadow, so the label reads over a dark or a bright scene
            cell_quad(v + 6 * (*n)++, gi, x + off, y + off, x + gw + off, y + size + off, 0xB0000000);
            cell_quad(v + 6 * (*n)++, gi, x, y, x + gw, y + size, color);
        }
        x += adv;
    }
}

void quad(Vtx *v, float cx, float cy, float rx, float ry, float w, float h, uint32_t color) {
    float x0 = (cx - rx / g_aspect) * w, x1 = (cx + rx / g_aspect) * w;
    float y0 = (cy - ry) * h, y1 = (cy + ry) * h;
    Vtx q[4] = {{x0, y0, 0, 1, color, 0, 0}, {x1, y0, 0, 1, color, 1, 0},
                {x0, y1, 0, 1, color, 0, 1}, {x1, y1, 0, 1, color, 1, 1}};
    v[0] = q[0]; v[1] = q[1]; v[2] = q[2];
    v[3] = q[2]; v[4] = q[1]; v[5] = q[3];
}
void quad(Vtx *v, float cx, float cy, float r, float w, float h, uint32_t color) { quad(v, cx, cy, r, r, w, h, color); }
void icon_quad(Vtx *v, float cx, float cy, float half, float w, float h, uint32_t color) {
    float x0 = (cx - half / g_aspect) * w, x1 = (cx + half / g_aspect) * w;
    float y0 = (cy - half) * h, y1 = (cy + half) * h;
    Vtx q[4] = {{x0, y0, 0, 1, color, 0, 0}, {x1, y0, 0, 1, color, 1, 0},
                {x0, y1, 0, 1, color, 0, 1}, {x1, y1, 0, 1, color, 1, 1}};
    v[0] = q[0]; v[1] = q[1]; v[2] = q[2];
    v[3] = q[2]; v[4] = q[1]; v[5] = q[3];
}
} // namespace

void touch_draw(IDirect3DDevice9 *d) {
    if (!available()) return;
    bool on = enabled();
    if (on) camera_frame();
    IDirect3DSurface9 *bb = nullptr, *old = nullptr;
    if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return;
    D3DSURFACE_DESC desc;
    bb->GetDesc(&desc);
    float w = (float)desc.Width, h = (float)desc.Height;
    g_aspect = w / h;
    if (!g_tex) make_texture(d);
    if (!g_font) make_font_texture(d);
    if (!g_state) d->CreateStateBlock(D3DSBT_ALL, &g_state);
    if (!g_tex || !g_font || !g_state) { bb->Release(); return; }
    (void)gles_overlay_begin((uint32_t)desc.Width, (uint32_t)desc.Height);
    g_state->Capture();
    d->GetRenderTarget(0, &old);
    d->SetRenderTarget(0, bb);
    D3DVIEWPORT9 vp = {0, 0, desc.Width, desc.Height, 0, 1};
    d->SetViewport(&vp);
    d->BeginScene();
    d->SetVertexShader(nullptr);
    d->SetPixelShader(nullptr);
    d->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    touch_set_tex(d, g_tex);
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

    Vtx v[6 * (NB + 16)];
    int n = 0;
    // keyboard button: the disc here; its keys are drawn with the text batch so
    // they are crisp rectangles instead of soft dots
    {
        float kx, ky, r = k_kbd.r;
        touch::button_pos(k_kbd, g_aspect, &kx, &ky);
        uint32_t a = platform_text_input(-1) ? 0xF0 : 0x90;
        quad(v + 6 * n++, kx, ky, r, w, h, (k_kbd.color & 0xFFFFFF) | a << 24);
    }
    // the HUD (crosshair included) is on the second screen: a dot instead
    if (hud_screen_crosshair()) quad(v + 6 * n++, 0.5f, 0.5f, 0.007f, w, h, 0xD0FFFFFF);
    float sx, sy;
    touch::stick_pos(g_aspect, &sx, &sy);
    if (on) {
        quad(v + 6 * n++, sx, sy, STICK_R, w, h, 0x90FFFFFF);
        quad(v + 6 * n++, sx + g_stick_x * STICK_R / g_aspect,
             sy + g_stick_y * STICK_R, STICK_R * 0.45f, w, h, 0xD0FFFFFF);
        if (!g_camera_drag) {  // the fixed-base camera keeps its ring and knob
            uint32_t la = g_look_active ? 0xA0u : 0x60u;
            quad(v + 6 * n++, LOOK_X, LOOK_Y, LOOK_R, w, h, (la << 24) | 0x00FFFFFFu);
            quad(v + 6 * n++, LOOK_X + g_stick_rx * LOOK_R / g_aspect,
                 LOOK_Y - g_stick_ry * LOOK_R, LOOK_R * 0.45f, w, h, 0xD0FFFFFF);
        }
    }
    for (int i = 0; on && i < NB; i++) {
        if (!button_visible(g_btn[i])) continue;
        float bx, by;
        button_pos_ui(g_btn[i], g_aspect, &bx, &by);
        uint32_t col = g_touch_colored ? g_btn[i].color : 0xFFE8E8E8u;
        uint32_t a;
        if (g_btn[i].trig == 1) a = g_lt ? 0xF0 : 0x90;
        else if (g_btn[i].trig == 2) a = g_rt ? 0xF0 : 0x90;
        else a = (g_buttons & g_btn[i].bit) ? 0xF0 : 0x90;
        quad(v + 6 * n++, bx, by, g_btn[i].r, w, h, (col & 0xFFFFFF) | a << 24);
    }
    for (int i = 0; on && g_hot_on && i < 8; i++) {
        float bx, by;
        touch::button_pos(g_hotkeys[i], g_aspect, &bx, &by);
        quad(v + 6 * n++, bx, by, g_hotkeys[i].r, w, h, 0x90FFFFFF);
    }
    touch_draw_up(d, 2 * n, v);
    // Custom PNG icons from port/icons/<button>.png, if present.
    if (on) {
        for (int i = 0; i < NB; i++) {
            if (!button_visible(g_btn[i])) continue;
            float bx, by;
            button_pos_ui(g_btn[i], g_aspect, &bx, &by);
            if (IDirect3DTexture9 *tex = load_icon(d, g_btn[i].name)) {
                Vtx q[6];
                icon_quad(q, bx, by, g_btn[i].r * 0.88f, w, h, 0xFFFFFFFFu);
                touch_set_tex(d, tex);
                touch_draw_up(d, 2, q);
            }
        }
        for (int i = 0; g_hot_on && i < 8; i++) {
            float bx, by;
            touch::button_pos(g_hotkeys[i], g_aspect, &bx, &by);
            if (IDirect3DTexture9 *tex = load_icon(d, g_hotkeys[i].name)) {
                Vtx q[6];
                icon_quad(q, bx, by, g_hotkeys[i].r * 0.90f, w, h, 0xFFFFFFFFu);
                touch_set_tex(d, tex);
                touch_draw_up(d, 2, q);
            }
        }
        touch_set_tex(d, g_tex);
    }
    // The keyboard icon and the button labels use their own atlas (crisp solid
    // rectangles and glyphs), so they go in a second batch with the same states.
    {
        Vtx tv[6 * 160];
        int tn = 0;
        {  // keyboard button: dark body with light keys and a space bar
            float kx, ky, r = k_kbd.r;
            touch::button_pos(k_kbd, g_aspect, &kx, &ky);
            float x = kx * w, y = ky * h, s = r * h;
            bool active = platform_text_input(-1) != 0;
            uint32_t body = active ? 0xD8303030 : 0xB8303030;
            uint32_t key = active ? 0xF0FFFFFF : 0xB0FFFFFF;
            auto rect = [&](float x0, float y0, float x1, float y1, uint32_t c) {
                cell_quad(tv + 6 * tn++, SOLID_CELL, x0, y0, x1, y1, c);
            };
            rect(x - 0.66f * s, y - 0.40f * s, x + 0.66f * s, y + 0.40f * s, body);
            float kw = 0.17f * s, kh = 0.14f * s, gx = 0.24f * s;
            for (int row = 0; row < 2; row++)
                for (int k = 0; k < 4; k++)
                    rect(x + (k - 1.5f) * gx - kw / 2, y + (row - 1) * 0.19f * s - kh / 2,
                         x + (k - 1.5f) * gx + kw / 2, y + (row - 1) * 0.19f * s + kh / 2, key);
            rect(x - 0.30f * s, y + 0.20f * s - kh / 2, x + 0.30f * s, y + 0.20f * s + kh / 2, key);
        }
        for (int i = 0; on && i < NB; i++) {
            if (!button_visible(g_btn[i])) continue;
            if (load_icon(d, g_btn[i].name)) continue;
            float bx, by;
            button_pos_ui(g_btn[i], g_aspect, &bx, &by);
            uint32_t col = g_btn[i].text;
            if (g_btn[i].label) {
                if (!g_touch_labels) continue;
                int len = (int)strlen(g_btn[i].label);
                float size = g_btn[i].r * h * 0.55f;
                // shrink long labels to stay inside the disc
                float adv = size * 6.4f / 7.f, gw = size * 5.f / 7.f;
                float span = (len - 1) * adv + gw;
                float maxw = g_btn[i].r * h * 1.55f;
                if (span > maxw) size *= maxw / span;
                text_px(tv, &tn, g_btn[i].label, bx, by, size, w, h, col);
                continue;
            }
            float x = bx * w, y = by * h, s = g_btn[i].r * h;
            auto rect = [&](float x0, float y0, float x1, float y1) {
                cell_quad(tv + 6 * tn++, SOLID_CELL, x0, y0, x1, y1, col);
            };
            if (!strcmp(g_btn[i].name, "Back")) {
                // two overlapping windows, centred on the disc
                float bw = s * 0.78f, bh = s * 0.62f, t = s * 0.13f;
                auto frame = [&](float x0, float y0, float x1, float y1) {
                    rect(x0, y0, x1, y0 + t);
                    rect(x0, y1 - t, x1, y1);
                    rect(x0, y0 + t, x0 + t, y1 - t);
                    rect(x1 - t, y0 + t, x1, y1 - t);
                };
                frame(x - bw * 0.725f, y - bh * 0.725f, x + bw * 0.275f, y + bh * 0.275f);
                frame(x - bw * 0.275f, y - bh * 0.275f, x + bw * 0.725f, y + bh * 0.725f);
            } else {  // Start: three stacked bars
                float bw = s * 0.9f, bh = s * 0.13f, gap = s * 0.26f;
                for (int k = -1; k <= 1; k++)
                    rect(x - bw / 2, y + k * gap - bh / 2, x + bw / 2, y + k * gap + bh / 2);
            }
        }
        for (int i = 0; on && g_hot_on && i < 8; i++) {
            if (load_icon(d, g_hotkeys[i].name)) continue;
            float bx, by;
            touch::button_pos(g_hotkeys[i], g_aspect, &bx, &by);
            float size = g_hotkeys[i].r * h * 0.95f;
            text_px(tv, &tn, g_hotkeys[i].label, bx, by, size, w, h, g_hotkeys[i].text);
        }
        touch_set_tex(d, g_font);
        touch_draw_up(d, 2 * tn, tv);
    }
    gles_overlay_end();
    d->EndScene();
    d->SetRenderTarget(0, old);
    if (old) old->Release();
    bb->Release();
    g_state->Apply();
}

extern "C" int touch_available(void) { return available(); }

static std::string cfg_path() { return std::string(g_save_dir) + "/touch.cfg"; }

// Port settings kept beside the saves: "<touch controls> <nintendo layout> <skip cutscenes>".
static bool g_nintendo, g_skip_cutscenes;
extern "C" void input_set_nintendo(int on);
extern "C" void input_set_skip_cutscenes(int on);
static void save_cfg() {
    if (FILE *f = fopen(cfg_path().c_str(), "w")) {
        fprintf(f, "%d %d %d\n", g_touch_on, g_nintendo, g_skip_cutscenes);
        fclose(f);
    }
}
static uint32_t guest_str(const char *s) {
    uint32_t g = gmalloc((uint32_t)strlen(s) + 1);
    memcpy(MEM + g, s, strlen(s) + 1);
    return g;
}

#ifdef GAME_MARVEL
// Video Settings in LEGO Marvel (widget menu at 0x8E9F60 / input 0x8E31B0).
// The display mode object at 0x1952470 holds the mode list (+0x1B8, 16-byte
// {w, h, refresh, ?} entries), its count (+0x1B4), the current mode (+0x1D4)
// and VSync (+0x1D8: 0 off, 1 on, 2 adaptive). Rows: 0 Screen Resolution
// (shown as Resolution Scale), 1 Refresh Rate (now Nintendo Button Layout),
// 2 VSync (now Touch Controls), 3 Aspect Ratio (held at From Screen-Res).
// Labels come from the text lookup 0x584500 by key; ours replace four keys.
const uint32_t M_MODES = 0x1952628, M_MODE = 0x1952644, M_VSYNC = 0x1952648;
const uint32_t M_ASPECT_MENU = 0x196C97C, M_TEXT_ON = 0x19937E8, M_TEXT_OFF = 0x19937EC;
const uint32_t M_SET_TEXT = 0x90D230;  // thiscall widget_text::set(const char *)
static uint32_t g_scale_text[11];      // "0.0" .. "1.0"
static int g_in_refresh_step;          // refresh prev/next pressed on the Nintendo row

static uint32_t guest_text(const char *s);
static void set_widget_text(CPU *c, uint32_t widget, uint32_t text) {
    if (!widget || !text) return;
    uint32_t eax = c->r[0], ecx = c->r[1], edx = c->r[2];
    c->r[1] = widget + 0x16C;
    rt_invoke(c, M_SET_TEXT, 1, &text);
    c->r[0] = eax; c->r[1] = ecx; c->r[2] = edx;
}

// Text lookup by key (cdecl key, flag -> char *).
extern "C" void f_584500_guest(CPU *c);
extern "C" void f_584500(CPU *c) {
    static const struct { const char *key, *text; } k_relabel[] = {
        {"PCSTRING_VIDEOSETTINGS", "Video and Port Settings"},
        {"PC_SETTINGS_VIDEO", "Video and Port Settings"},
        {"PCSTRING_SCREEN_RES", "Resolution Scale"},
        {"PCSTRING_REFRESHRATE", "Nintendo Button Layout"},
        {"PCSTRING_VERTICALSYNC", "Touch Controls"},
    };
    static uint32_t s_text[5];
    uint32_t key = ARG(0);
    f_584500_guest(c);
    if (!key || !available()) return;
    const char *k = (const char *)MEM + key;
    for (int i = 0; i < 5; i++)
        if (!strcmp(k, k_relabel[i].key)) {
            if (!s_text[i]) s_text[i] = guest_text(k_relabel[i].text);
            c->r[0] = s_text[i];
        }
}

// Values: the game writes each row's text, then ours overwrite rows 0-2.
extern "C" void f_8E9F60_guest(CPU *c);
extern "C" void f_8E9F60(CPU *c) {
    uint32_t self = c->r[1];
    if (available()) M32(M_ASPECT_MENU) = 3;
    f_8E9F60_guest(c);
    if (!available() || !self || !M32(M_MODES)) return;
    uint32_t rows = M32(self + 0x40);
    if (!rows) return;
    uint32_t w = M32(M32(M_MODES) + M32(M_MODE) * 16);
    int ww = 1280, wh = 720;
    SDL_GetWindowSize((SDL_Window *)platform_window(), &ww, &wh);
    int tenths = ww > 0 ? (int)((w * 10 + ww / 2) / ww) : 10;
    if (tenths < 0) tenths = 0;
    if (tenths > 10) tenths = 10;
    if (!g_scale_text[tenths]) {
        char b[8];
        snprintf(b, sizeof b, "%d.%d", tenths / 10, tenths % 10);
        g_scale_text[tenths] = guest_text(b);
    }
    uint32_t on = M32(M_TEXT_ON), off = M32(M_TEXT_OFF);
    set_widget_text(c, M32(rows + 0), g_scale_text[tenths]);
    set_widget_text(c, M32(rows + 4), g_nintendo ? on : off);
    set_widget_text(c, M32(rows + 8), g_touch_on ? on : off);
}

// Input: left/right/select on the Refresh row step the refresh rate
// (0x6D3600 / 0x6D3670, thiscall on the mode object); on the VSync row they
// cycle the VSync value. Both become toggles of our settings instead.
extern "C" void f_6D3600_guest(CPU *c);
// a swallowed call still pops its return address, as the guest's ret would
extern "C" void f_6D3600(CPU *c) { if (!g_in_refresh_step) { f_6D3600_guest(c); return; } g_in_refresh_step = 2; c->r[4] += 4; }
extern "C" void f_6D3670_guest(CPU *c);
extern "C" void f_6D3670(CPU *c) { if (!g_in_refresh_step) { f_6D3670_guest(c); return; } g_in_refresh_step = 2; c->r[4] += 4; }
extern "C" void f_8E31B0_guest(CPU *c);
extern "C" void f_8E31B0(CPU *c) {
    if (!available()) { f_8E31B0_guest(c); return; }
    uint32_t vsync = M32(M_VSYNC);
    g_in_refresh_step = 1;
    f_8E31B0_guest(c);
    bool changed = false;
    if (g_in_refresh_step == 2) {
        g_nintendo = !g_nintendo;
        input_set_nintendo(g_nintendo);
        changed = true;
    }
    g_in_refresh_step = 0;
    if (M32(M_VSYNC) != vsync) {
        M32(M_VSYNC) = vsync;
        g_touch_on = !g_touch_on;
        changed = true;
    }
    M32(M_ASPECT_MENU) = 3;
    if (changed) save_cfg();
}

// pcconfig "Widescreen"/"AspectRatio" setter (cdecl, pointer to the config
// value): the aspect lands in 0x1470FCC; 3 (From Screen-Res) applies the
// screen's aspect 0x1952638 through thiscall 0x5A8320 on 0x183C850.
const uint32_t M_ASPECT = 0x1470FCC, M_SCREEN_ASPECT = 0x1952638;
const uint32_t M_APPLY_ASPECT = 0x5A8320, M_ASPECT_OBJ = 0x183C850;
extern "C" void f_6D8F00_guest(CPU *c);
extern "C" void f_6D8F00(CPU *c) {
    f_6D8F00_guest(c);
    if (!available() || M32(M_ASPECT) == 3) return;
    uint32_t eax = c->r[0], ecx = c->r[1], a = M32(M_SCREEN_ASPECT);
    M32(M_ASPECT) = 3;
    c->r[1] = M_ASPECT_OBJ;
    rt_invoke(c, M_APPLY_ASPECT, 1, &a);
    c->r[0] = eax; c->r[1] = ecx;
}

// Graphics quality starts at its lowest on every launch (the phone can't load
// the high-quality shader set in reasonable time). pcconfig setters and the
// vendor-based defaults picker (0x6DAF30) run as usual, then these win.
// Shader 0x1470FD0/0x1470FD8 (+0x138C4E6, 0x183D6E0 bit 0x4000000),
// shadow 0x1470FD4 (setter clamps to 1..3), texture 0x1470FDC, and in
// 0x183D6E4: FSAA/EdgeAA 0x200000, soft particles 0x80000 and the effects
// (bloom 0x2, process colour 0x4, DoF 0x8, exposure 0x10, soft shadows 0x100,
// SSR 0x200, SSAO 0x400, speed blur 0x1000, motion blur 0x2000, ring 0x4000,
// lens filter 0x8000, water distortion 0x10000, edge highlight 0x20000000).
// AllowVendorExtensions (0x1471010) is off too.
// Low is the default: on the first launch (no save/low_defaults_v3_done) every
// setting is forced low as pcconfig.txt loads, and pcconfig.txt itself is
// rewritten to low, so later launches start low and keep menu changes. The
// vendor presets picker (0x6DAF30, the game's own "defaults") is always low.
static const struct { const char *key; int value; } k_low_cfg[] = {
    {"ShaderQuality", 0}, {"ShadowQuality", 1}, {"TextureQuality", 0}, {"FSAA", 0}, {"EdgeAA", 0},
    {"EdgeAAEnabled", 0}, {"SoftParticles", 0}, {"BloomEnabled", 0}, {"ExposureControlEnabled", 0},
    {"DoFEnabled", 0}, {"SoftShadowsEnabled", 0}, {"SpeedBlurEnabled", 0}, {"MotionBlurEnabled", 0},
    {"ProcessColourEnabled", 0}, {"WaterDistortionEnabled", 0}, {"SSAOEnabled", 0},
    {"LensFilterEnabled", 0}, {"RingEffectEnabled", 0}, {"ScreenSpaceReflectionsEnabled", 0},
    {"EdgeHightlightEnabled", 0}, {"AllowVendorExtensions", 0}, {"IgnoreVendorPresets", 1},
};

static bool find_ci(const std::string &dir, const char *name, std::string &out, int depth) {
    DIR *d = opendir(dir.c_str());
    if (!d) return false;
    bool hit = false;
    while (struct dirent *de = readdir(d)) {
        if (de->d_name[0] == '.') continue;
        std::string p = dir + "/" + de->d_name;
        if (!strcasecmp(de->d_name, name)) { out = p; hit = true; break; }
        struct stat st;
        if (depth > 0 && stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode) &&
            strcasecmp(de->d_name, "CachedShaders") && find_ci(p, name, out, depth - 1)) { hit = true; break; }
    }
    closedir(d);
    return hit;
}

static void rewrite_pcconfig_low() {
    std::string path;
    if (!find_ci(g_save_dir, "pcconfig.txt", path, 6)) { LOG("low defaults: no pcconfig.txt yet"); return; }
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return;
    std::string text, line, out;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
    fclose(f);
    bool seen[sizeof k_low_cfg / sizeof k_low_cfg[0]] = {};
    size_t pos = 0;
    while (pos < text.size()) {
        size_t e = text.find('\n', pos);
        line = text.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
        pos = e == std::string::npos ? text.size() : e + 1;
        size_t k0 = line.find_first_not_of(" \t"), k1 = line.find_first_of(" \t=", k0);
        if (k0 != std::string::npos && k1 != std::string::npos) {
            std::string key = line.substr(k0, k1 - k0);
            for (size_t i = 0; i < sizeof k_low_cfg / sizeof k_low_cfg[0]; i++)
                if (!strcasecmp(key.c_str(), k_low_cfg[i].key)) {
                    size_t v0 = line.find_first_not_of(" \t=", k1);
                    size_t v1 = v0 == std::string::npos ? std::string::npos : line.find_first_of(" \t\r", v0);
                    std::string tail = v1 == std::string::npos ? (line.size() && line.back() == '\r' ? "\r" : "") : line.substr(v1);
                    line = line.substr(0, v0 == std::string::npos ? line.size() : v0) + std::to_string(k_low_cfg[i].value) + tail;
                    seen[i] = true;
                }
        }
        out += line;
        if (e != std::string::npos) out += '\n';
    }
    if ((f = fopen(path.c_str(), "wb"))) {
        fwrite(out.data(), 1, out.size(), f);
        fclose(f);
    }
    int missing = 0;
    for (bool s : seen) missing += !s;
    LOG("low defaults: rewrote %s (%d keys not present)", path.c_str(), missing);
}

static void restore_pcconfig_defaults() {
    std::string path;
    if (!find_ci(g_save_dir, "pcconfig.txt", path, 6)) { LOG("defaults: no pcconfig.txt yet"); return; }
    std::string bak = path.substr(0, path.size() - 12) + "pcconfig_low.bak";
    LOG("defaults: moved %s aside (%s) so the game uses its own defaults",
        path.c_str(), rename(path.c_str(), bak.c_str()) == 0 ? "ok" : strerror(errno));
}

static bool first_launch_low() {
    static int v = -1;
    if (v < 0) {
        std::string marker = std::string(g_save_dir) + "/v015_defaults_done";
        struct stat st;
        v = stat(marker.c_str(), &st) != 0;
        if (v) {
            restore_pcconfig_defaults();
            if (FILE *f = fopen(marker.c_str(), "w")) fclose(f);
        }
    }
    return v;
}
static void force_low_quality_now() {
    M32(0x1470FD0) = 0; M32(0x1470FD8) = 0; M8(0x138C4E6) = 0;
    M32(0x183D6E0) &= ~0x4000000u;
    M32(0x1470FD4) = 1; M32(0x183D6E4) |= 0x80u;
    M32(0x1470FDC) = 0;
    M32(0x183D6E4) &= ~(0x200000u | 0x80000u | 0x2u | 0x4u | 0x8u | 0x10u | 0x100u | 0x200u |
                        0x400u | 0x1000u | 0x2000u | 0x4000u | 0x8000u | 0x10000u | 0x20000000u);
    M8(0x1471010) = 0;
}
// 0.2.6 (TJ: back to 0.1.5): nothing is forced; the game's own defaults apply.
// The first launch of this version moves the low pcconfig.txt aside once
// (pcconfig_low.bak) so the game recreates it with its defaults.
static void force_low_quality() {}
extern "C" void port_restore_defaults(void) { (void)first_launch_low(); }
#define LOW_QUALITY_HOOK(addr) \
    extern "C" void f_##addr##_guest(CPU *c); \
    extern "C" void f_##addr(CPU *c) { f_##addr##_guest(c); force_low_quality(); }
LOW_QUALITY_HOOK(6D8ED0)  // FSAA / EdgeAA
LOW_QUALITY_HOOK(6D8F70)  // ShaderQuality
LOW_QUALITY_HOOK(6D8FB0)  // ShadowQuality
LOW_QUALITY_HOOK(6D3BD0)  // TextureQuality
LOW_QUALITY_HOOK(6D9000)  // SoftParticles
extern "C" void f_6DAF30_guest(CPU *c);   // defaults by GPU vendor/device: always low
extern "C" void f_6DAF30(CPU *c) { f_6DAF30_guest(c); }
LOW_QUALITY_HOOK(6D9040)  // BloomEnabled
LOW_QUALITY_HOOK(6D9070)  // ExposureControlEnabled
LOW_QUALITY_HOOK(6D90A0)  // DoFEnabled
LOW_QUALITY_HOOK(6D90D0)  // SoftShadowsEnabled
LOW_QUALITY_HOOK(6D9100)  // SpeedBlurEnabled
LOW_QUALITY_HOOK(6D9130)  // MotionBlurEnabled
LOW_QUALITY_HOOK(6D9160)  // ProcessColourEnabled
LOW_QUALITY_HOOK(6D9190)  // WaterDistortionEnabled
LOW_QUALITY_HOOK(6D91C0)  // SSAOEnabled
LOW_QUALITY_HOOK(6D9280)  // LensFilterEnabled
LOW_QUALITY_HOOK(6D91F0)  // RingEffectEnabled
LOW_QUALITY_HOOK(6D9220)  // ScreenSpaceReflectionsEnabled
LOW_QUALITY_HOOK(6D9250)  // EdgeHightlightEnabled
LOW_QUALITY_HOOK(6D3DC0)  // AllowVendorExtensions

static uint32_t guest_text(const char *s) {
    uint32_t g = gmalloc((uint32_t)strlen(s) + 1);
    memcpy(MEM + g, s, strlen(s) + 1);
    return g;
}

// Port settings come from save/touch.cfg ("<touch controls> <nintendo layout>"),
// touch on by default.
static void load_cfg_marvel() {
    if (FILE *f = fopen(cfg_path().c_str(), "r")) {
        int t = 1, n = 0;
        if (fscanf(f, "%d %d", &t, &n) >= 1) { g_touch_on = t != 0; g_nintendo = n != 0; }
        fclose(f);
    }
    input_set_nintendo(g_nintendo);
}
#endif
#ifdef GAME_BATMAN
// Video (and Port) Settings item input handler. Items: 0 Screen Resolution
// (shown as Resolution Scale, see d3d9_bridge.cpp), 1 Refresh Rate (now
// Nintendo Button Layout), 2 VSync (now Touch Controls), 3 Aspect Ratio (now
// Skip Cutscenes). Runs the game's code for the others, then keeps any change
// it made to the VSync byte as the touch-controls choice.
extern "C" void f_6C42C0_guest(CPU *c);
extern "C" void f_6C42C0(CPU *c) {
    // arg: menu input state; +0x0A item index, +0x5C/+0x60 left/right,
    // +0x68 Back pressed, which reverts the menu's values (ours is restored
    // by enabled()).
    uint32_t in = ARG(0);
    int item = (int16_t)M16(in + 0xA);
    bool back = M32(in + 0x68) != 0;
    if (available() && !back && (item == 1 || item == 3)) {
        if (M32(in + 0x5C) || M32(in + 0x60)) {
            if (item == 1) {
                g_nintendo = !g_nintendo;
                input_set_nintendo(g_nintendo);
                LOG("touch: nintendo layout %s", g_nintendo ? "on" : "off");
            } else {
                g_skip_cutscenes = !g_skip_cutscenes;
                input_set_skip_cutscenes(g_skip_cutscenes);
                LOG("touch: skip cutscenes %s", g_skip_cutscenes ? "on" : "off");
            }
            save_cfg();
            M32(0x99E380) = M32(0x99E390);  // as the game does on a change (menu sound)
        }
        RETC(0);
    }
    uint8_t before = M8(G_VSYNC_OPTION);
    f_6C42C0_guest(c);
    uint8_t after = M8(G_VSYNC_OPTION);
    if (!available() || back || item != 2 || after == before) return;
    g_touch_on = after != 0;
    save_cfg();
    LOG("touch: controls %s", g_touch_on ? "on" : "off");
}

// Video Settings draw: values for the repurposed items. The value formats are
// patched in touch_setup_guest ("%s: %d.%d" and "%s: %s"); the current mode
// entry is swapped for the scale digits and On/Off text just while it draws.
extern "C" void f_6C80D0_guest(CPU *c);
extern "C" void f_6C80D0(CPU *c) {
    if (!available() || !M32(0x9D0EEC)) { f_6C80D0_guest(c); return; }  // no mode list yet
    uint32_t mode = M32(0x9D0EEC) + M32(0x9D0F38) * 16;
    uint32_t w = M32(mode), h = M32(mode + 4), hz = M32(mode + 8);
    int ww = 1280, wh = 720;
    SDL_GetWindowSize((SDL_Window *)platform_window(), &ww, &wh);
    int tenths = ww > 0 ? (int)((w * 10 + ww / 2) / ww) : 10;
    if (tenths < 2) tenths = 2;
    if (tenths > 10) tenths = 10;
    M32(mode) = tenths / 10;
    M32(mode + 4) = tenths % 10;
    M32(mode + 8) = M32(g_nintendo ? 0x9D588C : 0x9D5890);  // the game's "On"/"Off"
    // Aspect Ratio value: its case 3 prints "%s: %s" with the string at 0x9D58B0.
    uint32_t aspect = M32(0xAD7294), aspect_text = M32(0x9D58B0);
    M32(0xAD7294) = 3;
    M32(0x9D58B0) = M32(g_skip_cutscenes ? 0x9D588C : 0x9D5890);
    f_6C80D0_guest(c);
    M32(mode) = w;
    M32(mode + 4) = h;
    M32(mode + 8) = hz;
    M32(0xAD7294) = aspect;
    M32(0x9D58B0) = aspect_text;
}

// The display mode list builder (0x52E2D0) drops modes under 640x480, which
// hides the low resolution scales. It sorts the surviving modes with qsort
// right after filtering (return address 0x52E3BD); refill the array with every
// scaled mode there, so the rest of the builder sees them all.
extern "C" void f_7401A0_guest(CPU *c);
extern "C" void bridge_scaled_mode(uint32_t i, uint32_t *w, uint32_t *h);
extern "C" void f_7401A0(CPU *c) {
    if (available() && M32(c->r[4]) == 0x52E3BD && ARG(2) == 16) {
        uint32_t base = ARG(0), n = ARG(1), obj = c->r[7];  // edi = display object
        for (uint32_t i = 0; i < n; i++) {
            uint32_t w, h;
            bridge_scaled_mode(i, &w, &h);
            M32(base + i * 16) = w;
            M32(base + i * 16 + 4) = h;
            M32(base + i * 16 + 8) = 60;
            M32(base + i * 16 + 12) = 0x16;  // D3DFMT_X8R8G8B8, as enumerated
        }
        M32(obj + 0x618) = n;
    }
    f_7401A0_guest(c);
}

// pcconfig "Widescreen" setter, used at load and by the menu's Accept.
extern "C" void f_524860_guest(CPU *c);
extern "C" void f_524860(CPU *c) {
    f_524860_guest(c);
    if (available()) M32(G_ASPECT) = ASPECT_FROM_RES;
}

#endif
extern "C" void touch_setup_guest(void) {
#ifdef GAME_MARVEL
    load_cfg_marvel();
    return;
#endif
#ifdef GAME_SKYRIM
    /* No Skyrim menu hooks: the Android launcher writes touch.cfg
     * ("<touch> <nintendo> <camera: 0 stick, 1 drag>"). Configs from before the
     * camera row have two fields and start in drag mode. */
    if (FILE *f = fopen(cfg_path().c_str(), "r")) {
        int t = 1, n = 0, c = 1, labels = 1, colored = 1, sens = 1, hot = 0, ctx = 0;
        if (fscanf(f, "%d %d %d %d %d %d %d %d", &t, &n, &c, &labels, &colored, &sens, &hot, &ctx) >= 1) {
            g_touch_on = t != 0;
            g_nintendo = n != 0;
            g_camera_drag = c != 0;
            g_touch_labels = labels != 0;
            g_touch_colored = colored != 0;
            g_camera_sens = sens;
            g_hot_on = hot != 0;
            g_touch_contextual = ctx != 0;
        }
        fclose(f);
    } else {
        g_camera_drag = true;
    }
    load_layout();
    input_set_nintendo(g_nintendo);
    return;
#endif
    if (!available()) return;
    if (FILE *f = fopen(cfg_path().c_str(), "r")) {
        int t = 1, n = 0, k = 0;
        if (fscanf(f, "%d %d %d", &t, &n, &k) >= 1) { g_touch_on = t != 0; g_nintendo = n != 0; g_skip_cutscenes = k != 0; }
        fclose(f);
    }
    input_set_nintendo(g_nintendo);
    input_set_skip_cutscenes(g_skip_cutscenes);
    M8(G_VSYNC_OPTION) = g_touch_on;
    M32(G_ASPECT) = M32(G_ASPECT_MENU) = ASPECT_FROM_RES;
    uint32_t touch = guest_str("Touch Controls"), quit = guest_str("Quit Game"),
             scale = guest_str("Resolution Scale"), layout = guest_str("Nintendo Button Layout"),
             skip = guest_str("Skip Cutscenes"), title = guest_str("Video and Port Settings");
    strcpy((char *)MEM + 0x872A10, "%s: %d.%d");  // was "%s: %d x %d"
    strcpy((char *)MEM + 0x872A04, "%s: %s");     // was "%s: %dHz"
    // PC menu text tables (one per language): { id, char *text } pairs in .data.
    // Ids: 1 Quit to Windows, 0x12 Video Settings, 0x13 Screen Resolution,
    // 0x14 Refresh Rate, 0x15 Vertical Sync, 0x16 Aspect Ratio.
    int n = 0;
    for (uint32_t a = 0x934008; a < 0x934000 + 0x8A000 - 12; a += 4) {
        if (M32(a) != 0x15 || M32(a - 8) != 0x14 || M32(a + 8) != 0x16) continue;
        M32(a + 4) = touch;
        M32(a - 4) = layout;
        M32(a + 12) = skip;
        if (M32(a - 16) == 0x13) M32(a - 12) = scale;
        if (M32(a - 24) == 0x12) M32(a - 20) = title;
        n++;
        // "Quit to Windows" (id 1) sits 0x14 entries earlier in the same table.
        uint32_t q = a - 0x14 * 8;
        if (M32(q) == 1 && !strcmp((const char *)MEM + M32(q + 4), "Quit to Windows")) M32(q + 4) = quit;
    }
    LOG("touch: relabelled %d menu tables", n);
}
