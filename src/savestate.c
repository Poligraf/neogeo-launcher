/* Save states - see savestate.h. File: header + miniz-compressed stream of all module states. */
#include "savestate.h"
#include "ngcd.h"
#ifndef NGL_AOT_ONLY_68K
#include "m68k.h"
#endif
#include "miniz.h"
#include "recomp_rt.h"
#include "platform.h"
#include <neogeorecomp/cpu.h>

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define STATE_MAGIC   "NGLSTATE"
#define STATE_VERSION 1u
#define STATE_ARCADE  0x100u   /* added to the version: saved in arcade mode (its layout has the MVS part) */

void ngl_mus_restore_context(const void *src);
void ngl_mus_reset_bridge(void);

struct ngstate {
    uint8_t *buf;
    size_t pos, cap;
    bool saving, err, has_interpreter_context, unsupported_mode, callbacks_missing;
    bool fast;                   /* rollback: in memory, only what can change during play (state_keep) */
    uint8_t native;              /* the state was saved with translated code active */
};

/* after a load: convert between the run modes. In native mode ng_cpu holds the registers and the line
   overhang is ng_cycles - line_target, in the interpreter Musashi holds them and the overhang is
   ngl_int_carry. A state from the other mode is converted, so it can be loaded either way. */
static void adopt_run_mode(const ngstate_t *s)
{
    recomp_state_loaded();
#ifndef NGL_AOT_ONLY_68K
    extern int ngl_int_carry;
    if (!s->has_interpreter_context) ngl_mus_reset_bridge();
    if (recomp_active() && !s->native) {
        recomp_sync_from_musashi();
        recomp_set_overshoot(ngl_int_carry);
    } else if (!recomp_active() && s->native) {
        recomp_sync_to_musashi();
        ngl_int_carry = recomp_overshoot();
    }
#endif
    cpu_update_irq();
}

typedef struct {
    char     magic[8];
    uint32_t version, game_id;
    uint64_t time, frame;
    uint64_t raw_size, comp_size;
} FileHeader;

static uint32_t *s_framebuf;
static size_t s_framebuf_bytes;
static uint32_t s_game_id;
static char s_error[160];
static char s_path[1024];

bool st_saving(const ngstate_t *s) { return s->saving; }
bool st_fast(const ngstate_t *s) { return s->fast; }
void st_fail(ngstate_t *s) { s->err = true; }
void st_fail_callbacks(ngstate_t *s) { s->err = s->callbacks_missing = true; }

uint32_t st_peek_tag(const ngstate_t *s)
{
    uint32_t tag = 0;
    if (!s->saving && !s->err && s->cap - s->pos >= sizeof tag) memcpy(&tag, s->buf + s->pos, sizeof tag);
    return tag;
}
bool st_more(const ngstate_t *s) { return s->saving || (!s->err && s->pos < s->cap); }

void st_io(ngstate_t *s, void *p, size_t n)
{
    if (s->err) return;
    if (s->saving) {
        if (s->pos + n > s->cap) {
            size_t c = s->cap ? s->cap : 1 << 20;
            while (c < s->pos + n) c *= 2;
            uint8_t *nb = realloc(s->buf, c);
            if (!nb) { s->err = true; return; }
            s->buf = nb; s->cap = c;
        }
        memcpy(s->buf + s->pos, p, n);
    } else {
        if (s->pos + n > s->cap) { s->err = true; return; }
        memcpy(p, s->buf + s->pos, n);
    }
    s->pos += n;
}

/* a value that must be identical on load (structure sizes of this build) */
static void st_check(ngstate_t *s, uint32_t v)
{
    uint32_t r = v;
    st_io(s, &r, sizeof r);
    if (!s->saving && r != v) s->err = true;
}

static void set_error(const char *msg) { snprintf(s_error, sizeof s_error, "%s", msg); }
const char *state_error(void) { return s_error; }

void state_init(uint32_t *framebuf, size_t framebuf_bytes, uint32_t game_id)
{
    s_framebuf = framebuf;
    s_framebuf_bytes = framebuf_bytes;
    s_game_id = game_id;
}

/* $XDG_DATA_HOME/neogeo-launcher/states/<game id>/slotN.state */
const char *state_slot_path(int slot)
{
    const char *xdg = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    char base[900];
    if (xdg && *xdg) snprintf(base, sizeof base, "%s/neogeo-launcher/states/%08x", xdg, s_game_id);
    else snprintf(base, sizeof base, "%s/.local/share/neogeo-launcher/states/%08x", home ? home : "/tmp", s_game_id);
    snprintf(s_path, sizeof s_path, "%s/slot%d.state", base, slot);
    return s_path;
}

