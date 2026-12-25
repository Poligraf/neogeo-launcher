/* LSPC model: line-based renderer for sprites (incl. zoom, sticky chains, auto animation) and the FIX layer,
 * plus VRAM port and raster timer. VRAM layout:
 *   $0000-$6FFF SCB1  tile numbers/attributes (64 words per sprite)
 *   $7000-$74FF FIX map (40 columns x 32 rows, column-wise)
 *   $8000       SCB2  zoom ($8000+n: bits 11-8 horizontal, 7-0 vertical)
 *   $8200       SCB3  Y/sticky/height
 *   $8400       SCB4  X */
#include "ngcd.h"
#ifdef NGL_PANDORY
#include "device.h"
#endif
#include <string.h>
#include <stdlib.h>
#include "m68k.h"
static int watch_vram = -1;
/* diagnostics: NGL_LSPCLOG=prefix:F[:N] records frame F (and the next N-1) for the LSPC simulation (tools/lspc_sim): prefix.vram
   (VRAM at the start of the frame), prefix.lo (zoom table), prefix.wr (LSPC register writes with line and
   pixel) and prefix.spr (the sprites drawn per line) */
static FILE *lspclog_wr, *lspclog_spr, *lspclog_pix;
static long lspclog_frame = -1, lspclog_frames = 1;
static char lspclog_prefix[512];
static int lspclog_vpos(void) { return ng->vpos + 264 * (int)((long)ng->frame - lspclog_frame); }
static int vram_log(uint16_t a, int pos);
#ifdef NGL_PANDORY
/* words of VRAM / palette written since the last line job: the render thread keeps its own copy and gets the
   new values of these with each line */
#define VJ_MAX 1024
static uint16_t vd_list[VJ_MAX]; static int vd_n, vd_over; static uint8_t vd_bits[0x8800];
static uint16_t pd_list[VJ_MAX]; static int pd_n, pd_over; static uint8_t pd_bits[2][0x1000];
static inline void vram_dirty(uint16_t a)
{
    if (a >= 0x8800 || vd_bits[a]) return;
    if (vd_n >= VJ_MAX) { vd_over = 1; return; }
    vd_bits[a] = 1; vd_list[vd_n++] = a;
}
static inline void pal_dirty(int bank, int idx)
{
    if (pd_bits[bank][idx]) return;
    if (pd_n >= VJ_MAX) { pd_over = 1; return; }
    pd_bits[bank][idx] = 1; pd_list[pd_n++] = (uint16_t)(bank << 12 | idx);
}
#endif
static void vram_retime(int idx, int pos);

#ifdef NGL_PANDORY
#define RTLS __thread     /* render state: one copy for each render thread */
#else
#define RTLS
#endif
#define MAX_SPRITES      381
#define MAX_PER_LINE     96

/* byte k of a tile row -> bit plane spr_plane[k]; can be overridden via NGL_SPR_PLANES (diagnostics) */
static int spr_plane[4] = { 1, 0, 3, 2 };  /* NGCD: words byte-swapped compared to the cartridge format */

static uint32_t color_lut[0x10000];
static uint8_t  hzoom_mask[16][16];  /* [zoom][source pixel] = visible? */

/* order in which pixels are added when zooming horizontally. */
static const uint8_t hzoom_order[16] = { 8, 4, 12, 2, 14, 6, 10, 0, 9, 3, 15, 7, 13, 1, 11, 5 };

uint32_t video_color(uint16_t c)
{
    return color_lut[c];
}

static void build_color_lut(void)
{
    for (int c = 0; c < 0x10000; c++) {
        int r = ((c >> 8) & 0xF) << 1 | ((c >> 14) & 1);
        int g = ((c >> 4) & 0xF) << 1 | ((c >> 13) & 1);
        int b = ((c >> 0) & 0xF) << 1 | ((c >> 12) & 1);
        int dark = (c >> 15) & 1;
        /* 5 bits + dark bit -> 6-bit intensity -> 8 bits */
        r = (r << 1 | !dark); g = (g << 1 | !dark); b = (b << 1 | !dark);
        r = r * 255 / 63; g = g * 255 / 63; b = b * 255 / 63;
        color_lut[c] = 0xFF000000u | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
    }
}

static void build_hzoom(void)
{
    memset(hzoom_mask, 0, sizeof hzoom_mask);
    for (int z = 0; z < 16; z++)
        for (int k = 0; k <= z; k++)
            hzoom_mask[z][hzoom_order[k]] = 1;
}

/* fallback if 000-lo.lo is missing: uniform line selection. */
static void build_zoomy_fallback(void)
{
    for (int z = 0; z < 256; z++)
        for (int l = 0; l < 256; l++) {
            int src = (l <= z) ? (l * 256) / (z + 1) : 255;
            ng->zoomy[z << 8 | l] = (uint8_t)src; /* high nibble = tile, low = line */
        }
}

void video_init(const char *lo_rom_path)
{
    build_color_lut();
    build_hzoom();
    if (getenv("NGL_WATCH_VRAM")) watch_vram = (int)strtol(getenv("NGL_WATCH_VRAM"), NULL, 16);
    const char *pl = getenv("NGL_SPR_PLANES");
    if (ng->sys == SYS_AES) {          /* C-ROM pairs byte-interleaved: planes 0,2,1,3 (Geolith geo_lspc.c) */
        static const int cart_planes[4] = { 0, 2, 1, 3 };
        memcpy(spr_plane, cart_planes, sizeof spr_plane);
    }
    if (pl && strlen(pl) == 4) for (int k = 0; k < 4; k++) spr_plane[k] = pl[k] - '0';
    extern bool cart_have_lo;
    bool ok = ng->sys == SYS_AES && cart_have_lo;   /* cartridge: table already from the set */
    if (!ok && lo_rom_path) {
        FILE *f = fopen(lo_rom_path, "rb");
        if (f) {
            ok = fread(ng->zoomy, 1, 0x10000, f) == 0x10000;
            fclose(f);
        }
    }
    if (!ok) {
        port_log("note: 000-lo.lo not found, using a generated zoom table\n");
        build_zoomy_fallback();
    }
}

