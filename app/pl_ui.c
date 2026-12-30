/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: the FM-1 interface. PlayLoop's d-pad, A, B and crank become the FM-1's controls:
 *   16 white keys     the 16 steps of the selected track (tap: note on / off; hold + knob: edit)
 *   black keys        B S M D (select, audition, live record), D's drums 1-4, MUTE, CLEAR, UNDO
 *   KNOB 1-4          the four values of the page
 *   page buttons      HOME step, SCL pitch, LFO groove (again: track), ENV sound, EDIT synth, ARP random,
 *                     FX punch-in, GLO mix / setup, SEQ patterns / song, SAVE library
 *   FX held + keys    the 16 punch-in effects, from any page
 *   SELECT            tempo         ALGORITHM   level, then drive      PRESETS   the sound
 *   OCT- / OCT+       previous / next page; both together: help; both held 5 s: update mode */
#include "pl_ui.h"
#include "pl_sync.h"
#include "pl_gfx.h"
#include "pl_port.h"

ui_t U;
uint8_t pl_leds[NLEDS];
uint32_t frame, now_ms;

const uint8_t WHITE_KEY[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
const uint8_t BLACK_KEY[NBK] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};

static pl_input_t prev;
static uint32_t key_at[NKEYS], btn_at[NBTN];
static uint8_t key_used[NKEYS], key_had[NKEYS], btn_used[NBTN];
static uint8_t edit_held;                            /* EDIT is down: the knobs pick the edit page */
static void kit_ask_all(int src);
static void keys_octave(int d);
static void length_double(int up);
static int8_t keys_on PL_POOL, keys_oct PL_POOL, keys_last PL_POOL;   /* the keyboard (see keys_toggle_to) */
static int8_t pad_held_ch PL_POOL, pad_held_snd PL_POOL;               /* 1 + the track whose black key holds its preview, 0 none */
static int8_t keys_held_ch PL_POOL, keys_held_snd PL_POOL;            /* 1 + the track of the last key's held note, 0 none */
static int white_of[NKEYS], black_of[NKEYS];     /* note key -> white index / black index, -1 */
static uint32_t both_at;                         /* OCT- and OCT+ both down since */
static int rec;                                  /* REC armed */
static uint32_t undo_at;

#define NAV_HOLD_MS 400u
#define HOLD_MS 600u
#define TAP_MS 450u

static const char *const PAGE_NAMES[NPAGES] = {
    "STEP", "TRACKS", "FILTER 1", "ENV 1", "FILTER 2", "ENV 2", "SYNTH", "RANDOM", "PUNCH-IN", "DELAY", "REVERB", "COMPRESSOR", "DISTORTION", "CHORUS", "PHASER", "MIX", "CLIPS", "SONG",
    "LIBRARY", "SETUP", "LFO 1", "LFO 2", "MATRIX", "SPECTRUM", "IMAGER"};
static uint8_t imager_liss;                          /* IMAGER: knob 4 swaps Polar Sample (the first view) and Lissajous */
static uint32_t imager_turned;
int ui_scope_view(void) { return U.page != PG_GONIO ? SV_SPECTRUM : imager_liss ? SV_GONIO : SV_POLAR; }
static int8_t lfo_set PL_POOL;                       /* LFO: which of the two on each (0, 1): the LFO key swaps them */
int ui_lfo_set(void) { return lfo_set; }
const char *page_name(int p)
{
    static char lfo_name_buf[8];
    if (p == U.page && (p == PG_LFO || p == PG_LFO2)) {   /* the one on screen: its number */
        pl_strncpy(lfo_name_buf, "LFO 1", sizeof lfo_name_buf);
        lfo_name_buf[4] = (char)('1' + lfo_set);
        return lfo_name_buf;
    }
    return PAGE_NAMES[pl_clampi(p, 0, NPAGES - 1)];
}

/* the page map, as on the Playdate: rows of step pages, sound pages, the mix and setup, the arrangement */
const int8_t NAV_SLOT[16] = {
    PG_STEP, PG_TRACK, PG_SCOPE, PG_LFO2,
    PG_FILTER, PG_SYNTH, PG_RANDOM, PG_LFO,
    PG_FX, PG_MIX, NAV_TEMPO, PG_SETUP,
    NAV_HELP, PG_PATTERN, PG_SONG, PG_LIB,
};

const char *nav_info(int slot)
{
    switch (NAV_SLOT[slot & 15]) {
    case PG_STEP: return "Length, ratchet, chance";
    case PG_LFO2: return "Two waves on each";
    case PG_TRACK: return "Length, speed, slide";
    case PG_FILTER: return "Filters and envelopes";
    case PG_SYNTH: return "Shape the sounds";
    case PG_RANDOM: return "Roll grooves and kits";
    case PG_FX: return "Hold; again: delay, verb";
    case PG_MIX: return "Level, tempo, drive, scale; B S M D: the track";
    case NAV_TEMPO: return "Tempo and swing";
    case PG_SETUP: return "Colours, USB, LEDs, sync";
    case NAV_HELP: return "How it all works";
    case PG_PATTERN: return "16 rows of clips";
    case PG_SONG: return "Chain rows";
    case PG_LIB: return "Save and load songs";
    case PG_LFO: return "Waves on tracks, effects";
    default: return "";
    }
}

/* the buttons with two jobs: a pair of pages, or a second press that does something on its page */
const char *page_button(int p, int *twice)
{
    *twice = 0;
    switch (p) {
    case PG_STEP: *twice = 2; return "HOME";
    case PG_LFO2: *twice = 3; return "LFO";
    case PG_LFO: *twice = 3; return "LFO";
    case PG_MATRIX: *twice = 3; return "LFO";
    case PG_TRACK: *twice = 2; return "HOME";
    case PG_FILTER: *twice = 2; return "ENV";
    case PG_FILTER2: *twice = 2; return "ENV";
    case PG_ADSR: *twice = 2; return "ENV";
    case PG_ENV2: *twice = 2; return "ENV";
    case PG_SYNTH: *twice = 1; return "EDIT";
    case PG_RANDOM: *twice = 1; return "ARP";
    case PG_FX: case PG_DELAY: case PG_VERB: case PG_DIST: case PG_CHORUS: case PG_PHASER: return "FX";
    case PG_MIX: case PG_COMP: *twice = 2; return "GLO";
    case PG_SETUP: *twice = 2; return "GLO";
    case PG_SCOPE: case PG_GONIO: *twice = 2; return "GLO";
    case PG_PATTERN: *twice = 2; return "SEQ";
    case PG_SONG: *twice = 2; return "SEQ";
    case PG_LIB: *twice = 1; return "SAVE";
    default: return "";
    }
}

const char *page_again(int p)
{
    switch (p) {
    case PG_TRACK: return "HOME again: Steps";
    case PG_FILTER: return "ENV: env 1, hold: new sound";
    case PG_ADSR: return "ENV: filter 2, hold: new sound";
    case PG_FILTER2: return "ENV: env 2, hold: new sound";
    case PG_ENV2: return "ENV: filter 1, hold: new sound";
    case PG_SYNTH: return "EDIT: next, hold+turn: any";
    case PG_RANDOM: return "ARP again: roll";
    case PG_FX: return "FX again: Delay";
    case PG_DELAY: return "FX again: Reverb";
    case PG_VERB: return "FX again: Distortion";
    case PG_COMP: return "GLO again: Spectrum";
    case PG_DIST: return "FX again: Chorus";
    case PG_CHORUS: return "FX again: Phaser";
    case PG_PHASER: return "FX again: Punch-in";
    case PG_MIX: return "GLO again: Compressor";
    case PG_SCOPE: return "GLO again: Imager";
    case PG_GONIO: return "GLO again: Setup";
    case PG_SETUP: return "GLO again: Mix";
    case PG_PATTERN: return "SEQ again: Song";
    case PG_SONG: return "SEQ again: Clips, hold: fill";
    case PG_LIB: return "SAVE again: save";
    case PG_STEP: return "HOME again: Tracks";
    case PG_LFO2: case PG_LFO: return lfo_set ? "LFO again: Matrix" : "LFO again: LFO 2";
    case PG_MATRIX: return "LFO again: LFO 1";
    default: return "";
    }
}

static void go_page(int p);
static int select_turn(int d);
static void scale_turn(int d);

static void nav_go(int slot)
{
    int t = NAV_SLOT[slot & 15];
    U.nav = 0;
    U.full_redraw = 1;
    if (t == NAV_TEMPO) { U.overlay = OV_TEMPO; U.overlay_until = now_ms + 2500u; }
    else if (t == NAV_HELP) U.help = 1;
    else if (t >= 0) go_page(t);
}

/* a critically damped spring (implicit, stable at any frame time): x chases target, v is its speed */
void ui_spring(float *x, float *v, float target, float omega, float dt)
{
    float f = 1.0f + 2.0f * dt * omega, oo = omega * omega, hoo = dt * oo, det = 1.0f / (f + dt * hoo);
    float nx = (f * *x + dt * *v + dt * hoo * target) * det;
    *v = (*v + hoo * (target - *x)) * det;
    *x = nx;
}

/* a meter: jumps up to a new peak, falls smoothly (about 12 dB a second); a peak tick holds 0.7 s */
void ui_meter_feed(int r, float level)
{
    float *d = &U.meter_disp[r], fall = 1.0f - 3.0f * U.dt;
    if (fall < 0.0f) fall = 0.0f;
    *d = level > *d * fall ? level : *d * fall;
    if (*d >= U.meter_pk[r]) { U.meter_pk[r] = *d; U.meter_pk_t[r] = now_ms; }
    else if (now_ms - U.meter_pk_t[r] > 700u) {
        U.meter_pk[r] -= 0.8f * U.dt;
        if (U.meter_pk[r] < *d) U.meter_pk[r] = *d;
    }
}

void toast(const char *msg)
{
    pl_strncpy(U.toast, msg, sizeof U.toast);
    U.toast_at = now_ms;
    U.toast_len = 1400u;
    U.toast_new = 1;
    U.toast_on = 1;
}

void toastf(const char *fmt, ...)
{
    char m[48];
    va_list ap;
    va_start(ap, fmt);
    g_vfmt(m, sizeof m, fmt, ap);
    va_end(ap);
    toast(m);
}

static void toast_mute(const char *name, int muted) { toastf(muted ? "%s muted" : "%s is back", name); }

void ui_mark_dirty(void)
{
    U.dirty = 1;
    U.last_edit = now_ms;
    {
        int l;
        for (l = 0; l < NLANE; l++) lk_gc(CL.row[l]);   /* (a note gone: its locks too) */
    }
}
static void ui_edited(void) { ui_mark_dirty(); U.full_redraw = 1; }   /* the song changed, and the screen */

static int is_step_page(int p)
{
    return p == PG_STEP || p == PG_TRACK || IS_ENV_PAGE(p) || p == PG_SYNTH || p == PG_RANDOM ||
           p == PG_MIX || p == PG_SETUP || IS_SCOPE(p);
}

void ui_init(void)
{
    int k;
    pl_memset(&U, 0, sizeof U);
    for (k = 0; k < NKEYS; k++) white_of[k] = black_of[k] = -1;
    for (k = 0; k < 16; k++) white_of[WHITE_KEY[k]] = k;
    for (k = 0; k < NBK; k++) black_of[BLACK_KEY[k]] = k;
    for (k = 0; k < STEPS; k++) U.pop[k] = U.ghost[k] = 99;
    U.page = PG_STEP;
    U.sel_slot = 0;
    U.full_redraw = 1;
}

static int8_t lfo_pick PL_POOL;                      /* LFO: 0 all tracks, 1..4 the track picked, 5..8 the drum */
int ui_lfo_pick(void) { return lfo_pick; }
int ui_lfo_sel(void)                                  /* (a track or drum key held: that one) */
{
    int h = tracks_held(), d = parts_held();
    return (h >= 0 ? h + 1 : d >= 0 ? LFO_DRUM + d : lfo_pick) + lfo_set * NLFO;
}
int ui_on_lfo(void) { return U.page == PG_LFO || U.page == PG_LFO2 || U.page == PG_MATRIX; }
static int8_t mtx_slot PL_POOL;
int ui_mtx_slot(void) { return mtx_slot; }

static uint32_t jumped;                              /* the white keys that picked a pattern with SEQ held */
static int8_t mix_pick PL_POOL;                      /* MIX: 0 the sum, 1..4 the track picked, 5..8 the drum */
int ui_mix_sel(void)                                  /* (a track or drum key held: that one) */
{
    int h = tracks_held(), d = parts_held();
    if (IS_MFX(U.page)) return 0;   /* the effects alone: no track picked there */
    return d >= 0 ? LFO_DRUM + d : h >= 0 ? h + 1 : mix_pick;
}
static void pick_focus(int n)                          /* the one picked is the current one too: ALGORITHM, MUTE */
{
    Q.cur = n < LFO_DRUM ? n - 1 : TRK_PERC;
    if (n == TRK_PERC + 1) Q.drums_all = 1;
    else if (n >= LFO_DRUM) { Q.drums_all = 0; CH[TRK_PERC].last.snd = (int8_t)(n - LFO_DRUM); }
}

/* ---- the song: a list of rows. SONG or PATTERNS, whichever was open last, is what plays */
static tmix_t *mix_of(int sel);
static void song_load_row(int r)                       /* stopped: its clips and mutes are the ones in use */
{
    const uint32_t before = clips_key();
    int l;
    for (l = 0; l < NLANE; l++) clip_set(l, row_clip(song_row(r), l));
    Q.cur_slot = CL.row[TRK_PERC];
    Q.queued = -1;
    if (clips_key() != before) Q.slot_pop = 0;
    song_mutes(r);
}

static void launch_cancel(void)                        /* nothing waits for its bar line any more */
{
    int l;
    for (l = 0; l < NLANE; l++) CL.next[l] = -1;
    Q.queued = -1;
}

static void song_select(int r)
{
    U.sel_slot = pl_clampi(r, 0, S.list.n - 1);
    Q.run_from = U.sel_slot;                           /* PLAY starts here */
    if (!Q.playing) song_load_row(U.sel_slot);
}

/* in song mode D as a whole is never muted: the rows mute drum by drum */
static int d_stays_on(int trk)
{
    if (!S.song_on || trk != TRK_PERC || CH[trk].mute) return 0;
    toast("mute drums one by one");
    return 1;
}

static void song_mode(int on)
{
    if (on) {
        CH[TRK_PERC].mute = 0;
        U.sel_slot = pl_clampi(U.sel_slot, 0, S.list.n - 1);
        if (!S.song_on) {                              /* (playing a pattern: the row starts at the bar line) */
            S.song_on = 1; launch_cancel();
            Q.song_pos = U.sel_slot; Q.song_play = 0;
            ui_mark_dirty();
        }
        song_select(U.sel_slot);
    } else if (S.song_on) {                            /* the row's pattern and mutes stay */
        const int r = song_row_playing();
        if (r >= 0) U.sel_slot = r;
        S.song_on = 0; launch_cancel();
        ui_mark_dirty();
    }
}

static int song_leave(void)                /* a clip launched: the song is off; 1 = it was on */
{
    if (!S.song_on) return 0;
    S.song_on = 0; Q.run_from = 0;
    ui_mark_dirty();
    return 1;
}
/* the lanes a part key stands for: its own; D's all four drums */
static int key_lane_of(int b) { return b >= BK_S1 ? TRK_PERC + b - BK_S1 : b < TRK_PERC ? b : -1; }   /* a part key's lane, -1: D as a whole */
static int key_lanes(int b) { return b < TRK_PERC ? 1 << b : b == BK_P ? DRUM_LANES : 1 << (TRK_PERC + b - BK_S1); }

static void go_page(int p)
{
    if (p == U.page) return;
    if (p == PG_SONG) song_mode(1);
    else if (p == PG_PATTERN) { song_mode(0); Q.drums_all = 0; }   /* (CLIPS: a drum, never D as a whole) */
    if ((p == PG_LFO || p == PG_LFO2) && !ui_on_lfo()) { lfo_pick = 0; lfo_set = p == PG_LFO2; }   /* LFO: all tracks, until B S M D picks one */
    if (p == PG_MATRIX) {                              /* the matrix has no "all tracks": the track in hand, else the one that was picked */
        if (!ui_on_lfo()) lfo_pick = (int8_t)(Q.cur == TRK_PERC ? (Q.drums_all ? TRK_PERC + 1 : LFO_DRUM + CH[TRK_PERC].last.snd) : Q.cur + 1);
        else if (!lfo_pick) lfo_pick = 1;
        lfo_set = 0;
    }
    U.hdr_focus_t = now_ms;                           /* a cut; the header shows the new page's name, big, the pip glides */
    U.page = p;
    U.full_redraw = 1;
    if (p == PG_MIX || p == PG_GONIO) mix_pick = 0;   /* MIX, the imager: the sum, likewise */
    if (p == PG_LIB) {                                 /* the open song, else the first free slot */
        int k, bpm, pats;
        U.lib_sel = SET.lib_open ? SET.lib_open - 1 : 0;
        if (!SET.lib_open)
            for (k = 0; k < 16; k++) if (!plat_slot_info(k + 1, &bpm, &pats)) { U.lib_sel = k; break; }
    }
}

/* ------------------------------------------------------------ step editing */

static int snd_cur(void) { return CH[Q.cur].last.snd & 3; }

/* (TRACKS, playing: each long track follows its playhead, so what sounds is in view) */
int ui_page(int lane)
{
    const int follow = U.page == PG_TRACK && Q.playing && CH[lane].shown >= 0;
    return pl_clampi(follow ? CH[lane].shown / STEPS : U.view, 0, trk_npages(&TRK(lane)) - 1);
}
static int view_base(void) { return ui_base(cur_lane()); }
/* the 16 steps shown (on D: the picked part's). To write: after undo_touch, or the write reaches its copy too */
static const step_t *cur_steps(void)     /* the page shown (a masked one: as it reads, in `view`) */
{
    static step_t view[STEPS] PL_POOL;
    return page_read(&TRK(cur_lane()), ui_page(cur_lane()), view);
}
static step_t *cur_steps_w(void) { return trk_page_w(&TRK(cur_lane()), ui_page(cur_lane())); }

/* the steps the knobs edit: held ones, else the cursor's; none = the next note */
static unsigned target_mask(void)
{
    const step_t *s = cur_steps();
    unsigned m = 0;
    int i;
    for (i = 0; i < STEPS; i++)
        if (s[i].on && (U.held_steps ? (U.held_steps >> i) & 1u : i == U.cursor)) m |= 1u << i;
    return m;
}
/* a step of the page shown, heard: with its own locks (two pages of a track may be one, so say which step) */
static void preview(int lane, const step_t *st)
{
    const step_t *p = cur_steps();
    if (st >= p && st < p + STEPS) seq_lock_step(view_base() + (int)(st - p));
    seq_trigger(lane, st, eng_now(), 1.0f);
    seq_lock_step(-1);
}

static int edit_targets(step_t **out)          /* (to write: after undo_touch) */
{
    const unsigned m = target_mask();
    step_t *s;
    int n = 0, i;
    if (!m) return 0;
    s = cur_steps_w();
    for (i = 0; i < STEPS; i++) if ((m >> i) & 1u) out[n++] = &s[i];
    return n;
}

/* ------------------------------------------------------------ parameter locks: a step held, a control turned */

static uint32_t lk_key PL_POOL;                  /* the key, taken as the steps went down (it holds still) */

/* the sound step s of this lane plays (s -1: the next note's) */
static void step_snd(int s, sound_t *v)
{
    const int lane = cur_lane(), ref = s >= 0 ? lk_sound(CL.row[lane], lane, view_base() + s) : -1;
    *v = KIT(Q.cur, snd_cur());
    if (ref >= 0) lab_list_params(ref, v->p, v->x);
}
static void step_sound(int s, float *p)           /* ... its values */
{
    sound_t v;
    step_snd(s, &v);
    pl_memcpy(p, v.p, sizeof v.p);
}
static int env_knob(int k) { return (U.page == PG_ADSR ? EV_ATK : U.page == PG_FILTER2 ? EV_CUT2 : U.page == PG_ENV2 ? EV_E2ATK : EV_CUT) + k; }

/* the note of a step, by d: B S M, D's perc and synths walk the pattern's key; the other drums by semitones */
static int pit_tonal(int s)
{
    const int lane = cur_lane();
    float p[ENG_NPARAM];
    step_sound(s, p);
    return lane < TRK_PERC || lane == TRK_PERC + 3 || lab_synth(p);
}
static int cur_tune(void) { return (int)SHAPE(Q.cur, snd_cur()).tune; }
/* the note step s plays, as it sounds: A#2 (a drum that is not tuned: its semitones) */
void ui_step_note(int s, int pit, char *buf, int cap)
{
    float p[ENG_NPARAM];
    int n;
    if (!pit_tonal(s)) { g_fmt(buf, cap, pit ? "%+d" : "0", pit); return; }
    step_sound(s, p);
    n = rnd_note(p, cur_tune(), pit);
    g_fmt(buf, cap, "%s%d", NOTE_NAMES[((n % 12) + 12) % 12], n / 12 - 1);
}
static void pit_turn(step_t *st, int s, int d)
{
    const int tonal = pit_tonal(s), dir = d > 0 ? 1 : -1;
    const uint32_t key = U.held_steps ? lk_key : rnd_key_of();
    int n = d > 0 ? d : -d;
    float p[ENG_NPARAM];
    step_sound(s, p);
    while (n--) {
        const int q = tonal ? rnd_key_step(p, cur_tune(), key, st->pit, dir) : st->pit + dir;
        if (q < PIT_LO || q > PIT_HI) break;
        st->pit = (int8_t)q;
    }
}

static const char *const CHORDS[11] = {"OCT", "5TH", "SUS4", "MIN", "MIN7", "MIN9", "MIN11", "6/9", "MAJ9", "MAJ7", "MAJ"};
/* Plaits' CHORD, STRMCH and CHIP: knob 3 (value 4) picks the chord */
static int is_chord(const float *p, int k)
{
    const int e = lab_plaits(p);
    return k == 4 && (e == 6 || e == 22 || e == 23);
}
static int chord_of(float knob) { return pl_clampi((int)(knob * (11.22f / 127.0f)), 0, 10); }
static float chord_knob(const float *p, int val) { return (float)pl_clampi((int)p[4] + (int)pl_floorf((float)val * 1.27f + 0.5f), 0, 127); }

