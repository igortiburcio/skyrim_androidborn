/* Guest COM wrapper lifetime: a slot must come back when the guest lets go,
 * even while the D3D9 device still holds the host object (bound buffers and
 * targets do that), and the census must count what is live. */
#include "com_registry.h"
extern "C" {
#include "rt.h"
}
#include "d3d9_ifaces.h"
#include "harness.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <setjmp.h>
#include <sys/stat.h>
#include <unistd.h>

/* ---- runtime pieces the registry calls ---- */
uint8_t *MEM;
static uint8_t g_mem[1 << 20] __attribute__((aligned(16)));
static uint32_t g_bump = 16;
int g_log_level = 0;
char g_save_dir[1024] = "/tmp/opencode/comtest";
char g_game_dir[1024] = "/tmp/opencode/comtest";

uint32_t gmalloc(uint32_t size) {
    size = (size + 15u) & ~15u;
    if (g_bump + size >= sizeof g_mem) return 0;
    uint32_t p = g_bump;
    g_bump += size;
    return p;
}
void gfree(uint32_t) {}

static int g_shadow_forgot, g_bc_forgot, g_tex_forgot;
void shadow_forget(void *) { g_shadow_forgot++; }
void bc_forget(void *) { g_bc_forgot++; }
void tex_watch_forget(void *) { g_tex_forgot++; }

static jmp_buf g_fatal_jmp;
static char g_fatal_msg[512];
static bool g_fatal_armed;

void rt_fatal(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_fatal_msg, sizeof g_fatal_msg, fmt, ap);
    va_end(ap);
    if (g_fatal_armed) longjmp(g_fatal_jmp, 1);
    fprintf(stderr, "unexpected fatal: %s\n", g_fatal_msg);
    abort();
}

/* ---- fixtures ---- */
static void fresh() {
    com_reg_reset();
    MEM = g_mem;
    g_bump = 16;
    g_shadow_forgot = g_bc_forgot = g_tex_forgot = 0;
    com_reg_register(IFACE_IDirect3DTexture9, "IDirect3DTexture9", 0x5000);
    com_reg_register(IFACE_IDirect3DSurface9, "IDirect3DSurface9", 0x5100);
    com_reg_register(IFACE_IDirect3DVertexBuffer9, "IDirect3DVertexBuffer9", 0x5200);
    com_reg_set_limit(64);
}

static void *host_at(uintptr_t n) { return (void *)(0x10000 + 0x40 * n); }

static uint32_t refs(uint32_t g) { return M32(g + 12); }

/* ---- tests ---- */
TEST(wrap_fills_the_guest_structure) {
    fresh();
    uint32_t g = com_reg_wrap(host_at(1), IFACE_IDirect3DTexture9);
    CHECK(g != 0);
    CHECK(com_reg_host(g) == host_at(1));
    CHECK_INT(com_reg_live(), 1);
    CHECK_INT(M32(g + 8), IFACE_IDirect3DTexture9);
    CHECK_INT(refs(g), 1);
}

TEST(second_wrap_of_a_held_host_shares_the_wrapper) {
    fresh();
    uint32_t a = com_reg_wrap(host_at(1), IFACE_IDirect3DTexture9);
    uint32_t b = com_reg_wrap(host_at(1), IFACE_IDirect3DTexture9);
    CHECK(a == b);
    CHECK_INT(refs(a), 2);
    com_reg_release(a, false);
    CHECK_INT(com_reg_live(), 1);  /* one reference still in the guest's hands */
    com_reg_addref(b);
    com_reg_release(b, false);
    com_reg_release(b, false);
    CHECK_INT(com_reg_live(), 0);
}

/* The reported bug: the device keeps a reference to a bound buffer, so the
 * host outlives the guest's last Release. The slot must come back anyway. */