static void make_parent_dirs(const char *path)
{
    char d[1024];
    snprintf(d, sizeof d, "%s", path);
    for (char *p = d + 1; *p; p++)
        if (*p == '/' && p[-1] != ':') { *p = 0; plat_mkdir(d); *p = '/'; }
}

/* the whole machine, in a fixed order */
static void machine_state(ngstate_t *s)
{
    st_check(s, (uint32_t)sizeof(NGCD));
    st_check(s, (uint32_t)sizeof(ng_cpu_t));
    uint32_t context_bytes = 0;
#ifndef NGL_AOT_ONLY_68K
    const uint32_t context_size = m68k_context_size();
    if (s->saving) context_bytes = context_size;
#endif
    st_io(s, &context_bytes, sizeof context_bytes);
    st_check(s, (uint32_t)s_framebuf_bytes);
    if (s->err) return;
#ifndef NGL_AOT_ONLY_68K
    if (context_bytes && context_bytes != context_size) { st_fail(s); return; }
#endif
    s->has_interpreter_context = context_bytes != 0;

    /* NGCD: memory, video, interrupts, sound latches, CD-DA. ROM pointers and data (incl. a cartridge's S-ROM),
       the BIOS data, the memory card
       (kept on disk by the game itself) and the user's settings stay as they are in the running session. */
    if (s->fast) {
        /* rollback state: the same session, so the pointers and settings in NGCD are the session's own; leave
           out what never changes during play: BIOS, zoom table, memory card (off in online play) and, on a
           cartridge, the CD's sprite RAM, ADPCM RAM and the S-ROM copy */
        static const struct { size_t off, len; bool cart_only; } skip[] = {
            { offsetof(NGCD, spr), sizeof ng->spr, true },
            { offsetof(NGCD, fix), sizeof ng->fix, true },
            { offsetof(NGCD, pcm), sizeof ng->pcm, true },
            { offsetof(NGCD, memcard), sizeof ng->memcard, false },
            { offsetof(NGCD, bios), sizeof ng->bios, false },
            { offsetof(NGCD, zoomy), sizeof ng->zoomy, false },
        };
        const bool cart = ng->sys == SYS_AES;
        size_t at = 0;
        for (size_t i = 0; i < sizeof skip / sizeof skip[0]; i++) {
            if (skip[i].cart_only && !cart) continue;
            st_io(s, (uint8_t *)ng + at, skip[i].off - at);
            at = skip[i].off + skip[i].len;
        }
        st_io(s, (uint8_t *)ng + at, sizeof *ng - at);
    }
    NGCD *keep = NULL;
    if (!s->fast && !s->saving) {
        keep = malloc(sizeof *keep);
        if (!keep) { s->err = true; return; }
        memcpy(keep, ng, sizeof *keep);
    }
    if (!s->fast) st_io(s, ng, sizeof *ng);
    if (keep) {
        if (!s->err) {
            ng->sys = keep->sys;
            ng->prom = keep->prom; ng->prom_size = keep->prom_size;
            ng->crom = keep->crom; ng->crom_size = keep->crom_size;
            ng->vroma = keep->vroma; ng->vroma_size = keep->vroma_size;
            ng->vromb = keep->vromb; ng->vromb_size = keep->vromb_size;
            ng->m1 = keep->m1; ng->m1_size = keep->m1_size;
            ng->ngh = keep->ngh;
            if (ng->sys == SYS_AES) {   /* cartridge: the FIX data is S-ROM (CD: FIX RAM, part of the state) */
                memcpy(ng->fix, keep->fix, sizeof ng->fix);
                ng->fix_size = keep->fix_size;
            }
            memcpy(ng->memcard, keep->memcard, sizeof ng->memcard);
            memcpy(ng->bios, keep->bios, sizeof ng->bios);
            ng->have_bios = keep->have_bios;
            memcpy(ng->zoomy, keep->zoomy, sizeof ng->zoomy);
            memcpy(ng->dip_count, keep->dip_count, sizeof ng->dip_count);
            memcpy(ng->dip_opt, keep->dip_opt, sizeof ng->dip_opt);
            memcpy(ng->save_dir, keep->save_dir, sizeof ng->save_dir);
            ng->fixed_time = keep->fixed_time;
            ng->trace = keep->trace;
            ng->in_p1 = keep->in_p1; ng->in_p2 = keep->in_p2; ng->in_status = keep->in_status;
        }
        free(keep);
    }

    /* 68000: the translated code's register set and the interpreter's context */
    ST_IO(s, ng_cpu);
    ST_IO(s, ng_cycles);
    ST_IO(s, ng_pc_hi);
    if (context_bytes) {
#ifdef NGL_AOT_ONLY_68K
        /* A legacy AOT snapshot already has the authoritative CPU registers.
           Its interpreter context is an opaque, length-delimited record. */
        if (s->err || context_bytes > s->cap - s->pos) { st_fail(s); return; }
        s->pos += context_bytes;
#else
        uint8_t *ctx = malloc(context_bytes);
        if (!ctx) { s->err = true; return; }
        if (s->saving) m68k_get_context(ctx);
        st_io(s, ctx, context_bytes);
        if (!s->saving && !s->err) ngl_mus_restore_context(ctx);
        free(ctx);
#endif
    }
    { extern int ngl_int_carry; ST_IO(s, ngl_int_carry); }
    /* which register set was authoritative: the translated code's (ng_cpu) or the interpreter's */
    s->native = recomp_active();
    ST_IO(s, s->native);
#ifdef NGL_AOT_ONLY_68K
    if (!s->err && !s->native && s->has_interpreter_context) {
        s->unsupported_mode = true;
        st_fail(s);
        return;
    }
#endif
    if (s->native > 1 || (!s->native && !s->has_interpreter_context)) { st_fail(s); return; }
    if (!s->fast) st_io(s, s_framebuf, s_framebuf_bytes);   /* rollback: the last frame run draws it again */

    main_state(s);
    cart_prot_state(s);
    hle_state(s);
    sound_state(s);
    recomp_state(s);
    if (!st_saving(s)) { void ngl_irq_times_reset(void); ngl_irq_times_reset(); }
    hle_state_tail(s);   /* optional tail (0.15): BIOS eye-catcher */
    sound_state_tail(s); /* optional tail (0.16): Z80 NMI gate */
    if (ng->sys == SYS_CD) cd_dma_state_tail(s);
    /* Leave the existing optional Z80 record untouched on legacy saves. */
    uint32_t next_tag = 0;
    if (!s->saving && !s->err && s->cap - s->pos >= sizeof next_tag)
        memcpy(&next_tag, s->buf + s->pos, sizeof next_tag);
    recomp_callback_state(s, next_tag == NGL_CALLBACK_TAG);
    sound_z80_aot_state(s);
    sound_resampler_state(s);   /* optional tagged record (0.20) */
}