/* what knob k does to a held step on this page: LKT_* or a lock target; *pk the edit page's value (-1 none) */
static int lock_what(int k, const float *p, int *pk)
{
    static const int8_t MIX_K[4] = {LKT_PAN, LT_SYN + SY_DRIVE, LT_DSEND, LT_VERB};
    *pk = -1;
    if (IS_ENV_PAGE(U.page)) return env_target(p, env_knob(k));
    if (U.page == PG_MIX) return MIX_K[k];
    *pk = lab_col(Q.cur, snd_cur(), U.sub, k);
    return *pk == 255 ? LKT_NONE : lab_lock_target(p, *pk);
}

static int lock_page(void)
{
    return (IS_ENV_PAGE(U.page) || U.page == PG_SYNTH || U.page == PG_MIX) && !ui_keys() && U.held_steps && target_mask();
}
static int first_held(void)
{
    const step_t *s = cur_steps();
    int i;
    for (i = 0; i < STEPS; i++) if (((U.held_steps >> i) & 1u) && s[i].on) return i;
    return -1;
}
static void held_used(void)                      /* the held keys did something: not a tap on release */
{
    int i;
    for (i = 0; i < NKEYS; i++)
        if (white_of[i] >= 0 && ((U.held_steps >> white_of[i]) & 1u)) key_used[i] = 1;
}

/* the edit page shows a held step's own sound (a sound lock) */
static float peek_p[ENG_NPARAM] PL_POOL;
static void peek_update(void)
{
    const int s = U.page == PG_SYNTH && U.held_steps ? first_held() : -1;
    const int ref = s >= 0 ? lk_sound(CL.row[cur_lane()], cur_lane(), view_base() + s) : -1;
    if (ref >= 0) lab_list_params(ref, peek_p, 0);
    lab_peek(Q.cur, snd_cur(), ref >= 0 ? peek_p : 0);
    if (ref >= 0 && U.sub >= lab_ncols(Q.cur, snd_cur())) U.sub = 0;
}

static void lock_full(void) { toast("locks full (64)"); }

static void lock_knob(int k, int d)
{
    step_t *s;
    const int lane = cur_lane(), base = view_base(), dir = d > 0 ? 1 : -1, fast = (d > 1 || d < -1) ? d * 4 : d * 2;
    int i, full = 0;
    held_used();
    undo_touch(U_TRACK, CL.row[lane], lane);
    s = cur_steps_w();
    for (i = 0; i < STEPS; i++) {
        float p[ENG_NPARAM];
        int pk, t, at, n, val;
        const char *const *names;
        step_t *st = &s[i];
        if (!((U.held_steps >> i) & 1u) || !st->on) continue;
        step_sound(i, p);
        t = lock_what(k, p, &pk);
        if (t == LKT_NONE) continue;
        if (t == LKT_PIT) { pit_turn(st, i, d); continue; }
        if (t == LKT_LEN) { st->len = (int8_t)pl_clampi(st->len + d, 1, 12); continue; }
        if (t == LKT_VOL) { st->vol = (int8_t)pl_clampi(st->vol + d, 1, 8); continue; }
        if (t == LKT_PAN) { st->pan = (int8_t)pl_clampi(st->pan + d, -4, 4); continue; }
        if (t == LKT_VOICE || t == LKT_MODEL) {
            const int ref = lab_lock_walk(Q.cur, snd_cur(), lk_sound(CL.row[lane], lane, base + i), t == LKT_VOICE ? 1 : 2, dir);
            full |= lk_set_sound(CL.row[lane], lane, base + i, ref) < 0;
            continue;
        }
        val = lk_get(CL.row[lane], lane, base + i, t);
        if ((U.page == PG_FILTER && env_knob(k) == EV_TYPE) || (U.page == PG_FILTER2 && t == LT_F2TYPE)) {
            sound_t v;                                    /* a filter type: place by place */
            const int last = t == LT_F2TYPE ? 7 : 14;
            const int off = (int)pl_floorf((float)val * (float)last / 50.0f + 0.5f);
            step_snd(i, &v);
            at = t == LT_F2TYPE ? env_f2type_at(&v) : env_ftype_at(&v);
            val = (int)pl_floorf((float)pl_clampi(off + dir, -at, last - at) * 50.0f / (float)last + 0.5f);
        } else if (pk >= 0 && is_chord(p, pk)) {          /* the next chord that stays in the key */
            const int c = rnd_chord_step(p, cur_tune(), lk_key, st->pit, chord_of(chord_knob(p, val)), dir);
            if (c == chord_of(p[4])) val = 0;
            else val = pl_clampi((int)pl_floorf((((float)c + 0.5f) * (127.0f / 11.22f) - p[4]) / 1.27f + 0.5f), -100, 100);
        } else if (pk >= 0 && (n = lab_lock_choices(p, pk, &at, &names)) > 1) {   /* a switch: place by place */
            const int off = (int)pl_floorf((float)val * (float)(n - 1) / 50.0f + 0.5f);
            val = (int)pl_floorf((float)pl_clampi(off + dir, -at, n - 1 - at) * 50.0f / (float)(n - 1) + 0.5f);
            val = pl_clampi(val, -100, 100);
        } else val = pl_clampi(val + fast, -100, 100);
        full |= lk_set(CL.row[lane], lane, base + i, t, val) < 0;
    }
    if (full) lock_full();
    peek_update();
    ui_mark_dirty();
    if (!Q.playing) { i = first_held(); if (i >= 0) preview(lane, &s[i]); }
    U.full_redraw = 1;
}

/* a step's sound with its lock of target t on it, as the voice will hear it */
static void locked_snd(int s, int t, int val, sound_t *v)
{
    step_snd(s, v);
    if (val && (t < LT_DSEND || t >= LT_VCUT))
        eng_preview(v->p, v->x, t >= LT_VCUT ? EM_VCUT + t - LT_VCUT : t - LT_SYN + 1, (float)val / 50.0f);
}
void ui_shown_sound(sound_t *v, int *len)
{
    const int s = lock_page() ? first_held() : -1;
    int t;
    step_snd(s, v);
    *len = s >= 0 ? cur_steps()[s].len : CH[Q.cur].last.len;
    if (s < 0 || !lk_any(CL.row[cur_lane()], cur_lane(), view_base() + s)) return;
    for (t = LT_SYN; t < NLTGT; t++) {
        const int val = t < LT_DSEND || t >= LT_VCUT ? lk_get(CL.row[cur_lane()], cur_lane(), view_base() + s, t) : 0;
        if (val) eng_preview(v->p, v->x, t >= LT_VCUT ? EM_VCUT + t - LT_VCUT : t - LT_SYN + 1, (float)val / 50.0f);
    }
}
/* value k of a sound as the Edit page would write it */
static void lab_value(const float *p, int k, char *value, float *frac, int *bipolar)
{
    lab_peek(Q.cur, snd_cur(), p);
    lab_text(Q.cur, snd_cur(), k, value, 20);
    *frac = lab_frac(Q.cur, snd_cur(), k, bipolar);
    peek_update();
}

/* the knob band for a held step on FILTER, ADSR, SYNTH, MIX: what knob k holds, as the value the step will play,
 * and whether the step has its own there. 0: not such a view */
int ui_lock_slot(int k, char *label, char *value, float *frac, int *bipolar, int *locked)
{
    float p[ENG_NPARAM];
    sound_t v;
    const int s = lock_page() ? first_held() : -1;
    const int lane = cur_lane(), env = IS_ENV_PAGE(U.page);
    const step_t *st;
    int pk, t, val;
    if (s < 0) return 0;
    st = &cur_steps()[s];
    step_sound(s, p);
    t = lock_what(k, p, &pk);
    label[0] = value[0] = 0; *frac = 0.0f; *bipolar = 0; *locked = 0;
    if (t == LKT_NONE) return 1;
    if (env) { step_snd(s, &v); pl_strncpy(label, env_label(&v, env_knob(k)), 20); }
    else if (pk >= 0) pl_strncpy(label, lab_rowname(Q.cur, snd_cur(), pk), 20);
    else pl_strncpy(label, t == LKT_PAN ? "Pan" : t == LT_DSEND ? "Delay" : t == LT_VERB ? "Reverb" : "Drive", 20);
    if (t == LKT_PIT) {
        ui_step_note(s, st->pit, value, 20);
        *frac = st->pit / 24.0f; *bipolar = 1; *locked = st->pit != 0;
    } else if (t == LKT_LEN) { g_itoa(st->len, value); *frac = (st->len - 1) / 11.0f; *locked = st->len != 6; }
    else if (t == LKT_VOL) {
        g_itoa(st->vol, value); *frac = (st->vol - 1) / 7.0f; *locked = st->vol != step_default(Q.cur).vol;
    } else if (t == LKT_PAN) {
        if (!st->pan) pl_strncpy(value, "C", 20); else g_fmt(value, 20, "%c%d", st->pan < 0 ? 'L' : 'R', st->pan < 0 ? -st->pan : st->pan);
        *frac = st->pan / 4.0f; *bipolar = 1; *locked = st->pan != 0;
    } else if (t == LKT_VOICE || t == LKT_MODEL) {
        const int ref = lk_sound(CL.row[lane], lane, view_base() + s);
        *locked = ref >= 0 && lab_lock_marks(Q.cur, snd_cur(), ref, t == LKT_VOICE ? 1 : 2);
        lab_value(p, pk, value, frac, bipolar);
    } else if (t == LT_DSEND || t == LT_VERB) {        /* the lane's send with the step's on it */
        const tmix_t *m = lane < TRK_PERC ? &LMX(lane).tmix[lane] : &LMX(lane).pmix[lane - TRK_PERC];
        int to;
        val = lk_get(CL.row[lane], lane, view_base() + s, t);
        to = pl_clampi((t == LT_DSEND ? m->dly : m->verb) + val, 0, 100);
        if (to) g_fmt(value, 20, "%d%%", to); else pl_strncpy(value, "off", 20);
        *frac = to / 100.0f; *locked = val != 0;
    } else {
        val = lk_get(CL.row[lane], lane, view_base() + s, t);
        *locked = val != 0;
        locked_snd(s, t, val, &v);
        if (env) {
            env_text(&v, env_knob(k), value, 20);
            *frac = env_frac(&v, env_knob(k), bipolar);
        } else if (pk >= 0 && is_chord(p, pk))
            g_fmt(value, 20, "%s %s", NOTE_NAMES[((rnd_note(p, cur_tune(), st->pit) % 12) + 12) % 12], CHORDS[chord_of(chord_knob(p, val))]);
        else if (pk >= 0) lab_value(v.p, pk, value, frac, bipolar);
        else {                                         /* MIX: the sound's own drive, wherever it keeps it */
            int j;
            if (lab_lxr(v.p)) j = 32 + LXR_P_DRIVE;
            else {
                for (j = 2; j < ENG_NPARAM; j++) if (lab_lock_target(v.p, j) == t) break;
                if (j == ENG_NPARAM) j = 14;
            }
            lab_value(v.p, j, value, frac, bipolar);
        }
    }
    return 1;
}

/* ALGORITHM with a step held: its level */
static void lock_level(int d)
{
    step_t *t[STEPS];
    int n;
    int i;
    held_used();
    undo_touch(U_TRACK, CL.row[cur_lane()], cur_lane());
    n = edit_targets(t);
    if (!n) return;
    for (i = 0; i < n; i++) t[i]->vol = (int8_t)pl_clampi(t[i]->vol + d, 1, 8);
    CH[Q.cur].last = *t[n - 1];
    toastf("step level %d/8", t[n - 1]->vol);
    if (!Q.playing) preview(cur_lane(), t[0]);
}

/* PRESETS with a step held: the sound that step plays */
static void lock_preset(int d, int turns)
{
    const step_t *s;
    const int lane = cur_lane(), base = view_base();
    char name[20];
    int i, full = 0, ref = -1;
    held_used();
    undo_touch(U_TRACK, CL.row[lane], lane);
    s = cur_steps();
    for (i = 0; i < STEPS; i++) {
        int n = turns;
        if (!((U.held_steps >> i) & 1u) || !s[i].on) continue;
        ref = lk_sound(CL.row[lane], lane, base + i);
        while (n--) ref = lab_lock_walk(Q.cur, snd_cur(), ref, 0, d);
        full |= lk_set_sound(CL.row[lane], lane, base + i, ref) < 0;
    }
    if (ref >= 0) { lab_list_name(ref, name, sizeof name); toastf("step sound: %s", name); }
    else toast("step sound: own");
    if (full) lock_full();
    peek_update();
    i = first_held();
    if (!Q.playing && i >= 0) preview(lane, &s[i]);
}

/* CLEAR with a step held: its locks, and the bend and rate older steps carry */
static void lock_clear(void)
{
    step_t *s;
    int i;
    held_used();
    undo_touch(U_TRACK, CL.row[cur_lane()], cur_lane());
    s = cur_steps_w();
    for (i = 0; i < STEPS; i++)
        if (((U.held_steps >> i) & 1u) && s[i].on) { lk_clear_step(CL.row[cur_lane()], cur_lane(), view_base() + i); s[i].bnd = 4; s[i].bln = 6; }
    peek_update();
    toast("step locks cleared");
    ui_mark_dirty();
}

static void edit_steps(int knob, int d)
{
    step_t *t[STEPS], *last = &CH[Q.cur].last;
    int n = 0, i, changed = 0;
    if (target_mask()) { undo_touch(U_TRACK, CL.row[cur_lane()], cur_lane()); n = edit_targets(t); }
    for (i = -1; i < n; i++) {                       /* -1: the next note follows the edit */
        step_t *st = i < 0 ? last : t[i];
        step_t before = *st;
        if (i < 0 && n) continue;
        switch (U.page) {
        default:                                     /* STEP: how the hit comes */
            if (knob == 0) st->len = (int8_t)pl_clampi(st->len + d, 1, 12);   /* (level: ALGORITHM) */
            else if (knob == 1) {                    /* ratchet: 1 2 3 4 6 */
                int r = 0;
                while (r < 4 && RATCHETS[r] != st->rat) r++;
                st->rat = RATCHETS[pl_clampi(r + (d > 0 ? 1 : -1), 0, 4)];
            }
            else if (knob == 2) st->prob = (int8_t)pl_clampi(st->prob + d * 10, 10, 100);
            else cond_set(st, cond_index(st) + (d > 0 ? 1 : -1));
        }
        if (pl_memcmp(&before, st, sizeof before)) changed = 1;
    }
    if (n) {
        *last = *t[n - 1];                           /* new notes take what was just set */
        for (i = 0; i < NKEYS; i++)
            if (white_of[i] >= 0 && ((U.held_steps >> white_of[i]) & 1u)) key_used[i] = 1;
    }
    if (changed) {
        ui_mark_dirty();
        if (!Q.playing) preview(cur_lane(), n ? t[n - 1] : last);
    }
}

/* a step held + OCT- / OCT+: its note earlier / later by an eighth of a step */
static int can_nudge(void)
{
    return U.page == PG_STEP && !ui_keys() && U.held_steps && target_mask();
}

static void nudge(int d)
{
    step_t *t[STEPS];
    int n, i;
    undo_touch(U_TRACK, CL.row[cur_lane()], cur_lane());
    n = edit_targets(t);
    if (!n) return;
    for (i = 0; i < n; i++) t[i]->dly = (int8_t)pl_clampi(t[i]->dly + d, -7, 7);
    CH[Q.cur].last = *t[n - 1];
    for (i = 0; i < NKEYS; i++)
        if (white_of[i] >= 0 && ((U.held_steps >> white_of[i]) & 1u)) key_used[i] = 1;   /* (not a tap) */
    toastf(t[n - 1]->dly ? "nudge %+d/8" : "nudge 0", t[n - 1]->dly);
    ui_mark_dirty();
}

/* ------------------------------------------------------------ the knobs */

static int fx_any_live(void) { int i; for (i = 0; i < NFX; i++) if (Q.fx_live[i]) return 1; return 0; }

/* a finger on the mirrored screen went up (down: negative) by px pixels: with a punch-in held, its amount, half
 * the screen for the whole way */
void ui_touch_bend(int px)
{
    if (!fx_any_live() || Q.focus_fx < 0) return;
    fx_bend(Q.focus_fx, (float)px / 120.0f);
    ui_mark_dirty();
}

static void song_set_clip(int l, int w)                /* l < 0: all seven parts */
{
    songrow_t *r = song_row(U.sel_slot);
    const songrow_t was = *r;
    songrow_t to = was;
    if (l < 0) row_set_all(&to, w); else row_set_clip(&to, l, w);
    if (!pl_memcmp(&to, &was, sizeof to)) return;
    undo_touch(U_SONG, 0, 0);
    *r = to;                                           /* (the playing row: from its next bar) */
    if (!Q.playing) song_load_row(U.sel_slot);
    ui_mark_dirty();
}

static void song_insert(void)                         /* a copy of the selected row below it, selected */
{
    if (S.list.n >= SONG_MAX) { toast("list is full"); return; }
    undo_break();
    undo_touch(U_SONG, 0, 0);
    song_row_insert(U.sel_slot);
    song_select(U.sel_slot + 1);
    ui_mark_dirty();
}

/* CLIPS, OCT- / OCT+: the clips every part plays now (and the mutes) as a new song row below the one last played,
 * and the song page with it selected: the song carries on from there with the same clips */
static void song_capture(void)
{
    int l, m = 0;
    songrow_t *r;
    if (S.list.n >= SONG_MAX) { toast("list is full"); return; }
    undo_break();
    undo_touch(U_SONG, 0, 0);
    song_row_insert(U.sel_slot);
    r = song_row(++U.sel_slot);
    for (l = 0; l < NLANE; l++) row_set_clip(r, l, CL.row[l]);
    r->rep = 1;
    for (l = 0; l < TRK_PERC; l++) m |= CH[l].mute << l;
    r->mute = (uint8_t)(m | CH[TRK_PERC].smute << 4);      /* (D as a whole is never muted in a row) */
    toastf("row %d: the clips playing", U.sel_slot + 1);
    go_page(PG_SONG);
}

/* KNOB 4 past the last row: the first click says so, a second one while it says so makes the copy */
#define SONG_ASK_MS 1400u                              /* (as long as the message shows) */
static uint16_t add_ask PL_POOL;                       /* the row asked about, from 1; CLIPS KNOB 2's clip from 128 (0: none) */
static uint32_t add_ask_at PL_POOL;

/* CLIPS KNOB 2: the picked clip into the same part's clip one row below (over what is there). Two clicks, as a new row
 * on SONG */
static void clip_dup(void)
{
    const int l = cur_lane(), src = CL.cursor, w = src + 1, ask = 128 + l * SONG_MAX + src;
    const int asked = add_ask == ask && now_ms - add_ask_at <= SONG_ASK_MS;
    const char c = "BSMKSHP"[l];
    add_ask = 0;
    if (!clip_has_notes(src, l)) toast("nothing to copy");
    else if (w >= SLOTS) toast("no row below");
    else if (!asked) {
        add_ask = (uint16_t)ask;
        add_ask_at = now_ms;
        toastf(clip_has_notes(w, l) ? "turn again: copy %c%d over %c%d" : "turn again: copy %c%d to %c%d", c, src + 1, c, w + 1);
    } else {
        undo_break();
        undo_touch(U_PATTERN, w, 0);
        if (!clip_copy(w, src, l)) toast("locks full");
        else toastf("%c%d copied to %c%d", c, src + 1, c, w + 1);
        undo_break();
        CL.cursor = (uint8_t)w;                        /* (the cursor goes to the copy; it does not start) */
        U.full_redraw = 1;
    }
}

/* SONG: a part's key held picks up that part's clip of the selected row; KNOB 3 (the part) and KNOB 4 (the row) carry it, and letting go drops
 * it: the clip there and this one change places. A tap of the key is still its row's mute (now on its release) */
static int8_t drag_key PL_POOL;                        /* 1 + the part key held (0: none) */
static int8_t drag_lane PL_POOL, drag_row PL_POOL, drag_moved PL_POOL;   /* where it is carried to */
int ui_song_drag(int *row, int *lane, int *from_lane)   /* a clip is carried: 1, with where to, and the part it came from */
{
    if (!drag_key || !drag_moved) return 0;
    *row = drag_row; *lane = drag_lane; *from_lane = key_lane_of(drag_key - 1);
    return 1;
}

/* CLIPS: the same hold on a track's key picks up its clip of the cursor row; KNOB 3 (the part) and KNOB 4 (the row) carry it, letting go drops it
 * there (the two clips change places). Without a knob turn the key is what it was: a tap launches, a held key copies and clears */
static int8_t drag_src PL_POOL;                        /* the row its clip was picked up from */
static uint32_t drag_t PL_POOL;                        /* when the key went down: held this long it looks lifted, before any knob turn */
#define LIFT_MS 350u
int ui_clip_drag(int *row, int *lane, int *src_row, int *src_lane)   /* CLIPS: a clip is carried: 1, with where to and where from */
{
    if (U.page != PG_PATTERN || !drag_key || (!drag_moved && now_ms - drag_t < LIFT_MS)) return 0;
    *row = drag_row; *lane = drag_lane; *src_row = drag_src; *src_lane = key_lane_of(drag_key - 1);
    return 1;
}
static void clips_carry(int k, int d)
{
    if (k == 2) drag_lane = (int8_t)((drag_lane + (d > 0 ? 1 : NLANE - 1)) % NLANE);
    else drag_row = (int8_t)pl_clampi(drag_row + d, 0, SLOTS - 1);
    drag_moved = 1;
    toastf("%c%d > %c%d: let go to swap", "BSMKSHP"[key_lane_of(drag_key - 1)], drag_src + 1, "BSMKSHP"[drag_lane], drag_row + 1);
    U.full_redraw = 1;
}