TEST(slot_returns_when_the_guest_lets_go_but_the_host_lives) {
    fresh();
    void *host = host_at(1);
    uint32_t g = com_reg_wrap(host, IFACE_IDirect3DVertexBuffer9);
    CHECK_INT(com_reg_live(), 1);

    com_reg_release(g, false);  /* host still held by the device state */

    CHECK_INT(com_reg_live(), 0);
    /* a new acquisition for the same host must not hand out the dead wrapper */
    uint32_t again = com_reg_wrap(host, IFACE_IDirect3DVertexBuffer9);
    CHECK(again != g);
    CHECK(again != 0);
    CHECK_INT(com_reg_live(), 1);
    CHECK(com_reg_host(again) == host);
}

TEST(host_death_drops_the_host_keyed_caches) {
    fresh();
    uint32_t g = com_reg_wrap(host_at(2), IFACE_IDirect3DTexture9);
    com_reg_release(g, true);
    CHECK_INT(g_shadow_forgot, 1);
    CHECK_INT(g_bc_forgot, 1);
    CHECK_INT(g_tex_forgot, 1);
    CHECK_INT(com_reg_live(), 0);
}

/* A guest release while the host lives must not touch the caches: the object
 * is still there for the device. */
TEST(guest_release_does_not_drop_host_caches) {
    fresh();
    uint32_t g = com_reg_wrap(host_at(3), IFACE_IDirect3DTexture9);
    com_reg_release(g, false);
    CHECK_INT(g_shadow_forgot, 0);
    CHECK_INT(g_bc_forgot, 0);
    CHECK_INT(g_tex_forgot, 0);
}

/* Two interfaces of the same host can be alive at once (QueryInterface). The
 * second one must not take the first one's wrapper away. */
TEST(two_interfaces_of_one_host_both_stay_valid) {
    fresh();
    void *host = host_at(5);
    uint32_t tex = com_reg_wrap(host, IFACE_IDirect3DTexture9);
    uint32_t surf = com_reg_wrap(host, IFACE_IDirect3DSurface9);
    CHECK(tex != surf);
    CHECK_INT(com_reg_live(), 2);
    CHECK(com_reg_host(tex) == host);
    CHECK(com_reg_host(surf) == host);
    com_reg_release(tex, false);
    CHECK(com_reg_host(surf) == host);
    CHECK_INT(com_reg_live(), 1);
    com_reg_release(surf, false);
    CHECK_INT(com_reg_live(), 0);
}

TEST(interface_change_reuses_the_slot_when_the_guest_is_done) {    fresh();
    void *host = host_at(4);
    uint32_t tex = com_reg_wrap(host, IFACE_IDirect3DTexture9);
    com_reg_release(tex, false);
    uint32_t surf = com_reg_wrap(host, IFACE_IDirect3DSurface9);
    CHECK(surf != 0);
    CHECK(surf != tex);
    CHECK_INT(M32(surf + 8), IFACE_IDirect3DSurface9);
    CHECK_INT(com_reg_live(), 1);
}

TEST(slots_are_recycled_for_a_long_session) {
    fresh();
    com_reg_set_limit(16);  /* the old table was 65536: this is 4000x smaller */
    for (int i = 0; i < 64000; i++) {
        uint32_t g = com_reg_wrap(host_at((uintptr_t)(i % 4)), IFACE_IDirect3DVertexBuffer9);
        CHECK(g != 0);
        com_reg_release(g, false);
    }
    CHECK_INT(com_reg_live(), 0);
    CHECK_INT(com_reg_peak(), 1);  /* never more than one at a time */
}

