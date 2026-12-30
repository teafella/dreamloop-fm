/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: the sound engine (port of PlayLoop's tonic C engine).
 * Four drum channels (K S H P), four sounds each, sample-accurate events from the main loop
 * (a lock-free ring), and the master chain: duck, crush, ring, fuzz, filter, echo, spew, reverb,
 * tape stop / reverse, drive, compressor, soft clip.
 * Threading: eng_render runs in the audio interrupt; everything else is called from the main loop. */
#ifndef PL_ENGINE_H
#define PL_ENGINE_H
#include "pl_math.h"
#include <stdint.h>

#define ENG_NTRK 4                     /* K S H P: the kits' layout */
#define ENG_NCH 7                      /* the voices: K S H, then P's four sounds, one each (their own sequencer lanes) */
static inline int eng_trk(int c) { return c < ENG_NTRK - 1 ? c : ENG_NTRK - 1; }
#define ENG_NSND 4
#define ENG_NPARAM 18
/* the filter and envelope values a sound holds besides its 18 (bytes, all 0: filter off, no sustain). Where a
 * sound type has its own place for one (a synth's filter, an LXR's, a classic drum's attack and decay) that is
 * used and the byte here is not */
#define ENG_NX 16
#define X_F2END 12                    /* ... filter 2's; the rest (envelope 2) its 'W' */
#define X_SAVED 8                     /* the first ones are the song's 'X' section, the rest (filter 2) its 'Y' */
enum { X_ATK, X_SUS, X_REL, X_FTYPE, X_CUT, X_RES, X_ENV,     /* X_FTYPE 0 off, 1 low, 2 band, 3 high, 15 notch; X_ENV signed */
       X_F2TYPE = X_SAVED, X_F2CUT, X_F2RES, X_F2ENV,        /* filter 2: 0 off, 1 low, 2 band, 3 high, 4 bell, 5, 6 shelves, 7 notch */
       X_E2ATK = X_F2END, X_E2DEC, X_E2DEP, X_E2DEST };      /* envelope 2; X_E2DEP signed; X_E2DEST 0: the voice's usual */
/* where envelope 2 goes (the engine's numbers; X_E2DEST is one more) */
enum { E2_OFF, E2_CUT1, E2_RES1, E2_CUT2, E2_RES2, E2_PITCH, E2_LEVEL, E2_PAN, E2_DRIVE, E2_NOISE, E2_TIMBRE, E2_HARM, E2_MORPH,
       E2_EQHZ, E2_EQDB, E2_COLOR, E2_SUB, E2_MODAMT, E2_MODRATE, E2_N };
#define E2_KNOB E2_N                      /* one of the voice's own knobs (an engine's, an LXR's) */
#define E2_XKNOB 64                       /* X_E2DEST from here on: knob number X_E2DEST - E2_XKNOB */
#define ENG_NBANK 16                   /* one kit per pattern */
#define ENG_NMOD 6                     /* LFOs on one note's sound: LFO 1 and 2 of all, the track and the drum */

/* master fx mask bits (as the original engine) */
enum {
    FXE_ECHO = 1, FXE_CRUSH = 2, FXE_TAPE = 4, FXE_REV = 8, FXE_SPEW = 16, FXE_RING = 64,
    FXE_FUZZ = 128, FXE_SWEEP = 512
};

typedef struct {
    uint32_t time;              /* engine clock, samples */
    uint8_t ch, snd, mto, kind; /* kind 0 note, 1 duck, 2 sync pulse */
    uint8_t bank;               /* the pattern whose kit plays it */
    uint8_t smk[ENG_NMOD];      /* 2.2: LFOs on the sound's values: EM_* codes */
    int8_t smv[ENG_NMOD];       /* their amounts, -100..100 */
    uint8_t glen;               /* the step's trigger length 1..12: how long a sustaining note is held */
    uint16_t lk;                /* the step's parameter locks (pl_app.h LK_AT), 0 none */
    int8_t ds, vs;              /* this note's offsets on its lane's delay and reverb sends, percent */
    int16_t sref;               /* a sound lock: that preset instead of the kit's, -1 none */
    float vol, pitch, decmul, modamt, modrate, pan, xfm, tone, mamt;
} eng_event_t;

void eng_init(float sample_rate);
float eng_sr(void);
uint32_t eng_now(void);                            /* samples rendered so far */
/* the scope: the samples of voice ch (-1 none) as they are rendered. eng_scope_head: the next place of the ring */
#define ENG_SCOPE_N 1024
#define ENG_SCOPE_MIX ENG_NCH               /* eng_set_scope: the final mix, mono */
#define ENG_SCOPE_CHLR 32                   /* eng_set_scope: ENG_SCOPE_CHLR + a voice: it alone as L R pairs, after its level and pan */
#define ENG_SCOPE_DLR (ENG_SCOPE_CHLR + ENG_NCH)   /* ... and all of D's drums together */
#define ENG_SCOPE_LR (ENG_NCH + 1)          /* the final mix as L R pairs: half as long */
void eng_set_scope(int ch);
int eng_scope_head(void);
int eng_scope_at(int i);                           /* about +-8000 full */
/* slide (portamento): each note of this voice comes in from the last one's pitch, 0 off .. 1 the slowest */
void eng_set_slide(int ch, float slide01);
/* is voice ch sounding a note of sound snd? Then the seconds since it began, and its trigger length */
int eng_voice_age(int ch, int snd, float *secs, float *gate);

int eng_push(const eng_event_t *e);
void eng_hit_mod(const uint8_t *k, const int8_t *v);   /* the next eng_trigger: LFOs on its sound, ENG_NMOD (EM_*, 0 none) */
void eng_hit_locks(int at, int sref, int dsend, int vsend);   /* ... and the step's locks, sound lock, send offsets */
/* what a lock or LFO value does to a sound: p and its ENG_NX bytes x changed in place as the voice would hear it */
void eng_preview(float *p, uint8_t *x, int code, float v);
/* filter 1's type places (13 off, 14 notch) as the TYPE knob counts them: OFF always on the left, notch last */
#define FT_POS(pl) ((pl) == 13 ? 0 : (pl) == 14 ? 14 : (pl) + 1)
#define FT_PLACE(at) ((at) == 0 ? 13 : (at) == 14 ? 14 : (at) - 1)
void eng_release(int ch);                          /* a note started held (eng_hit_len with bit 7) lets go */
void eng_hit_len(int len);                         /* ... and the step's trigger length */
void eng_trigger(int ch, int snd, uint32_t when, float vol, float pitch, float decmul, float modamt,
                 float modrate, float pan, float xfm, float tone, int morph_to, float morph_amt, int bank);
/* where the kits live: sound (bank, ch, snd) is at base + ((bank * 4 + ch) * 4 + snd) * stride, its 18 values
 * at offset with its ENG_NX bytes after them; read when a note fires (NULL: the factory kit) */
void eng_set_kit_source(const void *base, int stride, int offset);
/* the parameter locks: n {at, tgt, val} bytes per pattern, stride bytes apart, then two more bits of each
 * one's at (four locks a byte); targets lo..hi-1 are the sound's
 * values (EM_* = tgt - lo + 1). sound: a preset's ENG_NPARAM values, for a sound lock */
void eng_set_lock_source(const void *first, int stride, int n, int lo, int hi, int lo2,
                         void (*sound)(int idx, float *p, uint8_t *x));   /* lo2..: the EM_VCUT.. targets */
void eng_sync_pulse(uint32_t when);
void eng_midi_clock(uint32_t when, uint8_t st);    /* MIDI clock out: F8 / FA at that sample (plat_midi_rt) */
void eng_skip(uint32_t n);                         /* the clock on by n samples that were not rendered */
void eng_midi_clock_stop(void);                    /* drop the queued ones, send FC */

/* master: mask, crank filter -1..1, tempo, per-effect values */
/* what an LFO can move in a sound, for one note. The order is that of the sequencer's targets from LT_SYN
 * (pl_app.h: target = LT_SYN + code - 1): don't reorder, songs hold them */
enum { EM_NONE, EM_MACHINE, EM_COLOR, EM_SUB, EM_NOISE, EM_GLIDE, EM_RESO, EM_FENV, EM_DRIVE,
       EM_KNOB,                          /* 9..14: an engine's knobs 3..8 (old songs: an LXR's six) */
       EM_CUTOFF = EM_KNOB + 6, EM_ATTACK, EM_FDECAY, EM_FTYPE, EM_EQHZ, EM_EQDB,
       EM_DMOD, EM_RATE, EM_AMOUNT, EM_SHAPE, EM_NATK,   /* a classic drum's own */
       EM_LXR };                         /* + an LXR voice's setting */
#define EM_VCUT 120                      /* the common filter and envelope (above the LXR's settings) */
enum { EM_VRES = EM_VCUT + 1, EM_VDEC, EM_VTYPE, EM_SUS, EM_REL, EM_F2CUT, EM_F2RES, EM_F2TYPE, EM_F2ENV, EM_E2ATK, EM_E2DEC, EM_E2DEP, EM_E2DEST, EM_VEND };   /* (the filter env: EM_FENV) */
void eng_set_fx(int mask);
void eng_set_filter(float f);
void eng_set_tempo(float bpm);
void eng_set_capture(int on);
void eng_set_fx_values(float crush01, float tape_sec, int rev_16ths, float fuzz01, float echo_16ths,
                       float spew_fb01, float ring_hz, int sweep_16ths, uint32_t anchor, float samples_per_16th);
void eng_set_mix(float vol_gain, float comp01, float drive01, float verb01);
/* the compressor, after the WMD MSCL (how much: eng_set_mix's comp01, the one COMP knob). atk, rel: ms a dB;
 * gain: dB after it. Stereo-linked RMS, soft knee, and a peak limiter at 0 dB behind the gain */
void eng_set_comp(float atk, float rel, float gain_db);
/* the master effects DIST, CHORUS, PHASER: four 0..127 values each (pl_mfx.c); the engine starts with them off */
void eng_set_mfx(const uint8_t v[3][4]);
/* what the COMP knob (amt 0..1) does, all at once: the threshold (RMS, dB of full scale; the MSCL's THLD on HIGH),
 * the ratio from 1.25:1 to infinite (as a slope, 1 - 1/ratio: 0.2 .. 1) and the make-up */
static inline float comp_threshold(float amt) { return 5.0f - 22.0f * amt; }
static inline float comp_slope(float amt) { return 0.2f + (amt > 0.0f ? 0.8f * pl_exp2f(0.5f * pl_log2f(amt)) : 0.0f); }
static inline float comp_makeup(float amt) { return (4.0f + 22.0f * amt) * comp_slope(amt) * (0.3f + 0.19f * amt); }
#define COMP_KNEE 10.0f                          /* dB: Over Easy */
static inline float comp_gr_db(float in_db, float thr, float slope)   /* what it takes off */
{
    const float over = in_db - thr, h = COMP_KNEE * 0.5f;
    if (over <= -h) return 0.0f;
    if (over >= h) return over * slope;
    return slope * (over + h) * (over + h) / (2.0f * COMP_KNEE);
}
void eng_set_bassmono(float hz);                    /* the master's side signal high-passed at hz (LR4): the bass in mono; 0 off */
void eng_set_stereo(int ch, float width, float stz);   /* a voice's (0..ENG_NCH - 1) or the master's (ENG_NCH): the side's gain, 1 as it is, 0 mono; Stereoize 0..1 */
void eng_set_track(int ch, float gain, float pan, float drive01, float send01);   /* the track mixer: level as a
                                                   gain, pan -1..1, its own drive, its reverb send */
void eng_set_delay_send(int ch, float send01);   /* a track's send into the echo (the punch-in's, at its time) */
void eng_set_echo_level(float g01);               /* what the tracks send into the echo: 0..1 */
void eng_set_verb_level(float g01);               /* what the tracks send into the reverb: 0..1 */
void eng_set_space(float dly_fb, float dly_lp, float dly_hp, float verb_rt, float verb_tone, float verb_hp);   /* the echo's feedback and loop
                                                   low-pass, the reverb's RT60 (0: with its amount) and what is added to its damping */
void eng_track_peaks(float *p);                    /* ENG_NCH peaks since the last call (after level and pan) */
void eng_set_master_split(int on);                 /* 1: eng_render leaves the MASTER pot out (the platform applies eng_master_now() after its USB tap) */
float eng_master_now(void);
void eng_set_master(float gain);                   /* the MASTER pot, 0..1 (applied last) */
void eng_set_stems(int on);                         /* 1: keep each track's voices apart (USB STEMS) */
                                                    /* (c: K S H P; P is its four voices summed) */
const float *eng_stem(int c);                      /* track c, mono, the last eng_render call's frames */
int eng_sync_out(void);                            /* 1: the left channel carries sync pulses */
void eng_set_sync_out(int on);                     /* left: sync pulses, right: drums mono */
void sync_apply(void);   /* SET.sync + headphones -> the engine's sync output */

typedef struct { float out, gr, heat, verb, load_peak, load_avg; int over; float core[2]; float cin; } eng_meter_t;   /* cin: the compressor's ears, mean square */   /* core: each one's own share of the time; cin: what the compressor hears (RMS) */
void eng_meter(eng_meter_t *m);                    /* load since the last call (and the levels, kept) */
void eng_meter_levels(eng_meter_t *m);             /* peak levels since the last call (each frame) */
void eng_note_load(float busy_fraction);           /* the platform reports how long a render took */
void eng_note_cores(float busy_fraction, float half_ticks);   /* ... and the same, to split between the cores:
                                                     * half_ticks, the time one buffer has, in plat_ticks */

/* render n stereo frames as float, -1..1 after the soft clip (before the MASTER gain) */
void eng_render(float *left, float *right, int n);
/* a second core for part of the voices: run hands it fn(arg) (0: do it yourself), wait returns 0 when it is done
 * (-1: it gave up, do it yourself). Never set: one core. */
void eng_set_worker(int (*run)(void (*fn)(uint32_t), uint32_t arg), int (*wait)(void));
int eng_core2(uint32_t *jobs);          /* 0 one core, 1 two (jobs: the second's so far), -1 the second gave up */

/* the sounds the sequencer and the UI expect (factory kit, for an empty start) */
extern const float ENG_FACTORY_KIT[ENG_NTRK][ENG_NSND][ENG_NPARAM];

#endif