static void song_knob(int k, int d)   /* 1 repeats, 2 the picked part's clip, 3 the part (the column), 4 pick one (past the end: a new one) */
{
    songrow_t *r = song_row(U.sel_slot);
    const int asked = add_ask == U.sel_slot + 1 && now_ms - add_ask_at <= SONG_ASK_MS;
    add_ask = 0;                                       /* (any other turn takes the question back) */
    if (drag_key) {                                    /* a clip in the hand: the part and the row are where it goes */
        if (k == 2) drag_lane = (int8_t)((drag_lane + (d > 0 ? 1 : NLANE - 1)) % NLANE);
        else if (k == 3) drag_row = (int8_t)pl_clampi(drag_row + d, 0, S.list.n - 1);
        else return;
        drag_moved = 1;
        toastf("row %d %c > row %d %c: let go to swap", U.sel_slot + 1, "BSMKSHP"[key_lane_of(drag_key - 1)], drag_row + 1, "BSMKSHP"[drag_lane]);
        U.full_redraw = 1;
        return;
    }
    if (k == 1) song_set_clip(CL.part, pl_clampi(row_clip(r, CL.part) + d, 0, SLOTS - 1));
    else if (k == 0) {
        undo_touch(U_SONG, 0, 0);
        r->rep = (uint8_t)pl_clampi(r->rep + d, 1, SONG_REP_MAX);
        ui_mark_dirty();
    } else if (k == 2) {
        CL.part = (uint8_t)((CL.part + (d > 0 ? 1 : NLANE - 1)) % NLANE);
        U.full_redraw = 1;
    } else if (d > 0 && U.sel_slot == S.list.n - 1) {  /* (a fast turn stops at the end) */
        if (asked || S.list.n >= SONG_MAX) song_insert();
        else {
            add_ask = (uint8_t)(U.sel_slot + 1);
            add_ask_at = now_ms;
            toastf("turn again: copy row %d", U.sel_slot + 1);
        }
    } else song_select(U.sel_slot + d);
}

static void song_mute_key(int b)                       /* a track or drum key: the selected row's mute */
{
    songrow_t *r = song_row(U.sel_slot);
    int m = r->mute, off;
    if (b == TRK_PERC) return;                             /* (D: its drums are muted one by one) */
    undo_touch(U_SONG, 0, 0);
    if (b < NTRK) {
        m ^= 1 << b;
        off = (m >> b) & 1;
    } else {
        const int bit = 0x10 << (b - BK_S1);
        m ^= bit;
        off = (m & bit) != 0;
    }
    r->mute = (uint8_t)m;
    if (!Q.playing || song_row_playing() == U.sel_slot) song_mutes(U.sel_slot);
    toast_mute(b < NTRK ? trk_name(b) : part_name(b - BK_S1), off);
    ui_mark_dirty();
}

static void send_turn(int d, int verb);
/* the reverb, both ways from OFF: right ROOM, left SPACE; a turn across the middle stops at OFF */
static void verb_turn(int step)
{
    const int was = mix_verb();
    int v = pl_clampi(was + step, -100, 100);
    if (was * v < 0) v = 0;
    S.mix.verb = (uint8_t)(v >= 0 ? v : 100 - v);
}

static void keys_spent(int part, int h)          /* a key held for a knob: no tap on its release */
{
    if (part >= 0) key_used[BLACK_KEY[BK_S1 + part]] = 1;
    if (h >= 0) key_used[BLACK_KEY[BK_K + h]] = 1;
}

static void gonio_turn(int k, int d);
int ui_imager_sel(void);
static void knob(int k, int d)
{
    if (k == 3 && fx_any_live() && Q.focus_fx >= 0) {   /* an effect held: KNOB 4 is its amount, on every page */
        fx_bend(Q.focus_fx, (float)d / 24.0f);
        ui_mark_dirty();
        return;
    }
    peek_update();
    if (lock_page() && !(U.page == PG_SYNTH && edit_held)) {
        lock_knob(k, d);
        return;
    }
    switch (U.page) {
    case PG_STEP:
        edit_steps(k, d);
        break;
    case PG_TRACK: {                                 /* TRACKS: the selected lane (a track or drum key picks it;
                                                      * D: all four drums): KNOB 1 its length, KNOB 2 its speed.
                                                      * KNOB 3 its slide, KNOB 4: swing, the whole
                                                      * groove (both the pattern's own) */
        static const uint8_t DIVS[4] = {DIV_32, 1, 2, 4};
        int l;
        if (k == 3) {
            MX.swing = (uint8_t)pl_clampi(MX.swing + d, 50, 75);
            ui_mark_dirty();
            break;
        }
        if (k == 2) {
            for (l = 0; l < NLANE; l++)
                if (lane_picked(l)) LMX(l).slide[l] = (uint8_t)pl_clampi(LMX(l).slide[l] + 4 * d, 0, 100);
            mix_send();
            ui_mark_dirty();
            break;
        }
        undo_drums_or_track();
        for (l = 0; l < NLANE; l++) {                /* (each by the same step: their differences stay) */
            track_t *tr = &TRK(l);
            if (!lane_picked(l)) continue;
            if (k == 1) {
                int idx = tr->div == DIV_32 ? 0 : tr->div == 4 ? 3 : tr->div == 2 ? 2 : 1;
                tr->div = DIVS[pl_clampi(idx + (d > 0 ? 1 : -1), 0, 3)];
            } else tr->len = (uint8_t)pl_clampi(tr->len + d, 1, MAXSTEPS);
        }
        ui_mark_dirty();
        break;
    }
    case PG_FILTER: case PG_ADSR: case PG_FILTER2: case PG_ENV2:
        undo_touch(U_SOUND, Q.cur, snd_cur());
        env_set(Q.cur, snd_cur(), env_knob(k), d);
        ui_mark_dirty();
        break;
    case PG_SYNTH: {
        int p = lab_col(Q.cur, snd_cur(), U.sub, k);
        if (edit_held) {                             /* EDIT held: any knob walks the pages, both ways */
            U.sub = pl_clampi(U.sub + d, 0, lab_ncols(Q.cur, snd_cur()) - 1);
            btn_used[B_EDIT] = 1;
            U.full_redraw = 1;
            break;
        }
        if (p == 255) break;
        undo_touch(U_SOUND, Q.cur, snd_cur());
        lab_set(Q.cur, snd_cur(), p, d);
        ui_mark_dirty();
        break;
    }
    case PG_RANDOM:
        if (k == 0) SET.rnd_style = (uint8_t)pl_clampi(SET.rnd_style + d, 0, NSTYLES - 1);
        else if (k == 1) SET.rnd_density = (uint8_t)pl_clampi(SET.rnd_density + d, 1, 8);
        else if (k == 2) {                            /* evolve: 0 off .. 100, in fives */
            int was = Q.ev_amt;
            Q.ev_amt = pl_clampi(Q.ev_amt + d * 5, 0, 100);
            if (!Q.ev_amt) { pl_memset(Q.ev, 0, sizeof Q.ev); Q.ev_fill = 0; }
            if (!was && Q.ev_amt) { Q.ev_slot = (int)clips_key(); if (!Q.ev_face) Q.ev_face = 1; }
        } else Q.ev_every = pl_clampi(Q.ev_every + (d > 0 ? 1 : -1), 0, 3);
        U.full_redraw = 1;                            /* (the die in the header) */
        break;
    case PG_FX:                                       /* KNOB 1 picks an effect, KNOB 4 sets its amount */
        if (Q.focus_fx < 0) Q.focus_fx = 0;
        if (k == 0) { Q.focus_fx = (Q.focus_fx + d % NFX + NFX) % NFX; U.fx_row = Q.focus_fx / 4; }
        else if (k == 3) { fx_bend(Q.focus_fx, (float)d / 24.0f); ui_mark_dirty(); }
        break;
    case PG_COMP: {                                  /* the MSCL's knobs */
        const int step = d > 1 || d < -1 ? d * 4 : d * 2;
        comp_t *c = &S.comp;
        if (k == 0) S.mix.comp = (uint8_t)pl_clampi(S.mix.comp + step, 0, 100);   /* (as on MIX) */
        else if (k == 1) c->atk = (int8_t)pl_clampi(c->atk + step, 1 - COMP_ATK_DEF, 100 - COMP_ATK_DEF);
        else if (k == 2) c->rel = (int8_t)pl_clampi(c->rel + step, 1 - COMP_REL_DEF, 100 - COMP_REL_DEF);
        else c->gain = (int8_t)pl_clampi(c->gain + d, -35, 35);
        mix_send();
        ui_mark_dirty();
        break;
    }
    case PG_DIST: case PG_CHORUS: case PG_PHASER: {   /* the table-driven effects: four knobs, 0..127 */
        uint8_t *v = &S.mfx[U.page - PG_DIST][k];
        const int hi = U.page == PG_DIST && k == 0 ? MFX_NDIST : 127, step = k == 0 && U.page == PG_DIST ? d : (d > 1 || d < -1) ? d * 4 : d * 2;
        *v = (uint8_t)pl_clampi(*v + step, 0, hi);
        mix_send();
        ui_mark_dirty();
        break;
    }
    case PG_DELAY: case PG_VERB: {                   /* the effect on its own: KNOB 4 how much goes into it */
        const int verb = U.page == PG_VERB, step = (d > 1 || d < -1) ? d * 4 : d * 2;
        if (k == 3) {
            if (verb) S.space.vsend = (uint8_t)pl_clampi(S.space.vsend + step, 0, 100);
            else S.space.damt = (uint8_t)pl_clampi(S.space.damt + step, 0, 100);
        } else if (!verb && k == 0) echo_turn(d);                  /* (the punch-in's time) */
        else if (!verb && k == 1) S.space.dfb = (uint8_t)pl_clampi(S.space.dfb + step, 0, DFB_MAX);
        else if (!verb) S.space.dtone = (uint8_t)pl_clampi(S.space.dtone + step, 0, 100);
        else if (k == 0) verb_turn(step);
        else if (k == 2) S.space.vtone = (uint8_t)pl_clampi(S.space.vtone + step, 0, 100);
        else {                                        /* decay: below the shortest, AUTO */
            int v = S.space.vdec;
            if (!v && d > 0) {                         /* from AUTO: on from where it is */
                const int space = mix_verb() < 0;
                const float a = (float)mix_verb() / 100.0f, rt = space ? 3.0f + a * a * 22.0f : 0.4f + a * a * 3.0f;
                for (v = 1; v < 100 && verb_rt(v, space) < rt; v++) {}
            }
            if (v) S.space.vdec = (uint8_t)pl_clampi(v + step, 0, 100);
        }
        mix_send();
        ui_mark_dirty();
        break;
    }
    case PG_MATRIX: {                                /* the lane picked: slot, source, target, amount */
        const int lane = mtx_lane(ui_lfo_sel());
        int h = tracks_held(), part = parts_held();
        if (h >= 0) key_used[BLACK_KEY[BK_K + h]] = 1;
        if (part >= 0) key_used[BLACK_KEY[BK_S1 + part]] = 1;
        if (k == 0) mtx_slot = (int8_t)pl_clampi(mtx_slot + d, 0, NMTX - 1);
        else {
            mtx_t *x = mtx_at(lane, mtx_slot);
            if (k == 1) x->src = (unsigned)pl_clampi((int)x->src + d, 0, NMS - 1);
            else if (k == 2) {
                int t = x->tgt, c = d > 0 ? d : -d;
                while (c-- > 0) {
                    const int u = mtx_tgt_next(lane, t, d > 0 ? 1 : -1);
                    if (u < 0) break;
                    t = u;
                }
                x->tgt = (unsigned)t;
                if (t != LT_OFF && !mtx_raw(x)) mtx_set_raw(x, 15);
            } else mtx_set_raw(x, mtx_raw(x) + d);
        }
        ui_edited();
        break;
    }
    case PG_LFO: case PG_LFO2: {                     /* the LFO picked (all tracks, or B S M D): target, shape, rate, depth */
        lfo_t *l = lfo_cur(ui_lfo_sel());
        int h = tracks_held(), part = parts_held();
        k = k == 0 ? 2 : k == 1 ? 0 : k == 2 ? 1 : 3;  /* (2.0.2: the target first) */
        if (h >= 0) key_used[BLACK_KEY[BK_K + h]] = 1;
        if (part >= 0) key_used[BLACK_KEY[BK_S1 + part]] = 1;
        if (k == 0) l->shape = (uint8_t)pl_clampi(l->shape + d, 0, NLSHAPE - 1);
        else if (k == 1) l->rate = (uint8_t)pl_clampi(l->rate + d, 0, NLRATE - 1);
        else if (k == 2) {                           /* (a track's own: only what one track can do) */
            int n = ui_lfo_sel(), t = l->tgt, st = d > 0 ? 1 : -1, c = d > 0 ? d : -d;
            while (c-- > 0) {
                const int u = lfo_tgt_next(n, t, st);
                if (u < 0) break;
                t = u;
            }
            l->tgt = (uint8_t)t;
        }
        else l->dep = (int8_t)pl_clampi(l->dep + d * 5, -100, 100);
        if (LFO_OF(ui_lfo_sel()) == TRK_PERC + 1) d_spread(1);
        ui_edited();
        break;
    }
    case PG_MIX: {                                   /* the sum; a track picked or held: that track (pan, drive, delay, reverb) */
        int h = tracks_held(), part = parts_held(), step = (d > 1 || d < -1) ? d * 4 : d * 2;
        const int sel = ui_mix_sel();
        if (sel) {                                    /* a drum: that part of D, on top of D's own */
            tmix_t *t = mix_of(sel);
            if (k == 0) { if (sel != TRK_PERC + 1) t->pan = (int8_t)pl_clampi(t->pan + (d > 0 ? 1 : -1), -8, 8); }   /* (not D as a whole) */
            else {                                    /* (the level is ALGORITHM's) */
                uint8_t *v = k == 1 ? &t->drive : k == 2 ? &t->dly : &t->verb;
                *v = (uint8_t)pl_clampi(*v + step, 0, 100);
                if (k == 1) t->floor = t->drive;
            }
            if (sel == TRK_PERC + 1) d_spread(0);
            keys_spent(part, h);
        } else if (k == 3) scale_turn(d);
        else if (k == 1) S.bpm = (uint8_t)pl_clampi(S.bpm + (d > 2 || d < -2 ? d * 3 : d), 40, 240);
        else {
            uint8_t *v = k == 0 ? &S.mix.vol : &S.mix.drive;
            *v = (uint8_t)pl_clampi(*v + step, 0, 100);
        }
        mix_send();
        ui_mark_dirty();
        break;
    }
    case PG_PATTERN:
        if (drag_key && (k == 2 || k == 3)) clips_carry(k, d);   /* a clip in the hand */
        else if (k == 0) SET.quant = (uint8_t)pl_clampi(SET.quant + d, 0, 6);   /* (a device setting, kept with the others) */
        else if (k == 1) { if (d > 0) clip_dup(); }
        else if (k == 3) { CL.cursor = (uint8_t)pl_clampi(CL.cursor + d, 0, SLOTS - 1); U.full_redraw = 1; }
        else {                                        /* the column: B S M, then D's drums */
            const int l = (cur_lane() + (d > 0 ? 1 : NLANE - 1)) % NLANE;
            pick_focus(l < TRK_PERC ? l + 1 : LFO_DRUM + l - TRK_PERC);
            U.full_redraw = 1;
        }
        break;
    case PG_SONG:
        song_knob(k, d);
        break;
    case PG_GONIO:                                    /* the pan, the stereo width, Stereoize: of what is picked, else the master */
        gonio_turn(k, d);
        break;
    case PG_SETUP:
        if (k == 0) {                    /* the palettes, each plain and inverted: twice as many looks */
            int c = (SET.palette * 2 + SET.invert + (d > 0 ? 1 : PL_NPAL * 2 - 1)) % (PL_NPAL * 2);
            SET.palette = (uint8_t)(c / 2); SET.invert = (uint8_t)(c & 1);
            plat_set_palette(SET.palette, SET.invert);
        }
        else if (k == 1) { SET.usb_only = (uint8_t)pl_clampi(SET.usb_only + d, 0, 4); plat_set_usb_only(SET.usb_only > 3 ? 3 : SET.usb_only); }
        else if (k == 2) { SET.leds = (uint8_t)pl_clampi(SET.leds + d, 0, 2); plat_set_leds_level(SET.leds); }
        else if (tracks_held() >= 0) {   /* a track key held: KNOB 4 the notes in channel */
            SET.notes_ch = (uint8_t)(d > 0);
            key_used[BLACK_KEY[BK_K + tracks_held()]] = 1;
        }
        else { SET.sync = SYNC_ORDER[pl_clampi(sync_pos(SET.sync) + d, 0, plat_bt_avail() ? 4 : 2)]; sync_apply(); }
        U.full_redraw = 1;
        break;
    default:
        break;
    }
}

/* ALGORITHM works on what is picked: a track, all of D, or one drum of D (on top of D's own) */
static tmix_t *mix_of(int sel)             /* the mix of pick sel (1..4 B S M D, 5..8 the drum), of the clip it plays */
{
    if (sel >= LFO_DRUM) return &LMX(TRK_PERC + sel - LFO_DRUM).pmix[sel - LFO_DRUM];
    return &LMX(lane_of(sel - 1, CH[TRK_PERC].last.snd)).tmix[sel - 1];
}
tmix_t *ui_algo_mix(void)
{
    return mix_of(Q.cur == TRK_PERC && !Q.drums_all ? LFO_DRUM + (CH[TRK_PERC].last.snd & 3) : Q.cur + 1);
}
static void algo_done(void)                /* (D as a whole: every drum's clip) */
{
    if (Q.cur == TRK_PERC && Q.drums_all) d_spread(0);
    mix_send();
}

/* ALGORITHM: its level; at full level it goes on into the drive. On the way down what it added to the drive
 * comes off first; the drive set on the MIX page stays. */
static void algo_turn(int d)
{
    tmix_t *t = ui_algo_mix();
    const int step = (d > 1 || d < -1) ? d * 4 : d * 2;
    uint8_t *v = t->lev >= 100 && (step > 0 || t->drive > t->floor) ? &t->drive : &t->lev;
    const int part = parts_held(), h = tracks_held();
    *v = (uint8_t)pl_clampi(*v + step, v == &t->drive ? t->floor : 0, 100);
    keys_spent(part, h);
    algo_done();
}

/* what the IMAGER page works on: 0 the master, a track, or a drum; D as a whole is the kick (no pan or width on the meta channel) */
int ui_imager_sel(void)
{
    const int sel = ui_mix_sel();
    return sel == TRK_PERC + 1 ? LFO_DRUM : sel;
}

/* the IMAGER page: knob 1 the pan, knob 2 the stereo width (0 mono .. 100 as it is .. 200), knob 3 Stereoize, of
 * the track or drum picked (as on MIX), else the master (no pan there); the page shows that sound alone; knob 4: the readout */
void ui_gonio_values(int *pan, int *width, int *stz)
{
    const int sel = ui_imager_sel();
    if (!sel) { *pan = 0; *width = S.mix.width; *stz = S.mix.stz; }
    else {
        const tmix_t *t = mix_of(sel);
        *pan = t->pan; *width = t->width; *stz = t->stz;
    }
}
static void gonio_turn(int k, int d)
{
    const int sel = ui_imager_sel(), part = parts_held(), h = tracks_held(), step = (d > 1 || d < -1) ? d * 4 : d * 2;
    tmix_t *tm = !sel ? 0 : mix_of(sel);
    if (k == 3) {                                    /* one flick, one swap */
        if (now_ms - imager_turned < 180u) return;
        imager_turned = now_ms;
        imager_liss ^= 1;
        U.full_redraw = 1;
        return;
    }
    if (k == 0 && !tm) {                             /* the master has no pan: knob 1 is the bass mono crossover */
        S.mix.bmono = (uint8_t)pl_clampi(S.mix.bmono + (d > 1 || d < -1 ? d * 2 : d), 0, BM_N - 1);
        mix_send();
        U.full_redraw = 1;
        ui_mark_dirty();
        return;
    }
    if (k == 0) {
        tm->pan = (int8_t)pl_clampi(tm->pan + pl_clampi(d, -3, 3), -8, 8);   /* (a detent a step; a fast turn, a few) */
    } else {
        uint8_t *v = k == 1 ? (tm ? &tm->width : &S.mix.width) : (tm ? &tm->stz : &S.mix.stz);
        *v = (uint8_t)pl_clampi(*v + step, 0, k == 1 ? 200 : 100);
    }
    keys_spent(part, h);
    mix_send();
    U.full_redraw = 1;
    ui_mark_dirty();
}

/* OCT- held: ALGORITHM turns the delay send of what is picked; OCT+ held: its reverb send */
static void send_turn(int d, int verb)
{
    tmix_t *t = ui_algo_mix();
    uint8_t *v = verb ? &t->verb : &t->dly;
    const int part = parts_held(), h = tracks_held();
    *v = (uint8_t)pl_clampi(*v + ((d > 1 || d < -1) ? d * 4 : d * 2), 0, 100);
    keys_spent(part, h);
    algo_done();
}

/* ------------------------------------------------------------ actions */

static void do_undo(int redo)
{
    char lab[24], msg[40];
    if (redo ? undo_redo(lab, sizeof lab) : undo_undo(lab, sizeof lab)) {
        g_fmt(msg, sizeof msg, "%s: %s", redo ? "redo" : "undo", lab);
        U.sel_slot = pl_clampi(U.sel_slot, 0, S.list.n - 1);
        if (U.page == PG_SONG) {
            song_select(U.sel_slot);
            if (song_row_playing() == U.sel_slot) song_mutes(U.sel_slot);
        }
        ui_mark_dirty();
    } else {
        pl_strncpy(msg, redo ? "nothing to redo" : "nothing to undo", sizeof msg);
    }
    toast(msg);
}

static void roll(void)
{
    undo_touch(U_CLIPS, ALL_LANES, 0);              /* (all seven: a roll can reach past the part it is for) */
    if (all_drums() && parts_held() < 0) {          /* the D key: all four drums, one beat in the style */
        int i;
        rnd_new_cuts();
        for (i = TRK_PERC; i < NLANE; i++) rnd_track(i);
        toastf("rolled %s drums", style_name(SET.rnd_style));
    } else {                                    /* B S M, or the one drum picked */
        rnd_track(cur_lane());
        toastf("rolled %s", lane_name(cur_lane()));
        if (parts_held() >= 0) key_used[BLACK_KEY[BK_S1 + parts_held()]] = 1;
    }
    {
        int s;
        for (s = 0; s < STEPS; s++) U.pop[s] = -(((s % 4) + s / 4) * 2) / 2 - (s / 4);
    }
    U.rolled_at = now_ms;
    ui_mark_dirty();
}

/* ARP held on RANDOM: another sound for the picked track or drum (D: all four). The notes stay. One undo step. */
static void sound_roll(void)
{
    char msg[40];
    undo_break();
    undo_touch(U_CLIPS, all_drums() && parts_held() < 0 ? DRUM_LANES : 1 << cur_lane(), 0);
    if (all_drums() && parts_held() < 0) {
        int i;
        for (i = 0; i < 4; i++) { lab_roll(TRK_PERC, i); kit_send(TRK_PERC, i); }
        pl_strncpy(msg, "new drum sounds", sizeof msg);
    } else {
        lab_dice(Q.cur, snd_cur(), 3);
        g_fmt(msg, sizeof msg, "new: %s", KIT(Q.cur, snd_cur()).name);
        if (parts_held() >= 0) key_used[BLACK_KEY[BK_S1 + parts_held()]] = 1;
    }
    U.rolled_at = now_ms;
    toast(msg);
    ui_mark_dirty();
}

