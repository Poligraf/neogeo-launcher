/* Sound: the original Z80 sound driver (SOUND3.Z80 from the disc, or the M1 ROM) runs on a Z80 core
 * (floooh/chips) and drives a YM2610 (ymfm). CD-DA comes directly from the BIN image. Output: 44.1 kHz
 * stereo. */
#define CHIPS_IMPL
extern "C" {
#include "ngcd.h"
#include "savestate.h"
}
#include "z80.h"
#include "ymfm_opn.h"
#include <vector>
#include <cstring>
#include <cmath>
#ifdef NGL_PANDORY
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <sched.h>
#include <pthread.h>
#include <unistd.h>
#include "device.h"
#include "z80_fast.h"
#endif

static const int OUT_RATE = 44100;

class YmIf : public ymfm::ymfm_interface {
public:
    int32_t timer[2] = { -1, -1 };   /* remaining YM cycles, -1 = off */
    bool irq = false;
    void ymfm_set_timer(uint32_t tnum, int32_t clocks) override { timer[tnum] = clocks; }
    void ymfm_update_irq(bool asserted) override { irq = asserted; }
    uint8_t ymfm_external_read(ymfm::access_class type, uint32_t address) override {
        if (ng->sys == SYS_AES) {     /* cartridge: V-ROMs (A and B possibly separate) */
            if (type == ymfm::ACCESS_ADPCM_A) return address < ng->vroma_size ? ng->vroma[address] : 0;
            if (type == ymfm::ACCESS_ADPCM_B) return address < ng->vromb_size ? ng->vromb[address] : 0;
            return 0;
        }
        if (type == ymfm::ACCESS_ADPCM_A || type == ymfm::ACCESS_ADPCM_B)
            return ng->pcm[address & 0xFFFFF];
        return 0;
    }
    void expire(uint32_t t) { m_engine->engine_timer_expired(t); }
};

static YmIf ymif;
static ymfm::ym2610 *ym;
static z80_t z80;
static uint64_t pins;
static bool nmi_pending;   /* a sound command is latched and not yet read (port $00) */
static bool nmi_enabled;   /* NEO-ZMC/Z80 NMI gate: OUT $08 enables, OUT $18 disables, off after reset (MAME
                              audio_cpu_enable_nmi_w, neogeodev wiki Z80 port map); a command that arrives while it
                              is off stays pending and raises the NMI once the driver enables it */
unsigned long snd_stat_cmd, snd_stat_ymw, snd_stat_nmi_ack;

#ifdef NGL_PANDORY
static bool w_on;                          /* the sound thread runs (cartridge systems) */
static void w_job(int type, uint8_t cmd);  /* queue a reset / a command for it */
static void w_start(void);
#endif
static uint32_t ym_rate;
static int ym_div = 144;            /* YM cycles per sample */
static double ym_acc;                 /* YM clocks since the last sample (whole numbers) */
#ifdef NGL_PANDORY
/* The YM2610's samples are not made one by one: they are counted, and made as one block when something could tell
   the difference (a register write, a read of the end flags, a timer, the end of the frame). ymfm gives 8448
   samples a frame, of which the output takes 740 (sound_end_frame); its FM part changes every 9 samples and its
   SSG part every 2, so only those values are kept. */
