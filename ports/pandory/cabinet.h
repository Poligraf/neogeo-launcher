/* The Pandory DX cabinet's keys and pacing, as pure functions (tests/cabinet_test.c).
 *
 * Start (keys 1 and 2):
 *  - Start is also a coin (a cabinet may have no Select): a press puts in a coin, and the game gets Start a
 *    moment after it, so the credit is there when Start comes. Home (AES) mode ignores the coin.
 *  - 1 and 2 together open and close the menu. A press is held back 100 ms, so that the first key of the
 *    chord does nothing in the game.
 *  - A tap shorter than all that still reaches the game: Start is given for at least NGP_PULSE frames. */
#ifndef NGL_PANDORY_CABINET_H
#define NGL_PANDORY_CABINET_H
#include <stdbool.h>

enum { NGP_HOLD_BACK = 6, NGP_COIN = 4, NGP_GAP = 2, NGP_PULSE = 5, NGP_START_AT = NGP_HOLD_BACK + NGP_COIN + NGP_GAP };
enum { NGP_OUT_COIN = 1, NGP_OUT_START = 2 };

typedef struct { int age1; bool was, blocked; } ngp_start_t;    /* age1: frames since the press + 1, 0 = idle */

/* once a frame, `down` = the key now: what the game gets this frame */
static inline int ngp_start_step(ngp_start_t *s, bool down)
{
    bool pressed = down && !s->was;
    s->was = down;
    if (s->blocked) { s->blocked = down; return 0; }   /* after a chord or the menu: nothing until let go */
    if (!s->age1) {
        if (!pressed) return 0;
        s->age1 = 1;
    }
    int age = s->age1++ - 1, out = 0;
    if (age >= NGP_HOLD_BACK && age < NGP_HOLD_BACK + NGP_COIN) out |= NGP_OUT_COIN;
    if (age >= NGP_START_AT) {
        if (down || age < NGP_START_AT + NGP_PULSE) out |= NGP_OUT_START;
        else s->age1 = 0;
    }
    return out;
}

/* the chord came (or the menu is open): what was pressed comes to nothing */
static inline void ngp_start_cancel(ngp_start_t *s) { s->age1 = 0; s->blocked = true; }

/* is this key-down the second key of a 1+2 chord? true once, until both are let go */
static inline bool ngp_chord_down(bool is_start_key, bool repeat, bool other_held, bool *latched)
{
    if (!is_start_key || repeat || *latched || !other_held) return false;
    *latched = true;
    return true;
}
static inline void ngp_chord_release(bool one_held, bool two_held, bool *latched)
{
    if (!one_held && !two_held) *latched = false;
}

/* ---------- pacing and frame skip ------------------------------------------------------------------
 * Frames are due every `period` ms. A picture is put up at the start of the next frame, with nearly a whole period
 * until the refresh that shows it, so a frame may end late without losing it, and the next frames catch up. A frame
 * that ends more than NGP_LATE of a period late leaves the next frame's picture undrawn, never two in a row. When the swap itself
 * had to wait, the display sets the pace and the schedule follows it. */
#define NGP_LATE 0.7
typedef struct { double due; bool skip; } ngp_pace_t;

static inline void ngp_pace_start(ngp_pace_t *p, double now) { p->due = now; p->skip = false; }

/* after a frame: now = time after the swap (or after the emulation of an undrawn frame), swap_ms = time the
   swap took. Returns how long to wait in ms; p->skip says whether the next picture is left out. */
static inline double ngp_pace_frame(ngp_pace_t *p, double now, double swap_ms, double period, bool allow_skip)
{
    bool skipped = p->skip;
    p->skip = false;
    p->due += period;
    double late = now - p->due;
    if (late > period * 3) { p->due = now; return 0; }      /* a pause (a state saved): go on from here, no rush */
    if (!skipped && swap_ms > 2.0 && late > -period * 0.5 && late < period * 0.5) {
        p->due = now;                                       /* the swap waited for the display */
        return 0;
    }
    if (late > period * NGP_LATE) { p->skip = allow_skip && !skipped; return 0; }
    return late < 0 ? -late : 0;
}

/* `at` = the time of the latest refresh: puts due on the display's own beat. True when the refresh that due stands
   for has passed already (a clock a little off must not cost a whole refresh). */
static inline bool ngp_pace_refresh(ngp_pace_t *p, double at, double period)
{
    double n = (p->due - at) / period;
    int k = (int)(n < 0 ? n - 0.5 : n + 0.5);
    if (k > -8 && k < 8) p->due = at + k * period;
    return k <= 0;
}
#endif