void ui_grid_patdice(void) { sound_roll(); }     /* the Launchpad's Keys button: ARP held on RANDOM */
void ui_grid_kitdice(void) { sound_roll(); }     /* the Launchpad's red button: the same */
void ui_grid_undo(int redo) { do_undo(redo); }   /* the Launchpad's arrows: undo, redo */

static void new_sound(void)
{
    undo_break();
    undo_touch(U_SOUND, Q.cur, snd_cur());
    lab_dice(Q.cur, snd_cur(), 3);
    U.rolled_at = now_ms;
    toastf("new: %s", KIT(Q.cur, snd_cur()).name);
    ui_mark_dirty();
}

/* the humanize dice: a held track key + ARP (on any page). The track's notes stay where they are; each gets a
 * little of its own volume, pitch, delay and pan. Again within 1.2 s: stronger (nudge, mix, wild), each tap rolled
 * from the track as it was before the first, so they do not pile up. One undo step. */
static void humanize(int ch)
{
    static const char *const NAMES[3] = {"nudge", "mix", "wild"};
    static const int8_t VOL[3] = {1, 2, 3}, PIT[3] = {1, 2, 5}, DLY[3] = {1, 2, 3}, PAN[3] = {0, 1, 3}, PITP[3] = {25, 50, 70};
    const int all = ch == TRK_PERC && Q.drums_all, lane = trk_lane(ch);
    const int lo = all ? TRK_PERC : lane, hi = all ? NLANE - 1 : lane;
    const track_t *base = 0;                      /* the lane as it was before the series */
    int i, n, k, l;
    int tag = all ? -2 : lane;
    if (now_ms - U.dice_at <= 1200u && U.dice_tag == tag && U.dice_n > 0)
        base = all ? undo_clips_base(DRUM_LANES, lo) : undo_track_base(CL.row[lane], lane);
    if (!base) U.dice_n = 0;
    U.dice_n = (int16_t)(U.dice_n < 3 ? U.dice_n + 1 : 3);
    U.dice_at = now_ms;
    U.dice_tag = (int8_t)tag;
    if (!base) {                                  /* (a copy of its own: the series' start) */
        undo_break();
        if (all) undo_touch(U_CLIPS, DRUM_LANES, 0); else undo_touch(U_TRACK, CL.row[lane], lane);
    }
    k = U.dice_n - 1;
    if (base)                                     /* (the run keeps the undo copy: one step for the series; all
                                                   * of them first: writing may move the copy) */
        for (l = lo; l <= hi; l++) TRK(l) = all ? *undo_clips_base(DRUM_LANES, l) : *base;
    for (n = 0, l = lo; l <= hi; l++) {
    track_t *t = &TRK(l);
    for (i = 0; i < MAXSTEPS; i++) {
        step_t *st;
        if (!trk_step(t, i)->on) continue;
        st = trk_step_w(t, i);
        n++;
        st->vol = (int8_t)pl_clampi(st->vol + pl_rng_range(&RNG, -VOL[k], VOL[k]), 1, 8);
        st->dly = (int8_t)pl_clampi(st->dly + pl_rng_range(&RNG, -DLY[k], DLY[k]), pl_mini(st->dly, 0), 7);
        if (pl_rng_range(&RNG, 1, 100) <= PITP[k]) {
            if (lab_tonal(KIT(ch, st->snd & 3).p) || (ch != TRK_PERC && lab_role(&KIT(ch, 0)) >= ROLE_BASS))   /* a melodic sound keeps its notes */
                st->bnd = (int8_t)pl_clampi(st->bnd + pl_rng_range(&RNG, -PIT[k], PIT[k]), -8, 8);
            else
                st->pit = (int8_t)pl_clampi(st->pit + pl_rng_range(&RNG, -PIT[k], PIT[k]), -24, 24);
        }
        if (PAN[k]) st->pan = (int8_t)pl_clampi(st->pan + pl_rng_range(&RNG, -PAN[k], PAN[k]), -4, 4);
        if (i / STEPS == ui_page(l)) U.pop[i % STEPS] = (int8_t)(-(i % 4) - 1);
    }
    }
    {
        const char *who = all ? trk_name(TRK_PERC) : lane_name(lane);
        if (!n) toastf("%s: no notes", who);
        else toastf("%s humanize: %s", who, NAMES[k]);
    }
    ui_mark_dirty();
}

static void toast_for(const char *msg, uint32_t ms)   /* a message that stays up longer than the usual 1.4 s */
{
    toast(msg);
    U.toast_len = (uint16_t)ms;
}

static void save_sound(void)
{
    int slot = lab_store_user(Q.cur, snd_cur(), -1);
    if (slot < 0) { toast("user bank full (32)"); return; }
    plat_save_user();
    { char m[32]; g_fmt(m, sizeof m, "saved as user %02d", slot + 1); toast_for(m, 2500u); }
}

static void lib_saved(int slot)
{
    SET.lib_open = (uint8_t)(slot + 1);
    plat_save_user();
    U.pop[slot] = 0;
    { char m[32]; g_fmt(m, sizeof m, "saved to %02d", slot + 1); toast_for(m, 2500u); }
}

static void lib_save_now(int slot)               /* erases and writes at once: audible while playing */
{
    if (U.save_slot == slot + 1) U.save_slot = 0;
    U.bg = BG_NONE;                                   /* (plat_save_slot drops a background one) */
    if (plat_save_slot(slot + 1) == 0) {
        U.dirty = 0;                                  /* the autosave holds it too (plat_save_slot) */
        lib_saved(slot);
    } else {
        toast("memory full");
    }
}

/* library saves still running or waiting: done now, before another song replaces the one they were asked for */
static void lib_save_flush(void)
{
    int running = U.bg == BG_LIBRARY ? U.bg_slot : 0;
    if (running && running != U.save_slot) lib_save_now(running - 1);
    if (U.save_slot) lib_save_now(U.save_slot - 1);
}

static void lib_save(int slot)
{
    lib_save_flush();                             /* (an earlier one still on its way: done first) */
    U.save_slot = slot + 1;                       /* in the background (saves_run), playing or not: stopped, the screen stays alive while it writes */
    U.save_told = 0;
    toastf("saving %02d...", slot + 1);
}

static void song_came(void)                        /* a song has come in: from its first row */
{
    kit_send_all();
    mix_send();
    Q.cur_slot = 0; Q.queued = -1; clips_reset(0);
    U.sel_slot = 0; Q.run_from = 0;
}

static void lib_load(int slot)
{
    char msg[40];
    int bpm, pats;
    lib_save_flush();
    if (!plat_slot_info(slot + 1, &bpm, &pats)) {   /* an empty slot: a new song there */
        song_new();
        song_came();
        SET.lib_open = (uint8_t)(slot + 1);
        undo_reset();
        g_fmt(msg, sizeof msg, "new song %02d", slot + 1);
    } else if (plat_load_slot(slot + 1) == 0) {
        store_autosave_is(slot + 1);                  /* power-on opens this song, not the one before */
        U.dirty = 0;
        U.bg = BG_NONE;
        song_came();
        SET.lib_open = (uint8_t)(slot + 1);
        undo_reset();
        if (Q.playing) seq_start();
        g_fmt(msg, sizeof msg, "loaded %02d", slot + 1);
    } else {
        g_fmt(msg, sizeof msg, "song %02d unreadable", slot + 1);
    }
    plat_save_user();
    toast(msg);
    U.full_redraw = 1;
}

static void clear_action(void)                    /* CLEAR held: what it clears depends on the page */
{
    char msg[40];
    switch (U.page) {
    case PG_FX: case PG_DELAY: case PG_VERB: case PG_DIST: case PG_CHORUS: case PG_PHASER:
        undo_touch(U_LANE, Q.cur_slot, 0);
        pl_memset(S.pat[Q.cur_slot].fx, 0, sizeof S.pat[Q.cur_slot].fx);
        toast("fx lane cleared");
        break;
    case PG_PATTERN: {                             /* a row's white key held: that row; else the picked part's clip in the cursor row (a part key held: that part's) */
        const int h = tracks_held(), dr = parts_held(), mask = h >= 0 ? key_lanes(h) : dr >= 0 ? key_lanes(BK_S1 + dr) : 1 << cur_lane();
        int l, row = -1;
        for (l = 0; l < 16; l++) if ((prev.keys >> WHITE_KEY[l]) & 1u) row = l;
        if (row >= 0) {                            /* a row's white key held: that whole row */
            undo_touch(U_PATTERN, row, 0);
            pattern_clear(row);
            key_used[WHITE_KEY[row]] = 1;
            toastf("row %d cleared", row + 1);
            break;
        }
        undo_touch(U_PATTERN, CL.cursor, 0);
        for (l = 0; l < NLANE; l++) if ((mask >> l) & 1) clip_clear(CL.cursor, l);
        if (h >= 0 || dr >= 0) key_used[BLACK_KEY[h >= 0 ? BK_K + h : BK_S1 + dr]] = 1;
        toastf("%c%d cleared", h >= 0 ? "BSMD"[h] : dr >= 0 ? "KSHP"[dr] : "BSMKSHP"[cur_lane()], CL.cursor + 1);
        break;
    }
    case PG_SONG:                                  /* the selected row */
        if (S.list.n <= 1) { toast("the last row stays"); return; }
        undo_break();
        undo_touch(U_SONG, 0, 0);
        g_fmt(msg, sizeof msg, "row %d deleted", U.sel_slot + 1);
        song_row_delete(U.sel_slot);
        song_select(U.sel_slot);
        toast(msg);
        break;
    case PG_LIB:
        if (U.save_slot == U.lib_sel + 1) U.save_slot = 0;
        if (U.bg == BG_LIBRARY && U.bg_slot == U.lib_sel + 1) U.bg = BG_NONE;
        if (plat_delete_slot(U.lib_sel + 1) == 0) {
            if (SET.lib_open == U.lib_sel + 1) SET.lib_open = 0;
            U.ghost[U.lib_sel] = 0;
            plat_save_user();
            toastf("deleted %02d", U.lib_sel + 1);
        }
        break;
    case PG_FILTER: case PG_ADSR: case PG_FILTER2: case PG_ENV2: case PG_SYNTH:
        undo_touch(U_SOUND, Q.cur, snd_cur());
        KIT(Q.cur, snd_cur()) = lab_factory(lab_home(Q.cur, snd_cur()));
        SHAPE(Q.cur, snd_cur()).tune = SHAPE(Q.cur, snd_cur()).dec = SHAPE(Q.cur, snd_cur()).tone = 0;
        kit_send(Q.cur, snd_cur());
        toast("sound reset");
        break;
    default: {
        int s;
        if (U.page == PG_TRACK && all_drums()) {      /* TRACKS with all drums picked: all four */
            int l;
            undo_touch(U_CLIPS, DRUM_LANES, 0);
            for (l = TRK_PERC; l < NLANE; l++) track_clear(CL.row[l], l);
            toastf("%s cleared", trk_name(TRK_PERC));
            break;
        }
        undo_touch(U_TRACK, CL.row[cur_lane()], cur_lane());
        for (s = 0; s < STEPS; s++) if (cur_steps()[s].on) U.ghost[s] = 0;
        if (U.page != PG_TRACK && trk_len(&TRK(cur_lane())) > STEPS) {   /* a long track: the page shown */
            const int pg = ui_page(cur_lane());
            step_t *w = cur_steps_w();
            for (s = 0; s < STEPS; s++) w[s].on = 0;
            trk_trim(&TRK(cur_lane()));
            toastf("%s page %d cleared", lane_name(cur_lane()), pg + 1);
        } else {
            track_clear(CL.row[cur_lane()], cur_lane());
            toastf("%s cleared", lane_name(cur_lane()));
        }
    }
    }
    ui_mark_dirty();
}

/* ------------------------------------------------------------ the Launchpad's ways in (pl_grid.c) */
void ui_grid_step(int w)
{
    if (cur_steps()[w].on) {
        undo_touch(U_TRACK, CL.row[cur_lane()], cur_lane());
        cur_steps_w()[w].on = 0;
        U.ghost[w] = 0;
    } else {
        step_place(view_base() + w);
        U.pop[w] = 0;
    }
    U.cursor = w;
    ui_mark_dirty();
}

void ui_grid_track(int ch)
{
    if (ch != Q.cur) { Q.cur = ch; U.full_redraw = 1; }
    if (ch == TRK_PERC && !Q.drums_all) { Q.drums_all = 1; U.full_redraw = 1; }
    U.pad_flash[ch] = 6;
}

/* a row of clips launched: the CLIPS page's and the other pages' white keys, the Launchpad. (2.2) It also ends
 * song mode: playing, the song's clips play out and these follow; stopped, PLAY then plays them. The song itself
 * stays as it is (SONG: its start slot twice brings it back) */
static void pattern_pick(int w)
{
    char msg[32];
    int l, was, waits = 0;
    for (l = 0; l < NLANE; l++) waits |= CL.next[l] == w;
    if (Q.playing && waits && !(S.song_on)) {        /* the row is waiting to come in: pressed again, it does not */
        for (l = 0; l < NLANE; l++) if (CL.next[l] == w) CL.next[l] = -1;
        if (Q.queued == w) Q.queued = -1;
        CL.cursor = (uint8_t)w;
        toastf("row %d cancelled", w + 1);
        U.full_redraw = 1;
        return;
    }
    was = song_leave();
    row_launch(w);
    CL.cursor = (uint8_t)w;
    if (Q.playing) {
        if (Q.queued >= 0) g_fmt(msg, sizeof msg, was ? "song off, next row %d" : "next up: row %d", w + 1);
        else pl_strncpy(msg, was ? "song off" : "", sizeof msg);
    } else {
        Q.slot_pop = 0;
        U.full_redraw = 1;
        g_fmt(msg, sizeof msg, was ? "song off, row %d" : "", w + 1);
    }
    if (msg[0]) toast(msg);
    U.pop[w] = 2;
}

void ui_grid_pattern(int w)                         /* a pattern from the grid, as on the PATTERNS page */
{
    if (w < 0 || w >= SLOTS) return;
    pattern_pick(w);
}

void ui_grid_len(int ch, int len)
{
    track_t *tr = &TRK(trk_lane(ch));
    undo_touch(U_TRACK, CL.row[trk_lane(ch)], trk_lane(ch));
    tr->len = (uint8_t)pl_clampi(ui_base(trk_lane(ch)) + len, 1, MAXSTEPS);   /* (a pad: of the page shown) */
    toastf("%s: %d steps", lane_name(trk_lane(ch)), tr->len);
    ui_mark_dirty();
}

void ui_grid_mute(int ch)
{
    if (d_stays_on(ch)) return;
    CH[ch].mute ^= 1u;
    toast_mute(trk_name(ch), CH[ch].mute);
}

static uint16_t grid_fx;                              /* punch-ins the Launchpad holds */
void ui_grid_fx(int k, int on)
{
    if (on) grid_fx |= (uint16_t)(1u << k);
    else grid_fx &= (uint16_t)~(1u << k);
    if (on) {
        Q.fx_live[k] = 1;
        Q.focus_fx = k;
        U.fx_row = k / 4;
        if (rec) undo_touch(U_LANE, Q.cur_slot, 0);
    } else {
        Q.fx_live[k] = 0;
    }
    ui_mark_dirty();
}

void ui_grid_amount(int on, float level)
{
    static float home;
    static int held = -1;
    if (on) {
        int fx = Q.focus_fx;
        if (held < 0) {                               /* needs a punch-in held: it is what the slider bends */
            if (fx < 0 || fx >= NFX || !Q.fx_live[fx]) return;
            held = fx;
            home = S.fxamt[fx];
        }
        S.fxamt[held] = pl_clampf(level, 0.0f, 1.0f) * fx_amt_max(held);
    } else if (held >= 0) {
        S.fxamt[held] = home;                         /* let go: the crank is where it was */
        held = -1;
    }
    ui_mark_dirty();
}

void ui_grid_play(void)
{
    seq_toggle();
    if (!IS_SCOPE(U.page)) toast(Q.playing ? "play" : "stop");   /* (its readout stays clean) */
}

static void track_pad(int ch, int keys)        /* keys: the FM-1's own black key (no preview while it plays) */
{
    if (prev.keys & (1u << BLACK_KEY[BK_MUTE])) {   /* MUTE held + pad: that track */
        key_used[BLACK_KEY[BK_MUTE]] = 1;
        if (d_stays_on(ch)) return;
        CH[ch].mute ^= 1u;
        toast_mute(trk_name(ch), CH[ch].mute);
        return;
    }
    if (ch != Q.cur) { Q.cur = ch; U.full_redraw = 1; }
    if (keys && ch == TRK_PERC && !Q.drums_all) { Q.drums_all = 1; U.full_redraw = 1; }
    U.pad_flash[ch] = 6;
    if (rec && Q.playing) {                         /* live recording: onto the nearest step (one take, one undo) */
        undo_touch(U_CLIPS, ALL_LANES, 0);
        if (seq_live_pad(ch)) ui_mark_dirty();
        return;
    }
    if (!keys || !Q.playing) {                      /* (a pad controller: always, it drums) */
        if (keys) seq_hit_hold(1);                  /* the black key: the preview lasts as long as it is down */
        seq_audition(ch, CH[ch].last.snd & 3);
        if (keys) { seq_hit_hold(0); pad_held_ch = (int8_t)(ch + 1); pad_held_snd = (int8_t)(CH[ch].last.snd & 3); }
    }
}

void ui_grid_pad(int ch, int vel)
{
    if (ch < 0 || ch >= NTRK) return;
    seq_hit_vol(vel);
    track_pad(ch, 0);
    seq_hit_vol(0);
}
/* Notes in: a keyboard or a computer on MIDI IN or over USB plays a track at the pitch it sends (note 60 is the
 * track's own note, a semitone per note, five octaves either way). Channel 1 plays the selected track; channels 2..8
 * play B, S, M, D-K, D-S, D-H, D-P whatever is selected; others are ignored. The velocity counts; a sound with sustain
 * holds until the note off; REC on and playing: recorded, as the keys. SET.notes_ch: 0 off, else on. */
uint8_t notes_last[3];
static int8_t notes_held_ch PL_POOL, notes_held_snd PL_POOL, notes_held_note PL_POOL, notes_held_midi PL_POOL;   /* 1 + the track, its sound, the note and channel held */
void ui_notes_in(uint8_t status, uint8_t note, uint8_t vel)
{
    int ch, snd, v, pit, keep;
    const int ty = status & 0xF0u, mch = status & 15;
    if (!SET.notes_ch || mch > 7) return;
    note &= 0x7F;
    if (ty == 0x80 || (ty == 0x90 && vel == 0)) {                   /* the note lets go */
        if (notes_held_ch && notes_held_note == (int8_t)note && notes_held_midi == mch) {
            if (seq_release(notes_held_ch - 1, notes_held_snd)) ui_mark_dirty();
            notes_held_ch = 0;
        }
        return;
    }
    if (ty != 0x90) return;
    if (prev.keys & (1u << BLACK_KEY[BK_MUTE])) return;             /* (MUTE held: the keys mute tracks, not these) */
    if (mch == 0) { ch = Q.cur; snd = CH[ch].last.snd & 3; }
    else if (mch <= 3) { ch = mch - 1; snd = CH[ch].last.snd & 3; }
    else { ch = TRK_PERC; snd = mch - 4; }
    pit = pl_clampi((int)note - 60, -KEYS_RANGE, KEYS_RANGE);
    notes_last[0] = note; notes_last[1] = vel; notes_last[2] = (uint8_t)(ch * 4 + snd + 1);
    if (U.page == PG_SETUP) U.full_redraw = 1;
    v = 1 + (int)(7.0f * pl_powf((float)vel / 127.0f, 0.7f) + 0.5f);
    U.pad_flash[ch] = 6;
    keep = CH[ch].last.snd;
    CH[ch].last.snd = (int8_t)snd;                                  /* (this hit's sound: what it records and plays) */
    seq_hit_vol(v);
    seq_hit_pit(pit);
    if (rec && Q.playing) {
        undo_touch(U_CLIPS, ALL_LANES, 0);
        if (seq_live_pad(ch)) ui_mark_dirty();
    } else {
        seq_hit_hold(1);
        seq_audition(ch, snd);
        seq_hit_hold(0);
    }
    seq_hit_pit(SEQ_NO_PIT);
    seq_hit_vol(0);
    CH[ch].last.snd = (int8_t)keep;
    notes_held_ch = (int8_t)(ch + 1); notes_held_snd = (int8_t)snd; notes_held_note = (int8_t)note; notes_held_midi = (int8_t)mch;
}

void ui_grid_padmode(void)               /* the pad controller: punch-ins <-> finger drumming */
{
    if (SET.usb_only < 3) return;
    SET.usb_only = SET.usb_only == 4 ? 3 : 4;
    toast(SET.usb_only == 4 ? "pads: drum" : "pads: punch-ins");
    U.full_redraw = 1;
}
void ui_grid_rec(void)
{
    rec = !rec;
    toast(rec ? "rec: play the pads" : "rec off");
}

static void sound_pad(int n)
{
    int i;
    const int on_d = Q.cur == TRK_PERC;               /* the numbers are D's four drums, from any track */
    const int was = cur_lane(), pg = ui_page(was);
    Q.cur = TRK_PERC;
    Q.drums_all = 0;
    CH[TRK_PERC].last.snd = (int8_t)n;
    if (U.held_steps && on_d) {                       /* on D the held steps move to that drum's lane */
        undo_touch(U_CLIPS, DRUM_LANES, 0);
        const track_t *a = &TRK(was), *b = &TRK(cur_lane());
        const int need = page_new(a, pg) + page_new(b, pg);
        if (cur_lane() != was && !pages_room(need)) toast("no room for more steps");   /* (else notes would be lost) */
        else if (cur_lane() != was) {
            step_t *s = trk_page_w(&TRK(was), pg), *to = trk_page_w(&TRK(cur_lane()), pg);
            for (i = 0; i < STEPS; i++)
                if (((U.held_steps >> i) & 1u) && s[i].on) {
                    lk_move(CL.row[was], was, CL.row[cur_lane()], cur_lane(), pg * STEPS + i);
                    to[i] = s[i]; to[i].snd = (int8_t)n; s[i].on = 0;
                }
        }
        for (i = 0; i < NKEYS; i++)
            if (white_of[i] >= 0 && ((U.held_steps >> white_of[i]) & 1u)) key_used[i] = 1;
        ui_mark_dirty();
    }
    if (!Q.playing) seq_audition(Q.cur, n);       /* the preview only while it stands */
    U.full_redraw = 1;
}

