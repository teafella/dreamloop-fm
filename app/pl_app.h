/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: the app's state and its modules. One instance, plain globals: the main loop owns
 * all of it; the audio interrupt only ever sees the engine (pl_engine.c). */
#ifndef PL_APP_H
#define PL_APP_H
#include <stdint.h>
#include "pl_engine.h"
#include "pl_hort.h"
#include "pl_lxr.h"
#include "pl_math.h"

#define STEPS 16                         /* a page of steps (a bar at 1/16): the keys, the screen, the fx lane */
#define NSTEPPG 8
#define MAXSTEPS (STEPS * NSTEPPG)        /* a track's longest */
#define PAGE_LIVE 49                     /* pages past the first the song's tracks may hold, all patterns together */
#define PL_PAGES (2 * PAGE_LIVE)         /* ... and as many again, for undo's copies of them (pl_pages.c) */
#define SLOTS 16
#define NTRK 4
#define TRK_LETTERS "BSMD"              /* the tracks as shown: bass, synth, melody, drum machine */
#define PART_LETTERS "KSHP"             /* D's four parts, each a lane: D-K kick, D-S snare, D-H hat, D-P perc */
#define TRK_PERC 3                       /* P: the track whose four sounds have a lane each */
/* full names, for popups and wherever there is room; the letters (TRK_LETTERS, PART_LETTERS) for the small places */
static __attribute__((noinline, unused)) const char *trk_name(int trk)
{
    static const char *const N[4] = {"Bass", "Synth", "Melody", "Drums"};
    return N[trk & 3];
}
static inline const char *part_name(int snd)
{
    static const char *const N[4] = {"Kick", "Snare", "Hat", "Perc"};
    return N[snd & 3];
}
/* who an LFO is for: 1..4 the tracks, 5..8 the drums */
static inline const char *lfo_name(int n) { return n > 4 ? part_name(n - 5) : trk_name(n - 1); }
/* a sound of a track: D's by drum, B S M (one each) by the track */
static inline const char *snd_name(int trk, int snd) { return trk == TRK_PERC ? part_name(snd) : trk_name(trk); }
/* the sequencer's lanes: K, S, H, then P1..P4. Each has its own steps, length, clock, voice (ENG_NCH of them) and
 * level; the kits, the keys and the mutes stay per track */
#define NLANE (NTRK + 3)
static inline int lane_trk(int l) { return l < TRK_PERC ? l : TRK_PERC; }
PL_FN int lane_of(int trk, int snd) { return trk == TRK_PERC ? TRK_PERC + (snd & 3) : trk; }
/* B, S and M have one sound each (slot 0); only D has four, one to a lane */
static inline int lane_snd(int l) { return l >= TRK_PERC ? l - TRK_PERC : 0; }
static inline const char *lane_name(int lane) { return lane >= TRK_PERC ? part_name(lane - TRK_PERC) : trk_name(lane); }
_Static_assert(NLANE == ENG_NCH, "a voice per lane");
#define NUSER 32
#define NAME_N 12

/* ------------------------------------------------------------ the platform (pl_platform.h) */
/* logical buttons (the FM-1's printed labels) */
enum { B_FX, B_SCL, B_ENV, B_LFO, B_EDIT, B_GLO, B_HOME, B_SAVE, B_ARP, B_SEQ, B_PLAY, B_REC,
       B_OCTDN, B_OCTUP, NBTN };
/* logical encoders */
enum { E_SELECT, E_ALGO, E_PRESETS, E_K1, E_K2, E_K3, E_K4, NENC };
#define NKEYS 27                         /* note keys, 0 = F3 .. 26 = G5 */

typedef struct {
    uint32_t buttons;                    /* bit per B_* (held) */
    uint32_t keys;                       /* bit per note key (held) */
    int16_t enc[NENC];                   /* clicks since the last frame, + = clockwise */
    uint16_t master;                     /* MASTER pot 0..1023 */
    uint8_t battery;                     /* 0..100, 255 unknown */
    uint8_t usb;                         /* a host is connected */
} pl_input_t;

/* LED levels, one per control: 41 = 14 buttons then 27 keys */
enum { LED_OFF, LED_GLOW, LED_MID, LED_BREATH, LED_ON };
#define NLEDS (NBTN + NKEYS)
extern uint8_t pl_leds[NLEDS];

/* ------------------------------------------------------------ steps and patterns */
/* a step, packed into two words: 16 patterns of them and the undo copies have to fit in RAM */
typedef struct {
    int32_t on : 2;                      /* a note is set */
    int32_t vol : 5, len : 5, pit : 7, bnd : 5, bln : 5;   /* 1..8, 1..12, -24..39, -8..8, 1..12 */
    int32_t snd : 3;                     /* 0..3 */
    int32_t dly : 4, pan : 4;            /* nudge -7..7 (eighths of a step: early / late), -4..4 */
    int32_t met : 4, mph : 5;            /* the sub-sequence: met passes long, mph a bit for each that plays */
    int32_t prob : 8;                    /* 10..100 % */
    int32_t rat : 4;                     /* ratchet: 1, 2, 3, 4 or 6 hits inside the step (1.1) */
} step_t;
_Static_assert(sizeof(step_t) == 8, "a step is two words");
extern const int8_t RATCHETS[5];

typedef struct {
    step_t s0[STEPS];                    /* the first page; the others through page_read (pl_pages.c) */
    uint8_t len, div;                    /* 1..128 steps; 1, 2, 4 sixteenths per step, DIV_32: two steps a sixteenth */
    uint8_t pg[NSTEPPG - 1];              /* pages 2..8 in the pool, from 1; 0: empty */
} track_t;
#define DIV_32 0x82                      /* 1/32 (1.4; older firmware loads it as 1/16) */
static inline int trk_div(const track_t *t) { return t->div == 2 || t->div == 4 ? t->div : 1; }  /* sixteenths a step */
static inline int trk_mul(const track_t *t) { return t->div == DIV_32 ? 2 : 1; }                 /* steps a sixteenth */
static inline int trk_note(const track_t *t) { return t->div == DIV_32 ? 32 : 16 / trk_div(t); } /* 1/n */

