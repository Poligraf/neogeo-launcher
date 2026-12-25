/* Pandory DX: log lines, profile and crash note (device.c). */
#ifndef NGL_PANDORY_DEVICE_H
#define NGL_PANDORY_DEVICE_H
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { NGP_T_FRAME, NGP_T_VIDEO, NGP_T_SOUND, NGP_T_DRAW, NGP_T_SWAP, NGP_T_WAIT, NGP_T_COUNT };

extern int ngp_profiling;             /* NGL_PROFILE=1 */
extern int ngl_skip_draw;             /* video.c: this frame's picture is not rendered */
/* thread times in microseconds, each written by one thread only: the sound thread and the render thread (busy),
   the 68000 side (waiting for either) */
enum { NGP_TH_SOUND, NGP_TH_RENDER, NGP_TH_WSOUND, NGP_TH_WRENDER, NGP_TH_NSOUND /* number of waits */, NGP_TH_COUNT };
extern volatile unsigned ngp_thr_us[NGP_TH_COUNT];
void ngp_pin_main(void);              /* 4 cores: this thread on core 0 (NGL_PIN=0: leave it) */
double ngp_now_ms(void);
void ngp_prof_add(int stage, double ms);
void ngp_prof_frame(bool skipped);    /* after every emulated frame; prints every 120 */
void ngp_prof_reset(void);            /* pauses and menus are not counted */
/* the display's refresh (DRM): false = cannot be waited for, the timer paces */
bool ngp_vblank_open(double *period_ms);
bool ngp_vblank_last(double *at_ms);  /* time of the latest refresh, without waiting */
bool ngp_vblank_wait(double *at_ms);  /* waits for the next one */
double ngp_vblank_period(void);
void ngp_prof_length(double frame_ms);
void ngp_prof_late(void);             /* a picture missed its refresh */
void ngp_log_key(int scancode, const char *name, bool used);

#ifdef __cplusplus
}
#endif
#endif