/* ------------------------------------------------------------ keys */

/* the number key held (a part of D, on the mixer), -1 none */
static int fx_mode(void);
static int keys_block(void) { return ui_keys() && !fx_mode(); }   /* (keyboard mode: a held key is a note, not a track or a drum) */
int parts_held(void)
{
    int i;
    if (keys_block()) return -1;
    for (i = 0; i < 4; i++) if ((prev.keys >> BLACK_KEY[BK_S1 + i]) & 1u) return i;
    return -1;
}

/* TRACKS: the track whose pad (B S M D) is held, -1 none */
int tracks_held(void)
{
    int i;
    if (keys_block()) return -1;
    for (i = 0; i < NTRK; i++) if ((prev.keys >> BLACK_KEY[BK_K + i]) & 1u) return i;
    return -1;
}

static int fx_mode(void) { return IS_FX_PAGE(U.page) || ((prev.buttons >> B_FX) & 1u); }
int ui_fx_held(void) { return (prev.buttons >> B_FX) & 1u; }

/* ---- the scale: auto (found in the notes of B, S and M) or chosen on the master's knob 4 */
static const char *const SCALE_NAMES[NSCALES] = {"major", "minor", "dorian", "phryg", "lydian", "mixo", "harm min", "pent min", "pent maj"};
static unsigned scale_mask(int mode, int root)
{
    static const int8_t IV[NSCALES][7] = {{0, 2, 4, 5, 7, 9, 11}, {0, 2, 3, 5, 7, 8, 10}, {0, 2, 3, 5, 7, 9, 10}, {0, 1, 3, 5, 7, 8, 10},
                                          {0, 2, 4, 6, 7, 9, 11}, {0, 2, 4, 5, 7, 9, 10}, {0, 2, 3, 5, 7, 8, 11}, {0, 3, 5, 7, 10, -1, -1},
                                          {0, 2, 4, 7, 9, -1, -1}};
    unsigned m = 0;
    int i;
    for (i = 0; i < 7; i++) if (IV[mode][i] >= 0) m |= 1u << ((IV[mode][i] + root) % 12);
    return m;
}
static int scale_auto(int *root, int *mode)       /* the best fit for the notes of the pattern's B, S and M; 0 if there are few */
{
    int cnt[12] = {0}, tot = 0, t, i, r, m, best = -1, bs = 0;
    for (t = 0; t < 3; t++) {
        const track_t *tr = &TRK(t);
        for (i = 0; i < trk_len(tr); i++) {
            const step_t *s = trk_step(tr, i);
            if (s->on) { cnt[((s->pit % 12) + 12) % 12]++; tot++; }
        }
    }
    if (tot < 4) return 0;
    for (r = 0; r < 12; r++)
        for (m = 0; m < 7; m++) {
            const unsigned mk = scale_mask(m, r);
            int sc = cnt[r], p;
            for (p = 0; p < 12; p++) sc += (mk >> p) & 1u ? 2 * cnt[p] : -3 * cnt[p];
            if (best < 0 || sc > bs) { best = r * 16 + m; bs = sc; }
        }
    *root = best / 16; *mode = best % 16;
    return 1;
}
int ui_scale_text(char *out, int n, float *frac)
{
    int r, m;
    const int sc = S.mix.scale;
    if (sc) {
        g_fmt(out, n, "%s %s", NOTE_NAMES[(sc - 1) % 12], SCALE_NAMES[(sc - 1) / 12]);
        *frac = (float)sc / (NSCALES * 12);
    } else {
        if (scale_auto(&r, &m)) g_fmt(out, n, "auto: %s %s", NOTE_NAMES[r], SCALE_NAMES[m]);
        else pl_strncpy(out, "auto", (size_t)n);
        *frac = 0.0f;
    }
    return sc;
}
/* the key's notes (a chosen scale, else the one found in the notes) in a dim glow, the other keys dark */
static void key_glow(void)
{
    int r, m, i, have = 0;
    unsigned mk = 0;
    if (S.mix.scale) { mk = scale_mask((S.mix.scale - 1) / 12, (S.mix.scale - 1) % 12); have = 1; }
    else if (scale_auto(&r, &m)) { mk = scale_mask(m, r); have = 1; }
    for (i = 0; i < NKEYS; i++) {
        const int pc = (((i - 7 + keys_oct * 12) % 12) + 12) % 12;
        pl_leds[NBTN + i] = have && (mk >> pc) & 1u ? LED_GLOW : LED_OFF;
    }
}
static void scale_turn(int d)
{
    const int a = d > 2 || d < -2 ? 12 : 1;          /* (a fast turn: a whole mode at a time) */
    S.mix.scale = (uint8_t)pl_clampi(S.mix.scale + (d > 0 ? a : -a), 0, NSCALES * 12);
}

/* ---- SELECT: on a page of steps (HOME, ARP) the step being edited, over the edges onto the other pages of the track;
 * on a page with a track picked (TRACKS, the sound pages, MIX, the imager, LFO) the track or drum, the master (MIX,
 * IMAGER) or all tracks (LFO) among them. Anywhere else: the tempo (0 is returned). */
static int select_turn(int d)
{
    const int up = d > 0;
    if (U.help || U.nav || ui_fx_held()) return 0;
    switch (U.page) {
    case PG_STEP: case PG_RANDOM: {                    /* the step: past an edge, the next page of the track */
        const track_t *tr = &TRK(cur_lane());
        const int len = trk_len(tr);
        int a = ui_page(cur_lane()) * STEPS + U.cursor + d;
        a = ((a % len) + len) % len;
        U.view = a / STEPS;
        U.cursor = a % STEPS;
        U.held_steps = 0;
        U.full_redraw = 1;
        return 1;
    }
    case PG_MIX: case PG_GONIO: {                      /* the master, B S M D, the drums */
        do mix_pick = (int8_t)((mix_pick + (up ? 1 : 8)) % 9); while (U.page == PG_GONIO && mix_pick == TRK_PERC + 1);
        if (mix_pick) pick_focus(mix_pick);
        break;
    }
    case PG_LFO: case PG_LFO2: case PG_MATRIX:         /* all tracks (not the matrix), B S M D, the drums */
        lfo_pick = (int8_t)((lfo_pick + (up ? 1 : 8)) % 9);
        if (!lfo_pick && U.page == PG_MATRIX) lfo_pick = (int8_t)(up ? 1 : 8);
        if (lfo_pick) pick_focus(lfo_pick);
        break;
    case PG_TRACK: case PG_SYNTH: case PG_FILTER: case PG_ADSR: case PG_FILTER2: case PG_ENV2: {   /* B S M, D as a whole (TRACKS), its drums */
        const int dall = U.page == PG_TRACK;
        int idx = Q.cur != TRK_PERC ? Q.cur : (Q.drums_all && dall) ? 3 : 4 + (CH[TRK_PERC].last.snd & 3);
        do idx = (idx + (up ? 1 : 7)) % 8; while (!dall && idx == 3);
        pick_focus(idx <= 3 ? idx + 1 : LFO_DRUM + idx - 4);
        U.held_steps = 0;
        break;
    }
    default: return 0;
    }
    U.full_redraw = 1;                                 /* (the page says which one: no message) */
    return 1;
}

/* the keyboard: SCL turns it on and off on any page, the screen stays (a message says so). The 27 keys then play the
 * selected track chromatically, the C key (the eighth from the left) its own note; OCT- / OCT+ shift an octave.
 * On HOME and ARP they set the note of the selected step instead (SELECT moves it). REC on and playing: recorded
 * onto the nearest step, with its note. FX held: the punch-ins, as always. On PATTERNS, SONG and LIBRARY the keys
 * keep their jobs. */
int ui_keys(void) { return keys_on && U.page != PG_PATTERN && U.page != PG_SONG && U.page != PG_LIB; }
int ui_keys_oct(void) { return keys_oct; }
int ui_keys_last(void) { return keys_last; }
static int keys_live(void) { return ui_keys() && !fx_mode() && !U.nav && !U.help; }
static int keys_pit(int key) { return pl_clampi(key - 7 + keys_oct * 12, -KEYS_RANGE, KEYS_RANGE); }
static void keys_toggle_to(int on)
{
    keys_on = (int8_t)on;
    keys_last = -1;
    toast(keys_on ? (U.page == PG_STEP || U.page == PG_RANDOM ? "keyboard mode: notes for the step" : "keyboard mode: play notes") : "step mode");
}
/* SCL held: the keys move the selected track's whole sequence (every page, the picked lanes) so that its root, the note
 * of its first step, lands on the key; OCT- / OCT+ shift it an octave. The root's key is the only one lit meanwhile. */
static uint8_t scl_held PL_POOL;
static int seq_root(int *pit)
{
    int l, i;
    for (l = 0; l < NLANE; l++) {
        const track_t *tr = &TRK(l);
        if (!lane_picked(l)) continue;
        for (i = 0; i < trk_len(tr); i++) {
            const step_t *s = trk_step(tr, i);
            if (s->on) { *pit = s->pit; return 1; }
        }
    }
    return 0;
}
static void seq_transpose(int d)
{
    int l, i;
    if (!d) return;
    for (l = 0; l < NLANE; l++) {                     /* (all or none: the intervals stay) */
        const track_t *tr = &TRK(l);
        if (!lane_picked(l)) continue;
        for (i = 0; i < trk_len(tr); i++) {
            const step_t *s = trk_step(tr, i);
            if (s->on && (s->pit + d < PIT_LO || s->pit + d > PIT_HI)) { toast("out of range"); return; }
        }
    }
    undo_drums_or_track();
    for (l = 0; l < NLANE; l++) {
        track_t *tr = &TRK(l);
        if (!lane_picked(l)) continue;
        for (i = 0; i < trk_len(tr); i++) {
            const step_t *s = trk_step(tr, i);
            if (s->on) trk_step_w(tr, i)->pit = (int8_t)(s->pit + d);
        }
    }
    ui_edited();
}
static void seq_root_to(int pit)
{
    int root;
    if (seq_root(&root)) seq_transpose(pit - root);
    else toast("no notes");
}

static void keys_octave(int d)
{
    keys_oct = (int8_t)pl_clampi(keys_oct + d, -3, 3);
    toastf(keys_oct ? "octave %+d" : "octave 0", keys_oct);
    U.full_redraw = 1;
}
static void keys_note(int key)
{
    int ch = Q.cur;
    keys_last = (int8_t)key;
    keys_held_ch = 0;
    if (U.page == PG_STEP || U.page == PG_RANDOM) {     /* HOME, ARP: the selected step gets the note (one placed, if empty) */
        const int w = U.cursor, pit = pl_clampi(keys_pit(key), PIT_LO, PIT_HI), was_on = cur_steps()[w].on;
        undo_touch(U_TRACK, CL.row[cur_lane()], cur_lane());
        if (!was_on) { step_put(view_base() + w, 0); U.pop[w] = 0; }       /* (set, not played) */
        cur_steps_w()[w].pit = (int8_t)pit;
        if (!Q.playing) preview(cur_lane(), &cur_steps()[w]);                 /* (stopped: you hear it; playing: it is just set) */
        U.pad_flash[ch] = 6;
        ui_edited();
        return;
    }
    U.pad_flash[ch] = 6;
    seq_hit_pit(keys_pit(key));
    if (rec && Q.playing) {                           /* live recording, as the pads: one take, one undo */
        undo_touch(U_CLIPS, ALL_LANES, 0);
        if (seq_live_pad(ch)) ui_mark_dirty();
        keys_held_ch = (int8_t)(ch + 1); keys_held_snd = (int8_t)(CH[ch].last.snd & 3);
    } else {
        seq_hit_hold(1);                              /* held as long as the key is down (a sound with sustain: the pad's tail) */
        seq_audition(ch, CH[ch].last.snd & 3);
        seq_hit_hold(0);
        keys_held_ch = (int8_t)(ch + 1); keys_held_snd = (int8_t)(CH[ch].last.snd & 3);
    }
    seq_hit_pit(SEQ_NO_PIT);
    U.full_redraw = 1;
}

static void white_down(int w, int key)
{
    const step_t *s = cur_steps();
    if (fx_mode()) {                                  /* punch-in */
        Q.fx_live[w] = 1;
        Q.focus_fx = w;
        U.fx_row = w / 4;
        btn_used[B_FX] = 1;
        if (rec) undo_touch(U_LANE, Q.cur_slot, 0);
        return;
    }
    switch (U.page) {
    case PG_TRACK: {                                  /* TRACKS: the selected track ends on this step */
        int l;
        undo_drums_or_track();
        const int end = view_base() + w + 1;          /* (on the page shown) */
        for (l = 0; l < NLANE; l++) if (lane_picked(l)) TRK(l).len = (uint8_t)end;
        toastf("%s: %d steps", all_drums() ? trk_name(TRK_PERC) : lane_name(cur_lane()), end);
        key_used[key] = 1;
        ui_mark_dirty();
        return;
    }
    case PG_PATTERN: {
        const int h = tracks_held(), dr = parts_held(), b = h >= 0 ? BK_K + h : dr >= 0 ? BK_S1 + dr : -1;
        int k, l, src = -1;
        char msg[32];
        if (b >= 0) {                                 /* a part key held: its clip from the cursor row to this one */
            int ok = 1;
            undo_touch(U_PATTERN, w, 0);
            for (l = 0; l < NLANE; l++) if (w != CL.cursor && ((key_lanes(b) >> l) & 1)) ok &= clip_copy(w, CL.cursor, l);
            key_used[BLACK_KEY[b]] = 1;
            key_used[key] = 1;
            g_fmt(msg, sizeof msg, "%s %d > %d", h >= 0 ? trk_name(h) : part_name(dr), CL.cursor + 1, w + 1);
            toast(ok ? msg : "no room for its locks");
            ui_mark_dirty();
            return;
        }
        for (k = 0; k < 16; k++)                      /* another row key held: copy it here */
            if (k != w && ((prev.keys >> WHITE_KEY[k]) & 1u)) src = k;
        if (src >= 0) {
            undo_touch(U_PATTERN, w, 0);
            pattern_copy(w, src);
            key_used[WHITE_KEY[src]] = 1;
            key_used[key] = 1;
            U.pop[w] = 0;
            toastf("copied row %d > %d", src + 1, w + 1);
            ui_mark_dirty();
        }
        return;
    }
    case PG_SONG:                                     /* the selected row: every part that variation */
        song_set_clip(-1, w);
        key_used[key] = 1;
        return;
    case PG_LIB:
        return;                                       /* on release (a hold loads) */
    case PG_LFO: case PG_LFO2: case PG_MATRIX: return;
    default:
        break;
    }
    /* a step page: a step held and an empty one tapped: the held one is copied there (a set one tapped is selected
     * with it, below). Else an empty step gets a note at once, a set one goes on release (if not edited) */
    if (!s[w].on && U.held_steps && !(U.held_steps >> w & 1u)) {
        const int src = first_held();
        if (src >= 0) {
            undo_touch(U_TRACK, CL.row[cur_lane()], cur_lane());
            cur_steps_w()[w] = s[src];
            lk_copy_step(CL.row[cur_lane()], cur_lane(), view_base() + src, view_base() + w);
            held_used();                               /* (the held step did something: its release is no tap) */
            U.cursor = w;
            U.held_steps |= (uint16_t)(1u << w);       /* (still holding: tap more to copy again) */
            key_had[key] = 0; key_used[key] = 1;
            U.pop[w] = 0;
            ui_mark_dirty();
            return;
        }
    }
    U.cursor = w;
    if (!U.held_steps) { U.steps_t = now_ms; lk_key = rnd_key_of(); }
    U.held_steps |= (uint16_t)(1u << w);
    key_had[key] = s[w].on;
    if (!s[w].on) {
        step_place(view_base() + w);
        U.pop[w] = 0;
        key_used[key] = 1;                            /* (the release keeps it) */
        ui_mark_dirty();
    } else {
        CH[Q.cur].last = s[w];
        if (!Q.playing) preview(cur_lane(), &s[w]);
    }
}

static void white_up(int w, int key, uint32_t held)
{
    const step_t *s = cur_steps();
    if (Q.fx_live[w] && fx_mode()) { Q.fx_live[w] = 0; return; }
    Q.fx_live[w] = 0;
    switch (U.page) {
    case PG_TRACK: case PG_LFO: case PG_LFO2: case PG_MATRIX: return;
    case PG_PATTERN:
        if (key_used[key]) return;
        pattern_pick(w);
        return;
    case PG_SONG: return;
    case PG_LIB:
        if (U.hold_kind == 2 && U.hold_arg == w) U.hold_kind = 0;   /* let go before the load */
        if (held < HOLD_MS) U.lib_sel = w;
        return;
    default:
        break;
    }
    U.held_steps &= (uint16_t)~(1u << w);
    if (key_had[key] && !key_used[key] && held < TAP_MS && s[w].on) {
        undo_touch(U_TRACK, CL.row[cur_lane()], cur_lane());
        cur_steps_w()[w].on = 0;
        U.ghost[w] = 0;
        ui_mark_dirty();
    }
}

static void sound_mute(int snd)          /* P: one of its sounds, so just the steps that play it */
{
    CH[TRK_PERC].smute ^= (uint8_t)(1u << snd);
    toast_mute(part_name(snd), snd_muted(TRK_PERC, snd));
    U.full_redraw = 1;
}

/* TRACKS: one lane held, another tapped: the held one's steps, length and speed go to the tapped one (its own
 * steps and locks go). B S M and the four drums; D as a whole takes no part */
#define COPY_HOLD_MS 150u                    /* held this long first: two keys drummed together copy nothing */
static uint32_t lane_down_t[BK_S4 + 1];


/* page k of track `from` as track `to` will have it: a drum plays its own sound; a synth has the one */
static void copy_page(step_t *buf, const track_t *src, int k, int from, int to)
{
    int i;
    for (i = 0; i < STEPS; i++) buf[i] = *trk_step(src, k * STEPS + i);
    for (i = 0; i < STEPS; i++) {
        if (to >= TRK_PERC) buf[i].snd = (int8_t)(to - TRK_PERC);
        else if (from >= TRK_PERC) buf[i].snd = 0;
    }
}

static int page_noted_in(const step_t *p)
{
    int i;
    for (i = 0; i < STEPS && !p[i].on; i++) {}
    return i < STEPS;
}

/* the pages a track copy will add: those the song doesn't hold, less the ones only the old track held */
static int copy_need(const track_t *src, const track_t *dst, int from, int to)
{
    step_t buf[STEPS];
    int k, need = 0;
    for (k = 1; k < NSTEPPG; k++) {
        if (k < trk_npages(src)) {
            copy_page(buf, src, k, from, to);
            if (page_noted_in(buf) && !page_find(buf)) need++;
        }
        if (dst->pg[k - 1] && !page_new(dst, k)) need--;
    }
    return need;
}

static int track_copy_core(int srow, int from, int drow, int to)   /* 0: no room for the steps. The caller undoes and says */
{
    const track_t *src = &S.pat[srow].t[from];
    track_t *dst = &S.pat[drow].t[to];
    step_t buf[STEPS];
    int k;
    if (!pages_room(copy_need(src, dst, from, to)) && !pages_room(copy_need(src, dst, from, to))) return 0;   /* (again: the first look may have freed hidden pages) */
    lk_clear_lane(drow, to);
    trk_wipe(dst);
    for (k = 0; k < trk_npages(src); k++) {
        copy_page(buf, src, k, from, to);
        (void)trk_page_put(dst, k, buf);
    }
    dst->len = src->len;
    dst->div = src->div;
    return 1;
}
static void track_copy_rows(int srow, int from, int drow, int to)   /* the clip of lane `from` in row srow, as lane `to`'s in row drow */
{
    undo_break();                            /* an undo step of its own */
    undo_touch(U_TRACK, drow, to);
    if (!track_copy_core(srow, from, drow, to)) {
        toast("no room for more steps");
        return;
    }
    undo_break();
    toastf("%s copied to %s", lane_name(from), lane_name(to));
    ui_mark_dirty();
}
static void track_copy(int from, int to) { track_copy_rows(CL.row[from], from, CL.row[to], to); }

/* a clip no row of the song plays for that part and with no notes: a place for one that comes from another part */
static int free_clip(int lane)
{
    int w, i;
    for (w = 0; w < SLOTS; w++) {
        if (clip_has_notes(w, lane)) continue;
        for (i = 0; i < S.list.n && row_clip(song_row(i), lane) != w; i++) {}
        if (i == S.list.n) return w;
    }
    return -1;
}

/* the dropped clip (row ra, part la) and the one where it lands (row rb, part lb) change places. In one part: the rows swap their clip
 * numbers. Across parts: each goes into a free clip of the other's part, with its notes, sound, mix, LFOs and locks */
static void song_drop(int ra, int la, int rb, int lb)
{
    songrow_t *a = song_row(ra), *b = song_row(rb);
    const int ca = row_clip(a, la), cb = row_clip(b, lb);
    if (la == lb) {
        if (ra == rb || ca == cb) return;
        undo_break();
        undo_touch(U_SONG, 0, 0);
        row_set_clip(a, la, cb);
        row_set_clip(b, lb, ca);
    } else {
        const int e1 = free_clip(lb), e2 = free_clip(la);
        if (e1 < 0 || e2 < 0) { toast("no empty clip to move it into"); return; }
        {
            const float *pa = S.kit[ca][lane_trk(la)][lane_snd(la)].p, *pb = S.kit[cb][lane_trk(lb)][lane_snd(lb)].p;
            if ((lb >= TRK_PERC && lab_engine(pa) && lab_model(pa) == HORT_WTAB) || (la >= TRK_PERC && lab_engine(pb) && lab_model(pb) == HORT_WTAB)) {
                toast("WAVE is not for drums");
                return;
            }
        }
        undo_break();
        undo_touch(U_PATTERN, e1, 0);                  /* (the song last: the first undo puts the rows back, the clips it moved into stay unused) */
        undo_touch(U_PATTERN, e2, 0);
        undo_touch(U_SONG, 0, 0);
        if (!track_copy_core(ca, la, e1, lb) || !track_copy_core(cb, lb, e2, la)) {
            clip_clear(e1, lb);
            clip_clear(e2, la);
            toast("no room for more steps");
            return;
        }
        {
            const int ok1 = clip_lane_move(e1, lb, ca, la), ok2 = clip_lane_move(e2, la, cb, lb);
            if (!ok1 || !ok2) toast("locks full");
        }
        kit_send_slot(e1);
        kit_send_slot(e2);
        row_set_clip(a, la, e2);
        row_set_clip(b, lb, e1);
    }
    undo_break();
    if (!Q.playing) song_load_row(U.sel_slot);
    toastf("row %d %c and row %d %c changed places", ra + 1, "BSMKSHP"[la], rb + 1, "BSMKSHP"[lb]);
    ui_mark_dirty();
}

