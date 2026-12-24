/* Android performance hint tied to the launcher's FPS cap.
 *
 * On Android 12+ (API 31) the platform exposes APerformanceHint: a session
 * tells the scheduler the work duration the app is aiming for, so a capped
 * frame rate can stay at a lower clock instead of being treated as a stalled
 * uncapped frame. The API is loaded with dlsym so the binary still starts on
 * older releases. Only created when the launcher sets LB_FPS_TARGET_NS. */
#include "rt.h"
#include <time.h>
#ifdef __ANDROID__
#include <dlfcn.h>
#include <unistd.h>
#include <sys/syscall.h>
#endif

#ifndef __ANDROID__
void perf_hint_start(void) {}
void perf_hint_frame(void) {}
#else
typedef struct APerformanceHintManager APerformanceHintManager;
typedef struct APerformanceHintSession APerformanceHintSession;
typedef APerformanceHintManager *(*get_mgr_fn)(void);
typedef APerformanceHintSession *(*create_fn)(APerformanceHintManager *, const int32_t *, size_t, int64_t);
typedef int (*report_fn)(APerformanceHintSession *, int64_t);

static APerformanceHintSession *g_session;
static report_fn g_report;
static uint64_t g_last_cpu_ns;
static int g_have_last;

static uint64_t proc_cpu_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void perf_hint_start(void) {
    const char *e = getenv("LB_FPS_TARGET_NS");
    if (!e || !*e) return;
    long long target = atoll(e);
    if (target <= 0) return;
    void *lib = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return;
    get_mgr_fn get_mgr = (get_mgr_fn)dlsym(lib, "APerformanceHint_getManager");
    create_fn create = (create_fn)dlsym(lib, "APerformanceHint_createSession");
    report_fn report = (report_fn)dlsym(lib, "APerformanceHint_reportActualWorkDuration");
    if (!get_mgr || !create || !report) return;
    APerformanceHintManager *mgr = get_mgr();
    if (!mgr) return;
    int32_t tid = (int32_t)syscall(__NR_gettid);
    APerformanceHintSession *s = create(mgr, &tid, 1, (int64_t)target);
    if (!s) return;
    g_session = s;
    g_report = report;
    g_last_cpu_ns = proc_cpu_ns();
    g_have_last = 1;
    LOG("performance hint: target %lld ns per frame", target);
}

void perf_hint_frame(void) {
    if (!g_session || !g_report) return;
    uint64_t now = proc_cpu_ns();
    if (!g_have_last) {
        g_last_cpu_ns = now;
        g_have_last = 1;
        return;
    }
    uint64_t delta = now >= g_last_cpu_ns ? now - g_last_cpu_ns : 0;
    g_last_cpu_ns = now;
    if (delta > 0) g_report(g_session, (int64_t)delta);
}
#endif
