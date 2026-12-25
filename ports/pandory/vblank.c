/* Pandory DX: the display's refresh. SDL's driver on the device puts a picture up without waiting for the refresh, so
 * a game paced by a timer drifts through it, and pictures are lost or shown twice in bursts. The kernel can be asked
 * directly (DRM_IOCTL_WAIT_VBLANK); that needs no DRM master, so it works beside SDL, which owns the display. */
#define _GNU_SOURCE 1
#include "device.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

typedef union {                                  /* union drm_wait_vblank */
    struct { unsigned type, sequence; unsigned long signal; } request;
    struct { unsigned type, sequence; long sec, usec; } reply;
} vbl_t;
static int fd = -1;
static double period, t0;
static unsigned s0;

static bool vblank(unsigned ahead, double *at, unsigned *seq)
{
    vbl_t v;
    int r;
    if (fd < 0) return false;
    do {
        memset(&v, 0, sizeof v);
        v.request.type = 1;                      /* relative */
        v.request.sequence = ahead;
        r = ioctl(fd, _IOWR('d', 0x3a, vbl_t), &v);
    } while (r < 0 && (errno == EINTR || errno == EAGAIN));
    if (r < 0) {
        fprintf(stderr, "display: waiting for the refresh failed (%s), the timer paces\n", strerror(errno));
        close(fd);
        fd = -1;
        return false;
    }
    *at = v.reply.sec * 1000.0 + v.reply.usec / 1000.0;
    *seq = v.reply.sequence;
    unsigned n = *seq - s0;
    if (period > 0 && n >= 600 && n < 1000000) { /* the longer it runs, the better the period is known */
        double p = (*at - t0) / n;
        if (p > period * 0.99 && p < period * 1.01) period = p;
    }
    return true;
}

bool ngp_vblank_open(double *period_ms)
{
    const char *e = getenv("NGL_VBLANK");
    unsigned s = 0;
    double t = 0;
    if (e && *e == '0') { fprintf(stderr, "display: NGL_VBLANK=0, the timer paces\n"); return false; }
    fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (fd < 0) { fprintf(stderr, "display: /dev/dri/card0: %s, the timer paces\n", strerror(errno)); return false; }
    if (!vblank(1, &t0, &s0) || !vblank(12, &t, &s)) return false;
    double ago = ngp_now_ms() - t, p = s != s0 ? (t - t0) / (s - s0) : 0;
    if (p < 16.0 || p > 17.5 || ago > 50 || ago < -1) {
        fprintf(stderr, "display: refresh every %.3f ms, seen %.1f ms late: not used, the timer paces\n", p, ago);
        close(fd);
        fd = -1;
        return false;
    }
    *period_ms = period = p;
    fprintf(stderr, "display: %.2f Hz, the game follows its refresh\n", 1000 / p);
    return true;
}

bool ngp_vblank_last(double *at) { unsigned s; return vblank(0, at, &s); }
bool ngp_vblank_wait(double *at) { unsigned s; return vblank(1, at, &s); }
double ngp_vblank_period(void) { return period; }