/* punch-in effects, in the order of the white keys on the FX page */
enum { FX_REP, FX_ROLL, FX_HALF, FX_SKIP,
       FX_REV, FX_TAPE, FX_ECHO, FX_SPEW,
       FX_FILTER, FX_SWEEP, FX_CRUSH, FX_FUZZ,
       FX_RING, FX_FM, FX_PITCH, FX_MORPH, NFX };

typedef struct { uint16_t mask; uint8_t amt[NFX]; } fxstep_t;   /* a recorded lane step: amounts 0..255 */
/* TAPE's brake plays the capture, falling behind by half the brake's time: past 1.16 s it would run off the
 * 0.58 s buffer (a jump back to full speed). Its crank stops at 1.1 s; the amounts keep their meaning below that */
#define ECHO_N 8                          /* ECHO's note values (FXDEF); below the middle: ECHO_MS0 .. ECHO_MS1 ms */
#define ECHO_MS0 10.0f
#define ECHO_MS1 900.0f
static inline float echo_amt(int i) { return 0.5f + ((float)i + 0.5f) / (2.0f * ECHO_N); }   /* note value i */
static inline float fx_amt_max(int k) { return k == FX_TAPE ? (1.1f - 0.1f) / (2.0f - 0.1f) : 1.0f; }

/* a parameter lock: one step's own offset on a value of its sound (or the sound it plays instead) */
#define NLOCK 64                         /* per pattern */
/* at: the low 8 bits of LK_AT(lane, step), 0 with the high bits 0: free. The high 2 bits: pattern_t.lkhi,
 * two a lock, right behind the locks (the engine reads them there) */
typedef struct { uint8_t at, tgt; int8_t val; } plock_t;
#define LK_AT(lane, step) ((uint16_t)((lane) * MAXSTEPS + (step) + 1))
#define LK_SRC 200                       /* tgt: a sound lock, which kind of sound (val as a byte) */
#define LK_NUM 204                       /* tgt 204..207: its number among that kind (high bits in tgt, low in val) */

typedef struct {
    track_t t[NLANE];                    /* by lane */
    fxstep_t fx[STEPS];
    plock_t lk[NLOCK];
    uint8_t lkhi[NLOCK / 4];
} pattern_t;
_Static_assert(sizeof(plock_t) == 3, "locks are three bytes");

/* ------------------------------------------------------------ pages (pl_pages.c) */
PL_FN int trk_len(const track_t *t) { return t->len ? t->len : STEPS; }
static inline int trk_npages(const track_t *t) { return (trk_len(t) + STEPS - 1) / STEPS; }
#define NVAR 96                          /* masked pages: a pool page with some of its steps off */
#define PG_IDS (PL_PAGES + NVAR)         /* what track_t.pg names: pool pages, then masked ones */
const step_t *page_read(const track_t *t, int pg, step_t *buf);   /* 16 steps to read (in buf, or where they lie) */
const step_t *trk_step(const track_t *t, int s);       /* one step to read */
int page_base(int id, unsigned *mask);                 /* the pool page behind a number, and which of its steps */
const step_t *page_data(int base);
int page_ref(int base, unsigned mask);                 /* the number for these steps of a pool page (0: none free) */
int page_load(const step_t *p);                        /* a pool page with these (name it at once) */
step_t *trk_page_w(track_t *t, int pg);                /* ... to write: a track of the song's own */
static inline step_t *trk_step_w(track_t *t, int s) { return &trk_page_w(t, s / STEPS)[s % STEPS]; }
void trk_wipe(track_t *t);                             /* every step off */
void trk_trim(track_t *t);                             /* pages with no note go */
int trk_same(const track_t *a, const track_t *b);
int pages_live(void);                                  /* different pages the song's tracks hold */
int page_new(const track_t *t, int pg);                /* would writing this page take one more? */
void pages_loading(int on);                             /* a song being read: no limit but the pool's */
int trk_page_put(track_t *t, int pg, const step_t *src);   /* a whole page, shared with an equal one; 0: no room */
int page_find(const step_t *p);                        /* a page of the song's that holds these (0: none) */
void pages_tidy(void);                                 /* join equal pages; only with no step held */
int pages_room(int need);                              /* may it hold that many more? (hidden pages given up first) */
/* undo's side: count its entries' pages; give up its oldest entry (0: none left) */
void undo_count_pages(uint8_t *cnt);
int undo_evict(void);
static inline void page_count(const track_t *t, uint8_t *cnt)
{
    int k;
    for (k = 0; k < NSTEPPG - 1; k++) if (t->pg[k] && t->pg[k] <= PG_IDS && cnt[t->pg[k] - 1] < 255) cnt[t->pg[k] - 1]++;
}

/* ------------------------------------------------------------ sounds */
/* x as a whole number of s'ths, rounded (a constant expression: tables keep small whole numbers for the decimals
 * written in their source, and divide by s on use, which gives the very float the decimal is) */
#define QN(x, s) ((double)(x) * (s) + ((x) < 0 ? -0.5 : 0.5))
typedef struct { char name[NAME_N]; float p[ENG_NPARAM]; uint8_t x[ENG_NX]; } sound_t;
typedef struct { int8_t tune, dec, tone, to; } shape_t;        /* -12..12, -8..8, -10..10, 0..3 */

typedef struct { char fam; const char *name; float p[ENG_NPARAM]; } factory_t;
extern const int LAB_NF;
int lab_x(int i, uint8_t *x);            /* the filter and envelope bytes a converted preset carries (1), or none (0) */
factory_t lab_f(int i);                  /* preset i of 0 .. LAB_NF - 1 (a copy: the engine sounds are stored small) */

/* ------------------------------------------------------------ effects table */
typedef struct {
    const char *name, *label;            /* "REPEAT", "LENGTH" */
    uint8_t kind;                        /* 0 list, 1 linear, 2 exponential */
    float lo, hi;
    const float *list; uint8_t nlist;
    const char *const *txt;              /* list values as text */
    const char *unit;                    /* after the number */
    uint8_t bi, sign, dec1;              /* filter: low/high; show the sign; one decimal */
    float def;
    uint16_t eng;                        /* the engine's mask bit, 0 = the sequencer plays it */
} fxdef_t;
extern const fxdef_t FXDEF[NFX];