/* ---------- LSPC-Register --------------------------------------------- */
uint16_t video_lspc_read(uint32_t a)
{
    switch (a & 0xE) {
    case 0x0: case 0x2: return ng->vram[ng->vram_addr];
    case 0x4: return ng->vram_mod;
    case 0x6: case 0xE: {
        /* line counter: $F8-$FF vertical sync, $100-$10F top border, $110-$1EF picture, $1F0-$1FF bottom
           border (VBlank starts at $1F0); vpos 0 is $100, the first picture line (vpos 16) $110 */
        unsigned line = ng->vpos < 0x100 ? (unsigned)ng->vpos + 0x100 : (unsigned)ng->vpos - 8;
        return (uint16_t)(line << 7 | (ng->anim_counter & 7));
    }
    }
    return 0xFFFF;
}

void video_lspc_write(uint32_t a, uint16_t v)
{
    /* a long write (move.l) reaches the LSPC as two words; both come with the end of the instruction, but the
       68000 puts the first word on the bus 4 cycles before the second: correct its timing once the second
       arrives (only VRAM data and the timer load depend on the write time) */
    static int last_reg = -1, last_pos, last_wlog = -1, last_line = -1;
    int pos = ngl_line_pos(), reg = (int)(a & 0xE);
    if (reg == last_reg + 2 && pos == last_pos && ng->vpos == last_line) {
        if (last_reg == 0x2 && last_wlog >= 0) vram_retime(last_wlog, pos - 4);
        if (last_reg == 0xA && (ng->lspc_mode & 0x20)) ng->timer_count -= 2;
    }
    last_reg = reg; last_pos = pos; last_wlog = -1; last_line = ng->vpos;
    if (lspclog_wr) fprintf(lspclog_wr, "%d %d %x %04x\n", lspclog_vpos(), pos / 2, (unsigned)reg, v);
    switch (reg) {
    case 0x0: ng->vram_addr = v; break;
    case 0x2:
        if (ng->vram_addr == watch_vram)
            port_log("VRAM[%04x]=%04x PC=%06x frame %llu line %d\n", ng->vram_addr, v, m68k_get_reg(NULL, M68K_REG_PPC), (unsigned long long)ng->frame, ng->vpos);
        last_wlog = vram_log(ng->vram_addr, pos);
        ng->vram[ng->vram_addr] = v;
#ifdef NGL_PANDORY
        vram_dirty(ng->vram_addr);
#endif
        ng->vram_addr = (uint16_t)((ng->vram_addr & 0x8000) | ((ng->vram_addr + ng->vram_mod) & 0x7FFF));
        break;
    case 0x4: ng->vram_mod = v; break;
    case 0x6: ng->lspc_mode = v; break;
    case 0x8: ng->timer_reload = (ng->timer_reload & 0xFFFF) | (uint32_t)v << 16; break;
    case 0xA:
        ng->timer_reload = (ng->timer_reload & 0xFFFF0000u) | v;
        if (ng->lspc_mode & 0x20) {     /* loaded 2 pixels after the write, see run_line_68k */
            ng->timer_count = pos / 2 + 2 + (int64_t)ng->timer_reload + 1;
            ngl_seg_request_break();
        }
        break;
    case 0xC: /* IRQ acknowledge: bit 1 = raster timer, bit 2 = VBlank */
        if (v & 2) ng->irq_pending &= ~(1 << IRQ_TIMER);
        if (v & 4) ng->irq_pending &= ~(1 << IRQ_VBLANK);
        m68k_update_irq();
        break;
    }
}

#ifdef NGL_PANDORY
int video_lazy;
static void video_kick(void);
#endif
void video_end_frame(void)
{
#ifdef NGL_PANDORY
    {   /* the picture of the frame must be finished */
        double t0 = ngp_profiling ? ngp_now_ms() : 0;
        if (video_lazy) video_kick(); else video_sync();
        if (ngp_profiling) ngp_prof_add(NGP_T_VIDEO, ngp_now_ms() - t0);
    }
#endif
    if (!(ng->lspc_mode & 0x08)) {
        if (ng->anim_timer == 0) {
            ng->anim_counter++;
            ng->anim_timer = (uint8_t)(ng->lspc_mode >> 8);
        } else {
            ng->anim_timer--;
        }
    }
}

/* ---------- pixel decoding -------------------------------------------- */
static inline int spr_pixel(const uint8_t *tile, int x, int y)
{
    int blk = (x < 8 ? 2 : 0) + (y >= 8 ? 1 : 0);
    const uint8_t *p = tile + blk * 32 + (y & 7) * 4;
    int s = x & 7;
    return ((p[0] >> s) & 1) << spr_plane[0] | ((p[1] >> s) & 1) << spr_plane[1] |
           ((p[2] >> s) & 1) << spr_plane[2] | ((p[3] >> s) & 1) << spr_plane[3];
}

static inline int fix_pixel(const uint8_t *tile, int x, int y)
{
    static const uint8_t col_off[4] = { 0x10, 0x18, 0x00, 0x08 };
    uint8_t v = tile[col_off[x >> 1] + y];
    return (x & 1) ? v >> 4 : v & 15;
}