enum { YM_DIV = 16, FM_MAX = 1200, SSG_MAX = 5000 };
static int ym_clk;                    /* ym_acc as an integer */
static uint32_t ym_due;               /* samples counted but not made */
static int16_t fr_fm[2 * FM_MAX];     /* this frame's FM/ADPCM values (L,R) */
static uint16_t fr_ssg[SSG_MAX];      /* this frame's SSG sums */
static ymfm::ym2610::ngl_sink fr = { fr_fm, 0, fr_ssg, 0 };
static uint32_t fr_n, fr_index;       /* samples of this frame, ymfm's index of its first one */
static int32_t fr_l, fr_r, fr_s;      /* what was playing when it began */
static void ym_frame_begin(void)
{
    fr.nfm = fr.nssg = 0; fr_n = 0;
    fr_index = ym->ngl_sampindex();
    ym->ngl_last(fr_l, fr_r, fr_s);
}
static void ym_sync(void)
{
    if (!ym_due) return;
    if (fr.nfm + ym_due / 9 + 2 > FM_MAX || fr.nssg + ym_due / 2 + 2 > SSG_MAX) {  /* cannot happen: 264 lines a frame */
        while (ym_due > 8000) { ym_frame_begin(); ym->ngl_advance(8000, fr); ym_due -= 8000; }
        ym_frame_begin();
    }
    ym->ngl_advance(ym_due, fr);
    fr_n += ym_due;
    ym_due = 0;
}
/* sample k of this frame */
static inline void ym_sample(uint32_t k, int32_t *l, int32_t *r)
{
    uint32_t r9 = fr_index % 9, r2 = fr_index & 1;
    uint32_t f = (r9 + k) / 9 + (r9 == 0), g = (r2 + k) / 2 + (r2 == 0);
    if (f > fr.nfm) f = fr.nfm;       /* (the index wraps once in 2 hours) */
    if (g > fr.nssg) g = fr.nssg;
    int32_t s = (g ? fr_ssg[g - 1] : fr_s) * 2 / 3 / 2;
    *l = (f ? fr_fm[2 * f - 2] : fr_l) + s;
    *r = (f ? fr_fm[2 * f - 1] : fr_r) + s;
}
#endif
static std::vector<int32_t> ym_buf;   /* stereo pairs (L,R) of this frame */
static std::vector<int16_t> out_ring; /* finished 44.1 kHz samples */
#ifdef NGL_PANDORY
static std::atomic<size_t> ring_r, ring_w;   /* the sound thread writes, the program reads */
extern "C" { int sound_async; }              /* the window: a frame's sound is played when it is ready, without waiting */
#else
static size_t ring_r, ring_w;
#endif
static int16_t cd_buf[588 * 2 * 8];
static int cd_avail, cd_idx;
static double out_acc;                /* fraction of 44.1 kHz output samples */

extern "C" int sound_output_rate(void) { return OUT_RATE; }

extern "C" void sound_init(void)
{
    ym = new ymfm::ym2610(ymif);
    ym->reset();
    ym_rate = ym->sample_rate((uint32_t)YM_CLOCK);
    /* cycles per sample as an integer (YM2610: 144): samples per line are thus exact and independent of the
       master clock, as on the hardware (512 YM cycles per raster line). */
    ym_div = (int)(YM_CLOCK / ym_rate + 0.5);
    out_ring.assign(OUT_RATE, 0);
    pins = z80_init(&z80);
#ifdef NGL_PANDORY
    if (getenv("NGL_SOUND_ASYNC")) sound_async = 1;      /* tests: as in the window */
    if (ym_div != YM_DIV) { fprintf(stderr, "sound: unexpected YM2610 rate\n"); abort(); }
    ym_frame_begin();
    if (!w_on) w_start();
#endif
}

extern "C" void sound_reset_z80(void)
{
#ifdef NGL_PANDORY
    if (w_on && ng->sys == SYS_AES) { w_job(1, 0); return; }
    sound_sync();
#endif
    ng->z80_bank[0] = 0x1E; ng->z80_bank[1] = 0x0E; ng->z80_bank[2] = 0x06; ng->z80_bank[3] = 0x02;   /* linear initial mapping */
    pins = z80_reset(&z80);
    nmi_pending = false;
    nmi_enabled = false;
    ng->sound_reply = 0;
}

/* 68000 writes of the current line, delivered at their Z80 cycle (68000 cycle / 3) while the Z80 runs the line
   afterwards: two commands written a few hundred cycles apart keep that distance (Windjammers sends a prefix
   and the effect 858 68000 cycles later and its NMI handler must have finished the first one). */
typedef struct { int at; uint8_t cmd; } cmdent_t;
static cmdent_t cmdq[16];
static int ncmdq;

extern "C" void sound_write_cmd_at(uint8_t cmd, int pos68k)
{
    if (ng->trace) port_log("snd cmd %02x (frame %llu line %d cycle %d)\n", cmd, (unsigned long long)ng->frame, ng->vpos, pos68k);
    snd_stat_cmd++;
    if (ncmdq == 16) { sound_sync(); ng->sound_cmd = cmdq[0].cmd; nmi_pending = true; memmove(cmdq, cmdq + 1, sizeof cmdq[0] * 15); ncmdq--; }
    int at = pos68k / 3;
    cmdq[ncmdq].at = at < 0 ? 0 : at > Z80_CYC_PER_LINE - 1 ? Z80_CYC_PER_LINE - 1 : at;
    cmdq[ncmdq].cmd = cmd;
    ncmdq++;
}