static bool write_file(const char *path, const FileHeader *h, const void *data, size_t n)
{
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = plat_fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(h, sizeof *h, 1, f) == 1 && fwrite(data, 1, n, f) == n;
    ok = fclose(f) == 0 && ok;
    if (ok) ok = plat_rename(tmp, path) == 0;   /* atomic: an old slot survives a failed save */
    if (!ok) remove(tmp);
    return ok;
}

bool state_save(const char *path)
{
    ngstate_t s = { .saving = true };
    machine_state(&s);
    if (s.err) { free(s.buf); set_error("out of memory"); return false; }
    mz_ulong clen = mz_compressBound((mz_ulong)s.pos);
    uint8_t *cbuf = malloc(clen);
    if (!cbuf || mz_compress2(cbuf, &clen, s.buf, (mz_ulong)s.pos, 1) != MZ_OK) {
        free(cbuf); free(s.buf); set_error("compression failed"); return false;
    }
    FileHeader h;
    memset(&h, 0, sizeof h);
    memcpy(h.magic, STATE_MAGIC, 8);
    h.version = STATE_VERSION | (ngl_mvs ? STATE_ARCADE : 0);
    h.game_id = s_game_id;
    h.time = (uint64_t)time(NULL);
    h.frame = ng->frame;
    h.raw_size = s.pos;
    h.comp_size = clen;
    make_parent_dirs(path);
    bool ok = write_file(path, &h, cbuf, clen);
    free(cbuf); free(s.buf);
    if (!ok) { set_error(strerror(errno)); return false; }
    return true;
}

/* In memory, uncompressed (rollback): the same stream as a file, into a buffer that is reused */
bool state_keep(uint8_t **buf, size_t *size, size_t *cap)
{
    ngstate_t s = { .buf = *buf, .cap = *cap, .saving = true, .fast = true };
    machine_state(&s);
    *buf = s.buf; *cap = s.cap; *size = s.pos;
    if (s.err) { set_error("out of memory"); return false; }
    return true;
}