/* CLIPS: the clip dropped (row ra, part la) and the one where it lands (row rb, part lb) change places, notes, sound, mix, LFOs and locks, through a
 * free clip of the first part. The cursor follows the dropped clip */
static int clip_move_cell(int drow, int to, int srow, int from)   /* 0: no room for its steps; -1: its locks did not all fit */
{
    if (!track_copy_core(srow, from, drow, to)) return 0;
    return clip_lane_move(drow, to, srow, from) ? 1 : -1;
}
static void clips_drop(int ra, int la, int rb, int lb)
{
    int t, i, r1, r2, r3;
    char lab[24];
    clip_t keep;
    {
        const float *pa = S.kit[ra][lane_trk(la)][lane_snd(la)].p, *pb = S.kit[rb][lane_trk(lb)][lane_snd(lb)].p;
        if ((lb >= TRK_PERC && lab_engine(pa) && lab_model(pa) == HORT_WTAB) || (la >= TRK_PERC && lab_engine(pb) && lab_model(pb) == HORT_WTAB)) {
            toast("WAVE is not for drums");
            return;
        }
    }
    for (t = 0; t < SLOTS; t++) {                       /* the stand in: empty, in no row of the song, not one of the two rows (their undo copies are taken while it is in use) */
        if (t == ra || t == rb || clip_has_notes(t, la)) continue;
        for (i = 0; i < S.list.n && row_clip(song_row(i), la) != t; i++) {}
        if (i == S.list.n) break;
    }
    if (t == SLOTS) { toast("no empty clip to swap through"); return; }
    undo_break();
    undo_touch(U_PATTERN, ra, 0);                       /* (a row's copy is kept once the row has changed: each is touched just before its change) */
    clip_pack(&keep, t, la);                            /* (the stand in is put back as it was: no undo step of its own) */
    r1 = clip_move_cell(t, la, ra, la);
    r2 = r1 ? clip_move_cell(ra, la, rb, lb) : 0;
    if (r2 && rb != ra) undo_touch(U_PATTERN, rb, 0);
    r3 = r2 ? clip_move_cell(rb, lb, t, la) : 0;
    clip_clear(t, la);
    clip_unpack(&keep, la);
    if (!r1 || !r2 || !r3) {                            /* nothing half done: back to how it was */
        undo_break();
        if (r2) (void)undo_undo(lab, sizeof lab);       /* (the first row had changed) */
        toast("no room for more steps");
        ui_mark_dirty();
        return;
    }
    undo_break();
    clip_follow(la, ra, lb, rb);                        /* (a clip that was playing keeps playing where it went) */
    kit_send_slot(ra);
    kit_send_slot(rb);
    kit_send_slot(t);
    if (r1 < 0 || r2 < 0 || r3 < 0) toast("locks full");
    else toastf("%c%d and %c%d changed places", "BSMKSHP"[la], ra + 1, "BSMKSHP"[lb], rb + 1);
    CL.cursor = (uint8_t)rb;
    pick_focus(lb < TRK_PERC ? lb + 1 : LFO_DRUM + lb - TRK_PERC);
    U.full_redraw = 1;
    ui_mark_dirty();
}

static void copy_from_held(int b)
{
    const int to = key_lane_of(b);
    int o;
    if (U.page != PG_TRACK || to < 0 || (rec && Q.playing) || (prev.keys & (1u << BLACK_KEY[BK_MUTE]))) return;
    for (o = 0; o <= BK_S4; o++) {
        const int from = key_lane_of(o);
        if (o == b || from < 0 || from == to || !((prev.keys >> BLACK_KEY[o]) & 1u)) continue;
        if (now_ms - lane_down_t[o] < COPY_HOLD_MS) continue;
        track_copy(from, to);
        return;
    }
}

static void black_down(int b, int key)
{
    U.bk_last = b;
    if (U.page == PG_PATTERN && b <= BK_S4) {          /* CLIPS: picked now, launched on release (held: copy, clear) */
        const int to = key_lane_of(b);
        int o, copied = 0;
        lane_down_t[b] = now_ms;
        for (o = 0; o <= BK_S4 && to >= 0 && !copied; o++) {      /* another track's key held: its clip of the cursor row, copied to this track's */
            const int from = key_lane_of(o);
            if (o == b || from < 0 || from == to || !((prev.keys >> BLACK_KEY[o]) & 1u) || now_ms - lane_down_t[o] < COPY_HOLD_MS) continue;
            if (prev.keys & (1u << BLACK_KEY[BK_MUTE])) break;
            track_copy_rows(CL.cursor, from, CL.cursor, to);
            key_used[BLACK_KEY[o]] = 1;
            key_used[key] = 1;
            copied = 1;
        }
        if (copied) return;
        if (prev.keys & (1u << BLACK_KEY[BK_MUTE])) key_used[key] = 1;     /* (a mute: nothing to launch) */
        else {
            if (b != BK_P) pick_focus(b <= BK_P ? b + 1 : LFO_DRUM + b - BK_S1);   /* (D has no clip: not picked) */
            if (key_lane_of(b) >= 0 && !drag_key) {         /* held: this part's clip of the cursor row is in the hand once a knob turns */
                drag_key = (int8_t)(b + 1);
                drag_lane = (int8_t)key_lane_of(b);
                drag_row = drag_src = (int8_t)CL.cursor;
                drag_moved = 0;
                drag_t = now_ms;
            }
            U.full_redraw = 1;
            return;
        }
    }
    if (U.page == PG_SONG && (b <= BK_S4 || b == BK_MUTE)) {   /* mutes, kept with the row (no X needed) */
        key_used[key] = 1;
        if (b != BK_MUTE && key_lane_of(b) >= 0 && !drag_key) {    /* held: this part's clip is in the hand (a tap: the mute, on release) */
            drag_key = (int8_t)(b + 1);
            drag_lane = (int8_t)key_lane_of(b);
            drag_row = (int8_t)U.sel_slot;
            drag_moved = 0;
        } else if (b != BK_MUTE && !drag_key) song_mute_key(b);
        return;
    }
    if (b <= BK_S4 && (ui_on_lfo() || IS_SEL_PAGE(U.page))) {
        if (prev.keys & (1u << BLACK_KEY[BK_MUTE])) key_used[key] = 1;     /* (a mute: no pick on release) */
        else if (IS_SEL_PAGE(U.page) && rec && Q.playing) {                  /* (recording: the keys play) */
            key_used[key] = 1;
            mix_pick = 0;
        } else if (IS_MFX(U.page)) {                    /* nothing to pick */
            key_used[key] = 1;
            return;
        } else {                                       /* LFO, MIX: this one's own (picked on release) */
            pick_focus(b <= BK_P ? b + 1 : LFO_DRUM + b - BK_S1);
            U.full_redraw = 1;
            return;
        }
    }
    if (b <= BK_S4) lane_down_t[b] = now_ms;
    if (b <= BK_P) { track_pad(b, 1); copy_from_held(b); }
    else if (b <= BK_S4) {
        if (prev.keys & (1u << BLACK_KEY[BK_MUTE])) {   /* MUTE held + 1..4: that drum of D */
            key_used[BLACK_KEY[BK_MUTE]] = 1;
            sound_mute(b - BK_S1);
        } else { sound_pad(b - BK_S1); copy_from_held(b); }
    }
    else if (b == BK_CLEAR) {
        if (U.held_steps && !ui_keys() && target_mask()) { key_used[key] = 1; lock_clear(); }
        else if (rec && Q.playing && fx_mode()) {
            undo_touch(U_LANE, Q.cur_slot, 0);
            Q.erasing = 1;                           /* live: wipes the lane under the playhead */
        } else {
            U.hold_kind = 1;
            U.hold_from = now_ms;
        }
    } else if (b == BK_UNDO) {
        undo_at = now_ms;
    }
}

/* CLIPS, a part's key: where the cursor row's clip is playing it stops the part (at the clip's end), where it waits
 * to come in it does not after all, else it launches the clip */
static void clips_key_tap(int b)
{
    int l, plays = 1, waits = 1;
    const int mask = key_lanes(b), row = CL.cursor;
    for (l = 0; l < NLANE; l++) {
        if (!((mask >> l) & 1)) continue;
        waits &= CL.next[l] == row;
        plays &= CL.row[l] == row && CL.next[l] < 0 && !lane_muted(l) && !((CL.stop >> l) & 1);
    }
    if (!waits && !plays) song_leave();
    for (l = 0; l < NLANE; l++) {
        if (!((mask >> l) & 1)) continue;
        if (waits) CL.next[l] = -1;
        else if (plays) clip_stop(l);
        else clip_unmute(l, row);
    }
    U.full_redraw = 1;
}
static void black_up(int b, int key, uint32_t held)
{
    if (drag_key == b + 1) {                             /* SONG: the clip in the hand is let go (or it was a tap: the mute) */
        const int moved = drag_moved, lane = key_lane_of(b), tr = drag_row, tl = drag_lane;
        drag_key = 0;
        drag_moved = 0;
        U.full_redraw = 1;
        if (U.page == PG_SONG) {
            if (!moved) song_mute_key(b);
            else if (tr != U.sel_slot || tl != lane) song_drop(U.sel_slot, lane, tr, tl);
            return;
        }
        if (U.page == PG_PATTERN && moved) {
            key_used[key] = 1;
            if (tr != drag_src || tl != lane) clips_drop(drag_src, lane, tr, tl);
            return;
        }
        if (U.page != PG_PATTERN) return;                /* (CLIPS, no knob turned: the key does what it did) */
    }
    if (b <= BK_P && pad_held_ch == b + 1) { seq_release(b, pad_held_snd); pad_held_ch = 0; }   /* the previewed note lets go */
    if (U.page == PG_PATTERN && b <= BK_S4) {
        if (!key_used[key] && b != BK_P && held < TAP_MS) clips_key_tap(b);   /* (held: only picked. D has no clip) */
        return;
    }
    if (b <= BK_S4 && IS_SEL_PAGE(U.page)) {           /* a tap picks it, again: the sum */
        const int n = b >= BK_S1 ? LFO_DRUM + b - BK_S1 : b + 1;
        if (key_used[key]) return;
        mix_pick = (int8_t)(mix_pick != n ? n : 0);
        if (mix_pick) pick_focus(mix_pick);             /* (the page says which: no message) */
        U.full_redraw = 1;
        return;
    }
    if (b <= BK_P && ui_on_lfo()) {                    /* a tap picks the track, again: all tracks (a hold: knobs) */
        if (key_used[key]) return;
        lfo_pick = (int8_t)(lfo_pick == b + 1 && U.page != PG_MATRIX ? 0 : b + 1);
        if (lfo_pick) pick_focus(lfo_pick);
        U.full_redraw = 1;
        return;
    }
    if (b >= BK_S1 && b <= BK_S4 && ui_on_lfo()) {        /* a tap picks the drum, again: D as a whole */
        const int n = LFO_DRUM + b - BK_S1;
        if (key_used[key]) return;
        lfo_pick = (int8_t)(lfo_pick == n ? TRK_PERC + 1 : n);
        pick_focus(lfo_pick);
        U.full_redraw = 1;
        return;
    }
    if (b == BK_MUTE && !key_used[key] && U.page == PG_PATTERN) {
        const int l = cur_lane();
        clip_mute(l);
        toast_mute(lane_name(l), lane_muted(l) && CL.next[l] < 0);
        U.full_redraw = 1;
        return;
    }
    if (b == BK_MUTE && !key_used[key]) {        /* mute <-> play, however long it was held */
        if (CH[Q.cur].mute) { CH[Q.cur].mute = 0; toastf("%s is back", trk_name(Q.cur)); }
        else if (Q.cur == TRK_PERC && !Q.drums_all) { sound_mute(CH[Q.cur].last.snd & 3); return; }   /* (one drum picked) */
        else if (d_stays_on(Q.cur)) return;
        else { CH[Q.cur].mute = 1; toastf("%s muted", trk_name(Q.cur)); }
    } else if (b == BK_CLEAR) {
        Q.erasing = 0;
        if (U.hold_kind == 1) {
            U.hold_kind = 0;
            if (U.page == PG_SONG && !key_used[key] && held < TAP_MS) song_insert();   /* a tap: a new row */
        }
    } else if (b == BK_UNDO && !key_used[key]) {
        if (held < 500u) do_undo(0);
    }
}

/* ------------------------------------------------------------ buttons */

static void button_down(int b)
{
    switch (b) {
    case B_PLAY:
        seq_toggle();
        if (!IS_SCOPE(U.page)) toast(Q.playing ? "play" : "stop");   /* (its readout stays clean) */
        break;
    case B_REC:
        rec = !rec;
        toast(rec ? (IS_FX_PAGE(U.page) ? "rec: hold fx" : "rec: play the pads") : "rec off");
        break;
    case B_HOME: break;                               /* on release: STEP; held: the page map */
    case B_LFO:
        if (U.page == PG_MATRIX) go_page(PG_LFO);                                   /* LFO 1, 2, the matrix, 1 */
        else if (ui_on_lfo() && lfo_set) go_page(PG_MATRIX);
        else if (ui_on_lfo()) { lfo_set = 1; go_page(PG_LFO2); }
        else go_page(PG_LFO);
        break;
    case B_ENV:
        if (ui_pattern_held() >= 0) {                /* PATTERNS, a pattern held: its kit to all */
            key_used[WHITE_KEY[ui_pattern_held()]] = 1;
            btn_used[B_ENV] = 1;
            kit_ask_all(ui_pattern_held());
        }
        else if (IS_ENV_PAGE(U.page)) {}   /* again: on release the next, held a new sound */
        else { go_page(PG_FILTER); btn_used[B_ENV] = 1; }
        break;
    case B_EDIT:
        if (U.page != PG_SYNTH) { go_page(PG_SYNTH); btn_used[B_EDIT] = 1; }
        break;                                       /* again: on release the next page (held: a knob picks) */
    case B_GLO: go_page(U.page == PG_MIX ? PG_COMP : U.page == PG_COMP ? PG_SCOPE : U.page == PG_SCOPE ? PG_GONIO : U.page == PG_GONIO ? PG_SETUP : PG_MIX); break;
    case B_SEQ:                                   /* (on release: a white key held with it picks a pattern instead; */
        U.full_redraw = 1;                           /* (the keys light the patterns while it is down) */
        if (S.song_on && U.page != PG_SONG) { go_page(PG_SONG); btn_used[B_SEQ] = 1; }   /* in song mode, at once) */
        break;
    case B_SAVE: break;                           /* (on release: a hold keeps the evolve variation) */
    case B_ARP: {
        int h = tracks_held();
        if (h >= 0) {                             /* a track key held: humanize it, on this page */
            humanize(h);
            key_used[BLACK_KEY[BK_K + h]] = 1;
            btn_used[B_ARP] = 1;
        } else if (U.page != PG_RANDOM) { go_page(PG_RANDOM); btn_used[B_ARP] = 1; }
        break;
    }
    case B_SCL:                                       /* (on release, if nothing was done with it: keyboard mode on or off) */
        scl_held = 1;
        break;
    case B_OCTDN: case B_OCTUP:                       /* on release: page, or help with both; a step held: nudge */
        if (scl_held) { seq_transpose(b == B_OCTUP ? 12 : -12); btn_used[b] = 1; btn_used[B_SCL] = 1; break; }   /* SCL held: an octave */
        {   /* a channel's key held (step mode): OCT+ doubles its length, OCT- halves it, as on TRACKS */
            const int h = tracks_held(), d = parts_held();
            if ((h >= 0 || d >= 0) && !can_nudge() && !fx_mode() && U.page != PG_SONG && U.page != PG_PATTERN && U.page != PG_LIB) {
                if (h >= 0) key_used[BLACK_KEY[BK_K + h]] = 1;
                if (d >= 0) key_used[BLACK_KEY[BK_S1 + d]] = 1;
                length_double(b == B_OCTUP);
                btn_used[b] = 1;
                break;
            }
        }
        if (can_nudge()) { nudge(b == B_OCTUP ? 1 : -1); btn_used[b] = 1; }
        break;
    default:
        break;
    }
}

/* SEQ held on the song page: fill the song, after a question (as the Playdate's hold B). SEQ: the patterns
 * with notes, in order; SAVE: all sixteen. One undo step. */
static void song_fill(int all)
{
    int n, k = 0;
    undo_break();
    undo_touch(U_SONG, 0, 0);
    pl_memset(&S.list, 0, sizeof S.list);
    for (n = 0; n < SLOTS; n++)
        if (all || pattern_has_notes(n)) { row_set_all(song_row(k), n); song_row(k)->rep = 1; k++; }
    if (k == 0) { row_set_all(song_row(0), Q.cur_slot); song_row(0)->rep = 1; k = 1; }   /* nothing played yet */
    S.list.n = (uint8_t)k;
    Q.song_pos = 0; Q.song_play = 0;
    song_select(0);
    toastf("song: %d row%s", k, k == 1 ? "" : "s");
    ui_mark_dirty();
}

/* A kit to every pattern (2.0.2, as on the Perkons): on PATTERNS, hold a pattern and press ENV; a question, then
 * ENV again gives its kit (the sounds and their shapes) to all 16 patterns, notes kept. No undo (it would take 16
 * kits of memory): hence the question. */
/* Kits from and to the viewer page (fm1_mirror.h: a sound at a time). Taking the first sound makes the undo step,
 * the whole kit then one step; the engine gets it when it is all in. */
static int kit_in_open PL_POOL;
int ui_kit_out(int i, uint8_t *raw, int cap)
{
    const sound_t *v = &KIT(i / 4, i % 4);
    const shape_t *sh = &SHAPE(i / 4, i % 4);
    int n = 0, k;
    if (i < 0 || i > 15 || cap < 1 + NAME_N + 4 * ENG_NPARAM + 4 + ENG_NX) return 0;
    raw[n++] = ENG_NPARAM;
    for (k = 0; k < NAME_N; k++) raw[n++] = (uint8_t)(k < NAME_N - 1 ? v->name[k] & 127 : 0);
    for (k = 0; k < ENG_NPARAM; k++) {
        union { float f; uint32_t u; } x;
        x.f = v->p[k];
        raw[n++] = (uint8_t)x.u; raw[n++] = (uint8_t)(x.u >> 8); raw[n++] = (uint8_t)(x.u >> 16); raw[n++] = (uint8_t)(x.u >> 24);
    }
    raw[n++] = (uint8_t)sh->tune; raw[n++] = (uint8_t)sh->dec; raw[n++] = (uint8_t)sh->tone; raw[n++] = (uint8_t)sh->to;
    for (k = 0; k < ENG_NX; k++) raw[n++] = v->x[k];
    return n;
}
int ui_kit_in(int i, const uint8_t *raw, int n)
{
    sound_t v;
    shape_t *sh;
    int k, at = 1 + NAME_N;
    const int base = 1 + NAME_N + 4 * ENG_NPARAM + 4;
    if (i < 0 || i > 15 || (n != base && n != base + X_SAVED && n != base + X_F2END && n != base + ENG_NX) || raw[0] != ENG_NPARAM) return 0;
    for (k = 0; k < NAME_N; k++) v.name[k] = (char)(raw[1 + k] & 127);
    v.name[NAME_N - 1] = 0;
    for (k = 0; k < ENG_NPARAM; k++, at += 4) {
        union { float f; uint32_t u; } x;
        x.u = (uint32_t)raw[at] | (uint32_t)raw[at + 1] << 8 | (uint32_t)raw[at + 2] << 16 | (uint32_t)raw[at + 3] << 24;
        if (!(x.f == x.f) || x.f > 1e6f || x.f < -1e6f) return 0;   /* (not a number, or far out: not taken) */
        v.p[k] = x.f;
    }
    for (k = 0; k < ENG_NX; k++) v.x[k] = k < n - base ? raw[base + k] : 0;   /* (a kit file from before: none) */
    snd_convert(&v);
    if (!kit_in_open) { undo_break(); undo_touch(U_CLIPS, ALL_LANES, 0); kit_in_open = 1; }
    KIT(i / 4, i % 4) = v;
    sh = &SHAPE(i / 4, i % 4);
    sh->tune = (int8_t)pl_clampi((int8_t)raw[at], -12, 12);
    sh->dec = (int8_t)pl_clampi((int8_t)raw[at + 1], -8, 8);
    sh->tone = (int8_t)pl_clampi((int8_t)raw[at + 2], -10, 10);
    sh->to = (int8_t)(raw[at + 3] & 3);
    return 1;
}
void ui_kit_in_done(void)
{
    if (!kit_in_open) return;
    kit_in_open = 0;
    toast("kit loaded");
    U.full_redraw = 1;
    ui_mark_dirty();
}

int ui_pattern_held(void)                /* PATTERNS: the pattern key held, -1 none */
{
    int k;
    if (U.page != PG_PATTERN) return -1;
    for (k = 0; k < 16; k++) if ((prev.keys >> WHITE_KEY[k]) & 1u) return k;
    return -1;
}

/* a question over the page, `ms` to answer in (title 0: in place already) */
static void ask(int kind, const char *title, const char *a, const char *b, uint32_t ms)
{
    U.ask_kind = kind;
    if (title) pl_strncpy(U.ask_title, title, sizeof U.ask_title);
    pl_strncpy(U.ask_a, a, sizeof U.ask_a);
    pl_strncpy(U.ask_b, b, sizeof U.ask_b);
    U.overlay = OV_ASK;
    U.overlay_until = now_ms + ms;
}
static void kit_ask_all(int src)
{
    U.ask_arg = src;
    g_fmt(U.ask_title, sizeof U.ask_title, "KIT %02d TO ALL?", src + 1);
    ask(3, 0, "ENV again: all 16 patterns", "any other key: keep them", 6000u);
}