/* ------------------------------------------------------------ LFOs (1.5): one for all tracks, one per track */
enum { LS_SINE, LS_TRI, LS_RAMP, LS_SQUARE, LS_SH, LS_DRIFT, LS_HIT, LS_STEP, NLSHAPE };   /* STEP: 0, then the depth */
/* 2.2: after the effects the synth's own values (a synth's notes only; older firmware reads them as MORPH) */
enum { SY_MACHINE, SY_COLOR, SY_SUB, SY_NOISE, SY_GLIDE, SY_RESO, SY_FENV, SY_DRIVE, NSYT };
enum { LT_OFF, LT_LEVEL, LT_PITCH, LT_PAN, LT_DELAY, LT_DECAY, LT_TONE, LT_CHANCE, LT_FX, LT_SYN = LT_FX + NFX,
       LT_ENG = LT_SYN + NSYT,               /* an engine's knobs 3..8 (1 and 2 are PITCH and DECAY) */
       LT_CUTOFF = LT_ENG + 6, LT_ATTACK, LT_FDECAY, LT_FTYPE, LT_EQHZ, LT_EQDB,
       LT_DMOD, LT_RATE, LT_AMOUNT, LT_SHAPE, LT_NATK, LT_LXR,   /* (as pl_engine.h's EM_*) */
       LT_DSEND = LT_LXR + LXR_NPARAM, LT_VERB,   /* the lane's sends to the echo and the reverb */
       LT_VCUT, LT_VRES, LT_VDEC, LT_VTYPE, LT_SUS, LT_REL,   /* the common filter and envelope (EM_VCUT..) */
       LT_F2CUT, LT_F2RES, LT_F2TYPE, LT_F2ENV,              /* filter 2 */
       LT_E2ATK, LT_E2DEC, LT_E2DEP, LT_E2DEST,              /* envelope 2 */
       NLTGT };
_Static_assert(NLTGT <= 128, "mtx_t has 7 bits for the target");
_Static_assert(LT_E2DEST - LT_VCUT == EM_E2DEST - EM_VCUT, "filter targets");
_Static_assert(NLTGT <= LK_SRC, "lock targets");
_Static_assert(LT_CUTOFF - LT_SYN + 1 == EM_CUTOFF && LT_LXR - LT_SYN + 1 == EM_LXR, "LFO targets");
#define LFO_DRUM (NTRK + 1)              /* the first drum's own LFO */
#define NLFO (LFO_DRUM + 4)              /* 0: all tracks; 1..4: B S M D; 5..8: D's kick, snare, hat, perc */
#define NLRATE 8                         /* 1/16 1/8 1/4 1/2 1 2 4 8 bars, always on the tempo */
#define NLFOSET 2                        /* LFOs on each: n, n + NLFO (LFO 2) */
#define NLFOS (NLFO * NLFOSET)
#define LFO_OF(n) ((n) % NLFO)           /* which one of them: all, a track, a drum */
typedef struct { uint8_t shape, rate, tgt; int8_t dep; } lfo_t;   /* tgt LT_*; dep -100..100 */
/* the matrix: a lane's modulation sources aimed at its sound, one clip's (the LFO page's third page). Each note
 * reads the sources once and moves the targets, as an LFO on a value of the sound does. tgt 0: the slot is free */
#define NMTX 6
enum { MS_LFO1, MS_LFO2, MS_VEL, MS_NOTE, MS_RAND, NMS };   /* its lane's own LFO 1 and 2, velocity, pitch, a dice roll */
/* 2 bytes a slot (the pool is tight): tgt LT_* in 7 bits, src in 3, the amount in 6 as a two's complement -31..31 steps of 3.2 % */
typedef struct { uint16_t tgt : 7, src : 3, amt : 6; } mtx_t;
_Static_assert(sizeof(mtx_t) == 2, "the matrix is two bytes a slot");
static inline int mtx_raw(const mtx_t *x) { return (int)(x->amt ^ 32u) - 32; }              /* -31..31 */
static inline int mtx_pct(const mtx_t *x) { return mtx_raw(x) * 100 / 31; }                  /* -100..100 */
static inline void mtx_set_raw(mtx_t *x, int v) { x->amt = (unsigned)(v < -31 ? -31 : v > 31 ? 31 : v) & 63u; }

/* ------------------------------------------------------------ the song state (saved) */
typedef struct {
    uint8_t vol, comp, drive, verb;      /* 0..100; verb 101..200: SPACE 1..100 (older firmware: ROOM 100) */
    uint8_t width, stz;                  /* the master's: width 0..200 (100 as it is, 0 mono), Stereoize 0..100 */
    uint8_t scale;                       /* 0 auto (from the notes), else 1 + mode * 12 + root */
    uint8_t bmono;                       /* bass mono: 0 off, else 1..48 (bm_hz) */
} mix_t;

typedef struct {                         /* the DELAY and REVERB pages (song-wide) */
    uint8_t dfb, dtone;                  /* the delay: feedback 0..95 %, tone 0..100 (50 middle) */
    uint8_t vdec, vtone;                 /* the reverb: decay 0 AUTO (with its amount) or 1..100, tone 0..100 */
    uint8_t damt;                        /* the delay: how much of the sends reaches it, 0..100 */
    uint8_t vsend;                        /* the reverb: how much of the sends reaches it, 0..100 */
} space_t;
#define DFB_MAX 95
typedef struct {                         /* the COMPRESSOR page (song-wide; the COMP knob is mix.comp). All 0: as it comes */
    int8_t atk, rel;                     /* knob positions from COMP_ATK_DEF, COMP_REL_DEF */
    int8_t gain;                         /* dB after it: -35..35 */
} comp_t;
#define MFX_NDIST 9                        /* DIST's types 1..9, 0 off */
#define MFX_DEF {{0, 64, 127, 64}, {0, 40, 64, 64}, {0, 30, 80, 80}}   /* as they come: all off */
#define COMP_ATK_DEF 30                  /* 1 ms a dB */
#define COMP_REL_DEF 30                  /* 8 ms a dB */
/* the knobs as the MSCL's, 1..100: attack 0.15 ms .. 0.1 s a dB, release 0.6 ms .. 4 s a dB */
static inline float comp_atk_ms(int v) { return 0.15f * pl_exp2f((float)(v - 1) * (9.381f / 99.0f)); }
static inline float comp_rel_ms(int v) { return 0.6f * pl_exp2f((float)(v - 1) * (12.703f / 99.0f)); }
static const space_t SPACE_DEF = {55, 50, 0, 50, 100, 100};            /* as the effects sounded before they had pages */
static inline float verb_rt(int dec, int space)   /* ROOM 0.3 .. 6 s, SPACE 2 .. 25 s */
{
    return (space ? 2.0f : 0.3f) * pl_exp2f((space ? 3.6438562f : 4.3219281f) * (float)(dec - 1) / 99.0f);
}

