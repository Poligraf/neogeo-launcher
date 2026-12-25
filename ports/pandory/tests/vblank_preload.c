/* Test aid (LD_PRELOAD, ARM under qemu, or a PC build): a display that refreshes at 59.94 Hz behind /dev/dri/card0, for
 * vblank.c. VBL_FAIL=n: the n-th wait fails. Not part of the program. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static int mine = -1;
int open(const char *path, int flags, ...)
{
    static int (*real)(const char *, int, ...);
    va_list a; va_start(a, flags); int mode = va_arg(a, int); va_end(a);
    if (!real) real = (int (*)(const char *, int, ...))dlsym(RTLD_NEXT, "open");
    if (!strcmp(path, "/dev/dri/card0")) return mine = real("/dev/null", flags);
    return real(path, flags, mode);
}
int open64(const char *path, int flags, ...)
{
    va_list a; va_start(a, flags); int mode = va_arg(a, int); va_end(a);
    return open(path, flags | 0400000, mode);          /* O_LARGEFILE on ARM */
}
int ioctl(int fd, unsigned long req, ...)
{
    static int (*real)(int, unsigned long, ...);
    static int n;
    va_list a; va_start(a, req); void *p = va_arg(a, void *); va_end(a);
    if (!real) real = (int (*)(int, unsigned long, ...))dlsym(RTLD_NEXT, "ioctl");
    if (fd != mine || (req & 0xFF) != 0x3a) return real(fd, req, p);
    if (getenv("VBL_FAIL") && ++n >= atoi(getenv("VBL_FAIL"))) { errno = EINVAL; return -1; }
    unsigned *v = p;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    double now = t.tv_sec * 1e3 + t.tv_nsec / 1e6, V = 1000 / 59.94;
    double k = floor(now / V) + v[1], at = k * V;
    if (at > now) { t.tv_sec = 0; t.tv_nsec = (long)((at - now) * 1e6); nanosleep(&t, NULL); }
    v[1] = (unsigned)k; ((long *)(v + 2))[0] = (long)(at / 1000); ((long *)(v + 2))[1] = (long)(fmod(at, 1000) * 1000);
    return 0;
}