static void kit_to_all(int src)
{
    int n;
    for (n = 0; n < SLOTS; n++) {
        if (n == src) continue;
        pl_memcpy(S.kit[n], S.kit[src], sizeof S.kit[n]);
        pl_memcpy(S.shape[n], S.shape[src], sizeof S.shape[n]);
        S.kown[n] = 1;
    }
    S.kown[src] = 1;
    kit_send_all();
    toastf("kit %02d > all 16", src + 1);
    ui_mark_dirty();
}

/* ---- songs from the viewer page (2.0.2) */
static int xf_state PL_POOL, xf_len PL_POOL, xf_armed PL_POOL, xf_last PL_POOL;   /* (RAM is tight: in the pool) */

int ui_xfer_ask(int kind, int len)
{
    if (U.overlay == OV_ASK) return 0;           /* (another question is up) */
    U.ask_arg = kind;
    xf_len = len;
    xf_state = 2;
    if (kind == 3) ask(4, "SYNC TO FM-1?", "ENV: all songs and sounds go", "any other key: keep them", 20000u);
    else if (kind == 1) ask(4, "LOAD SONG?", "ENV: load it, unsaved goes", "any other key: keep yours", 20000u);
    else ask(4, "RESTORE BACKUP?", "ENV: all 16 songs replaced", "any other key: keep them", 20000u);
    return 1;
}
int ui_xfer_state(void) { return xf_state; }

static void xf_loaded(int lib)                   /* a song came in: as a library load does it */
{
    U.dirty = lib ? 0 : 1;
    U.bg = 0;
    song_came();
    if (U.page == PG_SONG) S.song_on = 1;
    else if (U.page == PG_PATTERN) S.song_on = 0;
    SET.lib_open = (uint8_t)lib;
    undo_reset();
    if (Q.playing) seq_start();
    U.full_redraw = 1;
}

int ui_saves_done(void)                  /* nothing waits to be written */
{
    return !U.dirty && !U.bg && !U.save_slot && !store_user_due() && !store_bg_busy();
}

static void xf_answer(int yes)
{
    if (U.ask_arg == 3) {
        sync_answer(yes);
        xf_state = 0;
        toast(yes ? "syncing..." : "kept as it was");
        return;
    }
    if (!yes) { xf_state = 0; toast(U.ask_arg == 1 ? "song kept" : "library kept"); return; }
    lib_save_flush();
    if (U.ask_arg == 1) {
        if (store_song_decode(store_snap_bytes(), xf_len) == 0) { xf_loaded(0); toast("song loaded"); xf_state = 1; }
        else { song_new(); xf_loaded(0); toast("song unreadable"); xf_state = 0; }
        store_upload_end();
    } else {
        xf_armed = 1; xf_last = 0; xf_state = 1;
        toast("restoring...");
    }
}

int ui_xfer_slot(int slot, int len)
{
    int ok;
    if (!xf_armed || slot < 1 || slot > 16) return 0;
    if (len <= 0) { int b, p; ok = !plat_slot_info(slot, &b, &p) || plat_delete_slot(slot) == 0; }
    else {
        ok = store_song_decode(store_snap_bytes(), len) == 0 && plat_save_slot(slot) == 0;
        if (ok) xf_last = slot;
    }
    store_upload_end();
    return ok;
}
int ui_xfer_user(int len)
{
    int ok;
    if (!xf_armed) return 0;
    ok = store_user_decode(store_snap_bytes(), len) == 0 && plat_save_user() == 0;
    store_upload_end();
    return ok;
}
void ui_xfer_done(void)
{
    if (!xf_armed) return;
    xf_armed = 0;
    if (xf_last && plat_load_slot(xf_last) == 0) { store_autosave_is(xf_last); xf_loaded(xf_last); }
    else { song_new(); xf_loaded(0); }
    plat_set_palette(SET.palette, SET.invert);
    toastf("backup restored");
}

static void song_ask_fill(void) { ask(2, "FILL SONG?", "SEQ: patterns with notes", "SAVE: all 16 in order", 6000u); }

static void save_press(void)
{
        if (U.ask_kind == 1) {                        /* the second press: overwrite */
            U.ask_kind = 0;
            U.overlay = OV_NONE;
            lib_save(U.ask_arg);
        } else if (IS_ENV_PAGE(U.page) || U.page == PG_SYNTH) {
            save_sound();
        } else if (U.page != PG_LIB) {
            go_page(PG_LIB);
        } else {
            int bpm, pats;
            if (!plat_slot_info(U.lib_sel + 1, &bpm, &pats) || SET.lib_open == U.lib_sel + 1) {
                lib_save(U.lib_sel);
            } else {
                U.ask_arg = U.lib_sel;
                g_fmt(U.ask_title, sizeof U.ask_title, "OVERWRITE %02d?", U.lib_sel + 1);
                ask(1, 0, "SAVE again: save over it", "any other key: keep it", 4000u);
            }
        }
}

/* page k of a track of n steps once it is `to` long: the new steps are the first n again */
static void double_page(step_t *buf, const track_t *t, int k, int n, int to)
{
    int i;
    for (i = 0; i < STEPS; i++) buf[i] = *trk_step(t, k * STEPS + i);
    for (i = pl_maxi(n, k * STEPS); i < pl_mini(to, (k + 1) * STEPS); i++) buf[i - k * STEPS] = *trk_step(t, i - n);
}

static int double_need(void)                 /* the pages the song doesn't already hold */
{
    step_t buf[STEPS];
    int l, k, need = 0;
    for (l = 0; l < NLANE; l++) {
        const track_t *t = &TRK(l);
        const int n = trk_len(t), to = pl_mini(2 * n, MAXSTEPS);
        if (!lane_picked(l)) continue;
        for (k = pl_maxi(n / STEPS, 1); k * STEPS < to; k++) {
            double_page(buf, t, k, n, to);
            if (page_noted_in(buf) && !page_find(buf)) need++;
        }
    }
    return need;
}

/* TRACKS, OCT+: the track twice as long, its steps and their locks again in the new half. OCT-: half as long,
 * nothing deleted. With all drums picked: all four */
static void length_double(int up)
{
    int l, i, len = 0;
    undo_drums_or_track();
    if (up && !pages_room(double_need()) && !pages_room(double_need())) {   /* no room for the copies: nothing */
        toast("no room for more steps");                                     /* changes */
        return;
    }
    for (l = 0; l < NLANE; l++) {
        track_t *t = &TRK(l);
        const int n = trk_len(t), to = up ? pl_mini(2 * n, MAXSTEPS) : pl_maxi(n / 2, 1);
        if (!lane_picked(l)) continue;
        if (up) {
            for (i = n / STEPS; i * STEPS < to; i++) {
                step_t buf[STEPS];
                double_page(buf, t, i, n, to);
                (void)trk_page_put(t, i, buf);
            }
            lk_double(CL.row[l], l, n);
        }
        t->len = (uint8_t)to;
        len = to;
    }
    toastf("%s: %d steps", all_drums() ? trk_name(TRK_PERC) : lane_name(cur_lane()), len);
    ui_mark_dirty();
}

static void button_up(int b, uint32_t held)
{
    if (b == B_SCL) {                                /* a tap: keyboard mode on or off (held, with a key or OCT: it transposed) */
        scl_held = 0;
        if (!btn_used[B_SCL] && held < TAP_MS) keys_toggle_to(!keys_on);
        U.full_redraw = 1;
    }
    if (b == B_SAVE && !btn_used[B_SAVE]) save_press();
    if (b == B_SEQ) U.full_redraw = 1;
    if (b == B_SEQ && !btn_used[B_SEQ] && (U.page == PG_SONG || held < TAP_MS))   /* (held: only a look) */
        go_page(U.page == PG_SONG ? PG_PATTERN : U.page == PG_PATTERN ? PG_SONG : PG_PATTERN);
    if (b == B_HOME && !btn_used[B_HOME] && held < NAV_HOLD_MS) go_page(U.page == PG_STEP ? PG_TRACK : PG_STEP);   /* again: TRACKS */
    if (b == B_FX && !btn_used[B_FX] && held < TAP_MS)
        go_page(IS_FX_PAGE(U.page) && U.page != PG_PHASER ? (U.page == PG_VERB ? PG_DIST : U.page + 1) : PG_FX);   /* again: DELAY, REVERB, DIST, CHORUS, PHASER */
    if (b == B_ARP && U.page == PG_RANDOM && !btn_used[B_ARP]) roll();
    if (b == B_ENV && IS_ENV_PAGE(U.page) && !btn_used[B_ENV]) go_page(U.page == PG_ENV2 ? PG_FILTER : U.page + 1);
    if (b == B_EDIT && U.page == PG_SYNTH && !btn_used[B_EDIT]) { U.sub = (U.sub + 1) % lab_ncols(Q.cur, snd_cur()); U.full_redraw = 1; }
    if ((b == B_OCTDN || b == B_OCTUP) && !btn_used[b] && U.page == PG_SONG) go_page(PG_PATTERN);   /* as SEQ there */
    else if ((b == B_OCTDN || b == B_OCTUP) && !btn_used[b] && U.page == PG_PATTERN) song_capture();   /* CLIPS: the clips playing as a song row */
    else if ((b == B_OCTDN || b == B_OCTUP) && !btn_used[b] && ui_keys()) keys_octave(b == B_OCTUP ? 1 : -1);
    else if ((b == B_OCTDN || b == B_OCTUP) && !btn_used[b] && U.page == PG_TRACK) length_double(b == B_OCTUP);
    else if ((b == B_OCTDN || b == B_OCTUP) && !btn_used[b] && trk_len(&TRK(cur_lane())) > STEPS) {
        const int n = trk_npages(&TRK(cur_lane()));   /* a long track: its pages of steps */
        U.view = (ui_page(cur_lane()) + (b == B_OCTUP ? 1 : n - 1)) % n;
        U.held_steps = 0;
        U.full_redraw = 1;
    }
    else if ((b == B_OCTDN || b == B_OCTUP) && !btn_used[b]) {
        int p = U.page + (b == B_OCTUP ? 1 : -1);
        go_page((p + NPAGES) % NPAGES);
    }
}

/* ------------------------------------------------------------ the frame */

static void help_input(uint32_t bp, uint32_t kp)
{
    if (bp & (1u << B_OCTUP)) U.help = U.help % 5 + 1;
    else if (bp & (1u << B_OCTDN)) U.help = (U.help + 3) % 5 + 1;
    else if (bp || kp) U.help = 0;
    U.full_redraw = 1;
}

/* Saving. Autosave: 4 s after the last change. Stopped: at once. Playing: in the background, a few bytes a
 * frame and no erase (the audio and the sequencer keep running); so are library saves and settings. It
 * needs sectors erased ahead, which happens while stopped and idle (store_prep_step); without them a save
 * waits for the stop, except a SAVE: that one plays to the bar line, holds there, writes, erases the room
 * again and goes on (not while following another clock, which cannot be held). A background save can also stall (no write while a computer records over USB): once
 * stopped it is given up and written the ordinary way, or it would be gone at power-off */
static void saves_run(void)
{
    if (sync_writing()) return;          /* (the flash is being replaced) */
    int idle = now_ms - U.last_input >= 2000u, r, k;
    if (Q.brk && Q.playing) {                     /* the break of a SAVE with no erased room */
        if (Q.brk == BRK_HELD && (int32_t)(eng_now() - Q.brk_at) >= 0) Q.brk = BRK_FLASH;   /* (muted next frame) */
        else if (Q.brk == BRK_FLASH) {            /* one thing a frame: the save, the settings, then the erases */
            if (U.save_slot) lib_save_flush();
            else if (store_user_due()) plat_save_user();
            else if (!store_prep_step()) seq_resume();
        }
        return;
    }
    if (!Q.playing && idle && U.bg && U.bg != BG_LIBRARY) {     /* an erase silences ~20 ms: once nothing was played for 2 s */
        if (U.bg == BG_USER) plat_save_user();
        else { U.dirty = 0; plat_save_slot(0); }           /* (drops the background one) */
        U.bg = BG_NONE;
    } else if (U.bg) {
        if (U.bg == BG_LIBRARY && !Q.playing && now_ms - U.bg_try_at > 4000u) { lib_save_flush(); return; }   /* (stalled: the ordinary way) */
        for (k = 0, r = 1; r > 0 && k < (U.bg == BG_LIBRARY ? (Q.playing ? 4 : 8) : 1); k++) r = Q.playing ? store_bg_step() : store_bg_step_now();   /* asked for: sooner */
        if (r > 0 && U.bg == BG_LIBRARY && now_ms - U.save_msg_at >= 300u) {     /* how far it is: the message stays up and moves */
            const int pc = store_bg_progress();
            if (pc != U.save_pc) { U.save_pc = (int8_t)pc; U.save_pc_at = now_ms; }
            U.save_msg_at = now_ms;
            if (Q.playing && now_ms - U.save_pc_at > 3000u) {                   /* no write has got through for 3 s (a write takes 2.3 ms here: no room in a 2.9 ms gap) */
                U.save_pc_at = 0;
                if (!seq_following()) {                                         /* a break at the bar line, the whole save at once (a few ms) */
                    U.save_slot = U.bg_slot;
                    U.bg = BG_NONE;
                    Q.brk = BRK_ASKED;
                    toast_for("saving at the bar line...", 2500u);
                } else toast_for("saves when you stop", 2500u);
            } else if (U.save_pc_at) toastf("saving %02d... %d%%", U.bg_slot, pc);
        }
        if (r > 0) return;
        if (U.bg == BG_AUTO && r < 0) U.dirty = 1;
        if (U.bg == BG_LIBRARY && r < 0 && !U.save_slot) U.save_slot = U.bg_slot;   /* cancelled: again */
        k = U.bg;
        U.bg = BG_NONE;                                    /* (a failed settings save stays due) */
        if (k == BG_LIBRARY && !r) lib_saved(U.bg_slot - 1);
    } else if (U.save_slot && !Q.playing) {                  /* stopped: start it now; no erased room: one sector erased a frame (the screen goes on between) */
        if (store_bg_start(U.save_slot) == 0) { U.bg = BG_LIBRARY; U.bg_slot = U.save_slot; U.save_slot = 0; U.dirty = 0; U.bg_try_at = now_ms; U.save_pc = -1; U.save_pc_at = now_ms; }
        else if (!store_prep_step()) lib_save_flush();       /* (nothing left to erase: the whole save at once) */
    } else if (U.save_slot && Q.playing && now_ms - U.bg_try_at >= 100u) {
        U.bg_try_at = now_ms;
        if (store_bg_start(U.save_slot) == 0) { U.bg = BG_LIBRARY; U.bg_slot = U.save_slot; U.save_slot = 0; U.dirty = 0; U.save_pc = -1; U.save_pc_at = now_ms; }
        else if (!seq_following()) Q.brk = BRK_ASKED;      /* no erased room: a break at the bar line */
        else if (!U.save_told) { U.save_told = 1; toast("saves at stop"); }
    } else if (store_user_due() && (Q.playing || idle) && now_ms - U.user_try_at >= 500u) {
        U.user_try_at = now_ms;
        if (!Q.playing) plat_save_user();
        else if (store_bg_user() == 0) U.bg = BG_USER;
    } else if (U.dirty && now_ms - U.last_edit > 4000u) {
        if (!Q.playing) {
            if (!idle) return;
            U.dirty = 0;
            plat_save_slot(0);
        } else if (now_ms - U.bg_try_at >= 1000u) {
            U.bg_try_at = now_ms;
            if (store_bg_start(0) == 0) { U.dirty = 0; U.bg = BG_AUTO; }
        }
    } else if (!U.dirty && !Q.playing && now_ms - U.last_edit > 4000u && now_ms - U.last_input > 4000u &&
               now_ms - U.prep_at >= 250u) {
        U.prep_at = now_ms;
        store_prep_step();
    }
}

/* the compressor's picture: what it hears and what it takes off now (dB), and the reduction lately */
static void comp_feed(void)
{
    static uint8_t odd PL_POOL;
    eng_meter_t cm;
    float level, gr;
    int i;
    eng_meter_levels(&cm);
    level = cm.cin > 1e-6f ? 3.0103f * pl_log2f(cm.cin) : -60.0f;
    gr = cm.gr < 0.999f ? -6.0206f * pl_log2f(1.0f - cm.gr) : 48.0f;
    U.comp_in = level > U.comp_in ? level : pl_maxf(level, U.comp_in - 40.0f * U.dt);
    U.comp_gr = gr > U.comp_gr ? gr : pl_maxf(gr, U.comp_gr - 40.0f * U.dt);
    if ((odd ^= 1) != 0) {
        for (i = 0; i < (int)sizeof U.comp_hist - 1; i++) U.comp_hist[i] = U.comp_hist[i + 1];
        U.comp_hist[i] = (uint8_t)pl_clampi((int)(U.comp_gr * 4.0f + 0.5f), 0, 255);
    }
}

static void presses_spent(uint32_t bp, uint32_t kp)   /* these buttons and keys have done their job */
{
    int i;
    for (i = 0; i < NBTN; i++) if ((bp >> i) & 1u) btn_used[i] = 1;
    for (i = 0; i < NKEYS; i++) if ((kp >> i) & 1u) key_used[i] = 1;
}