/* ---------- line renderer -----------------------------------------------
 * The LSPC works on a sprite line in three steps (measured in a Verilator simulation of the MiSTer core's
 * LSPC2, transcribed from the chip by Furrtek; tools/lspc_sim):
 *   line D-2: parse - SCB3 (Y, size, sticky bit) of sprites 1, 2, ... in turn, from about pixel 1 of the line
 *             (lines start where the line counter steps), 0.8 pixels per sprite, 1.6 for a sprite that goes
 *             into the list of active sprites (up to 96);
 *   line D-1: render - list entry k reads SCB2/SCB3/SCB4 at pixel 4k and its SCB1 tile at pixel 4k+6, and
 *             draws into the line buffer (palette indexes);
 *   line D:   output - the line buffer through the palette, with the FIX layer.
 * The VRAM is read as it is at those moments: writes of the current line are logged with their pixel, and
 * vram_at() undoes the ones that come later. All three steps run at the end of a line, so a write in line L
 * reaches the parse of line L+2 or L+3 and the render of line L+1 or L+2, depending on its pixel. */
static RTLS uint16_t sprbuf[2][512];          /* palette index | $8000, 0 = empty; 512 wide because of overflow */
static RTLS uint16_t act_list[4][97];         /* active sprites per line (by vpos & 3), 0-terminated */

#define WLOG_MAX 1024
typedef struct { uint16_t addr, old; int px; } wl_t;
static wl_t wlog[WLOG_MAX];
static int nwlog;
static uint32_t wstamp[0x8800], wline = 1;   /* written in the current line if wstamp == wline */

void video_log_irq(int px) { if (lspclog_wr) fprintf(lspclog_wr, "# irq %d %d\n", lspclog_vpos(), px); }

/* palette writes of the current line: the palette is read while the line is shown, pixel x of the picture at
   pixel 14 + x of the line (CHBL in the simulation: picture from pixel counter $10E to $0CD) */
#define PLOG_MAX 1024
typedef struct { uint16_t idx, old; uint8_t bank; int px; } pl_t;
static pl_t plog[PLOG_MAX];
static int nplog;
static uint32_t pstamp[2][0x1000];

void video_pal_log(int bank, int idx)
{
#ifdef NGL_PANDORY
    pal_dirty(bank, idx);
#endif
    if (nplog >= PLOG_MAX) return;
    plog[nplog].idx = (uint16_t)idx; plog[nplog].bank = (uint8_t)bank; plog[nplog].old = ng->pal[bank][idx];
    plog[nplog].px = ngl_line_pos() / 2;
    nplog++;
    pstamp[bank][idx] = wline;
}


void video_line_begin(void)
{
    {   /* palette writes running over the end of the previous line belong to this line (stamped below) */
        int keep = 0;
        for (int i = 0; i < nplog; i++) if (plog[i].px >= 384) { plog[keep] = plog[i]; plog[keep].px -= 384; keep++; }
        nplog = keep;
    }
    /* writes that land after the end of the previous line (the last instruction ran over it) belong to
       this line */
    int keep = 0; wline++;
    for (int i = 0; i < nwlog; i++)
        if (wlog[i].px >= 384) { wlog[keep] = wlog[i]; wlog[keep].px -= 384; wstamp[wlog[keep].addr] = wline; keep++; }
    nwlog = keep;
    for (int i = 0; i < nplog; i++) pstamp[plog[i].bank][plog[i].idx] = wline;
    if (lspclog_frame < 0 && !lspclog_prefix[0]) {
        const char *e = getenv("NGL_LSPCLOG"); const char *c = e ? strrchr(e, ':') : NULL;
        const char *c2 = c; if (c) { while (c2 > e && c2[-1] != ':') c2--; }
        if (c && c2 > e && c2 - 1 > e && strchr(e, ':') != c) {   /* prefix:F:N */
            snprintf(lspclog_prefix, sizeof lspclog_prefix, "%.*s", (int)(c2 - 1 - e), e);
            lspclog_frame = atol(c2); lspclog_frames = atol(c + 1); if (lspclog_frames < 1) lspclog_frames = 1;
        } else if (c) { snprintf(lspclog_prefix, sizeof lspclog_prefix, "%.*s", (int)(c - e), e); lspclog_frame = atol(c + 1); }
        else lspclog_prefix[0] = 1;
    }
    if (ng->vpos == 0 && lspclog_frame >= 0 && (long)ng->frame == lspclog_frame && !lspclog_wr) {
        char p[600]; FILE *f;
        snprintf(p, sizeof p, "%s.vram", lspclog_prefix);
        if ((f = fopen(p, "wb"))) { fwrite(ng->vram, 2, 0x8800, f); fclose(f); }
        snprintf(p, sizeof p, "%s.lo", lspclog_prefix);
        if ((f = fopen(p, "wb"))) { fwrite(ng->zoomy, 1, 0x10000, f); fclose(f); }
        snprintf(p, sizeof p, "%s.wr", lspclog_prefix); lspclog_wr = fopen(p, "w");
        snprintf(p, sizeof p, "%s.spr", lspclog_prefix); lspclog_spr = fopen(p, "w");
        snprintf(p, sizeof p, "%s.pix", lspclog_prefix); lspclog_pix = fopen(p, "wb");
        {   /* graphics for the simulation: sprite tiles with their plane order, FIX tiles (unbanked part) */
            bool cart = ng->sys == SYS_AES && ng->crom;
            snprintf(p, sizeof p, "%s.gfx", lspclog_prefix);
            if ((f = fopen(p, "wb"))) {
                uint32_t n = cart ? ng->crom_size : (uint32_t)sizeof ng->spr;
                fwrite(spr_plane, sizeof spr_plane, 1, f); fwrite(&n, 4, 1, f);
                fwrite(cart ? ng->crom : ng->spr, 1, n, f); fclose(f);
            }
            snprintf(p, sizeof p, "%s.fix", lspclog_prefix);
            const uint8_t *bf = hle_board_fix();
            if ((f = fopen(p, "wb"))) {
                uint32_t n = bf ? 0x20000 : (ng->sys == SYS_AES && ng->fix_size > 0x20000 ? ng->fix_size : 0x20000);
                fwrite(bf ? bf : ng->fix, 1, n, f); fclose(f);
            }
        }
        if (lspclog_wr) fprintf(lspclog_wr, "regs %04x %04x %04x %04x %08x %02x\n", ng->vram_addr, ng->vram_mod, ng->lspc_mode, ng->anim_counter, ng->timer_reload, ng->anim_timer);
    }
    if (ng->vpos == 0 && lspclog_wr && (long)ng->frame == lspclog_frame + lspclog_frames) {
        fclose(lspclog_wr); lspclog_wr = NULL;
        if (lspclog_spr) fclose(lspclog_spr);
        lspclog_spr = NULL;
        if (lspclog_pix) fclose(lspclog_pix);
        lspclog_pix = NULL;
        lspclog_frame = -2;
    }
}