bool state_put_back(const uint8_t *buf, size_t size)
{
    ngstate_t s = { .buf = (uint8_t *)buf, .cap = size, .saving = false, .fast = true };
    machine_state(&s);
    if (s.err || s.pos != s.cap) { set_error("state does not fit"); return false; }
    adopt_run_mode(&s);
    return true;
}

static bool read_header(FILE *f, FileHeader *h)
{
    if (fread(h, sizeof *h, 1, f) != 1) { set_error("empty slot"); return false; }
    if (memcmp(h->magic, STATE_MAGIC, 8)) { set_error("not a save state"); return false; }
    if ((h->version & ~STATE_ARCADE) != STATE_VERSION) { set_error("state from another version"); return false; }
    if (!(h->version & STATE_ARCADE) != !ngl_mvs) {
        set_error(ngl_mvs ? "state of the home mode (AES)" : "state of the arcade mode (MVS)");
        return false;
    }
    if (h->game_id != s_game_id) { set_error("state of another game"); return false; }
    return true;
}

bool state_info(const char *path, time_t *when)
{
    FILE *f = plat_fopen(path, "rb");
    if (!f) return false;
    FileHeader h;
    bool ok = read_header(f, &h);
    fclose(f);
    if (ok && when) *when = (time_t)h.time;
    return ok;
}

bool state_load(const char *path)
{
    FILE *f = plat_fopen(path, "rb");
    if (!f) { set_error("empty slot"); return false; }
    FileHeader h;
    if (!read_header(f, &h)) { fclose(f); return false; }
    if (h.comp_size > (1u << 30) || h.raw_size > (1u << 30)) { fclose(f); set_error("damaged state"); return false; }
    uint8_t *cbuf = malloc(h.comp_size), *raw = malloc(h.raw_size);
    bool ok = cbuf && raw && fread(cbuf, 1, h.comp_size, f) == h.comp_size;
    fclose(f);
    mz_ulong rlen = (mz_ulong)h.raw_size;
    ok = ok && mz_uncompress(raw, &rlen, cbuf, (mz_ulong)h.comp_size) == MZ_OK && rlen == h.raw_size;
    free(cbuf);
    if (!ok) { free(raw); set_error("damaged state"); return false; }

    /* keep the current state: if the file turns out not to fit, nothing changes */
    ngstate_t backup = { .saving = true };
    machine_state(&backup);
    if (backup.err) { free(raw); free(backup.buf); set_error("out of memory"); return false; }

    ngstate_t s = { .buf = raw, .cap = h.raw_size, .saving = false };
    machine_state(&s);
    bool good = !s.err && s.pos == s.cap;
    free(raw);
    if (!good) {
        ngstate_t r = { .buf = backup.buf, .cap = backup.pos, .saving = false };
        machine_state(&r);
        adopt_run_mode(&r);
        free(backup.buf);
#ifdef NGL_AOT_ONLY_68K
        if (s.unsupported_mode) {
            set_error("interpreter save state requires the compatibility build");
            return false;
        }
#endif
        set_error(s.callbacks_missing ? "state from an older version, this game cannot continue from it"
                                      : "state from another version");
        return false;
    }
    free(backup.buf);
    adopt_run_mode(&s);
    return true;
}

typedef struct {
    uint64_t saved_at, modified_at;
    int slot;
} StateSlot;

static int newest_slot_first(const void *a, const void *b)
{
    const StateSlot *left = a, *right = b;
    if (left->saved_at != right->saved_at) return left->saved_at > right->saved_at ? -1 : 1;
    if (left->modified_at != right->modified_at) return left->modified_at > right->modified_at ? -1 : 1;
    return left->slot - right->slot;
}

int state_load_latest(void)
{
    StateSlot slots[STATE_SLOTS];
    int count = 0;
    for (int slot = 1; slot <= STATE_SLOTS; slot++) {
        FILE *file = plat_fopen(state_slot_path(slot), "rb");
        if (!file) continue;
        FileHeader header;
        if (read_header(file, &header))
            slots[count++] = (StateSlot){ header.time, plat_file_write_time(file), slot };
        fclose(file);
    }

    qsort(slots, count, sizeof *slots, newest_slot_first);
    for (int i = 0; i < count; i++) {
        int slot = slots[i].slot;
        if (state_load(state_slot_path(slot))) return slot;
        port_log("Auto-load slot %d failed: %s\n", slot, state_error());
    }
    return count ? -1 : 0;
}
