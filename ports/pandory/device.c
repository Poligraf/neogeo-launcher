/* Pandory DX: profile line, key log and a crash note in the launcher's log. */
#define _GNU_SOURCE 1
#include "device.h"
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

int ngp_profiling;
int ngl_skip_draw;
volatile unsigned ngp_thr_us[NGP_TH_COUNT];

static double sum[NGP_T_COUNT], t_first;
static int frames, skipped_n, late_n, hitch_n;
static double longest;

double ngp_now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

void ngp_prof_add(int stage, double ms) { sum[stage] += ms; }

void ngp_prof_reset(void)
{
    memset(sum, 0, sizeof sum);
    frames = skipped_n = late_n = hitch_n = 0;
    longest = 0;
    t_first = 0;
}

void ngp_prof_late(void) { late_n++; }

void ngp_prof_length(double frame_ms)
{
    hitch_n += frame_ms > 34;
    if (frame_ms > longest) longest = frame_ms;
}

static long rss_kb(void)
{
    FILE *f = fopen("/proc/self/status", "r");
    char line[128];
    long kb = 0;
    while (f && fgets(line, sizeof line, f))
        if (!strncmp(line, "VmRSS:", 6)) kb = atol(line + 6);
    if (f) fclose(f);
    return kb;
}

void ngp_prof_frame(bool skipped)
{
    if (!ngp_profiling) return;
    double now = ngp_now_ms();
    if (!t_first) { ngp_prof_reset(); t_first = now; return; }
    frames++;
    skipped_n += skipped;
    if (frames < 120) return;
    static unsigned prev[NGP_TH_COUNT];
    unsigned th[NGP_TH_COUNT];
    for (int i = 0; i < NGP_TH_COUNT; i++) { unsigned v = ngp_thr_us[i]; th[i] = v - prev[i]; prev[i] = v; }
    fprintf(stderr, "threads: sound busy %.1f render busy %.1f | 68000 side waits for sound %.1f (%.1f times) for render %.1f ms a frame\n",
            th[NGP_TH_SOUND] / 1000.0 / frames, th[NGP_TH_RENDER] / 1000.0 / frames,
            th[NGP_TH_WSOUND] / 1000.0 / frames, (double)th[NGP_TH_NSOUND] / frames, th[NGP_TH_WRENDER] / 1000.0 / frames);
    double cpu = sum[NGP_T_FRAME] - sum[NGP_T_VIDEO] - sum[NGP_T_SOUND];
    fprintf(stderr, "profile: %.1f fps | cpu %.1f video %.1f sound %.1f | picture %.1f present %.1f | wait %.1f ms a frame"
                    " | %d of %d pictures skipped | rss %ld kB\n",
            frames * 1000.0 / (now - t_first), cpu / frames, sum[NGP_T_VIDEO] / frames, sum[NGP_T_SOUND] / frames,
            sum[NGP_T_DRAW] / frames, sum[NGP_T_SWAP] / frames, sum[NGP_T_WAIT] / frames, skipped_n, frames, rss_kb());
    double p = ngp_vblank_period();
    fprintf(stderr, "display: %.3f Hz | %d pictures late for their refresh | longest frame %.1f ms, %d over 34 ms\n",
            p > 0 ? 1000 / p : 0.0, late_n, longest, hitch_n);
    ngp_prof_reset();
    t_first = now;
}

void ngp_log_key(int scancode, const char *name, bool used)
{
    static int n;
    if (n >= 24) return;
    n++;
    fprintf(stderr, "key: scancode %d (%s)%s\n", scancode, name, used ? ", a game button" : "");
}

/* ---------- crash note: only write(2) in the handler ------------------------------------------------ */
static void put(const char *s) { if (write(2, s, strlen(s)) < 0) return; }
static void hex(const char *name, uintptr_t v)
{
    char b[64];
    int n = 0;
    while (*name && n < 40) b[n++] = *name++;
    b[n++] = '='; b[n++] = '0'; b[n++] = 'x';
    for (int i = 7; i >= 0; i--) b[n++] = "0123456789abcdef"[v >> (4 * i) & 15];
    b[n++] = ' ';
    if (write(2, b, (size_t)n) < 0) return;
}
static void cat(const char *path)
{
    char b[512];
    ssize_t n;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return;
    put("--- "); put(path); put("\n");
    while ((n = read(fd, b, sizeof b)) > 0) if (write(2, b, (size_t)n) < 0) break;
    close(fd);
}
static void crashed(int sig, siginfo_t *si, void *ctx)
{
    put("\n*** crash ***\n");
    hex("signal", (uintptr_t)sig);
    hex("address", (uintptr_t)si->si_addr);
#ifdef __arm__
    const mcontext_t *m = &((ucontext_t *)ctx)->uc_mcontext;
    put("\n"); hex("pc", m->arm_pc); hex("lr", m->arm_lr); hex("sp", m->arm_sp);
    put("\n"); hex("r0", m->arm_r0); hex("r1", m->arm_r1); hex("r2", m->arm_r2); hex("r3", m->arm_r3);
    put("\n"); hex("r4", m->arm_r4); hex("r5", m->arm_r5); hex("r6", m->arm_r6); hex("r7", m->arm_r7);
    put("\n"); hex("r8", m->arm_r8); hex("r9", m->arm_r9); hex("r10", m->arm_r10); hex("fp", m->arm_fp);
    hex("ip", m->arm_ip);
    put("\nstack:");
    const uintptr_t *sp = (const uintptr_t *)(uintptr_t)(m->arm_sp & ~3u);
    for (int i = 0; i < 32 && ((uintptr_t)(sp + i) & ~4095u) == ((uintptr_t)sp & ~4095u); i++) hex("", sp[i]);
#else
    (void)ctx;
#endif
    put("\n");
    cat("/proc/self/maps");
    cat("/proc/self/status");
    cat("/proc/meminfo");
    raise(sig);                       /* SA_RESETHAND: the default action now ends the program */
}

__attribute__((constructor)) static void crash_note_install(void)
{
    if (getenv("NGL_NO_CRASH_NOTE")) return;
    static char stack[65536];
    stack_t ss = { .ss_sp = stack, .ss_size = sizeof stack };
    sigaltstack(&ss, NULL);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = crashed;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
    const int sigs[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
    for (unsigned i = 0; i < sizeof sigs / sizeof *sigs; i++) sigaction(sigs[i], &sa, NULL);
}

#include <sched.h>
#include <unistd.h>
void ngp_pin_main(void)
{
    const char *p = getenv("NGL_PIN");
    if ((p && *p == '0') || sysconf(_SC_NPROCESSORS_ONLN) < 4) return;
    cpu_set_t cs;
    CPU_ZERO(&cs); CPU_SET(0, &cs);
    sched_setaffinity(0, sizeof cs, &cs);     /* only this thread; the ones it makes later inherit it */
}
