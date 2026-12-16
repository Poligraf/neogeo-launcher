/* Rewind: the machine state of every frame, kept as the difference to the frame before (XOR, runs of zero words
 * left out), within a memory budget; holding the rewind key steps back one frame per frame. */
#pragma once
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void rewind_reset(void);                 /* forget everything (after a load, a restart, online play) */
bool rewind_record(void);                /* after a frame: keep the state; false when out of memory */
bool rewind_step(void);                  /* back one frame (the machine state is put back); false: nothing left */
double rewind_seconds(void);             /* how far back it reaches, at 59.6 frames per second */
size_t rewind_bytes(void);

#ifdef __cplusplus
}
#endif