/* the LSPC carries a CPU write out in its next CPU slot: fast VRAM (SCB2-4) at pixels 1 mod 4, slow VRAM
   (SCB1, FIX) at pixels 0 mod 4 and at least one pixel later (measured in the simulation) */
static int vram_land(uint16_t a, int pos)
{
    int px = pos / 2;
    return a >= 0x8000 ? px + ((1 - px) & 3) : px + 1 + ((-(px + 1)) & 3);
}

static void vram_retime(int idx, int pos) { wlog[idx].px = vram_land(wlog[idx].addr, pos); }

static int vram_log(uint16_t a, int pos)
{
    if (a >= 0x8800 || nwlog >= WLOG_MAX) return -1;
    wlog[nwlog].addr = a; wlog[nwlog].old = ng->vram[a]; wlog[nwlog].px = vram_land(a, pos);
    wstamp[a] = wline;
    return nwlog++;
}

#ifdef NGL_PANDORY
/* ---- render side. Everything from here to the end of the render functions reads a "view" (vv) of the
   machine instead of ng, with its own copy of VRAM and palette and of the write logs of the line, so that it
   can run on its own thread: the 68000 side hands it one job per raster line (video_line_end below). */
typedef struct {
    uint16_t *vram; uint16_t (*pal)[0x1000]; uint8_t *zoomy, *crom, *spr, *fix; uint32_t crom_size, fix_size;
    int sys; bool spr_disable, fix_disable, video_enable, shadow; int pal_bank; uint8_t anim_counter;
    uint16_t lspc_mode; uint64_t frame;
} vview_t;
static __thread vview_t vv;
/* The big arrays live on the heap, one set per render thread: thread-local storage this large would make SDL's
   audio thread (a 64 KB stack) impossible to create. */
typedef struct {
    uint16_t m_vram[0x8800], m_pal[2][0x1000]; wl_t m_wl[WLOG_MAX]; uint32_t m_ws[0x8800];
    pl_t m_pl[PLOG_MAX]; uint32_t m_ps[2][0x1000];
} rstate_t;
static __thread rstate_t *RS;
#define r_vram (RS->m_vram)
#define r_pal (RS->m_pal)
#define r_wlog (RS->m_wl)
#define r_wstamp (RS->m_ws)
#define r_plog (RS->m_pl)
#define r_pstamp (RS->m_ps)
static __thread int r_nwlog, r_nplog; static __thread uint32_t r_wline;
/* two render threads draw alternate stripes of 16 lines; every thread applies all VRAM/palette updates and
   keeps its own state, but only parses, renders and colours the lines it owns (me < 0: all, no thread) */
static __thread int r_me = -1;
#define OWNS(l) (r_me < 0 || ((((l) >> 4) & 1) == r_me))
#define ng (&vv)
#define wlog r_wlog
#define nwlog r_nwlog
#define wstamp r_wstamp
#define wline r_wline
#define plog r_plog
#define nplog r_nplog
#define pstamp r_pstamp
#endif
static inline uint16_t pal_at(int bank, int idx, int px)
{
    uint16_t v = ng->pal[bank][idx];
    if (pstamp[bank][idx] != wline) return v;
    for (int i = nplog - 1; i >= 0; i--)
        if (plog[i].idx == idx && plog[i].bank == bank && plog[i].px > px) v = plog[i].old;
    return v;
}

/* VRAM word as it was at pixel px of the current line */
static inline uint16_t vram_at(uint16_t a, int px)
{
    if (wstamp[a] != wline) return ng->vram[a];
    uint16_t v = ng->vram[a];
    for (int i = nwlog - 1; i >= 0; i--)
        if (wlog[i].addr == a && wlog[i].px > px) v = wlog[i].old;
    return v;
}

/* parse for line vpos (runs at the end of line vpos-2) */
static void parse_line(int vpos)
{
    uint16_t *list = act_list[vpos & 3];
    int nact = 0, y = 0, rows = 0, t5 = 5;          /* t5: time in 1/5 pixel */
    for (int n = 1; n < MAX_SPRITES && nact < MAX_PER_LINE; n++) {
#ifdef NGL_PANDORY
        uint16_t scb3 = nwlog ? vram_at((uint16_t)(0x8200 + n), t5 / 5) : ng->vram[0x8200 + n];
#else
        uint16_t scb3 = vram_at((uint16_t)(0x8200 + n), t5 / 5);
#endif
        if (!(scb3 & 0x40)) { y = 0x200 - (scb3 >> 7); rows = scb3 & 0x3F; }
        bool on = false;
        if (rows) {
            int sline = (vpos - y) & 0x1FF;
            on = rows > 0x20 || sline < rows * 16;
        }
        if (on) list[nact++] = (uint16_t)n;
        t5 += on ? 8 : 4;
    }
    list[nact] = 0;
}

