/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: the LXR-02's four voice types (DRUM, SNARE, CYMBAL, HIHAT), ported from Elixir (GPL-3.0), whose
 * voices are a port of the LXR-02 firmware, Copyright (C) 2012-2026 Erica Synths, GPL-3.0 (which builds on Julian
 * Schmidt's Sonic Potions LXR). A voice slot plays one type with its LXR_NPARAM settings, mono; pan is a setting
 * the host applies. lxr_trigger and lxr_render belong to the audio interrupt, the descriptions are const. */
#ifndef PL_LXR_H
#define PL_LXR_H
#include <stdint.h>
#include "pl_port.h"                    /* PL_FN */

#define LXR_NSLOT 14                     /* 0..6 a channel's voice, 7..13 its fading tail */
#define LXR_NPARAM 31                    /* each value 0..127; a sound stores exactly these */
enum { LXR_DRUM, LXR_SNARE, LXR_CYM, LXR_HAT, LXR_NTYPE };

/* the settings' indices, saved with the sounds. FM1..FM6 are the type's own oscillator settings:
 *   DRUM   FM amount, FM frequency, FM wave, FM / MIX
 *   SNARE  noise frequency, noise mix
 *   CYMBAL, HIHAT   modulator 1: frequency, gain, wave; modulator 2: frequency, gain, wave
 * REPEAT is the hi-hat's open decay (DECAY its closed one). tools/gen_lxr.py reads this enum */
enum {
    LXR_P_COARSE, LXR_P_FINE, LXR_P_WAVE, LXR_P_PWM,
    LXR_P_FM1, LXR_P_FM2, LXR_P_FM3, LXR_P_FM4, LXR_P_FM5, LXR_P_FM6,
    LXR_P_PDECAY, LXR_P_PAMOUNT, LXR_P_PSLOPE,
    LXR_P_ATTACK, LXR_P_DECAY, LXR_P_SLOPE, LXR_P_REPEAT,
    LXR_P_CWAVE, LXR_P_CLEVEL, LXR_P_CPITCH,
    LXR_P_CUTOFF, LXR_P_RESO, LXR_P_FTYPE, LXR_P_FDRIVE,
    LXR_P_DRIVE, LXR_P_SRATE, LXR_P_VOLUME, LXR_P_PAN,
    LXR_P_VAMOUNT, LXR_P_VDEST, LXR_P_VOLMOD,
    LXR_P_COUNT
};
_Static_assert(LXR_P_COUNT == LXR_NPARAM, "LXR_NPARAM");

typedef struct {
    const char *label;                   /* <= 6 chars; "-": the type has no such setting */
    uint8_t min, max, def;
    const char *const *names;            /* enum names or 0 */
    uint8_t bipolar;                     /* shown around the middle (value - 63) */
} lxr_param_t;

const char *lxr_type_name(int type);
const lxr_param_t *lxr_param(int type, int i);
/* the edit pages: 4 setting indices a page, 255 empty; VOICE's knobs 0 and 1 are the host's (Voice, Type) */
int lxr_npages(int type);
const char *lxr_page_name(int type, int page);
int lxr_page_param(int type, int page, int knob);
void lxr_defaults(int type, uint8_t *v);                 /* LXR_NPARAM values */

/* a hit: semitones from the sound's tune, vel 1..127, decay_mul on the amp decay's time (1: as set),
 * hat_open: the HIHAT's open decay */
void lxr_trigger(int slot, int type, const uint8_t *v, int semitones, int vel, float decay_mul, int hat_open);
void lxr_set_cutoff(int slot, float f);   /* the filter's cutoff as a part of the sample rate, as the voice plays */
void lxr_mod_live(int slot, int i, float add);   /* a setting while the note sounds */
float lxr_reso(int slot);                 /* its resonance 0..1, as the voice plays ... */
void lxr_set_reso(int slot, float r);     /* ... and a new one */
void lxr_hand_over(int from, int to);    /* the sounding voice moves to a tail slot */
int lxr_render(int slot, float *out, int n);             /* n mono samples, +-1 full; 0: finished */
void lxr_reset(void);
/* the slot's pan 0..127 as of its hit (PAN with the velocity's modulation: 63 the middle). The LXR's per-voice LFO
 * is left out: the sequencer's own LFOs move the settings (lxr_lfo_param) */
int lxr_slot_pan(int slot);

/* the LXR-02's kits, from app/lxr_private/ (tools/gen_lxr.py); without it: no kits and the sampled clicks silent.
 * voice: 0..2 drum 1..3, 3 snare, 4 cymbal, 5 hi-hat */
int lxr_kit_count(void);
const char *lxr_kit_name(int k);         /* <= 8 chars */
void lxr_kit_voice(int k, int voice, int *type, uint8_t *v);

/* the kits' drums one by one, for the preset knob: in groups, copies left out. A name is "<kit> <group>", <= 11 chars */
enum { LXRG_BD, LXRG_SD, LXRG_CH, LXRG_OH, LXRG_CY, LXRG_D2, LXRG_D3, LXR_NGROUP };
int lxr_preset_count(void);              /* 0 in a build without the kits */
int lxr_preset_first(int group);
void lxr_preset(int i, int *kind, uint8_t *v);
void lxr_preset_name(int i, char *buf, int cap);
int lxr_preset_find(const char *name);   /* -1: not one of them; a trailing "*" (edited) is ignored */

/* ---- a PlayLoop sound that plays an LXR voice (value 0 is PL_LXR): value 1 its kind (0..3 the types, 4 the
 * hi-hat opened), values 2..12 the settings, three of 7 bits each as one whole number (exact in a float) */
#define PL_LXR 6
#define LXR_NKIND 5
#define LXR_OPENHAT 4
PL_FN int lxr_kind(const float *p)
{
    const int k = (int)(p[1] + 0.5f);
    return k < 0 ? 0 : k >= LXR_NKIND ? LXR_NKIND - 1 : k;
}
static inline int lxr_type(const float *p) { return lxr_kind(p) == LXR_OPENHAT ? LXR_HAT : lxr_kind(p); }
static inline int lxr_get(const float *p, int i)
{
    const float w = p[2 + i / 3];
    return w > 0.0f && w < 16777216.0f ? (int)(((uint32_t)(int32_t)w >> (7 * (i % 3))) & 127u) : 0;
}
/* the decay a sound plays: a hi-hat has two, CLOSED (DECAY) and OPEN (REPEAT's place) */
static inline int lxr_decay_param(int kind) { return kind == LXR_OPENHAT ? LXR_P_REPEAT : LXR_P_DECAY; }
static inline void lxr_put(float *p, int i, int v)
{
    const float w = p[2 + i / 3];
    uint32_t x = w > 0.0f && w < 16777216.0f ? (uint32_t)(int32_t)w : 0u;
    x = (x & ~(127u << (7 * (i % 3)))) | ((uint32_t)(v & 127) << (7 * (i % 3)));
    p[2 + i / 3] = (float)(int32_t)x;
}
/* what a step's BEND and RATE turn, and the six settings the sequencer's LFOs reach */
static inline int lxr_bend_param(int type) { return lxr_param(type, LXR_P_PAMOUNT)->label[0] != '-' ? LXR_P_PAMOUNT : LXR_P_FM1; }
static inline int lxr_rate_param(int type) { return lxr_param(type, LXR_P_PDECAY)->label[0] != '-' ? LXR_P_PDECAY : LXR_P_FM2; }
static inline int lxr_is_noise(int type)           /* its first FM setting is a noise level (the snare) */
{
    const char *s = lxr_param(type, LXR_P_FM1)->label;
    return s[0] == 'N' && s[1] == 'O';
}
static inline int lxr_lfo_param(int type, int n)
{
    switch (n) {
    case 0: return LXR_P_CUTOFF;
    case 1: return LXR_P_FM1;
    case 2: return LXR_P_FM2;
    case 3: return LXR_P_RESO;
    case 4: return LXR_P_DRIVE;
    default: return lxr_param(type, LXR_P_PAMOUNT)->label[0] != '-' ? LXR_P_PAMOUNT : LXR_P_SRATE;
    }
}
#endif
