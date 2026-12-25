/* gcc -Wall -I.. cabinet_test.c -o cabinet_test && ./cabinet_test */
#include "cabinet.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(void)
{
    /* every press length: the coin comes first, never with Start, and Start always follows */
    for (int len = 1; len <= 30; len++) {
        ngp_start_t s = { 0 };
        int first_coin = -1, first_start = -1, coins = 0, starts = 0, both = 0, first_any = -1;
        for (int f = 0; f < 60; f++) {
            int o = ngp_start_step(&s, f < len);
            if (o && first_any < 0) first_any = f;
            if (o & NGP_OUT_COIN) { coins++; if (first_coin < 0) first_coin = f; }
            if (o & NGP_OUT_START) { starts++; if (first_start < 0) first_start = f; }
            if (o == (NGP_OUT_COIN | NGP_OUT_START)) both++;
        }
        CHECK(coins == NGP_COIN);
        CHECK(starts >= NGP_PULSE);
        CHECK(!both);
        CHECK(first_coin >= 0 && first_start > first_coin);
        CHECK(first_any == NGP_HOLD_BACK);
        if (len > NGP_START_AT + NGP_PULSE) CHECK(starts == len - NGP_START_AT);   /* held as long as the key */
    }
    /* chord: second key 3 frames after the first; neither reaches the game, and both work afterwards */
    {
        ngp_start_t a = { 0 }, b = { 0 };
        bool latched = false;
        int out = 0;
        for (int f = 0; f < 80; f++) {
            bool one = f < 30, two = f >= 3 && f < 30;
            if (f == 3 && ngp_chord_down(true, false, one, &latched)) { ngp_start_cancel(&a); ngp_start_cancel(&b); }
            ngp_chord_release(one, two, &latched);
            if (latched) { ngp_start_cancel(&a); ngp_start_cancel(&b); }
            out |= ngp_start_step(&a, one) | ngp_start_step(&b, two);
        }
        CHECK(out == 0);
        CHECK(!latched);
        int got = 0;
        for (int f = 0; f < 40; f++) got |= ngp_start_step(&a, f < 2) | ngp_start_step(&b, f < 20);
        CHECK(got == (NGP_OUT_COIN | NGP_OUT_START));
    }
    /* a key held through a cancel stays dead until let go */
    {
        ngp_start_t s = { 0 };
        ngp_start_step(&s, true);
        ngp_start_cancel(&s);
        int o = 0;
        for (int f = 0; f < 50; f++) o |= ngp_start_step(&s, true);
        CHECK(o == 0);
        ngp_start_step(&s, false);
        for (int f = 0; f < 50; f++) o |= ngp_start_step(&s, true);
        CHECK(o == (NGP_OUT_COIN | NGP_OUT_START));
    }
    /* the second key of a chord goes down in the very frame of the cancel: it stays dead */
    {
        ngp_start_t s = { 0 };
        ngp_start_cancel(&s);
        int o = 0;
        for (int f = 0; f < 50; f++) o |= ngp_start_step(&s, true);
        CHECK(o == 0);
    }
    /* far too slow even without drawing: still never two skips in a row */
    {
        ngp_pace_t p; ngp_pace_start(&p, 0);
        double t = 0;
        int twice = 0;
        bool was = false;
        for (int f = 0; f < 100; f++) {
            t += 30; t += ngp_pace_frame(&p, t, 0, 16.67, true);
            if (p.skip && was) twice++;
            was = p.skip;
        }
        CHECK(!twice);
    }
    /* the chord fires once however often key-downs come */
    {
        bool latched = false;
        CHECK(ngp_chord_down(true, false, true, &latched));
        CHECK(!ngp_chord_down(true, false, true, &latched));
        ngp_chord_release(true, false, &latched);
        CHECK(!ngp_chord_down(true, false, true, &latched));
        ngp_chord_release(false, false, &latched);
        CHECK(!ngp_chord_down(true, false, false, &latched));
        CHECK(ngp_chord_down(true, false, true, &latched));
    }
    /* pacing, on time: the work is short, the swap waits for a 60 Hz display; no skips */
    {
        ngp_pace_t p; ngp_pace_start(&p, 0);
        double t = 0, P = 1000.0 / 60.0, vs = 1000.0 / 59.94;
        int skips = 0;
        for (int f = 1; f <= 2000; f++) {
            double work = t + 9.0, shown = vs * f;
            if (shown < work) shown = work;
            double w = ngp_pace_frame(&p, shown, shown - work, P, true);
            t = shown + w;
            skips += p.skip;
        }
        CHECK(skips == 0);
    }
    /* too slow with drawing (22 ms), fast enough without (10 ms): skips, never two in a row */
    {
        ngp_pace_t p; ngp_pace_start(&p, 0);
        double t = 0, P = 1000.0 / 60.0;
        int skips = 0, twice = 0;
        bool was = false;
        for (int f = 0; f < 600; f++) {
            bool skip = p.skip;
            t += skip ? 10.0 : 22.0;
            t += ngp_pace_frame(&p, t, 0, P, true);
            skips += p.skip;
            if (p.skip && was) twice++;
            was = p.skip;
        }
        CHECK(skips > 100);
        CHECK(!twice);
        CHECK(t < 600 * P * 1.05);                      /* the game keeps its speed */
    }
    /* a display that nobody waits for: 59.94 Hz, frames of 6 to 13 ms. The timer loses and repeats pictures, following
       the refresh does not; also with a period known 0.1 % wrong at first, and after a frame that took 50 ms */
    {
        int bad[2] = { 0, 0 }, shown_n[2] = { 0, 0 };
        for (int vb = 0; vb < 2; vb++) {
            const double V = 1000.0 / 59.94, off = 5.0;          /* refresh k is at off + k V */
            double P = vb ? V * 1.001 : 1000.0 / 60.0, t = 0;
            ngp_pace_t p; ngp_pace_start(&p, 0);
            long last = -1;
            unsigned rs = 1;
            for (int f = 0; f < 20000; f++) {
                rs = rs * 1103515245u + 12345u;
                t += f == 5000 ? 50.0 : 6.0 + (rs >> 16) % 700 / 100.0;
                bool skipped = p.skip;
                long up = (long)((t - off) / V) + 1;             /* the refresh that shows it */
                if (!skipped) {
                    if (f > 20 && (f < 5000 || f > 5010)) bad[vb] += last >= 0 && up != last + 1;
                    last = up; shown_n[vb]++;
                } else last++;
                double w = ngp_pace_frame(&p, t, 0, P, true);
                if (!vb) { t += w; continue; }
                double at = off + (up - 1) * V;
                bool passed = ngp_pace_refresh(&p, at, P);
                if (w > 0 && !passed) { t = off + up * V; p.due = t; }
            }
        }
        printf("pictures lost or repeated in 20000: timer %d, following the refresh %d\n", bad[0], bad[1]);
        CHECK(bad[0] > 20);
        CHECK(bad[1] == 0);
        CHECK(shown_n[1] > 19990);
    }
    /* a picture goes up at the start of the next frame: frames of 21 and 10 ms in turn, each longer than a refresh every
       second time, must not lose or repeat one */
    {
        const double V = 1000.0 / 59.52;
        ngp_pace_t p; ngp_pace_start(&p, 0);
        double t = 0;
        long last = 0;
        int bad = 0, skips = 0;
        for (int f = 0; f < 5000; f++) {
            long up = (long)((t + 2.5) / V) + 1;             /* the refresh that shows the picture put up now */
            if (f > 10) bad += up != last + 1;
            last = up;
            t += f & 1 ? 21.0 : 10.0;
            double w = ngp_pace_frame(&p, t, 0, V, true);
            skips += p.skip;
            long k = (long)(t / V + 1e-6);
            bool passed = ngp_pace_refresh(&p, k * V, V);
            if (w > 0 && !passed) { t = (k + 1) * V; p.due = t; }
        }
        /* a pause of 80 ms: no rush to catch up afterwards */
        p.due = t; t += 80;
        CHECK(ngp_pace_frame(&p, t, 0, V, true) == 0 && !p.skip);
        CHECK(ngp_pace_frame(&p, t + 6, 0, V, true) > 10);
        printf("uneven frames: %d lost or repeated, %d skipped\n", bad, skips);
        CHECK(!bad && !skips);
    }
    /* skipping switched off */
    {
        ngp_pace_t p; ngp_pace_start(&p, 0);
        double t = 0;
        int skips = 0;
        for (int f = 0; f < 100; f++) { t += 25; t += ngp_pace_frame(&p, t, 0, 16.67, false); skips += p.skip; }
        CHECK(!skips);
    }
    printf(fails ? "%d failure(s)\n" : "cabinet keys and pacing ok\n", fails);
    return fails != 0;
}