/* render the list of line vpos into the line buffer (runs at the end of line vpos-1) */
static void render_sprites(int vpos)
{
    uint16_t *line = sprbuf[vpos & 1];
    memset(line, 0, sizeof sprbuf[0]);
    const uint16_t *list = act_list[vpos & 3];

    if (!ng->spr_disable) {
        const uint16_t *vram = ng->vram;
        int y = 0, rows = 0, zoom_y = 0xFF, x = 0, zoom_x = 0xF;
        uint8_t anim = ng->anim_counter;
        uint32_t crom_tiles = ng->crom_size / 128, crom_mask = 1;
        while (crom_mask < crom_tiles) crom_mask <<= 1;
        crom_mask--;
        bool anim_off = ng->lspc_mode & 0x08;
        (void)vram;

        for (int k = 0; k < MAX_PER_LINE && list[k]; k++) {
            int n = list[k], ta = 4 * k, tt = 4 * k + 6;
            uint16_t scb2 = vram_at((uint16_t)(0x8000 + n), ta), scb3 = vram_at((uint16_t)(0x8200 + n), ta),
                     scb4 = vram_at((uint16_t)(0x8400 + n), ta);
            if (scb3 & 0x40) {
                x = (x + zoom_x + 1) & 0x1FF;
                zoom_x = (scb2 >> 8) & 0xF;
            } else {
                y = 0x200 - (scb3 >> 7);
                rows = scb3 & 0x3F;
                zoom_y = scb2 & 0xFF;
                x = scb4 >> 7;
                zoom_x = (scb2 >> 8) & 0xF;
            }
            /* the parse decided that the sprite is on this line: the render does not check the size again
               (a size changed in between does not drop it, measured in the simulation) */
            int sline = (vpos - y) & 0x1FF;
            int zline = sline & 0xFF;
            bool invert = sline & 0x100;
            if (rows > 0x20) {
                /* endless height: the pattern repeats mirrored */
                if (invert) zline ^= 0xFF;
                int period = (zoom_y + 1) << 1;
                zline %= period;
                if (zline > zoom_y) { zline = period - 1 - zline; invert = !invert; }
            } else {
                if (invert) zline ^= 0xFF;
            }
            uint8_t zy = ng->zoomy[zoom_y << 8 | zline];
            int tile_row = zy >> 4, pix_row = zy & 0xF;
            if (invert) { tile_row ^= 0x1F; pix_row ^= 0xF; }
            tile_row &= 0x1F;

            uint16_t lo = vram_at((uint16_t)(n * 64 + tile_row * 2), tt);
            uint16_t attr = vram_at((uint16_t)(n * 64 + tile_row * 2 + 1), tt);
            uint32_t tile = lo | (uint32_t)(attr & 0xF0) << 12;
            if (!anim_off) {
                if (attr & 0x08) tile = (tile & ~7u) | (anim & 7);
                else if (attr & 0x04) tile = (tile & ~3u) | (anim & 3);
            }
            if (lspclog_spr && (long)ng->frame == lspclog_frame + lspclog_frames - 1) fprintf(lspclog_spr, "%d %d %d %05x %d %d\n", vpos, k, n, (unsigned)tile, pix_row ^ ((attr & 2) ? 0xF : 0), x);
            const uint8_t *td;
            if (ng->sys == SYS_AES) {     /* cartridge: C-ROM; tile number masked like the address decoding */
                if (tile >= crom_tiles) { tile &= crom_mask; if (tile >= crom_tiles) continue; }
                td = &ng->crom[tile * 128];
            } else {
                tile &= 0x7FFF; /* 4 MiB sprite RAM = 32768 tiles */
                td = &ng->spr[tile * 128];
            }
            if (attr & 2) pix_row ^= 0xF;
#ifdef NGL_PANDORY
            {   /* a row of 16 pixels with all bit planes zero draws nothing */
                const uint8_t *r0 = td + (pix_row >= 8 ? 1 : 0) * 32 + (pix_row & 7) * 4;
                const uint8_t *r1 = r0 + 64;
                if (!(r0[0] | r0[1] | r0[2] | r0[3] | r1[0] | r1[1] | r1[2] | r1[3])) continue;
            }
#endif
            uint16_t pbase = (uint16_t)((attr >> 8) << 4);
            bool hflip = attr & 1;
            int ox = x;
            for (int i = 0; i < 16; i++) {
                int sx = hflip ? 15 - i : i;
                if (!hzoom_mask[zoom_x][i]) continue;
                int c = spr_pixel(td, sx, pix_row);
                int px = ox & 0x1FF;
                if (c) line[px] = (uint16_t)(pbase | c) | 0x8000;
                ox++;
            }
        }
    }
}

/* end of line vpos: output it, render line vpos+1, parse line vpos+2 */
#ifdef NGL_PANDORY
static void line_end_impl(int vpos, uint32_t *framebuf, int skip)
#else
void video_line_end(int vpos, uint32_t *framebuf)
#endif
{
#ifdef NGL_PANDORY
    /* frame skip: nothing the game can see is made here but the list of active sprites */
    if (skip) {
        int pp = (vpos + 2) % LINES_PER_FRAME;
        if (pp >= FIRST_VIS_LINE && pp < FIRST_VIS_LINE + SCREEN_H && OWNS(pp)) parse_line(pp);
        return;
    }
#endif
    int r = (vpos + 1) % LINES_PER_FRAME, p = (vpos + 2) % LINES_PER_FRAME;
#ifdef NGL_PANDORY
    if (vpos >= FIRST_VIS_LINE && vpos < FIRST_VIS_LINE + SCREEN_H && OWNS(vpos))
#else
    if (vpos >= FIRST_VIS_LINE && vpos < FIRST_VIS_LINE + SCREEN_H)
#endif
        video_render_line(vpos, &framebuf[(vpos - FIRST_VIS_LINE) * SCREEN_W]);
#ifdef NGL_PANDORY
    if (r >= FIRST_VIS_LINE && r < FIRST_VIS_LINE + SCREEN_H && OWNS(r)) render_sprites(r);
    if (p >= FIRST_VIS_LINE && p < FIRST_VIS_LINE + SCREEN_H && OWNS(p)) parse_line(p);
#else
    if (r >= FIRST_VIS_LINE && r < FIRST_VIS_LINE + SCREEN_H) render_sprites(r);
    if (p >= FIRST_VIS_LINE && p < FIRST_VIS_LINE + SCREEN_H) parse_line(p);
#endif
}