typedef struct {                         /* 1.3: a track's place in the mix (song-wide) */
    uint8_t lev;                         /* 0..100, 100 = as before */
    int8_t pan;                          /* -8..8 */
    uint8_t drive, verb;                 /* 0..100: its own drive, its reverb send (100 = as before) */
    uint8_t floor;                       /* the drive set on the MIX page: ALGORITHM goes no lower */
    uint8_t dly;                         /* 0..100: its delay send (the echo) */
    uint8_t width, stz;                  /* 0..200 (100 as it is, 0 mono); Stereoize 0..100 */
} tmix_t;

typedef struct {                         /* a pattern's mix */
    tmix_t tmix[NTRK];                   /* the track mixer (MIX, a track key held; ALGORITHM) */
    tmix_t pmix[4];                      /* P1..P4 on top of P's own (MIX, a number key held) */
    uint8_t slide[NLANE];                /* 0..100: each lane's slide (portamento) */
    uint8_t swing;                       /* 50 straight .. 75: every second 16th comes late */
} pmix_t;

/* song mode: a list of rows, played top to bottom and round again. A row says which variation (the row of clips,
 * 0..15) each of the seven parts plays, four bits a part */
#define SONG_MAX 99
#define SONG_REP_MAX 16
typedef struct {
    uint8_t v[(NLANE + 1) / 2];          /* by lane: row_clip */
    uint8_t rep;                         /* 1..SONG_REP_MAX */
    uint8_t mute;                        /* bits 0..3: B S M D muted; bits 4..7: D's drums */
} songrow_t;
PL_FN int row_clip(const songrow_t *r, int l) { return (r->v[l >> 1] >> ((l & 1) * 4)) & 15; }
static inline void row_set_clip(songrow_t *r, int l, int n)
{
    r->v[l >> 1] = (uint8_t)((r->v[l >> 1] & (0xF0 >> ((l & 1) * 4))) | (n << ((l & 1) * 4)));
}
static inline void row_set_all(songrow_t *r, int n) { int l; for (l = 0; l < NLANE; l++) row_set_clip(r, l, n); }
#define NSCALES 9                        /* major, minor, dorian, phrygian, lydian, mixolydian, harmonic minor, pentatonics */
typedef struct { uint8_t n; songrow_t row[SONG_MAX]; } songlist_t;   /* n >= 1 */

typedef struct {
    pattern_t pat[SLOTS];
    songlist_t list;
    uint8_t song_on;
    uint8_t bpm;
    float fxamt[NFX];                    /* crank positions 0..1 (TAPE: up to fx_amt_max) */
    mix_t mix;
    space_t space;
    comp_t comp;
    uint8_t mfx[3][4];                   /* DIST (type, amount, mix, level), CHORUS and PHASER (mix, rate, depth, feedback): 0..127 (pl_mfx.c) */
    /* 1.1: every pattern has its own kit; kown[n]: pattern n has one (else it takes the kit in use
     * the first time it plays or is shown) */
    shape_t shape[SLOTS][NTRK][4];
    sound_t kit[SLOTS][NTRK][4];
    uint8_t kown[SLOTS];
    lfo_t lfo[SLOTS][NLFOS];             /* 1.5: the LFOs; every pattern its own */
    mtx_t mtx[SLOTS][NLANE][NMTX];       /* the matrix of each clip (a pattern's row, a lane) */
    pmix_t mx[SLOTS];                    /* every pattern its own mix */
} song_t;

/* ---- clips: a clip is one part's share of a pattern slot (a "row"): its steps and locks, its sound, its mix and
 * LFOs. Every part (lane) plays the clip of a row of its own. Q.cur_slot is the row last launched whole (in song
 * mode the kick's): the punch-in lane, swing and the all-tracks LFOs on the master effects follow it */
typedef struct {
    uint8_t row[NLANE];                  /* by lane: the row whose clip it plays */
    int8_t next[NLANE];                  /* ... takes over when that one has played out (-1 none) */
    uint32_t start[NLANE];               /* ... the tick it came in */
    uint32_t ring[16];                   /* the rows of the last scheduled ticks (seq_t.ring_t), four bits a lane */
    uint8_t cursor, part;                /* CLIPS: the row the part keys launch from; SONG: the part picked */
    uint8_t stop;                        /* lanes to stop when their clip has played out, a bit each */
} clips_t;
extern clips_t CL;
/* (TRK, KIT and their like are calls: written out at each of their many uses they cost the flash that is short) */
songrow_t *song_row(int i);
track_t *lane_track(int l);
#define TRK(l) (*lane_track(l))                      /* the lane's track, in the clip it plays */
pmix_t *lane_mx(int l);
#define LMX(l) (*lane_mx(l))                         /* ... its mix */
#define MX (S.mx[Q.cur_slot])
#define CUR_LFO (S.lfo[Q.cur_slot])

/* the kit: each part's sound is its clip's */
#define KIT_ROW(ch, snd) (CL.row[lane_of((ch), (snd))])
sound_t *kit_at(int ch, int snd);
#define KIT(ch, snd) (*kit_at((ch), (snd)))
shape_t *part_shape(int ch, int snd);
#define SHAPE(ch, snd) (*part_shape((ch), (snd)))

typedef struct {                         /* a channel's runtime */
    uint8_t mute;
    uint8_t smute;                       /* sounds muted, bit n = sound n + 1: their steps stay quiet (P only) */
    int pos, loop, shown, apos;
    step_t last;                         /* the next note: values a new step gets */
} chan_t;

#define PL_NPAL 7                        /* colour palettes, each plain and inverted (pl_platform.h has the colours) */