/* BIOS HLE (no cycle position): at once */
extern "C" void sound_write_cmd(uint8_t cmd)
{
#ifdef NGL_PANDORY
    if (w_on && ng->sys == SYS_AES) { w_job(2, cmd); return; }
    sound_sync();
#endif
    ng->sound_cmd = cmd;
    snd_stat_cmd++;
    if (ng->trace) port_log("snd cmd %02x (frame %llu line %d)\n", cmd, (unsigned long long)ng->frame, ng->vpos);
    nmi_pending = true;
}

/* Cartridge Z80: $0000-$7FFF M1 fixed, $8000-$BFFF/$C000-$DFFF/$E000-$EFFF/$F000-$F7FF banks (16/8/4/2 KiB),
   $F800-$FFFF RAM 2 KiB. Bank select: IN from port $08-$0B, upper address byte = bank. */
static inline uint8_t *cart_z80_ptr(uint16_t a, bool wr)
{
    if (a >= 0xF800) return &ng->z80ram[a];
    if (wr) return NULL;
    uint32_t o;
    if (a < 0x8000) o = a;
    else if (a < 0xC000) o = (uint32_t)ng->z80_bank[3] * 0x4000 + (a & 0x3FFF);
    else if (a < 0xE000) o = (uint32_t)ng->z80_bank[2] * 0x2000 + (a & 0x1FFF);
    else if (a < 0xF000) o = (uint32_t)ng->z80_bank[1] * 0x1000 + (a & 0x0FFF);
    else o = (uint32_t)ng->z80_bank[0] * 0x0800 + (a & 0x07FF);
    return ng->m1_size ? &ng->m1[o % ng->m1_size] : NULL;
}

static uint8_t io_read(uint8_t port, uint16_t addr)
{
    if (ng->sys == SYS_AES && port >= 0x08 && port <= 0x0B) {
        ng->z80_bank[port - 0x08] = (uint8_t)(addr >> 8);
        return 0;
    }
    switch (port) {
    case 0x00: nmi_pending = false; snd_stat_nmi_ack++; return ng->sound_cmd;
    case 0x04: return ym->read(0);
    case 0x05: return ym->read(1);
    case 0x06:
#ifdef NGL_PANDORY
        ym_sync();                             /* the ADPCM end flags */
#endif
        return ym->read(2);
    case 0x07: return ym->read(3);
    }
    return 0;
}

static void io_write(uint8_t port, uint8_t v)
{
    switch (port) {
    case 0x04: case 0x05: case 0x06: case 0x07:
#ifdef NGL_PANDORY
        if (port & 1) ym_sync();               /* data; the address ports change nothing that is heard */
#endif
        ym->write(port & 3, v); snd_stat_ymw++; break;
    case 0x0C: ng->sound_reply = v; break;
    case 0x00: ng->sound_cmd = 0; break;   /* clears the command latch */
    }
    if ((port & 0x1C) == 0x08) nmi_enabled = true;
    else if ((port & 0x1C) == 0x18) nmi_enabled = false;
}

/* YM2610 timers A/B: they count without a pause, a reload starts from the overflow. Stepped with the Z80 (every
   Z80 cycle = 2 YM clocks), so the timer interrupt reaches the Z80 at the right cycle and the period is not
   rounded up to the stepping (stepping once per line made every period a multiple of 512 YM clocks: music too
   slow). */
static inline void ym_timers(int clocks)
{
    for (int t = 0; t < 2; t++) {
        if (ymif.timer[t] < 0) continue;
        ymif.timer[t] -= clocks;
        if (ymif.timer[t] <= 0) {
            int32_t over = ymif.timer[t];
            ymif.timer[t] = -1;
#ifdef NGL_PANDORY
            ym_sync();
#endif
            ymif.expire((uint32_t)t);   /* the engine may reload the timer */
            if (ymif.timer[t] > 0) ymif.timer[t] += over;
        }
    }
}

/* two YM clocks (one Z80 cycle): timers, and a sample whenever one is complete, so register writes and the
   timer B prescaler phase (ymfm counts it in samples) come at the right clock */