#ifdef NGL_PANDORY
static RTLS const uint8_t *r_board_fix;
#endif
void video_render_line(int vpos, uint32_t *fb)
{
    const uint16_t *pal = ng->pal[ng->pal_bank];
    uint32_t back = color_lut[pal[0xFFF]];
    for (int x = 0; x < SCREEN_W; x++) fb[x] = back;
    if (!ng->video_enable) return;

    /* palette indexes first; colours at the end, at each pixel's time if the palette changed in this line */
    static RTLS uint16_t pix[SCREEN_W];
    const uint16_t *line = sprbuf[vpos & 1];
    for (int i = 0; i < SCREEN_W; i++) pix[i] = line[i] ? (line[i] & 0xFFF) : 0xFFF;

    if (!ng->fix_disable) {
        int row = (vpos >> 3) & 31, py = vpos & 7;
        /* cartridge with S data > 128 KiB: row/column banks (MAME neogeo_spr.cpp, BSD-3) */
        bool banked = ng->sys == SYS_AES && ng->fix_size > 0x20000 && cart_fix_banktype;
        int gbank[34] = { 0 };
        if (banked && cart_fix_banktype == 1) {
            int bank = 0, k = 0, y = 0;
            while (y < 32) {
                if (ng->vram[0x7500 + k] == 0x0200 && (ng->vram[0x7580 + k] & 0xff00) == 0xff00) {
                    bank = ng->vram[0x7580 + k] & 3;
                    gbank[y++] = bank;
                }
                gbank[y++] = bank;
                k += 2;
            }
        }
        uint32_t fmask = (ng->sys == SYS_AES && ng->fix_size ? ng->fix_size : 0x20000) - 1;
        /* the LSPC reads the map entry of column col during the line, for the left 4 pixels at line pixel
           9 + 8 col and again for the right 4 at 13 + 8 col (simulation: FIX map latch before each S-ROM fetch) */
#ifdef NGL_PANDORY
        const uint8_t *bf = r_board_fix;       /* as it was at this line's end */
#else
        const uint8_t *bf = hle_board_fix();   /* the BIOS's FIX ROM (its US screen) */
#endif
        for (int half = 0; half < 320 / 4; half++) {
            int col = half >> 1;
            uint16_t e = vram_at((uint16_t)(0x7000 + col * 32 + row), 9 + 4 * half);
            uint32_t code = e & 0xFFF;
            if (banked) {
                if (cart_fix_banktype == 1) code += 0x1000 * (gbank[(row - 2) & 31] ^ 3);
                else if (cart_fix_banktype == 3) code += 0x3000;   /* no banking: the default bank */
                else code += 0x1000 * (((ng->vram[0x7500 + ((row - 1) & 31) + 32 * (col / 6)] >> (5 - (col % 6)) * 2) & 3) ^ 3);
            }
            const uint8_t *td = bf ? &bf[((e & 0xFFF) * 32) & 0x1FFFF] : &ng->fix[(code * 32) & fmask];
            uint16_t pb = (uint16_t)((e >> 12) << 4);
#ifdef NGL_PANDORY
            {   /* the 4 pixels of this half come from two bytes: both zero draws nothing */
                static const uint8_t co[4] = { 0x10, 0x18, 0x00, 0x08 };
                int k0 = (half & 1) * 4;
                if (!(td[co[k0 >> 1] + py] | td[co[(k0 >> 1) + 1] + py])) continue;
            }
#endif
            for (int k = (half & 1) * 4; k < (half & 1) * 4 + 4; k++) {
                int c = fix_pixel(td, k, py);
                if (c) pix[col * 8 + k] = (uint16_t)(pb | c);
            }
        }
    }

    if (lspclog_pix && (long)ng->frame == lspclog_frame + lspclog_frames - 1) { int16_t v = (int16_t)vpos; fwrite(&v, 2, 1, lspclog_pix); fwrite(pix, 2, SCREEN_W, lspclog_pix); }
    if (nplog) for (int x = 0; x < SCREEN_W; x++) fb[x] = color_lut[pal_at(ng->pal_bank, pix[x], 14 + x)];
    else for (int x = 0; x < SCREEN_W; x++) fb[x] = color_lut[pal[pix[x]]];

    if (ng->shadow)
        for (int x = 0; x < SCREEN_W; x++) fb[x] = (fb[x] >> 1 & 0x7F7F7F) | 0xFF000000u;
}

#ifdef NGL_PANDORY
/* one job per raster line: the new words of VRAM and palette, the write logs of the line and the flags the
   render reads, taken at the end of the line exactly as the serial code would read them */
typedef struct {
    int vpos, skip, sys, pal_bank, seed; uint32_t *fb;
    bool spr_disable, fix_disable, video_enable, shadow; uint8_t anim_counter; uint16_t lspc_mode; uint64_t frame;
    uint32_t lineno; int nwl, npl, nvj, npj;
    uint8_t *zoomy, *crom, *spr, *fix; uint32_t crom_size, fix_size; const uint8_t *board_fix;
    wl_t wl[WLOG_MAX]; pl_t pl[PLOG_MAX];
    uint16_t vja[VJ_MAX], vjv[VJ_MAX], pja[VJ_MAX], pjv[VJ_MAX];
} vjob_t;

static uint16_t seed_v[0x8800], seed_p[2][0x1000];   /* written by the 68000 side while the workers are idle */