typedef struct {                         /* settings (saved with the user sounds) */
    uint8_t palette, invert, leds, sync, swing_view, rnd_style, rnd_density, lib_open;
    uint8_t screen_safe;                 /* 1: the panel at 12 MHz (C held at power-on toggles it) */
    uint8_t usb_only;                    /* 1: the device's own output is silent while a computer records over USB */
    uint8_t quant;                       /* CLIPS: when a launched clip comes in: 0 at once, 1 beat, 2 half bar, 3 bar, 4 two bars, 5 four bars, 6 where the clip has played out */
    uint8_t notes_ch;                    /* notes in (MIDI IN jack, USB from a computer): 0 off, else the channel 1..16 */
} settings_t;

extern song_t S;                         /* the working song */
extern chan_t CH[NLANE];                 /* mute, smute, last: by track (0..3); pos, loop, shown, apos: by lane */
static inline int snd_muted(int ch, int snd) { return (CH[ch].smute >> (snd & 3)) & 1; }
extern settings_t SET;
/* the Sync knob's order on the screen: OFF, MIDI IN, PULSE, BT OUT, BT IN (SET.sync: 0 off, 1 pulse, 3 MIDI IN, 4 BT OUT, 5 BT IN) */
static const uint8_t SYNC_ORDER[5] = {0, 3, 1, 4, 5};
static inline int sync_pos(int s) { int i; for (i = 0; i < 5; i++) if (SYNC_ORDER[i] == s) return i; return 0; }
extern sound_t USER[NUSER];
extern uint8_t user_used[NUSER];

/* ------------------------------------------------------------ the sequencer (pl_seq.c) */
typedef struct {
    int playing;
    int cur;                             /* track 0..3 */
    int drums_all;                       /* on D: all four drums picked (the D key), not one (a drum key) */
    int cur_slot;                        /* pattern 0..15 */
    int queued;                          /* -1 none */
    int song_pos;                        /* the playing row, 1-based (not started: the row before the next) */
    int run_from;
    uint32_t tick_count;
    uint32_t pat_tick;                   /* when the pattern playing last started from the top (pattern_bars) */
    uint32_t next_sample;
    float frac;
    uint32_t look;                       /* samples ahead */
    uint8_t brk;                         /* a break at the bar line to save: BRK_* */
    uint32_t brk_at;                     /* ... the bar line's sample time */
    uint32_t beat_at;
    int bar_shown;                       /* 0..15, the bar position of the last scheduled step */
    int hold_mode, hold_start;
    /* punch-in */
    uint8_t fx_live[NFX];                /* held now */
    uint8_t fx_on[NFX];                  /* what the sequencer plays at this step */
    float fx_use[NFX];
    uint16_t live_bits, shown_bits;
    int focus_fx;                        /* the effect the knobs bend, -1 */
    int rec_arm, erasing;
    int lane_pop[STEPS];
    /* step animation and hit times */
    uint32_t hit_at[NLANE][STEPS];
    int slot_pop;
    int capture;
    int sync_silent;
    int song_play;                       /* which time through the row, from 1 (0: not started) */
    int live_skip[NLANE];                 /* live recording put a note on this tick: not twice (-1) */
    /* the last scheduled ticks, for live recording: when they sound, which pattern, each track's step */
    uint32_t ring_t[16];
    int8_t ring_slot[16], ring_pos[16][NLANE];
    int ring_head;
    /* evolve (the RANDOM page's generative mode): live variations over the pattern, never saved unless kept */
    int ev_amt;                          /* 0 off .. 100 */
    int ev_every;                        /* 0..3: a new variation every 1, 2, 4, 8 bars */
    int ev_face;                         /* the die in the header, 1..6 */
    int ev_fill;                         /* this bar is a fill */
    int ev_slot;                         /* the pattern the variation belongs to */
    struct { int8_t op, arg; } ev[NLANE][STEPS];
    int ev_sub, ev_tonic;                /* this bar's turnaround (1 tritone, 2 Coltrane); the key's tonic, 0..11 from C */
} seq_t;
extern seq_t Q;
/* the lane on screen: the track picked, on P the lane of its picked sound */
PL_FN int cur_lane(void) { return lane_of(Q.cur, CH[TRK_PERC].last.snd); }
static inline int trk_lane(int trk) { return lane_of(trk, CH[TRK_PERC].last.snd); }   /* any track's, as shown */
PL_FN int all_drums(void) { return Q.cur == TRK_PERC && Q.drums_all; }
static inline int lane_picked(int l) { return all_drums() ? l >= TRK_PERC : l == cur_lane(); }
lfo_t *lfo_cur(int n);                   /* LFO n of the clip it is for, as shown and edited */
mtx_t *mtx_at(int lane, int i);          /* slot i of the matrix of the clip the lane plays */
int mtx_lane(int n);                     /* the lane the LFO page's pick n (0, B S M D, a drum) means for the matrix */
int mtx_tgt_next(int lane, int t, int dir);   /* the TARGET knob's walk: -1 at the ends */
int mtx_lane_any(int lane);              /* is a slot of it aimed at something */
void d_spread(int lfo);                  /* D as a whole (its mix, or lfo: its LFOs): to the rows of all four drum clips */
void clips_reset(int row);               /* every part on that row, nothing queued */
void clip_set(int lane, int row);        /* now */
int lane_muted(int lane);               /* stopped is muted: a part not playing a clip */
void clip_unmute(int lane, int row);    /* a launch by hand: a stopped part a few steps late still joins this bar */
void clip_mute(int lane);               /* at once; again: back, from the next bar (or clip_unmute's late join) */
void clip_stop(int lane);               /* at its clip's end (stopped: at once) */
void clip_launch(int lane, int row);     /* playing: once the clip in play has played out; stopped: now */
void row_launch(int row);                /* all seven */
int clips_pending(void);                 /* lanes still to switch */
uint32_t clips_key(void);                /* the rows in play, four bits a lane */
int clip_has_notes(int row, int lane);
void clip_clear(int row, int lane);      /* its steps and locks */
int clip_lane_move(int dst, int dl, int src, int sl);   /* a clip's sound and the rest but its notes, to another part's clip */
void clip_follow(int la, int ra, int lb, int rb);   /* two clips changed places: the parts playing them go with them */
int clip_copy(int dst, int src, int lane);   /* the whole clip; 0: no room for its locks */
/* a clip on its own, for undo */
typedef struct {
    track_t t;
    plock_t lk[NLOCK];                   /* the row's table (only this lane's locks are taken back) */
    uint8_t lkhi[NLOCK / 4];
    sound_t v;
    shape_t sh;
    tmix_t m;
    uint8_t slide, row, kown;
    lfo_t lfo[NLFOSET];
    mtx_t mtx[NMTX];
} clip_t;
void clip_pack(clip_t *c, int row, int lane);
void clip_unpack(const clip_t *c, int lane);     /* back into c->row */
void undo_drums_or_track(void);          /* before an edit of the picked lanes */
static inline int lane_silent(int l) { return CH[lane_trk(l)].mute || (l >= TRK_PERC && snd_muted(TRK_PERC, l - TRK_PERC)); }
void one_sound(int slot);                 /* B S M: the sound each played goes to its slot 1 (old songs) */
void p_split(pattern_t *p);              /* the notes on P1's lane go to the lanes of their sounds (old songs) */