static inline void ym_clock2(void)
{
    ym_timers(2);
#ifdef NGL_PANDORY
    if ((ym_clk += 2) >= YM_DIV) { ym_clk -= YM_DIV; ym_due++; }
    return;
#endif
    ym_acc += 2;
    if (ym_acc >= ym_div) {
        ym_acc -= ym_div;
        ymfm::ym2610::output_data o;
        ym->generate(&o, 1);
        ym_buf.push_back(o.data[0] + o.data[2] / 2);
        ym_buf.push_back(o.data[1] + o.data[2] / 2);
    }
}

#ifdef NGL_PANDORY
static int fast_on = -1;              /* NGL_Z80_FAST=0: the clock-by-clock core only */

/* the mapping cart_z80_ptr() gives, as pages; made again when a bank, or the ROM, changed */
static void fast_map(void)
{
    static uint8_t bank[4]; static const uint8_t *rom; static bool made;
    static uint8_t none[0x800];
    if (made && rom == ng->m1 && !memcmp(bank, ng->z80_bank, sizeof bank)) return;
    if (!made) memset(none, 0xFF, sizeof none);
    made = true; rom = ng->m1; memcpy(bank, ng->z80_bank, sizeof bank);
    zf_ram = ng->z80ram;
    for (int p = 0; p < 32; p++) {
        const uint8_t *q = cart_z80_ptr((uint16_t)(p << 11), false);
        zf_page[p] = q ? q : none;
    }
}

/* whole instructions from clock c on, as long as nothing from outside can come in between; returns the clocks */
static inline int run_fast(int c, int next_event)
{
    const bool nmi = nmi_pending && nmi_enabled, irq = ymif.irq;
    if ((z80.int_bits & Z80_NMI) || ((z80.int_bits & Z80_INT) != 0) != irq || (irq && z80.iff1) ||
        nmi != ((z80.pins & Z80_NMI) != 0) || (pins & Z80_HALT)) return 0;
    int limit = next_event - c;
    for (int t = 0; t < 2; t++)
        if (ymif.timer[t] >= 0 && (ymif.timer[t] - 1) / 2 < limit) limit = (ymif.timer[t] - 1) / 2;
    if (limit < 4) return 0;
    fast_map();
    int n = z80_run_fast(&z80, limit, &pins);
    if (n) {
        for (int t = 0; t < 2; t++) if (ymif.timer[t] >= 0) ymif.timer[t] -= 2 * n;
        ym_clk += 2 * n;
        ym_due += (uint32_t)ym_clk / YM_DIV;
        ym_clk %= YM_DIV;
    }
    return n;
}
#endif

/* one raster line (or several without commands) of Z80 + YM for the given commands; zreset = the Z80 is held in reset */
static void run_line_impl(const cmdent_t *cq, int ncq, bool zreset, int total = Z80_CYC_PER_LINE)
{
    if (!zreset) {
        int qi = 0;
#ifdef NGL_PANDORY
        if (fast_on < 0) { const char *e = getenv("NGL_Z80_FAST"); fast_on = !(e && *e == '0'); }
        const bool fast = fast_on && ng->sys == SYS_AES && !(ng->m1_size & 0x7FF);
#endif
        for (int c = 0; c < total; c++) {
#ifdef NGL_PANDORY
            if (fast && z80.step == Z80_M1_T2) {
                c += run_fast(c, qi < ncq && cq[qi].at < total ? cq[qi].at : total);
                if (c >= total) break;
            }
#endif
            while (qi < ncq && cq[qi].at <= c) { ng->sound_cmd = cq[qi].cmd; nmi_pending = true; qi++; }
            if (nmi_pending && nmi_enabled) pins |= Z80_NMI; else pins &= ~Z80_NMI;
            if (ymif.irq) pins |= Z80_INT; else pins &= ~Z80_INT;
            pins = z80_tick(&z80, pins);
            ym_clock2();                             /* YM clock = 2 x Z80 clock */
            if (pins & Z80_MREQ) {
                uint16_t a = Z80_GET_ADDR(pins);
                if (ng->sys == SYS_AES) {
                    if (pins & Z80_RD) { uint8_t *p = cart_z80_ptr(a, false); Z80_SET_DATA(pins, p ? *p : 0xFF); }
                    else if (pins & Z80_WR) { uint8_t *p = cart_z80_ptr(a, true); if (p) *p = Z80_GET_DATA(pins); }
                }
                else if (pins & Z80_RD) { Z80_SET_DATA(pins, ng->z80ram[a]); }
                else if (pins & Z80_WR) { ng->z80ram[a] = Z80_GET_DATA(pins); }
            } else if (pins & Z80_IORQ) {
                uint8_t port = (uint8_t)Z80_GET_ADDR(pins);
                if (pins & Z80_M1) { Z80_SET_DATA(pins, 0xFF); }
                else if (pins & Z80_RD) { Z80_SET_DATA(pins, io_read(port, Z80_GET_ADDR(pins))); }
                else if (pins & Z80_WR) { io_write(port, Z80_GET_DATA(pins)); }
            }
        }
        for (; qi < ncq; qi++) { ng->sound_cmd = cq[qi].cmd; nmi_pending = true; }
        /* NMI is edge-triggered: release the pin after acceptance */
        if (!(nmi_pending && nmi_enabled)) pins &= ~Z80_NMI;
    }
    else for (int qi = 0; qi < ncq; qi++) { ng->sound_cmd = cq[qi].cmd; nmi_pending = true; }
    if (zreset) for (int c = 0; c < total; c++) ym_clock2();   /* the YM runs on while the Z80
                                                                             is held in reset */
}