static void vjob_run(const vjob_t *j)
{
    if (j->seed) { memcpy(r_vram, seed_v, sizeof r_vram); memcpy(r_pal, seed_p, sizeof r_pal); return; }
    for (int i = 0; i < j->nvj; i++) r_vram[j->vja[i]] = j->vjv[i];
    for (int i = 0; i < j->npj; i++) r_pal[j->pja[i] >> 12][j->pja[i] & 0xFFF] = j->pjv[i];
    vv.vram = r_vram; vv.pal = r_pal; vv.zoomy = j->zoomy; vv.crom = j->crom; vv.spr = j->spr; vv.fix = j->fix;
    vv.crom_size = j->crom_size; vv.fix_size = j->fix_size; vv.sys = j->sys;
    vv.spr_disable = j->spr_disable; vv.fix_disable = j->fix_disable; vv.video_enable = j->video_enable;
    vv.shadow = j->shadow; vv.pal_bank = j->pal_bank; vv.anim_counter = j->anim_counter;
    vv.lspc_mode = j->lspc_mode; vv.frame = j->frame;
    r_wline = j->lineno; r_board_fix = j->board_fix;
    r_nwlog = j->nwl; memcpy(r_wlog, j->wl, sizeof(wl_t) * (size_t)j->nwl);
    for (int i = 0; i < r_nwlog; i++) r_wstamp[r_wlog[i].addr] = r_wline;
    r_nplog = j->npl; memcpy(r_plog, j->pl, sizeof(pl_t) * (size_t)j->npl);
    for (int i = 0; i < r_nplog; i++) r_pstamp[r_plog[i].bank][r_plog[i].idx] = r_wline;
    line_end_impl(j->vpos, j->fb, j->skip);
}

#undef ng
#undef wlog
#undef nwlog
#undef wstamp
#undef wline
#undef plog
#undef nplog
#undef pstamp

/* ---- 68000 side ---- */
#include <pthread.h>
#include <unistd.h>
#include <sched.h>
/* room for a whole frame and more: a game does its work after the VBlank and then waits, so its lines come in one go,
   and the 68000 must not have to wait for the drawing (it starts on the next frame meanwhile) */
#define VJOBS 320
#define VWAKE 16
#define NRT 2
static vjob_t *vjobs;
static unsigned vhead, vtail[NRT];
static int vsleep, vquit, von;
static pthread_mutex_t vmx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t vcv = PTHREAD_COND_INITIALIZER;
static pthread_t vthr[NRT];
static int vcore[NRT] = { -1, -1 };      /* cores of the render threads (4 cores; NGL_PIN=0: no pinning) */

static unsigned vtail_min(void)
{
    unsigned a = __atomic_load_n(&vtail[0], __ATOMIC_ACQUIRE), b = __atomic_load_n(&vtail[1], __ATOMIC_ACQUIRE);
    return (int)(a - b) < 0 ? a : b;
}

static void *vworker(void *arg)
{
    int me = (int)(intptr_t)arg;
    r_me = me;
    RS = (rstate_t *)calloc(1, sizeof(rstate_t));
    if (!RS) return NULL;
    if (vcore[me] >= 0) {
        cpu_set_t cs; CPU_ZERO(&cs); CPU_SET(vcore[me], &cs);
        pthread_setaffinity_np(pthread_self(), sizeof cs, &cs);
    }
    for (;;) {
        unsigned t = __atomic_load_n(&vtail[me], __ATOMIC_RELAXED);
        if (t != __atomic_load_n(&vhead, __ATOMIC_ACQUIRE)) {
            static __thread unsigned nth;
            if (ngp_profiling && (nth++ & 7) == 4) {   /* one line in 8 is timed */
                double t0 = ngp_now_ms();
                vjob_run(&vjobs[t % VJOBS]);
                __atomic_fetch_add(&ngp_thr_us[NGP_TH_RENDER], (unsigned)((ngp_now_ms() - t0) * 8000.0), __ATOMIC_RELAXED);
            } else vjob_run(&vjobs[t % VJOBS]);
            __atomic_store_n(&vtail[me], t + 1, __ATOMIC_RELEASE);
            continue;
        }
        if (__atomic_load_n(&vquit, __ATOMIC_ACQUIRE)) return NULL;
        pthread_mutex_lock(&vmx);
        __atomic_fetch_add(&vsleep, 1, __ATOMIC_SEQ_CST);
        while (__atomic_load_n(&vhead, __ATOMIC_ACQUIRE) == t && !__atomic_load_n(&vquit, __ATOMIC_ACQUIRE))
            pthread_cond_wait(&vcv, &vmx);
        __atomic_fetch_sub(&vsleep, 1, __ATOMIC_SEQ_CST);
        pthread_mutex_unlock(&vmx);
    }
}

static void vwake(void) { pthread_mutex_lock(&vmx); pthread_cond_broadcast(&vcv); pthread_mutex_unlock(&vmx); }

void video_sync(void)
{
    if (!von) return;
    unsigned h = __atomic_load_n(&vhead, __ATOMIC_RELAXED);
    if (vtail_min() == h) return;
    double t0 = ngp_profiling ? ngp_now_ms() : 0;
    vwake();
    while (vtail_min() != h) sched_yield();
    if (ngp_profiling) ngp_thr_us[NGP_TH_WRENDER] += (unsigned)((ngp_now_ms() - t0) * 1000.0);
}

unsigned video_mark(void) { return __atomic_load_n(&vhead, __ATOMIC_RELAXED); }
bool video_done(unsigned mark) { return !von || (int)(vtail_min() - mark) >= 0; }
void video_finish(unsigned mark)
{
    if (video_done(mark)) return;
    double t0 = ngp_profiling ? ngp_now_ms() : 0;
    vwake();
    while (!video_done(mark)) sched_yield();
    if (ngp_profiling) ngp_thr_us[NGP_TH_WRENDER] += (unsigned)((ngp_now_ms() - t0) * 1000.0);
}
static void video_kick(void) { if (von && __atomic_load_n(&vsleep, __ATOMIC_SEQ_CST)) vwake(); }

