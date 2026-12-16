/* Interrupt sampling of the 68000 as measured in fx68k (tools/fx68k_sim), shared by the translated-code runtime
 * (recomp_rt.c) and the reference interpreter (main.c). valid[l] is the cycle from which the LSPC drives IPL
 * with level l (absolute in the caller's time base). */
#ifndef NGL_IRQ_SAMPLE_H
#define NGL_IRQ_SAMPLE_H
#include <stdint.h>

/* highest pending level whose IPL was valid at sample time s */
static inline int irq_seen_at(int pending, const int64_t *valid, int64_t s)
{
    for (int i = 3; i >= 1; i--) if ((pending & (1 << i)) && valid[i] <= s) return i;
    return 0;
}

/* pending level above the mask that is not yet seen */
static inline int irq_unseen(int pending, int mask)
{
    for (int i = 3; i >= 1; i--) if ((pending & (1 << i)) && i > mask) return 1;
    return 0;
}

/* STOP: the 68000 samples IPL every 4 cycles from 2 cycles before the end of STOP (stop_end) and starts the
 * exception 6 cycles after the sample that sees an unmasked level. Returns that start, or -1 if no sample
 * before `limit` sees one; *lvl gets the level. */
static inline int64_t irq_stop_time(int pending, int mask, const int64_t *valid, int64_t stop_end, int64_t limit,
                                    int *lvl)
{
    for (int64_t samp = stop_end - 2; samp < limit; samp += 4) {
        int64_t next = INT64_MAX;            /* first IPL change after this sample */
        for (int i = 3; i >= 1; i--) {
            if (!(pending & (1 << i)) || i <= mask) continue;
            if (valid[i] <= samp) { *lvl = irq_seen_at(pending, valid, samp); return samp + 6; }
            if (valid[i] < next) next = valid[i];
        }
        if (next == INT64_MAX) return -1;
        if (next > samp + 4) samp += (next - samp - 1) / 4 * 4;
    }
    return -1;
}
#endif