#ifdef NGL_PANDORY
/* Sound thread (cartridge systems): the Z80 and the YM2610 run on a second core, one job per raster line, in
   order and with the same inputs as in the serial code, so the result is the same. The 68000 side waits for it
   only where it can see the result: reading the reply port, the end of the frame, state save/load. */
enum { J_LINE, J_RESET, J_CMD, J_FRAME };
static void end_frame_impl(void);
typedef struct { uint8_t type, n, zres, cmd; cmdent_t q[16]; } job_t;
#define JOBS 1024
static job_t jobs[JOBS];
static std::atomic<unsigned> j_head, j_tail;      /* head: written by the 68000 side, tail: by the worker */
static std::atomic<bool> w_sleep, w_quit;
static std::mutex w_mx;
static std::condition_variable w_cv;
static pthread_t w_thr; static bool w_joinable;
static void do_job(const job_t &j)
{
    if (j.type == J_LINE) run_line_impl(j.q, j.n, j.zres);
    else if (j.type == J_RESET) {
        ng->z80_bank[0] = 0x1E; ng->z80_bank[1] = 0x0E; ng->z80_bank[2] = 0x06; ng->z80_bank[3] = 0x02;
        pins = z80_reset(&z80); nmi_pending = false; nmi_enabled = false; ng->sound_reply = 0;
    } else if (j.type == J_FRAME) end_frame_impl();
    else { ng->sound_cmd = j.cmd; snd_stat_cmd++; nmi_pending = true; }
}

static void worker(void)
{
    {   /* this thread has core 1 to itself (the render threads have 2 and 3, the rest of the program core 0); NGL_PIN=0 turns it off */
        const char *pin = getenv("NGL_PIN");
        if (!(pin && *pin == '0') && sysconf(_SC_NPROCESSORS_ONLN) >= 4) {
            cpu_set_t cs; CPU_ZERO(&cs); CPU_SET(1, &cs);
            pthread_setaffinity_np(pthread_self(), sizeof cs, &cs);
        }
    }
    for (;;) {
        unsigned t = j_tail.load(std::memory_order_relaxed);
        if (t != j_head.load(std::memory_order_acquire)) {
            /* lines without commands that are already there run as one stretch */
            unsigned h = j_head.load(std::memory_order_acquire), k = 0;
            while (k < 32 && t + k != h) {
                const job_t &j = jobs[(t + k) % JOBS];
                if (j.type != J_LINE || j.n || j.zres) break;
                k++;
            }
            /* the clock is a system call here: one stretch in 8 is timed */
            static unsigned nth; int weight = jobs[t % JOBS].type == J_FRAME ? 1 : (nth++ & 7) ? 0 : 8;
            if (!ngp_profiling) weight = 0;
            double t0 = weight ? ngp_now_ms() : 0;
            if (k > 1) run_line_impl(NULL, 0, false, (int)k * Z80_CYC_PER_LINE);
            else { k = 1; do_job(jobs[t % JOBS]); }
            if (weight) ngp_thr_us[NGP_TH_SOUND] += (unsigned)((ngp_now_ms() - t0) * 1000.0 * weight);
            j_tail.store(t + k, std::memory_order_release);
            continue;
        }
        if (w_quit.load()) return;
        std::unique_lock<std::mutex> lk(w_mx);
        w_sleep.store(true);
        w_cv.wait(lk, [&] { return j_head.load(std::memory_order_acquire) != t || w_quit.load(); });
        w_sleep.store(false);
    }
}

