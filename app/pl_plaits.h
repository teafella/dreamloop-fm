/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: all 24 engines of Mutable Instruments Plaits (app/plaits/, MIT) behind the engine interface of
 * pl_hort.h: model HORT_PLAITS + n. One voice a channel (no fading tails: their memory is the engines'). */
#ifndef PL_PLAITS_H
#define PL_PLAITS_H
#include "pl_hort.h"
#ifdef __cplusplus
extern "C" {
#endif
#define PLTS_N 24
const char *plts_name(int e);
int plts_base(int e);                            /* the MIDI note it sounds for note 0 at TUNE 0 */
const hort_knob_t *plts_knob(int e, int i);
void plts_trigger(int ch, int e, const int16_t *k, int nt, int vel);
void plts_mod(int ch, int knob, float add);       /* while the note sounds: knob 2..6 (harm, timbre, morph, aux, LPG tone) */
int plts_render(int ch, float *out, int n);      /* +-1 a full voice; 0: finished */
void plts_reset(void);
#ifdef __cplusplus
}
#endif
#endif
