/* SPDX-License-Identifier: GPL-3.0-only
 * FM-1 sync: the saved-data blocks to and from a computer over SysEx, and "play the song once" for a host that
 * records it. The wire format is in docs/FM1_SYNC.md. */
#ifndef PL_SYNC_H
#define PL_SYNC_H
#include <stdint.h>

/* a SysEx body (after F0, without F7): -1 not ours, else the reply's length (0: none), a whole frame in m */
int sync_frame(const uint8_t *p, uint32_t n, uint8_t *m, uint32_t max, uint32_t ms);
int sync_tick(uint32_t ms);          /* each main loop pass; 1: restart now, the saved data was replaced */
int sync_writing(void);                  /* blocks are coming in: the app leaves the flash and the panel alone */
int sync_rendering(void);                /* playing once for a recording: PLAY is the only lamp */
void sync_answer(int yes);               /* the question on the screen, answered (or run out) */
uint32_t sync_loop_ticks(void);          /* one loop of the clips playing, in 16ths */
#endif