static void w_wake(void) { std::lock_guard<std::mutex> lk(w_mx); w_cv.notify_one(); }

static job_t *w_slot(void)
{
    unsigned h = j_head.load(std::memory_order_relaxed);
    while (h - j_tail.load(std::memory_order_acquire) >= JOBS) { w_wake(); sched_yield(); }
    return &jobs[h % JOBS];
}
static void w_job(int type, uint8_t cmd)
{
    job_t *j = w_slot();
    j->type = (uint8_t)type; j->cmd = cmd; j->n = 0; j->zres = 0;
    unsigned h = j_head.load(std::memory_order_relaxed) + 1;
    j_head.store(h, std::memory_order_release);
    if (w_sleep.load() && h - j_tail.load(std::memory_order_acquire) >= 8) w_wake();
}
static void w_push(void)
{
    unsigned h = j_head.load(std::memory_order_relaxed) + 1;
    j_head.store(h, std::memory_order_release);
    if (w_sleep.load() && h - j_tail.load(std::memory_order_acquire) >= 8) w_wake();
}

extern "C" void sound_sync(void)
{
    if (!w_on) return;
    unsigned h = j_head.load(std::memory_order_relaxed);
    if (j_tail.load(std::memory_order_acquire) == h) return;
    double t0 = ngp_profiling ? ngp_now_ms() : 0;
    w_wake();
    while (j_tail.load(std::memory_order_acquire) != h) sched_yield();
    if (ngp_profiling) ngp_thr_us[NGP_TH_NSOUND]++;
    if (ngp_profiling) ngp_thr_us[NGP_TH_WSOUND] += (unsigned)((ngp_now_ms() - t0) * 1000.0);
}

static void w_stop(void)
{
    if (!w_on) return;
    sound_sync();
    w_on = false;
    w_quit.store(true);
    w_wake();
    if (w_joinable) { pthread_join(w_thr, NULL); w_joinable = false; }
}

static void w_start(void)
{
    const char *e = getenv("NGL_SOUND_THREAD");
    if (e && *e == '0') return;
    w_on = true;
    /* a small stack: every thread's default 8 MB counts against the device's small commit limit */
    pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 512 * 1024);
    if (pthread_create(&w_thr, &at, [](void *) -> void * { worker(); return NULL; }, NULL)) { w_on = false; return; }
    w_joinable = true;
    atexit(w_stop);
}
#else
extern "C" void sound_sync(void) {}
#endif

extern "C" void sound_run_line(void)
{
#ifdef NGL_PANDORY
    if (w_on && ng->sys == SYS_AES) {
        job_t *j = w_slot();
        j->type = J_LINE; j->n = (uint8_t)ncmdq; j->zres = ng->z80_reset;
        memcpy(j->q, cmdq, sizeof cmdq[0] * (size_t)ncmdq);
        ncmdq = 0;
        w_push();
        return;
    }
    sound_sync();
#endif
    run_line_impl((const cmdent_t *)cmdq, ncmdq, ng->z80_reset);
    ncmdq = 0;
}

static void cdda_next(int32_t *l, int32_t *r)
{
    *l = *r = 0;
    if (!ng->cdda_track || ng->cdda_paused) return;
    if (cd_idx >= cd_avail) {
        if (ng->cdda_pos >= ng->cdda_len) {
            if (ng->cdda_loop) ng->cdda_pos = 0;
            else { ng->cdda_track = 0; return; }
        }
        uint32_t n = ng->cdda_len - ng->cdda_pos;
        if (n > 8) n = 8;
        size_t got = disc_read_audio(ng->cdda_start + ng->cdda_pos, n, cd_buf);
        if (!got) { ng->cdda_track = 0; return; }
        ng->cdda_pos += (uint32_t)got;
        cd_avail = (int)got * 588;
        cd_idx = 0;
    }
    *l = cd_buf[cd_idx * 2];
    *r = cd_buf[cd_idx * 2 + 1];
    cd_idx++;
}

static inline int16_t clamp16(int32_t v) { return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }

/* At the end of the frame: resample the YM buffer to 44.1 kHz and mix with CD-DA. */
static void end_frame_impl(void)
{
    out_acc += (double)OUT_RATE * LINES_PER_FRAME * Z80_CYC_PER_LINE / Z80_CLOCK;
    int n = (int)out_acc;
    out_acc -= n;
#ifdef NGL_PANDORY
    ym_sync();
    size_t in_n = fr_n;
#else
    size_t in_n = ym_buf.size() / 2;
#endif
    size_t wpos = ring_w, rpos = ring_r;
    for (int i = 0; i < n; i++) {
        int32_t yl = 0, yr = 0;
        if (in_n) {
            double pos = (double)i * in_n / n;
            size_t k = (size_t)pos;
            if (k >= in_n) k = in_n - 1;
#ifdef NGL_PANDORY
            ym_sample((uint32_t)k, &yl, &yr);
#else
            yl = ym_buf[k * 2]; yr = ym_buf[k * 2 + 1];
#endif
        }
        int32_t cl, cr;
        cdda_next(&cl, &cr);
        size_t next = (wpos + 2) % out_ring.size();
        if (next == rpos) break; /* buffer full */
        out_ring[wpos] = clamp16(yl + (cl * 3) / 4);
        out_ring[wpos + 1] = clamp16(yr + (cr * 3) / 4);
        wpos = next;
    }
    ring_w = wpos;
#ifdef NGL_PANDORY
    ym_frame_begin();
#endif
    ym_buf.clear();
}

extern "C" void sound_end_frame(void)
{
#ifdef NGL_PANDORY
    if (w_on && ng->sys == SYS_AES) {      /* the sound thread does it, after the frame's last line */
        w_job(J_FRAME, 0);
        w_wake();
        if (!sound_async) sound_sync();
        return;
    }
#endif
    sound_sync();
    end_frame_impl();
}

extern "C" int sound_fetch(int16_t *out, int max_frames)
{
    int n = 0;
    size_t r = ring_r, w = ring_w;
    while (n < max_frames && r != w) {
        out[n * 2] = out_ring[r];
        out[n * 2 + 1] = out_ring[r + 1];
        r = (r + 2) % out_ring.size();
        n++;
    }
    ring_r = r;
    return n;
}

extern "C" void sound_stats(void)
{
    sound_sync();
    port_log("Sound: %lu commands, %lu NMI acknowledges, %lu YM writes, Z80 PC=%04x\n",
             snd_stat_cmd, snd_stat_nmi_ack, snd_stat_ymw, z80.pc);
}

/* optional tail (0.16): the NMI gate; older states had none and behaved as if it were always enabled */
extern "C" void sound_state_tail(ngstate_t *s)
{
    if (!st_more(s)) { nmi_enabled = true; return; }
    ST_IO(s, nmi_enabled);
}

/* save states: Z80, YM2610 (ymfm's own serialisation), timers, partial samples and the CD-DA buffer. Queued
   output samples are not state: they are dropped on load. */
extern "C" void sound_state(ngstate_t *s)
{
    sound_sync();
    uint32_t zsize = (uint32_t)sizeof z80;
    ST_IO(s, zsize);
    if (zsize != sizeof z80) { st_fail(s); return; }
    ST_IO(s, z80);
    ST_IO(s, pins);
    ST_IO(s, nmi_pending);
    ST_IO(s, ymif.timer);
    ST_IO(s, ymif.irq);
#ifdef NGL_PANDORY
    ym_sync();
    ym_acc = ym_clk;
#endif
    ST_IO(s, ym_acc);
#ifdef NGL_PANDORY
    ym_clk = (int)ym_acc;
#endif
    ST_IO(s, out_acc);
    ST_IO(s, cd_buf);
    ST_IO(s, cd_avail);
    ST_IO(s, cd_idx);
    std::vector<uint8_t> ybuf;
    uint32_t ylen = 0;
    if (st_saving(s)) {
        ymfm::ymfm_saved_state ys(ybuf, true);
        ym->save_restore(ys);
        ylen = (uint32_t)ybuf.size();
    }
    ST_IO(s, ylen);
    if (ylen > (1u << 20)) { st_fail(s); return; }
    ybuf.resize(ylen);
    st_io(s, ybuf.data(), ylen);
    if (!st_saving(s)) {
        ymfm::ymfm_saved_state ys(ybuf, false);
        ym->save_restore(ys);
#ifdef NGL_PANDORY
        ym_frame_begin();
#endif
        ym_buf.clear();
        { size_t w = ring_w; ring_r = w; }
    }
}