TEST(too_many_live_objects_abort_with_the_census) {
    fresh();
    com_reg_set_limit(8);  /* ids 1..7: id 0 is never handed out */
    uint32_t held[7];
    for (int i = 0; i < 7; i++) held[i] = com_reg_wrap(host_at((uintptr_t)i), IFACE_IDirect3DSurface9);
    CHECK_INT(com_reg_live(), 7);

    g_fatal_armed = true;
    if (setjmp(g_fatal_jmp) == 0) {
        com_reg_wrap(host_at(100), IFACE_IDirect3DSurface9);
        FAILF("the eighth live object did not abort");
    }
    g_fatal_armed = false;
    CHECK(strstr(g_fatal_msg, "out of COM objects") != nullptr);
    CHECK(strstr(g_fatal_msg, "live 7/8") != nullptr);
    CHECK(strstr(g_fatal_msg, "IDirect3DSurface9 7") != nullptr);
}

TEST(summary_reports_what_was_reclaimed) {
    fresh();
    uint32_t a = com_reg_wrap(host_at(1), IFACE_IDirect3DTexture9);
    com_reg_release(a, false);
    uint32_t b = com_reg_wrap(host_at(2), IFACE_IDirect3DTexture9);
    char s[512];
    com_reg_summary(s, sizeof s);
    CHECK(strstr(s, "live 1/64") != nullptr);
    CHECK(strstr(s, "created 2") != nullptr);
    CHECK(strstr(s, "reclaimed 1") != nullptr);
    CHECK(com_reg_host(b) == host_at(2));
}

TEST(dump_lists_the_live_objects) {
    fresh();
    char dir[1200];
    snprintf(dir, sizeof dir, "/tmp/opencode/comtest-%d", (int)getpid());
    mkdir(dir, 0755);
    snprintf(g_save_dir, sizeof g_save_dir, "%s", dir);
    com_reg_wrap(host_at(1), IFACE_IDirect3DTexture9);
    com_reg_wrap(host_at(2), IFACE_IDirect3DSurface9);
    com_reg_dump("native test");
    char path[1300];
    snprintf(path, sizeof path, "%s/comdump.txt", dir);
    FILE *f = fopen(path, "r");
    CHECK(f != nullptr);
    if (f) {
        char body[4096] = {};
        size_t n = fread(body, 1, sizeof body - 1, f);
        fclose(f);
        CHECK(n > 0);
        CHECK(strstr(body, "live 2/64") != nullptr);
        CHECK(strstr(body, "IDirect3DTexture9") != nullptr);
        CHECK(strstr(body, "IDirect3DSurface9") != nullptr);
    }
    snprintf(g_save_dir, sizeof g_save_dir, "/tmp/opencode/comtest");
}

TEST(save_file_can_shrink_the_table_on_a_device) {
    fresh();
    char dir[1200], path[1300];
    snprintf(dir, sizeof dir, "/tmp/opencode/comtest-%d", (int)getpid());
    mkdir(dir, 0755);
    snprintf(path, sizeof path, "%s/comlimit.txt", dir);
    FILE *f = fopen(path, "w");
    CHECK(f != nullptr);
    if (f) {
        fputs("12\n", f);
        fclose(f);
    }
    snprintf(g_save_dir, sizeof g_save_dir, "%s", dir);
    com_reg_reset();  /* forget the limit so the file is read again */
    CHECK_INT(com_reg_limit(), 12);
    snprintf(g_save_dir, sizeof g_save_dir, "/tmp/opencode/comtest");
}

int main(void) {
    RUN(wrap_fills_the_guest_structure);
    RUN(second_wrap_of_a_held_host_shares_the_wrapper);
    RUN(slot_returns_when_the_guest_lets_go_but_the_host_lives);
    RUN(host_death_drops_the_host_keyed_caches);
    RUN(guest_release_does_not_drop_host_caches);
    RUN(two_interfaces_of_one_host_both_stay_valid);
    RUN(interface_change_reuses_the_slot_when_the_guest_is_done);
    RUN(slots_are_recycled_for_a_long_session);
    RUN(too_many_live_objects_abort_with_the_census);
    RUN(summary_reports_what_was_reclaimed);
    RUN(dump_lists_the_live_objects);
    RUN(save_file_can_shrink_the_table_on_a_device);
    return th_report("com_registry");
}