void seq_init(void);
void seq_start(void);
void seq_stop(void);
void seq_toggle(void);
void seq_schedule(uint32_t extra);       /* call often: schedules notes up to Q.look ahead */
/* BRK_ASKED: play to the bar line; BRK_HELD: nothing more is scheduled; BRK_FLASH: that time has come, the
 * output is muted and the flash may be erased (seq_resume goes on from the same step) */
enum { BRK_NONE, BRK_ASKED, BRK_HELD, BRK_FLASH };
void seq_resume(void);
extern uint32_t seq_stop_at;             /* stop the sequencer at this 16th (the browser's WAV), 0 never */
void seq_apply_fx(void);                 /* live / recorded fx to the engine, every frame */
float seq_step_samples(void);
/* an outside MIDI clock (Sync FOLLOW, BT FOLLOW; the platform's main loop hands in F8 FA FB FC with their time) */
void seq_clock_in(uint8_t st, uint32_t at);
void seq_clock_locate(uint32_t step);             /* Song Position Pointer: where the next start or continue is */
int seq_following(void);
float seq_ext_bpm(void);                 /* the followed tempo, 0 while no clock comes */
void seq_trigger(int ch, const step_t *st, uint32_t when, float vm);
#define SEQ_NO_PIT (-128)
#define PIT_LO (-24)                     /* a step's note, semitones (2.2: up to +39, what its 6 bits hold) */
#define PIT_HI 39
#define KEYS_RANGE 60                    /* the keyboard: five octaves either way (OCT -3..+3) */
void seq_hit_hold(int on);               /* the next audition's note is held until seq_release */
int seq_release(int ch, int snd);        /* 1: it set a recorded note's length */
void seq_hit_pit(int p);                /* the next audition / live note at this pitch (the keyboard) */
void seq_audition(int ch, int snd);
void seq_hit_vol(int v);                 /* the next pad hits at volume v 1..8 (0: the track's own) */
int seq_live_pad(int ch);                /* REC: a pad lands on the nearest step of its track; 1 = placed */
void seq_enter_slot(int n, int before);  /* pattern n comes up: a pattern without a kit takes before's */
uint32_t seq_swing_of(uint32_t tick);    /* how late that tick plays, samples */
float fx_value(int k);                   /* held: live position, else recorded or live */
float fx_value_of(int k, float a);
int fx_list_index(int k, float a);
void echo_turn(int d);                   /* the DELAY page's TIME: a note value a click, or free time */
void fx_text(int k, char *buf, int cap);
int fx_bend(int k, float delta);         /* move an effect's macro; 1 = a list value changed */
uint16_t fx_engine_mask(uint16_t bits);

/* steps */
int row_bars(const songrow_t *r);        /* the bars the longest clip of a song row takes; 1 unless one is past 16 steps */
int clips_bars(void);                    /* ... of the clips playing */
step_t step_default(int ch);
#define BM_N 49                          /* bass mono: 0 off, 1..48 a smooth run of crossovers, 40 to 300 Hz, an even ratio apart */
int bm_hz(int v);                        /* the crossover for a bmono value, Hz (0: off) */
void step_place(int idx);                /* a note from CH[cur].last */
void step_put(int idx, int sound);       /* the same; sound 0: nothing is heard */
#define NSUBS 21                         /* ALL, then every pattern of 2, 3 and 4 passes that is not a shorter one */
int cond_index(const step_t *st);        /* 0..NSUBS-1 in SUBS */
void cond_set(step_t *st, int c);
extern const int8_t SUBS[NSUBS][2];      /* {length, mask}: bit 0 the first pass */
/* does the step sound on this pass of its lane? */
static inline int sub_plays(const step_t *st, int loop) { return st->met <= 1 || ((st->mph >> (loop % st->met)) & 1); }
void sub_text(const step_t *st, char *s); /* "*--*" (s: 5 bytes), "" when it plays every pass */

/* sounds */
int mix_verb(void);                     /* the reverb, -100 (SPACE) .. 100 (ROOM) */
void kit_send(int ch, int snd);          /* a sound of the pattern in use to the engine */
void kit_send_slot(int n);               /* pattern n's kit */
void kit_send_all(void);                 /* every pattern's kit */
void kit_default(void);
sound_t lab_factory(int n);
#define LAB_TONE 4                       /* the synth voices' family (T, 2.2) */
int lab_first(int fam);                  /* first factory sound of a family 0..3, LAB_TONE */
int lab_home(int ch, int snd);           /* a slot's factory sound: on D by the drum (kick snare hat perc) */
int lab_family(char f);
void lab_changed(int ch, int snd);       /* a value moved: mark, send, audition */
void lab_dice(int ch, int snd, int strength);   /* 1 nudge, 2 mix, 3 wild */
void lab_roll(int ch, int snd);                  /* any preset of the slot's role (the kit dice, ENV's third tap) */
/* what a sound is for: the drums by their family (LXR by its kit voice), the synths by the line they suit */
enum { ROLE_KICK, ROLE_SNARE, ROLE_HAT, ROLE_PERC, ROLE_BASS, ROLE_SYNTH, ROLE_MELODY, NROLE };
int lab_role(const sound_t *v);                  /* -1: none (saved by you, or made by the dice) */
const char *lab_role_name(int role);
void lab_source(const sound_t *v, char *buf, int cap);   /* where it comes from: CLASSIC, ANALOG K808, LXR KIT ... */
void lab_revert(int ch, int snd);
int lab_store_user(int ch, int snd, int slot);  /* -1: no free slot */
int lab_jump(int ch, int snd, int kind, int dir);   /* the presets popup's KNOB 3 (kind 0: the next role) and 4 (1: the next source: classic, an engine, LXR) */
int lab_browse(int ch, int snd, int dir);       /* PRESETS: next / previous sound; returns the list index */
void lab_browse_name(int ch, int snd, char *buf, int cap);
int lab_browse_tag(int ch, int snd, char *tag, int cap);