void ui_frame(const pl_input_t *real)
{
    pl_input_t quiet = *real;
    const pl_input_t *in = real;
    uint32_t bp = in->buttons & ~prev.buttons, br = ~in->buttons & prev.buttons;
    uint32_t kp = in->keys & ~prev.keys, kr = ~in->keys & prev.keys;
    uint32_t both = (1u << B_OCTDN) | (1u << B_OCTUP);
    int i;
    frame++;
    if (sync_writing()) {                /* the saved data is being replaced: the panel waits */
        quiet.buttons = 0;
        quiet.keys = 0;
        pl_memset(quiet.enc, 0, sizeof quiet.enc);
        in = &quiet;
        bp = kp = 0;
        br = prev.buttons;
        kr = prev.keys;
    }
    if (in->buttons || in->keys) U.last_input = now_ms;
    for (i = 0; i < NENC; i++) if (in->enc[i]) U.last_input = now_ms;

    /* OCT- + OCT+: tap both = help, hold 5 s = update mode */
    if ((in->buttons & both) == both) {
        if (!both_at) both_at = now_ms ? now_ms : 1;
        btn_used[B_OCTDN] = btn_used[B_OCTUP] = 1;
        if (now_ms - both_at > 2000u) {
            int left = (int)((5000u - (now_ms - both_at) + 999u) / 1000u);
            if (now_ms - both_at >= 5000u) {
                lib_save_flush();
                if (store_user_due()) { Q.playing = 0; plat_save_user(); }
                plat_uboot();
            }
            if (left != U.uboot_left) { U.uboot_left = left; U.full_redraw = 1; }
        }
        bp &= ~both;
    } else {
        if (both_at && (in->buttons & both) == 0) {
            if (now_ms - both_at < 1000u) { U.help = U.help ? 0 : 1; U.full_redraw = 1; }
            both_at = 0;
            br &= ~both;
        }
        if (U.uboot_left) { U.uboot_left = 0; U.full_redraw = 1; toast("update cancelled"); }
    }

    if (U.help) {                                     /* help pages: OCT turns, anything else closes */
        if (bp || kp) help_input(bp, kp);
        prev = *in;
        presses_spent(~0u, ~0u);
        goto rest;
    }
    if (U.overlay == OV_ASK && U.ask_kind >= 2 && (bp || kp || now_ms > U.overlay_until)) {
        const int kind = U.ask_kind, env = (int)((bp >> B_ENV) & 1u);
        U.ask_kind = 0;
        U.overlay = OV_NONE;
        U.full_redraw = 1;
        if (kind == 2) {                              /* the fill question: SEQ or SAVE answers */
            if (bp & (1u << B_SEQ | 1u << B_SAVE)) song_fill((bp >> B_SAVE) & 1u);
            else toast("song kept");
        } else if (kind == 3) {                       /* the kit question: ENV answers, anything else keeps */
            if (env) kit_to_all(U.ask_arg);
            else toast("kits kept");
        } else {
            xf_answer(env);                           /* a song from the viewer page: ENV takes it */
        }
        presses_spent(bp, kp);
        bp = 0;
        kp = 0;
    }
    if (U.overlay == OV_ASK && (bp & ~(1u << B_SAVE) || kp || now_ms > U.overlay_until)) {
        U.ask_kind = 0;                               /* any other key cancels */
        U.overlay = OV_NONE;
        toast("not saved");
        bp &= (1u << B_SAVE);
        kp = 0;
    }

    if (U.nav) {                                      /* the page map, as on the Playdate: HOME held, SELECT picks,
                                                       * letting go of HOME goes there (a white key: at once) */
        int d = in->enc[E_SELECT];
        while (d > 0) { do U.nav_sel = (U.nav_sel + 1) & 15; while (NAV_SLOT[U.nav_sel] == NAV_EMPTY); d--; }
        while (d < 0) { do U.nav_sel = (U.nav_sel + 15) & 15; while (NAV_SLOT[U.nav_sel] == NAV_EMPTY); d++; }
        if ((br & (1u << B_HOME)) || !((in->buttons >> B_HOME) & 1u)) nav_go(U.nav_sel);
        else if (bp) { U.nav = 0; U.full_redraw = 1; }
        else if (kp)
            for (i = 0; i < 16; i++)
                if (((kp >> WHITE_KEY[i]) & 1u) && NAV_SLOT[i] != NAV_EMPTY) { nav_go(i); break; }
        prev = *in;
        presses_spent(~0u, ~0u);
        goto rest;
    }

    /* buttons */
    edit_held = (uint8_t)((in->buttons >> B_EDIT) & 1u);
    for (i = 0; i < NBTN; i++) {
        if ((bp >> i) & 1u) { btn_at[i] = now_ms; btn_used[i] = 0; button_down(i); }
    }
    for (i = 0; i < NBTN; i++)
        if ((br >> i) & 1u) button_up(i, now_ms - btn_at[i]);
    /* HOME held: the page map, on the page you are on */
    if (((in->buttons >> B_HOME) & 1u) && !btn_used[B_HOME] && now_ms - btn_at[B_HOME] >= NAV_HOLD_MS) {
        btn_used[B_HOME] = 1;
        U.nav = 1;
        U.nav_sel = 0;
        for (i = 0; i < 16; i++) if (NAV_SLOT[i] == U.page) U.nav_sel = i;
        U.full_redraw = 1;
    }
    /* SAVE held with an evolve variation running: it becomes a new pattern, in the next empty slot */
    if (((in->buttons >> B_SAVE) & 1u) && !btn_used[B_SAVE] && U.ask_kind == 0 && (ev_any() || U.page == PG_RANDOM) && now_ms - btn_at[B_SAVE] >= HOLD_MS) {
        int d = ev_save_new();
        char msg[32];
        btn_used[B_SAVE] = 1;
        if (d >= 0) g_fmt(msg, sizeof msg, ev_any() ? "variation > pattern %02d" : "saved as pattern %02d", d + 1);
        else if (d == -1) pl_strncpy(msg, "pattern empty", sizeof msg);
        else pl_strncpy(msg, d == -2 ? "no empty pattern" : "no room for more steps", sizeof msg);
        toast(msg);
        ui_mark_dirty();
    }
    /* SEQ held on SONG: fill the song, after a question */
    if (((in->buttons >> B_SEQ) & 1u) && U.page == PG_SONG && !btn_used[B_SEQ] && U.ask_kind == 0 && now_ms - btn_at[B_SEQ] >= HOLD_MS) {
        btn_used[B_SEQ] = 1;
        song_ask_fill();
    }
    /* ARP held on RANDOM: another sound for the picked track or drum */
    if (((in->buttons >> B_ENV) & 1u) && IS_ENV_PAGE(U.page) && !btn_used[B_ENV] && U.ask_kind == 0 && now_ms - btn_at[B_ENV] >= HOLD_MS) {
        btn_used[B_ENV] = 1;                         /* ENV held on FILTER or ADSR: another preset for this sound */
        new_sound();
    }
    if (((in->buttons >> B_ARP) & 1u) && U.page == PG_RANDOM && !btn_used[B_ARP] && now_ms - btn_at[B_ARP] >= HOLD_MS) {
        btn_used[B_ARP] = 1;
        sound_roll();
    }

    /* keys: presses, then releases */
    prev.buttons = in->buttons;                       /* (fx_mode reads the FX button) */
    for (i = 0; i < NKEYS; i++) {
        if (!((kp >> i) & 1u)) continue;
        key_at[i] = now_ms;
        key_used[i] = 0;
        if (white_of[i] >= 0 && ((in->buttons >> B_SEQ) & 1u) && !S.song_on) {   /* SEQ held + a white key: that
                                                       * pattern, from any page (playing: after this one) */
            const int w = white_of[i];
            pattern_pick(w);
            if (!Q.playing) { toastf("row %d", w + 1); }
            btn_used[B_SEQ] = 1;
            key_used[i] = 1;
            jumped |= 1u << i;
            prev.keys |= 1u << i;
            continue;
        }
        if (scl_held && !fx_mode()) {                  /* SCL held: the sequence moves so its root is this key */
            seq_root_to(keys_pit(i));
            btn_used[B_SCL] = 1;
            key_used[i] = 1;
            jumped |= 1u << i;
            prev.keys |= 1u << i;
            continue;
        }
        if (keys_live()) { key_used[i] = 1; keys_note(i); prev.keys |= 1u << i; continue; }
        if (white_of[i] >= 0) white_down(white_of[i], i);
        else black_down(black_of[i], i);
        prev.keys |= 1u << i;
    }
    for (i = 0; i < NKEYS; i++) {
        if (!((kr >> i) & 1u)) continue;
        if ((jumped >> i) & 1u) { jumped &= ~(1u << i); continue; }   /* (it picked a pattern: nothing more) */
        if (keys_live() && key_used[i]) {
            if (keys_last == i && keys_held_ch) { if (seq_release(keys_held_ch - 1, keys_held_snd)) ui_mark_dirty(); keys_held_ch = 0; }   /* the held note lets go */
            continue;
        }
        if (white_of[i] >= 0) white_up(white_of[i], i, now_ms - key_at[i]);
        else black_up(black_of[i], i, now_ms - key_at[i]);
    }
    /* FX released: every effect it held goes off */
    if (!fx_mode())
        for (i = 0; i < NFX; i++) if (!((grid_fx >> i) & 1u)) Q.fx_live[i] = 0;   /* (the Launchpad's stay) */

    /* holds: UNDO -> redo, CLEAR -> clear, a library slot -> load */
    {
        int uk = BLACK_KEY[BK_UNDO];
        if (((in->keys >> uk) & 1u) && !key_used[uk] && now_ms - key_at[uk] >= 500u) {
            key_used[uk] = 1;
            do_undo(1);
        }
    }
    if (U.page == PG_LIB && !fx_mode())
        for (i = 0; i < 16; i++) {
            int k = WHITE_KEY[i];
            if (((in->keys >> k) & 1u) && !key_used[k]) {
                if (U.hold_kind != 2 || U.hold_arg != i) { U.hold_kind = 2; U.hold_arg = i; U.hold_from = key_at[k]; }
            }
        }
    if (U.hold_kind) {
        uint32_t need = U.hold_kind == 2 ? 700u : HOLD_MS;
        U.hold_frac = pl_u2f(now_ms - U.hold_from) / pl_u2f(need);
        if (U.hold_frac >= 1.0f) {
            int kind = U.hold_kind;
            U.hold_kind = 0;
            if (kind != 2) { key_used[BLACK_KEY[BK_CLEAR]] = 1; clear_action(); }
            else { key_used[WHITE_KEY[U.hold_arg]] = 1; U.lib_sel = U.hold_arg; lib_load(U.hold_arg); }
        }
    }

    /* encoders */
    if (in->enc[E_SELECT]) {
        int d = in->enc[E_SELECT];
        if (!select_turn(d)) {                         /* (a page with nothing to select: the tempo, as ever) */
            if (d > 2 || d < -2) d *= 3;
            S.bpm = (uint8_t)pl_clampi(S.bpm + d, 40, 240);
            U.overlay = OV_TEMPO;
            U.overlay_until = now_ms + 1400u;
            ui_mark_dirty();
        }
    }
    if (in->enc[E_ALGO]) {
        step_t *t[STEPS];
        const uint32_t oct = in->buttons & both;
        if (U.held_steps && !ui_keys() && edit_targets(t)) lock_level(in->enc[E_ALGO]);
        else if (oct && oct != both) {
            const int verb = oct == (1u << B_OCTUP);
            const tmix_t *mx;
            send_turn(in->enc[E_ALGO], verb);
            btn_used[verb ? B_OCTUP : B_OCTDN] = 1;        /* (no page or octave change on release) */
            mx = ui_algo_mix();
            toastf("%s: %s send %d%%",
                  (Q.cur != TRK_PERC || Q.drums_all) ? trk_name(Q.cur) : part_name(CH[TRK_PERC].last.snd & 3),
                  verb ? "reverb" : "delay", verb ? mx->verb : mx->dly);
            U.overlay = verb ? OV_VERB : OV_DELAY;
            U.overlay_until = now_ms + 1400u;
            U.full_redraw = 1;
        } else {
            const tmix_t *mx;
            algo_turn(in->enc[E_ALGO]);
            mx = ui_algo_mix();                             /* a popup at the bottom, the screen stays */
            toastf("%s: gain %d%%  drive %d%%",
                  (Q.cur != TRK_PERC || Q.drums_all) ? trk_name(Q.cur) : part_name(CH[TRK_PERC].last.snd & 3), mx->lev, mx->drive);
            U.overlay = OV_LEVEL;
            U.overlay_until = now_ms + 1400u;
            U.full_redraw = 1;
        }
        ui_mark_dirty();
    }
    if (in->enc[E_PRESETS] && U.held_steps && !ui_keys() && first_held() >= 0) {
        const int e = in->enc[E_PRESETS];
        lock_preset(e > 0 ? 1 : -1, e > 0 ? e : -e);
        ui_mark_dirty();
    } else if (in->enc[E_PRESETS]) {
        int d = in->enc[E_PRESETS] > 0 ? 1 : -1, n = in->enc[E_PRESETS] > 0 ? in->enc[E_PRESETS] : -in->enc[E_PRESETS];
        undo_touch(U_SOUND, Q.cur, snd_cur());
        while (n--) lab_browse(Q.cur, snd_cur(), d);
        U.overlay = OV_PRESET;
        U.overlay_until = now_ms + 1600u;
        ui_mark_dirty();
    }
    for (i = 0; i < 4; i++)
        if (in->enc[E_K1 + i]) {
            if (i >= 2 && U.overlay == OV_PRESET && now_ms < U.overlay_until) {   /* the presets popup: KNOB 3 jumps to the next role, KNOB 4 to the next source */
                int n = in->enc[E_K1 + i];
                const int d = n > 0 ? 1 : -1;
                undo_touch(U_SOUND, Q.cur, snd_cur());
                for (n = n > 0 ? n : -n; n--; ) lab_jump(Q.cur, snd_cur(), i - 2, d);
                U.overlay_until = now_ms + 1600u;
                ui_mark_dirty();
                continue;
            }
            knob(i, in->enc[E_K1 + i]); U.kb_focus_t = now_ms; U.kb_last = i;
        }
    {   /* a black key that needs a word in the band: a sound (its name), clear and undo (they want a hold).
         * Tracks show on the rail, mute on its light: they leave the band alone */
        uint32_t bk = 0;
        for (i = BK_S1; i <= BK_S4; i++) if (U.page != PG_SONG) bk |= 1u << BLACK_KEY[i];
        bk |= 1u << BLACK_KEY[BK_CLEAR] | 1u << BLACK_KEY[BK_UNDO];
        if (in->keys & bk) U.ks_focus_t = now_ms;
    }

rest:
    peek_update();
    prev = *in;
    if (!in->buttons && !in->keys && !U.held_steps) pages_tidy();   /* (no step in hand: equal pages may be one) */
    if (U.overlay != OV_NONE && U.overlay != OV_ASK && now_ms > U.overlay_until) { U.overlay = OV_NONE; U.full_redraw = 1; }

    /* the pattern in use always has a kit of its own */
    if (!S.kown[Q.cur_slot]) S.kown[Q.cur_slot] = 1;
    for (i = 0; i < NLANE; i++) S.kown[CL.row[i]] = 1;
    if (rec && Q.playing && !fx_mode()) undo_touch(U_CLIPS, ALL_LANES, 0);   /* a take is one undo step */
    for (i = 0; i < NTRK; i++) if (U.pad_flash[i]) { U.pad_flash[i]--; U.full_redraw = 1; }

    /* the sequencer: punch-in, recording, scheduling */
    Q.live_bits = 0;
    for (i = 0; i < NFX; i++) if (Q.fx_live[i]) Q.live_bits |= (uint16_t)(1u << i);
    if (Q.focus_fx >= 0 && !Q.fx_live[Q.focus_fx] && U.page != PG_FX) Q.focus_fx = -1;
    Q.rec_arm = rec && Q.playing && (Q.live_bits || Q.erasing);
    if (Q.rec_arm && Q.live_bits) ui_mark_dirty();
    seq_apply_fx();
    seq_schedule(0);
    undo_tick();

    saves_run();
    if (U.toast_new) { if (U.toast_new == 1) U.toast_new = 2; else { U.toast_new = 0; U.toast_at = now_ms; } }
    if (U.toast_on && now_ms - U.toast_at > U.toast_len) { U.toast_on = 0; U.full_redraw = 1; }
    for (i = 0; i < STEPS; i++) {
        if (U.pop[i] < 99) U.pop[i]++;
        if (U.ghost[i] < 99) U.ghost[i]++;
        if (Q.lane_pop[i] < 99) Q.lane_pop[i]++;
    }
    ui_leds();
    if (U.page == PG_COMP) comp_feed();
    ui_draw();
}

int ui_rec_armed(void) { return rec; }

/* ------------------------------------------------------------ LEDs */

static int playhead_step(int ch)
{
    if (!Q.playing) return -1;
    return CH[ch].shown;
}

/* did this lane's step sound just now? (a step that did not play leaves its time in the past) */
static int lane_hit_now(int lane, uint32_t now, uint32_t sp)
{
    uint32_t hit = Q.hit_at[lane][CH[lane].shown >= 0 ? CH[lane].shown % STEPS : 0];
    return Q.playing && (int32_t)(now - hit) >= 0 && now - hit < sp / 2u;
}

void ui_leds(void)
{
    static const uint8_t PAGE_BTN[NPAGES] = {B_HOME, B_HOME, B_ENV, B_ENV, B_ENV, B_ENV, B_EDIT, B_ARP, B_FX, B_FX, B_FX, B_FX, B_FX, B_FX, B_FX,
                                              B_GLO, B_SEQ, B_SEQ, B_SAVE, B_GLO, B_LFO, B_LFO, B_LFO, B_GLO, B_GLO};
    int i, w, beat;
    uint32_t sp = pl_f2u(seq_step_samples()), now = eng_now();
    uint8_t back = SET.leds ? LED_MID : LED_OFF;        /* the buttons' backlight: the printing reads on the black case (the glow is too faint) */
    for (i = 0; i < NBTN; i++) pl_leds[i] = back;
    for (; i < NLEDS; i++) pl_leds[i] = LED_GLOW;
    pl_leds[PAGE_BTN[U.page]] = LED_ON;
    if (ui_keys()) pl_leds[B_SCL] = ((now / 30000u) & 1u) ? LED_ON : LED_OFF;   /* the keyboard: SCL blinks slowly */
    beat = Q.playing && (int32_t)(now - Q.beat_at) >= 0 && now - Q.beat_at < sp;
    if (Q.playing) pl_leds[B_PLAY] = beat ? LED_MID : LED_ON;   /* playing: lit, a dip on each beat (the backlight is the mid level) */
    if (rec) pl_leds[B_REC] = Q.rec_arm ? LED_ON : LED_BREATH;
    pl_leds[B_FX] = Q.live_bits ? LED_ON : (Q.shown_bits ? LED_BREATH : back);

    /* white keys */
    for (w = 0; w < 16; w++) {
        uint8_t *l = &pl_leds[NBTN + WHITE_KEY[w]];
        const int peek = ((prev.buttons >> B_SEQ) & 1u) && !S.song_on;   /* SEQ held: the patterns, on any page */
        if (fx_mode() && !peek) {
            *l = Q.fx_live[w] ? LED_ON : ((Q.shown_bits >> w) & 1u) ? LED_MID : LED_OFF;
        } else if (U.page == PG_PATTERN || peek) {
            *l = (Q.queued == w) ? LED_BREATH : (Q.cur_slot == w) ? LED_ON : pattern_has_notes(w) ? LED_MID : LED_OFF;
        } else if (U.page == PG_SONG) {
            const int r = song_row_playing();        /* the selected row's pattern lit, the playing one breathing */
            *l = (row_clip(song_row(U.sel_slot), CL.part) == w) ? LED_ON : (r >= 0 && row_clip(song_row(r), CL.part) == w) ? LED_BREATH
                 : pattern_has_notes(w) ? LED_MID : LED_OFF;
        } else if (U.page == PG_LIB) {
            int bpm, pats;
            *l = (U.lib_sel == w) ? LED_BREATH : (SET.lib_open == w + 1) ? LED_ON
                 : plat_slot_info(w + 1, &bpm, &pats) ? LED_MID : LED_OFF;
        } else {
            const track_t *tr = &TRK(cur_lane());
            const int at = view_base() + w;
            const step_t *st = trk_step(tr, at);
            int head = playhead_step(cur_lane()) == at;
            if (at >= tr->len) *l = LED_OFF;
            else if (st->on) *l = head ? LED_OFF : (st->prob < 100 || st->met > 1) ? LED_MID : LED_ON;
            else *l = head ? LED_ON : (w % 4 == 0) ? LED_GLOW : LED_OFF;   /* an empty 1, 5, 9, 13: a faint glow, the count of four */
            if ((U.held_steps >> w) & 1u) *l = LED_ON;
        }
    }
    /* black keys */
#define HIT_NOW(lane) lane_hit_now(lane, now, sp)
    for (i = 0; i < 4; i++) {
        uint8_t *l = &pl_leds[NBTN + BLACK_KEY[BK_K + i]];
        int flash = 0, l2;
        for (l2 = 0; l2 < NLANE; l2++)
            if (lane_trk(l2) == i && HIT_NOW(l2)) flash = 1;
        if (i == TRK_PERC && Q.cur == TRK_PERC)         /* D: lit only with all four picked */
            *l = CH[i].mute ? LED_OFF : Q.drums_all ? LED_ON : LED_GLOW;
        else *l = CH[i].mute ? LED_OFF : (i == Q.cur || flash) ? LED_ON : LED_GLOW;
        if (IS_SEL_PAGE(U.page) || ui_on_lfo())        /* MIX, LFO: lit only the one the knobs set */
            *l = CH[i].mute ? LED_OFF : (IS_SEL_PAGE(U.page) ? ui_mix_sel() : LFO_OF(ui_lfo_sel())) == i + 1 ? LED_ON
               : flash ? LED_MID : LED_GLOW;
    }
    for (i = 0; i < 4; i++) {           /* the drum keys: the picked lit (all four with D), dipping on its hits; the
                                         * others flash on theirs, only half while D is on screen */
        const int mix = IS_SEL_PAGE(U.page) || ui_on_lfo(), sel = IS_SEL_PAGE(U.page) ? ui_mix_sel() : LFO_OF(ui_lfo_sel());
        const int on_d = mix ? sel > TRK_PERC : Q.cur == TRK_PERC, hit = HIT_NOW(TRK_PERC + i);
        const int pick = mix ? sel == TRK_PERC + 1 || sel == LFO_DRUM + i : on_d && lane_picked(TRK_PERC + i);
        pl_leds[NBTN + BLACK_KEY[BK_S1 + i]] = snd_muted(TRK_PERC, i) || CH[TRK_PERC].mute ? LED_OFF
            : pick ? (hit ? LED_MID : LED_ON) : hit ? (on_d ? LED_MID : LED_ON) : LED_GLOW;
    }
#undef HIT_NOW
    /* M C U each their own light (the LEDs have one colour): M a soft glow (lit while the track is muted),
     * C fully lit (blinking while it erases), U breathing */
    pl_leds[NBTN + BLACK_KEY[BK_MUTE]] = (CH[Q.cur].mute || (!all_drums() && snd_muted(Q.cur, snd_cur()))) ? LED_ON : LED_MID;
    pl_leds[NBTN + BLACK_KEY[BK_CLEAR]] = (U.hold_kind == 1 || Q.erasing) ? (((now / 4410u) & 1u) ? LED_ON : LED_OFF)
                                                                          : LED_ON;
    pl_leds[NBTN + BLACK_KEY[BK_UNDO]] = LED_BREATH;
    if (U.page == PG_PATTERN) {                      /* CLIPS: the cursor row's: playing lit, queued breathing, else
                                                      * a glow where it has notes */
        for (i = 0; i <= BK_S4; i++) {
            const int mask = key_lanes(i);
            int l, v = LED_OFF;
            for (l = 0; l < NLANE; l++) {
                int one;
                if (!((mask >> l) & 1)) continue;
                /* waiting to come in or to stop breathes; playing lit; a clip to launch glows; a part playing
                 * nothing is dark as a muted one */
                one = CL.next[l] == CL.cursor || (CL.row[l] == CL.cursor && ((CL.stop >> l) & 1)) ? LED_BREATH
                    : !clip_has_notes(CL.cursor, l) ? LED_OFF : CL.row[l] == CL.cursor && !lane_muted(l) ? LED_ON : LED_GLOW;
                if (one == LED_BREATH || v == LED_OFF || (one == LED_ON && v == LED_GLOW)) v = one;
            }
            if (i == BK_P) v = LED_OFF;                       /* (D: no clip of its own) */
            pl_leds[NBTN + BLACK_KEY[i]] = (uint8_t)v;
        }
    }
    if (U.page == PG_SONG) {                         /* the selected row's mutes: lit plays */
        const int m = song_row(U.sel_slot)->mute;
        for (i = 0; i < NTRK; i++) pl_leds[NBTN + BLACK_KEY[BK_K + i]] = (m >> i) & 1 || i == TRK_PERC ? LED_OFF : LED_ON;
        for (i = 0; i < 4; i++)
            pl_leds[NBTN + BLACK_KEY[BK_S1 + i]] = ((m >> TRK_PERC) | (m >> (4 + i))) & 1 ? LED_OFF : LED_ON;
        pl_leds[NBTN + BLACK_KEY[BK_MUTE]] = LED_OFF;
    }
    if (scl_held && !fx_mode()) {                   /* SCL held: the keys follow the octave of the current step (else of the root) when it leaves them */
        int p = 0, ok = 0;
        if (U.page == PG_STEP || U.page == PG_RANDOM) { const step_t *cs = &cur_steps()[U.cursor]; if (cs->on) { p = cs->pit; ok = 1; } }
        if (!ok) ok = seq_root(&p);
        if (ok && (p + 7 - keys_oct * 12 < 0 || p + 7 - keys_oct * 12 >= NKEYS))      /* (only when it left the keys: a key you hit stays where it is) */
            keys_oct = (int8_t)pl_clampi(p >= 0 ? p / 12 : -((-p + 11) / 12), -3, 3);
    }
    if (ui_keys() && !fx_mode()) {                   /* the keyboard: the key's notes in a dim glow, the selected step's note breathing, held keys lit */
        for (i = 0; i < NKEYS; i++) pl_leds[NBTN + i] = LED_OFF;
        key_glow();
        if (U.page == PG_STEP || U.page == PG_RANDOM) {   /* HOME, ARP: the note the selected step plays, breathing */
            const step_t *cs = &cur_steps()[U.cursor];
            const int k = cs->pit + 7 - keys_oct * 12;
            if (cs->on && k >= 0 && k < NKEYS) pl_leds[NBTN + k] = LED_BREATH;
        }
        for (i = 0; i < NKEYS; i++) if ((prev.keys >> i) & 1u) pl_leds[NBTN + i] = LED_ON;
    }
    if (scl_held && !fx_mode()) {                    /* SCL held: the key's notes dim, the sequence's root lit (its own key, else its note anywhere) */
        int root, any = 0;
        key_glow();
        if (seq_root(&root)) {
            for (i = 0; i < NKEYS; i++) if (keys_pit(i) == root) { pl_leds[NBTN + i] = LED_ON; any = 1; }
            for (i = 0; i < NKEYS && !any; i++) if ((((keys_pit(i) - root) % 12) + 12) % 12 == 0) pl_leds[NBTN + i] = LED_ON;
        }
    }
    if (sync_rendering()) {              /* a recording of the song: the PLAY lamp says it is still going */
        for (i = 0; i < NLEDS; i++) pl_leds[i] = LED_OFF;
        if (Q.playing) pl_leds[B_PLAY] = LED_ON;
    }
}