static void vstop(void)
{
    if (!von) return;
    video_sync();
    von = 0;
    __atomic_store_n(&vquit, 1, __ATOMIC_RELEASE);
    vwake();
    for (int i = 0; i < NRT; i++) pthread_join(vthr[i], NULL);
}

/* give every worker the machine's VRAM and palette as they are now (all queued lines are drawn first) */
static void vpost_seed(void)
{
    video_sync();
    memcpy(seed_v, ng->vram, sizeof seed_v); memcpy(seed_p, ng->pal, sizeof seed_p);
    unsigned h = __atomic_load_n(&vhead, __ATOMIC_RELAXED);
    vjob_t *j = &vjobs[h % VJOBS];
    memset(&j->seed, 0, sizeof j->seed); j->seed = 1; j->nvj = j->npj = j->nwl = j->npl = 0;
    __atomic_store_n(&vhead, h + 1, __ATOMIC_RELEASE);
    video_sync();
    j->seed = 0;
}

static void vstart(void)
{
    static int tried;
    if (tried) return;
    tried = 1;
    vjobs = (vjob_t *)calloc(VJOBS, sizeof(vjob_t));
    if (!vjobs || !RS) return;
    memcpy(r_vram, ng->vram, sizeof r_vram); memcpy(r_pal, ng->pal, sizeof r_pal);
    const char *e = getenv("NGL_VIDEO_THREAD");
    if ((e && *e == '0') || ng->sys != SYS_AES) return;
    int nthr = 0;
    const char *pin = getenv("NGL_PIN");     /* sound thread on core 1, the two render threads on 2 and 3, everything else on core 0 */
    if (!(pin && *pin == '0') && sysconf(_SC_NPROCESSORS_ONLN) >= 4) { vcore[0] = 2; vcore[1] = 3; }
    for (int i = 0; i < NRT; i++) {
        pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 512 * 1024);   /* see sound.cpp */
        if (pthread_create(&vthr[i], &at, vworker, (void *)(intptr_t)i)) break;
        nthr++;
    }
    if (nthr < NRT) {                    /* could not start both: stop what started and render on this thread */
        __atomic_store_n(&vquit, 1, __ATOMIC_RELEASE); vwake();
        for (int i = 0; i < nthr; i++) pthread_join(vthr[i], NULL);
        __atomic_store_n(&vquit, 0, __ATOMIC_RELEASE);
        return;
    }
    von = 1;
    atexit(vstop);
    vpost_seed();                        /* the workers start from the machine's VRAM and palette as they are */
}

/* the machine's VRAM and palette were replaced as a whole (state load): the render copy must follow */
void video_resync(void)
{
    if (!RS) RS = (rstate_t *)calloc(1, sizeof(rstate_t));
    if (!RS) return;
    video_sync();
    memcpy(r_vram, ng->vram, sizeof r_vram); memcpy(r_pal, ng->pal, sizeof r_pal);
    if (von) vpost_seed();
    memset(vd_bits, 0, sizeof vd_bits); memset(pd_bits, 0, sizeof pd_bits);
    vd_n = pd_n = vd_over = pd_over = 0;
}

void video_line_end(int vpos, uint32_t *framebuf)
{
    static vjob_t inl;     /* used without the thread */
    if (!RS) RS = (rstate_t *)calloc(1, sizeof(rstate_t));   /* this thread's own copy, for drawing without threads */
    if (!vjobs) vstart();
    if (vd_over || pd_over) video_resync();   /* too many writes in one line: take the whole thing */
    unsigned h = __atomic_load_n(&vhead, __ATOMIC_RELAXED);
    vjob_t *j = von ? &vjobs[h % VJOBS] : &inl;
    if (von) while (h - vtail_min() >= VJOBS) { vwake(); sched_yield(); }
    j->seed = 0;
    j->vpos = vpos; j->fb = framebuf; j->skip = ngl_skip_draw; j->sys = ng->sys; j->pal_bank = ng->pal_bank;
    j->spr_disable = ng->spr_disable; j->fix_disable = ng->fix_disable; j->video_enable = ng->video_enable;
    j->shadow = ng->shadow; j->anim_counter = ng->anim_counter; j->lspc_mode = ng->lspc_mode; j->frame = ng->frame;
    j->zoomy = ng->zoomy; j->crom = ng->crom; j->spr = ng->spr; j->fix = ng->fix;
    j->crom_size = ng->crom_size; j->fix_size = ng->fix_size;
    j->lineno = wline; j->board_fix = hle_board_fix();
    j->nwl = nwlog; memcpy(j->wl, wlog, sizeof(wl_t) * (size_t)nwlog);
    j->npl = nplog; memcpy(j->pl, plog, sizeof(pl_t) * (size_t)nplog);
    j->nvj = vd_n; j->npj = pd_n;
    for (int i = 0; i < vd_n; i++) { uint16_t a = vd_list[i]; j->vja[i] = a; j->vjv[i] = ng->vram[a]; vd_bits[a] = 0; }
    for (int i = 0; i < pd_n; i++) { uint16_t p = pd_list[i]; j->pja[i] = p; j->pjv[i] = ng->pal[p >> 12][p & 0xFFF]; pd_bits[p >> 12][p & 0xFFF] = 0; }
    vd_n = pd_n = 0;
    if (!von) { vjob_run(j); return; }
    __atomic_store_n(&vhead, h + 1, __ATOMIC_RELEASE);
    if (__atomic_load_n(&vsleep, __ATOMIC_SEQ_CST) && h + 1 - vtail_min() >= VWAKE) vwake();
}
#endif