/* the sound lab's 18 values */
typedef struct {
    uint8_t k;                           /* index in sound_t.p */
    const char *name, *info;
    const char *const *list; uint8_t nlist;
    float lo, hi, mul, add; uint8_t zero;
    uint8_t fmt;                         /* 0 hz, 1 ms, 2 pct, 3 semitones, 4 db, 5 one decimal, 6 list, 7 note,
                                            8 signed, one decimal */
    const void *alt;                     /* per mod mode (rate, amount) */
} labp_t;
extern const labp_t LABP[ENG_NPARAM], LABP_S[ENG_NPARAM];   /* a drum's, a synth's (2.2) */
extern const uint8_t LAB_COLS[3][4], LAB_COLS_S[3][4];       /* the edit grid: 255 = empty */
extern const char *const LAB_COLNAME[3], *const LAB_COLNAME_S[3];
PL_FN int lab_synth(const float *p) { return p[0] > 2.5f && p[0] < 3.5f; }   /* a synth voice (2.2) */
PL_FN int lab_engine(const float *p) { return p[0] > 3.5f && p[0] < 4.5f; }   /* an engine voice (pl_hort.h) */
PL_FN int lab_lxr(const float *p) { return p[0] > 5.5f; }       /* an LXR voice (pl_lxr.h) */
PL_FN int lab_model(const float *p) { return pl_clampi((int)(p[1] + 0.5f), 0, HORT_NMODEL - 1); }
/* a Plaits engine: its index (0..23), -1 for any other sound (WAVE is after them) */
PL_FN int lab_plaits(const float *p) { return lab_engine(p) && lab_model(p) >= HORT_PLAITS && lab_model(p) < HORT_WTAB ? lab_model(p) - HORT_PLAITS : -1; }
/* Plaits' CHORD, STRMCH and CHIP: which of its eleven chords HARM (p[4]) picks (chord_bank.cc's order), -1 for any
 * other sound. The one rule for the name shown, the notes rolled and evolved, and what sounds (pl_plaits.cpp) */
static inline int lab_chord(const float *p)
{
    const int e = lab_plaits(p);
    return e == 6 || e == 22 || e == 23 ? pl_clampi((int)(p[4] * (11.22f / 127.0f)), 0, 10) : -1;
}
/* its steps are notes (a synth, the ACID engine): dice and humanize leave their pitch alone */
/* what VOICE (knob 1) shows: 0 sine, 1 tri, 2 saw, 3 synth, the engines' categories (HCAT_*), last LXR */
static inline int lab_voice(const float *p)
{
    if (lab_lxr(p)) return 4 + HORT_NCAT;
    return lab_engine(p) ? 4 + hort_cat(lab_model(p)) : lab_synth(p) ? 3 : pl_clampi((int)(p[0] + 0.5f), 0, 2);
}
#define NVOICES (5 + HORT_NCAT)
static inline int lab_tonal(const float *p) { return lab_synth(p) || (lab_engine(p) && lab_model(p) == HORT_ACID); }
const labp_t *lab_row(const float *p, int k);          /* value k of this sound's kind (main loop only) */
int lab_ncols(int ch, int snd);                        /* the edit grid's columns: 5, an engine 3 or 4 */
static inline const labp_t *lab_rows(const float *p) { return lab_synth(p) ? LABP_S : LABP; }
int lab_col(int ch, int snd, int col, int i);          /* the value in that place of the edit grid, 255 empty */
const char *lab_colname(int ch, int snd, int col);
const char *lab_rowname(int ch, int snd, int k);
void lab_set(int ch, int snd, int k, int d);
void lab_peek(int ch, int snd, const float *p);   /* show this sound in place of the slot's (0: the slot's again) */
enum { LKT_NONE = -1, LKT_PIT = -2, LKT_LEN = -3, LKT_VOL = -4, LKT_PAN = -5, LKT_VOICE = -6, LKT_MODEL = -7 };
int lab_lock_target(const float *p, int k);
int lab_lock_choices(const float *p, int k, int *at, const char *const **names);
int lab_ref(int idx, int *src, int *num);        /* a place in the preset list by what it is ... */
int lab_ref_find(int src, int num);              /* ... and back (-1: not in this build) */
void lab_list_params(int idx, float *p, uint8_t *x);
/* the Filter and ADSR pages: the same eight controls on every sound */
enum { EV_CUT, EV_RES, EV_TYPE, EV_ENV, EV_ATK, EV_DEC, EV_SUS, EV_REL, EV_CUT2, EV_RES2, EV_TYPE2, EV_ENV2, EV_E2ATK, EV_E2DEC, EV_E2DEP, EV_E2DEST };
typedef struct { uint8_t type; float hz, res, oct, atk, dec, sus, rel; } envview_t;   /* type low band high bell comb form-u o a e i off */
void snd_convert(sound_t *v);                    /* a synth from before the common envelope */
void env_view(const sound_t *v, envview_t *o);
void env_view2(const sound_t *v, envview_t *o);   /* filter 2 (a classic drum: its noise filter) */
const char *env_label(const sound_t *v, int e);
void env_text(const sound_t *v, int e, char *buf, int cap);
float env_frac(const sound_t *v, int e, int *bipolar);
void env_set(int ch, int snd, int e, int d);
int env_target(const float *p, int e);
int env_f2type_at(const sound_t *v);
void env_view_e2(const sound_t *v, envview_t *o);   /* envelope 2's shape */
int env_e2_idle(const sound_t *v);                  /* does it go to something that is off? 1 a filter, 2 the eq */
int env_ftype_at(const sound_t *v);
void lab_list_name(int idx, char *buf, int cap);
int lab_lock_marks(int ch, int snd, int ref, int how);   /* did a sound lock change the voice (1), the model (2)? */
int lab_lock_walk(int ch, int snd, int cur, int how, int dir);
void lab_text(int ch, int snd, int k, char *buf, int cap);
float lab_frac(int ch, int snd, int k, int *bipolar);

