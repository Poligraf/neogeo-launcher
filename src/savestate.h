/* Save states: the complete machine state between two frames, in numbered slots per game.
 *
 * Every module with run-time state has a function X_state(ngstate_t *s) that passes each field through
 * ST_IO(); the same function saves and restores, so both directions always cover the same fields. The file
 * is compressed (miniz) and carries a header with a format version and the sizes of the raw structures it
 * contains: a state from an incompatible build is rejected instead of being misread.
 *
 * Translated code is not stored as such: the run time records which program files were activated and which
 * translated routines were invalidated by writes, and replays that log on load. A state therefore stays
 * valid when the game is translated again later. */
#ifndef SAVESTATE_H
#define SAVESTATE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define STATE_SLOTS 10

typedef struct ngstate ngstate_t;
void st_io(ngstate_t *s, void *p, size_t n);
bool st_saving(const ngstate_t *s);
bool st_fast(const ngstate_t *s);         /* rollback state (state_keep/state_put_back) */
bool st_more(const ngstate_t *s);         /* saving, or data left to load (optional tails) */
uint32_t st_peek_tag(const ngstate_t *s);  /* loading: the next 4 bytes as a tag, 0 at the end */
void st_fail(ngstate_t *s);               /* the data does not fit: abort the load */
void st_fail_callbacks(ngstate_t *s);     /* older state without the callback record of a game that needs it */
#define ST_IO(s, v) st_io((s), &(v), sizeof(v))

/* module hooks */
void recomp_state(ngstate_t *s);
#define NGL_CALLBACK_TAG 0x3542434eu  /* NCB5 */
void recomp_callback_state(ngstate_t *s, bool present);
void recomp_state_loaded(void);           /* after everything else is restored: rebuild the dispatch tables */
void sound_state(ngstate_t *s);
void sound_state_tail(ngstate_t *s);
void sound_resampler_state(ngstate_t *s);
void sound_z80_aot_state(ngstate_t *s);
void hle_state(ngstate_t *s);
void hle_state_tail(ngstate_t *s);
void cd_dma_state_tail(ngstate_t *s);
void cart_prot_state(ngstate_t *s);
void main_state(ngstate_t *s);

/* front end */
void state_init(uint32_t *framebuf, size_t framebuf_bytes, uint32_t game_id);
const char *state_slot_path(int slot);    /* slot 1..STATE_SLOTS */
bool state_save(const char *path);
bool state_load(const char *path);
int state_load_latest(void);             /* slot number, 0 if no matching slot, -1 if loading failed */
bool state_info(const char *path, time_t *when);   /* false: empty slot or unusable file */
const char *state_error(void);
/* rollback: the state in memory, uncompressed, without what never changes during play (BIOS, zoom table,
   memory card, the CD-only memory on a cartridge) and without the picture; only for this session.
   buf/cap are reused between calls */
bool state_keep(uint8_t **buf, size_t *size, size_t *cap);
bool state_put_back(const uint8_t *buf, size_t size);            /* reason of the last failure */

#ifdef __cplusplus
}
#endif
#endif
