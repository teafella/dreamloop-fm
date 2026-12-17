/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: Hortator's drum engines (github.com/deadactive/hortator, drum-v1.0.1; sources in app/hort/).
 * All synthesized: the SAMPLE model and the sample layer are not here. A voice slot plays one engine with
 * its eight knobs; hort_trigger and hort_render belong to the audio interrupt, the descriptions are const. */
#ifndef PL_HORT_H
#define PL_HORT_H
#include <stdint.h>
#ifndef PL_FN
#ifdef PL_SHARE
#define PL_FN __attribute__((weak, noinline))
#else
#define PL_FN static inline
#endif
#endif
#ifdef __cplusplus
extern "C" {
#endif

#define HORT_NCH 7                       /* the channels (ENG_NCH) */
#define HORT_NSLOT 14                    /* 0..6 a channel's voice, 7..13 its fading tail */
#define HORT_NKNOB 12                    /* knob 0 TUNE (semitones), knob 1 DECAY (ACID, too); WAVE alone has all 12 (values 2..13), the rest 8 */
/* model numbers are saved with the sounds. 0..44 are Hortator's own (14 was its SAMPLE model, 15..20 its
 * ports of Plaits' drums: Plaits' engines are here instead); from HORT_PLAITS the 24 of Plaits (pl_plaits.h), then WAVE */
#define HORT_NHORT 45
#define HORT_PLAITS 45
#define HORT_WTAB (HORT_PLAITS + 24)     /* WAVE (dm_wtab.c): InfeKt-style wavetable voice, tracks B S M only */
#define HORT_NMODEL (HORT_WTAB + 1)
enum { HCAT_ANALOG, HCAT_TRX, HCAT_EFM, HCAT_PLAITS, HCAT_WAVE, HORT_NCAT };   /* the VOICE kinds */
#define HORT_HOLE 14
#define HORT_SKIN 21
#define HORT_FM 22
#define HORT_ACID 23

enum { HF_INT = 0, HF_PCT = 1, HF_SEMI = 7, HF_ENUM = 8 };   /* Hortator's F_INT, F_PCT, F_SEMI, F_ENUM */
typedef struct {
    const char *label;                   /* "-": the engine has no such knob */
    uint8_t fmt;
    int8_t min, max, def;
} hort_knob_t;
/* the values' names of an HF_ENUM knob (0 for any other) */
const char *const *hort_knob_names(int model, int i);

/* K808, K909 and RIM have a DRIVE knob of their own: the sound's drive (value 14) is not used on them */
static inline int hort_has_drive(int model) { return model == 0 || model == 1 || model == 12; }
int hort_usable(int model);
int hort_cat(int model);
int hort_cat_n(int cat);
int hort_cat_model(int cat, int i);      /* the engines of a category, in the order MODEL goes through them */
const char *hort_cat_name(int cat);
/* a sound saved with one of Hortator's Plaits drums: the Plaits engine in its place (p: its 18 values) */
void hort_upgrade(float *p);
/* the next hort_trigger's pitch fine, cents -50 .. 50 over its whole semitones (WAVE reads it; the others play the semitone) */
void hort_fine(int cents);
const char *hort_name(int model);
const hort_knob_t *hort_knob(int model, int i);
/* a knob that is the same thing as a shared setting (the LFOs offer it once, under the shared name) */
enum { HR_NONE, HR_CUTOFF, HR_RESO, HR_DRIVE, HR_NOISE, HR_ATTACK };
PL_FN int hort_knob_role(int model, int i)
{
    static const char *const L[6] = {"CUTOF", "RESO", "DRIVE", "NOISE", "NOIS", "ATT"};
    static const uint8_t R[6] = {HR_CUTOFF, HR_RESO, HR_DRIVE, HR_NOISE, HR_NOISE, HR_ATTACK};   /* (CLIP and DIST are
                                                          * their engines' own, not the output's DRIVE) */
    const char *s = hort_knob(model, i)->label;
    int k, j;
    for (k = 0; k < 6; k++) {
        for (j = 0; L[k][j] && s[j] == L[k][j]; j++) { }
        if (!L[k][j] && !s[j]) return R[k];
    }
    return HR_NONE;
}

/* a hit: nt semitones from the sound's own tune, vel 1..127 (ACID: above 110 an accent), gate in samples
 * (ACID: the note's length; a note that arrives while it is held slides) */
void hort_trigger(int slot, int model, const int16_t *k, int nt, int vel, int gate);
int hort_slides(int slot, int model);    /* the next hit of this model would slide, not restart */
void hort_hand_over(int from, int to);
int hort_knob_now(int i, int j);
void hort_mod(int i, int j, int base, float add);   /* the sounding voice moves to a tail slot */
int hort_render(int slot, float *out, int n);    /* n samples, +-1 a full voice; 0: finished */
void hort_reset(void);
/* once a block, before the voices are rendered (the sequencer's thread): builds the wavetables WAVE has asked for */
void hort_work(void);
#ifdef __cplusplus
}
#endif
#endif