/* shape (tune, decay, tone, morph target) */
void shape_adjust(int ch, int snd, int row, int d);
void shape_text(int ch, int snd, int row, char *buf, int cap);

/* the randomizer */
typedef struct { const char *name; } style_info_t;
extern const int NSTYLES;
const char *style_name(int i);
void rnd_track(int ch);
void rnd_kit(void);                      /* a fresh kit: drums on D's parts, synths on B S M */
void rnd_new_cuts(void);
/* evolve: the bar line (from the sequencer), the step a track plays now (the pattern's, varied), keep */
void ev_bar(uint32_t bar);
const step_t *ev_step(int ch, const track_t *tr, int play, int len);
int ev_save_new(void);                  /* the variation into the next empty pattern: its slot, -1 none, -2 no room */
int ev_keep(void);                       /* the variation into the pattern; 1 = there was one */
int ev_any(void);                 /* a roll of everything: new hard edits shared by all tracks */

/* undo */
enum { U_NONE, U_TRACK, U_PATTERN, U_SOUND, U_SONG, U_LANE, U_CLIPS };   /* U_CLIPS: a = the lanes, their clips */
#define ALL_LANES ((1 << NLANE) - 1)
#define DRUM_LANES (0xF << TRK_PERC)
void undo_touch(int kind, int a, int b); /* before an edit of that target */
const track_t *undo_track_base(int slot, int trk);
const track_t *undo_clips_base(int mask, int lane);
void undo_break(void);                   /* the next touch starts a step of its own */   /* the copy before the run of edits on it still going, or 0 */
void undo_tick(void);                    /* every frame: settle what changed */
int undo_undo(char *label, int cap);
int undo_redo(char *label, int cap);
void undo_reset(void);

/* patterns, song */
int pattern_has_notes(int slot);
void pattern_clear(int slot);
void pattern_copy(int dst, int src);    /* (its pages are shared until one is edited) */
void track_clear(int slot, int ch);
void song_new(void);                     /* an empty song: demo pattern in 1 */
void song_mutes(int row);                /* the row's mutes to the tracks */
int song_row_playing(void);              /* the row sounding now, -1 none */
void song_row_insert(int row);           /* a copy of this row below it */
void song_row_delete(int row);           /* (the last one stays) */
void mix_send(void);
void lfo_default(void);                  /* every LFO off: sine, a bar, depth 50 */
int lfo_any(void);                       /* an LFO aims at something */
int lfo_of_lane(int lane);
int lfo_tgt_next(int n, int t, int dir); /* the next one offered after t, in the list's order (-1: none) */
int lfo_tgt_pos(int t);                  /* t's place in that order */
int lfo_tgt_shown(int n, int t);        /* ... and offered now (the synth's values: only with a synth on the track) */
int lfo_tgt_ok(int n, int t);            /* LFO n may aim at t (a track's own: what one track can do) */                /* 1 an LFO plays on this track (its own or the one for all) */
int lk_get(int slot, int lane, int step, int tgt);   /* a step's lock on tgt, 0: none */
int lk_set(int slot, int lane, int step, int tgt, int val);   /* 0 removes; -1: no room */
int lk_any(int slot, int lane, int step);
int lk_at(int slot, int i);             /* lock i's LK_AT, 0 free */
void lk_put(int slot, int i, int at);
void lk_clear_step(int slot, int lane, int step);
void lk_clear_lane(int slot, int lane);
void lk_copy_step(int slot, int lane, int from, int to);   /* its locks on another step of the lane */
void lk_move(int slot, int from, int dst, int to, int step);
void lk_double(int slot, int lane, int n);   /* the locks of steps 0..n-1 again at n */
void lk_gc(int slot);                        /* locks of steps with no note go */
int lk_sound(int slot, int lane, int step);  /* a step's sound lock: its place in the preset list, -1 none */
int lk_set_sound(int slot, int lane, int step, int idx);   /* idx -1: its own sound again */
void seq_lock_step(int step);                /* the step the next seq_trigger plays (-1: from the pointer) */
uint32_t rnd_key_of(void);                   /* the playing clips' key as 12 bits, 0: nothing to tell it from */
int rnd_note(const float *p, int tune, int pit);   /* the MIDI note sound p (tuned by tune) plays at step pitch pit */
int rnd_key_step(const float *p, int tune, uint32_t key, int pit, int dir);   /* the next note up or down that fits it */
int rnd_chord_step(const float *p, int tune, uint32_t key, int pit, int at, int dir);   /* ... chord 0..10 */
int rnd_key_snap(int lane, int pit, int off);   /* a note moved by off semitones, kept in the pattern's key */
int rnd_chord_snap(int lane, int pit, int want);   /* the chord (knob 0..127) nearest want that stays in key; -1: none */
uint32_t seq_lfo_zero(int n);          /* the step LFO n counts from: the bar its track or drum was last unmuted in */
float lfo_wave(int n, float pos);        /* LFO n's wave at pos (steps since the start), -1..1 */
float seq_pos_now(void);                 /* where the music is now, in steps; -1 stopped */
extern const uint8_t LFO_RATE[NLRATE];   /* a cycle, in steps */
void tmix_default(void);                 /* every pattern: full level, centre, no drive, full send, straight */

/* persistence (pl_store.c) */
int store_song_size(void);
int store_song_encode(uint8_t *buf, int cap);
int store_song_decode(const uint8_t *buf, int n);
int store_snap(void);                    /* the song encoded for the viewer page: its length (<0: none) */
const uint8_t *store_snap_bytes(void);
int store_slot_raw(int slot);            /* library slot 1..16 into the blob as it lies: its length, 0 empty, <0 bad */
int store_user_raw(void);                /* the user sounds and settings into the blob: its length */
uint8_t *store_upload(void);             /* the blob to fill from the viewer page (no autosave until _end) */
void store_upload_end(void);
int store_blob_max(void);
int store_user_encode(uint8_t *buf, int cap);
int store_user_decode(const uint8_t *buf, int n);

/* misc */
extern pl_rng_t RNG;
extern uint32_t frame;                   /* UI frames since boot */
extern uint32_t now_ms;
void toast(const char *msg);
void toastf(const char *fmt, ...);       /* g_fmt and toast in one */

#endif
