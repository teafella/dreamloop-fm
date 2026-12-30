/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: the pictures. PlayLoop's NEO look (block lettering, notched cells, black slabs,
 * hazard stripes, inversion) laid out for the FM-1's 240 x 240 screen:
 *    0..17   header slab: page, pattern, tempo, transport
 *   20..145  the page: on step pages the four tracks as 16-step lanes, one column per white key
 *  148..205  the knob bar: what KNOB 1-4 set right now
 *  208..239  the keyboard: the 16 white keys and what each black key does
 * Type (1.1 layout pass): the block caps carry numbers, values and titles; Roobert carries labels, captions
 * and help in sentence case. Every text has its own box and is measured before it is drawn: a value that
 * does not fit in block caps falls back to Roobert, nothing is drawn over anything else. */
#include "pl_ui.h"
#include "pl_gfx.h"
#include "pl_env.h"
#include "pl_icons.h"
#include "pl_port.h"

/* the tempo shown: the outside clock's while one is followed */
static int shown_bpm(void) { float b = seq_ext_bpm(); return b > 0.0f ? (int)(b + 0.5f) : S.bpm; }

#define HDR_H 18
#define LANE_X 16
#define STEP_W 14
#define CY0 20
#define CY1 146
#define KB_Y 148
#define KB_H 58
#define KS_Y 208

static const char TRK[] = TRK_LETTERS;
static float fx_frac(int k) { return pl_clampf(S.fxamt[k] / fx_amt_max(k), 0.0f, 1.0f); }   /* a crank, of its travel */
const char *const NOTE_NAMES[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char *const PALETTE_SHORT[PL_NPAL] = {"NIGHT", "AMBER", "TEAL", "BLUE", "LILAC", "FLAME", "BONE"};

static void upcase(char *s) { for (; *s; s++) if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 32); }

/* "REPEAT" -> "Repeat", "EQ HZ" stays: a name in capitals goes to sentence case, words of up to two
 * letters (FM, EQ, HZ) keep theirs; names that already have small letters stay as they are */
static void sentence(char *s)
{
    char *p, *w;
    for (p = s; *p; p++) if (*p >= 'a' && *p <= 'z') return;
    for (w = s; *w;) {
        char *e = w;
        while (*e && *e != ' ') e++;
        if (e - w > 2)
            for (p = (w == s) ? w + 1 : w; p < e; p++) if (*p >= 'A' && *p <= 'Z') *p = (char)(*p + 32);
        w = *e ? e + 1 : e;
    }
}
static void first_up(char *s) { if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 32); }

/* text in a box of width w: block caps at scale sc if they fit, else Roobert, cut to fit */
static void fit_value(const char *v, int x, int y_caps, int y_text, int w, int sc, int c)
{
    char t[24];
    if (g_caps_w(v, sc) <= w) { g_caps(v, x, y_caps, sc, c); return; }
    pl_strncpy(t, v, sizeof t);
    while (g_text_w(t) > w && pl_strlen(t) > 1) t[pl_strlen(t) - 1] = 0;
    g_text(t, x, y_text, c);
}

static int step_x(int s) { return LANE_X + s * STEP_W + 1; }

/* ------------------------------------------------------------ header */


/* evolve on: a die in the header, a new face with every variation (3x3 pips, bit 8 top left) */
static void draw_die(int dx, int dy)
{
    static const uint16_t FACE[7] = {0, 0x010, 0x101, 0x111, 0x145, 0x155, 0x16D};
    int r, c, f = FACE[Q.ev_face < 1 || Q.ev_face > 6 ? 1 : Q.ev_face];
    g_fill_paper(dx, dy, 12, 12);
    g_fill_ink(dx, dy, 1, 1); g_fill_ink(dx + 11, dy, 1, 1);
    g_fill_ink(dx, dy + 11, 1, 1); g_fill_ink(dx + 11, dy + 11, 1, 1);
    for (r = 0; r < 3; r++) for (c = 0; c < 3; c++)
        if ((f >> (8 - (r * 3 + c))) & 1) g_fill_ink(dx + 2 + c * 3, dy + 2 + r * 3, 2, 2);
}

static void icon_num(int page, int x, int y, int sc, int col)   /* which filter or envelope: 1 or 2, beside its curve */
{
    if (page == PG_FILTER || page == PG_FILTER2) g_caps(page == PG_FILTER ? "1" : "2", x + sc, y + 7 * sc - (sc == 1), sc, col);
    if (page == PG_ADSR || page == PG_ENV2) g_caps(page == PG_ADSR ? "1" : "2", x + 8 * sc, y + sc, sc, col);
}

/* the edit page's title: an LXR voice's page names are long */
static const char *edit_word(void) { return lab_lxr(KIT(Q.cur, CH[Q.cur].last.snd & 3).p) ? "LXR" : "SYNTH"; }

static void clip_name(char *b, int cap, int l) { g_fmt(b, cap, "%c%d", "BSMKSHP"[l], CL.row[l] + 1); }

static void draw_header_h(int hh)
{
    char b[16];
    int x, ty = (hh - 10) / 2;
    static const uint16_t *const ICONS[NPAGES] = {IC_VOL, IC_CHN, IC_FLT, IC_ENV, IC_FLT, IC_ENV, IC_SYN, IC_RND, IC_FX, IC_FX, IC_FX, IC_FX, IC_FX, IC_FX, IC_FX, IC_MIX,
                                                     IC_PAT, IC_SNG, IC_LIB, IC_CHN, IC_LFO, IC_LFO, IC_LFO, IC_MIX, IC_MIX};
    g_fill_ink(0, 0, GW, hh);
    g_icon(ICONS[U.page], 12, 3, ty - 1, 1, C_PAPER);
    icon_num(U.page, 3, ty - 1, 1, C_PAPER);
    if (U.page == PG_SYNTH) g_fmt(b, sizeof b, "%s %s", edit_word(), lab_colname(Q.cur, CH[Q.cur].last.snd & 3, U.sub));
    else pl_strncpy(b, page_name(U.page), sizeof b);
    g_caps_paper(b, 19, ty, 2);
    /* right: transport, pattern, tempo */
    x = GW - 4;
    if (Q.playing) g_tri(x - 8, ty, x - 8, ty + 9, x, ty + 4, C_PAPER);
    else g_fill_paper(x - 8, ty + 1, 8, 8);
    if (ui_rec_armed() && (frame / 12) % 2 == 0) g_disc(x - 15, ty + 4, 3, C_PAPER);
    else if (ui_rec_armed()) g_circle(x - 15, ty + 4, 3, C_PAPER);
    x -= 24;
    g_itoa(shown_bpm(), b);
    g_caps_r(b, x, ty, 2, C_PAPER);
    x -= g_caps_w(b, 2) + 8;
    clip_name(b, sizeof b, cur_lane());
    g_caps_r(b, x, ty, 2, C_PAPER);
    if (Q.ev_amt) draw_die(x - g_caps_w(b, 2) - 8 - 12, ty - 1);
}

static void draw_header(void) { draw_header_h(HDR_H); }

/* what the top encoders change (tempo, track level, sound): the grid shows it in its band, not as a card */
static int hdr_kind(void)
{
    if (U.overlay == OV_TEMPO) return 1;
    if (U.overlay == OV_PRESET) return 3;
    return 0;
}


/* ------------------------------------------------------------ the lanes */

static float lane_frac(const step_t *st, int *bi)   /* the page's value of a step, 0..1 (or -1..1) */
{
    *bi = 0;
    switch (U.page) {
    default: return (float)(st->len - 1) / 11.0f;   /* (the level is ALGORITHM's, a step held) */
    }
}

static void draw_note_tall(int x, int y, int h, const step_t *st, int ins)
{
    int bi, bh, by;
    float f = lane_frac(st, &bi);
    if (bi) {                                          /* pitch: from the middle up or down */
        int mid = y + h / 2, d = (int)(f * (h / 2 - 2));
        if (d >= 0) { by = mid - d - 3; bh = d + 4; }
        else { by = mid - 1; bh = -d + 4; }
    } else {
        bh = 8 + (int)(f * (h - 8) + 0.5f);
        by = y + h - bh;
    }
    if (ins > 0) { g_fill_ink(x + ins, by + ins, 12 - 2 * ins, bh - 2 * ins > 1 ? bh - 2 * ins : 1); return; }
    if (st->prob < 100) {                              /* chance: a dotted bar, the denser the likelier */
        g_rect(x, by, 12, bh, C_INK);
        if (st->prob >= 50) g_dither(x + 1, by + 1, 10, bh - 2);
        else { int j; for (j = by + 2; j < by + bh - 1; j += 3) g_fill_ink(x + 2, j, 8, 1); }
    } else {
        g_fill_ink(x, by, 12, bh);
    }
    g_notch(x, by, 12, 3, -1);
    if (st->rat > 1 && bh >= 8) {                      /* ratchet: one paper tick per hit along the top */
        int k, gap = st->rat > 4 ? 2 : 3;
        for (k = 0; k < st->rat; k++) g_fill_paper(x + 1 + k * gap, by + 4, 1, 3);
    }
    if (st->met > 1) g_tri(x, by + bh - 4, x, by + bh - 1, x + 3, by + bh - 1, C_PAPER);   /* meta: a second cut */
}

/* a track's letter, centred. The small font's 3 wide M reads as an H when it is big: the melody track's is 5 wide */
static void trk_caps(const char *l, int xc, int y, int sc, int c)
{
    static const uint8_t ROW[5] = {0x11, 0x1B, 0x15, 0x11, 0x11};
    int r, k;
    if (l[0] != 'M' || l[1]) { g_caps_c(l, xc, y, sc, c); return; }
    for (r = 0; r < 5; r++)
        for (k = 0; k < 5; k++)
            if (ROW[r] >> (4 - k) & 1) g_fill(xc - 5 * sc / 2 + k * sc, y + r * sc, sc, sc, c);
}

/* a sub-sequence's marks, 7 wide each: a diamond for a pass that plays (squares are the ratchet's), an underscore
 * for a rest (in the text: * and -). sub_w: how wide they come out */
static int is_sub(const char *v) { return (v[0] == '*' || v[0] == '-') && (v[1] == '*' || v[1] == '-'); }
static int sub_w(const char *m, int sc) { int n = (int)pl_strlen(m); return n ? (n * 9 - 2) * sc : 0; }
static void sub_marks(const char *m, int x, int y, int sc, int c)
{
    int r;
    for (; *m; m++, x += 9 * sc)
        if (*m == '*') for (r = 0; r < 7; r++) { int h = r < 4 ? r : 6 - r; g_fill(x + (3 - h) * sc, y + r * sc, (2 * h + 1) * sc, sc, c); }
        else g_fill(x, y + 5 * sc, 7 * sc, 2 * sc, c);
}

static void draw_lanes(int y0, int tall, int small, int gap, int only_cur)
{
    int i, s, y = y0, ytot = only_cur ? tall : tall + 3 * (small + gap);
    for (s = 4; s < STEPS; s += 4) {                   /* beats: dotted lines between the groups of four */
        int x = LANE_X + s * STEP_W, j;
        for (j = y0; j < y0 + ytot; j += 2) g_pixel(x, j, C_INK);
    }
    for (i = 0; i < NTRK; i++) {
        const int lane = trk_lane(i);
        const track_t *tr = &TRK(lane);
        int cur = i == Q.cur, h = cur ? tall : small, head = Q.playing ? CH[lane].shown : -1;
        const int base = ui_base(lane);
        char L[2] = {TRK[i], 0};
        if (only_cur && !cur) continue;
        /* the track letter */
        {   /* the track letter: muted crossed out */
            int fg = cur ? C_PAPER : C_INK, ly = cur ? y + 3 : y + (h - 10) / 2, fl = U.pad_flash[i] > 0;
            if (cur) g_fill_ink(0, y, LANE_X - 2, h);
            if (fl) g_fill(0, ly - 2, LANE_X - 2, 14, C_XOR);
            trk_caps(L, 7, ly, 2, fl ? (cur ? C_INK : C_PAPER) : fg);
            if (CH[i].mute) { g_line(1, ly + 11, LANE_X - 4, ly - 1, fg); g_line(2, ly + 11, LANE_X - 3, ly - 1, fg); }
        }
        for (s = 0; s < STEPS; s++) {
            int x = step_x(s);
            const step_t *st = trk_step(tr, base + s);
            if (base + s >= tr->len) {                /* beyond the track: a small cross */
                g_fill_ink(x + 4, y + h / 2, 5, 1);
                g_fill_ink(x + 6, y + h / 2 - 2, 1, 5);
                continue;
            }
            if (cur) {
                int pop = U.pop[s];
                if (st->on && pop < 0) continue;      /* (a roll reveals left to right) */
                if (st->on) draw_note_tall(x, y, h, st, pop < 4 ? 3 - pop : 0);
                else {
                    g_fill_ink(x + 5, y + h - 3, 2, 2);
                    if (U.ghost[s] < 5) g_dither(x + U.ghost[s], y + h - 20 + U.ghost[s] * 3, 12 - 2 * U.ghost[s], 20 - U.ghost[s] * 3);
                }
            } else if (st->on) {
                int bh = st->vol <= 3 ? h / 2 : h - 2;
                if (lane_silent(lane)) g_dither(x, y + h - bh, 12, bh);
                else g_fill_ink(x, y + h - bh, 12, bh);
                g_notch(x, y + h - bh, 12, 2, -1);
            } else {
                g_fill_ink(x + 5, y + h - 2, 2, 1);
            }
        }
        if (head >= base && head < base + STEPS && head < tr->len) g_fill(step_x(head - base) - 1, y - 1, 14, h + 2, C_XOR);   /* the playhead */
        if (cur) {                                     /* the cursor and the held keys */
            for (s = 0; s < STEPS; s++)
                if (((U.held_steps >> s) & 1u) || (s == U.cursor && !U.held_steps))
                    g_brackets(step_x(s), y, 12, h, 2, 4, 2, C_INK);
        }
        y += h + gap;
    }
}

static void draw_ruler(int y)
{
    int s;
    for (s = 0; s <= STEPS; s++) {
        int x = LANE_X + s * STEP_W;
        g_fill_ink(x, y + ((s % 4) ? 2 : 0), 1, (s % 4) ? 2 : 4);
    }
    g_fill_ink(LANE_X, y + 4, STEPS * STEP_W + 1, 1);
    {   /* the bar position of the pattern */
        if (Q.playing) {
            int x = step_x(Q.bar_shown);
            g_fill_ink(x, y, 12, 4);
        }
    }
}

static const char *const FXNAME[16] = {"REPEAT", "ROLL", "HALF", "SKIP", "REVERSE", "TAPE", "ECHO", "SPEW",
                                       "FILTER", "SWEEP", "CRUSH", "FUZZ", "RING", "FM", "PITCH", "MORPH"};
/* the LFOs (1.5) */
static const char *const LSHAPE[NLSHAPE] = {"SINE", "TRI", "RAMP", "SQUARE", "S+H", "DRIFT", "PER HIT", "STEP"};
static const char *const LSHAPE_T[NLSHAPE] = {"Sine", "Triangle", "Ramp", "Square", "S+H", "Drift", "Per hit", "Step"};
static const char *const LRATE[NLRATE] = {"1/16", "1/8", "1/4", "1/2", "1 BAR", "2 BARS", "4 BARS", "8 BARS"};
static const char *const LRATE_T[NLRATE] = {"1/16", "1/8", "1/4", "1/2", "1 bar", "2 bars", "4 bars", "8 bars"};
static const char *const LTGT[LT_FX] = {"OFF", "LEVEL", "PITCH", "PAN", "NUDGE", "DECAY", "TONE", "CHANCE"};
static const char *const SYNAME[NSYT] = {"MACHINE", "COLOR", "SUB", "NOISE", "GLIDE", "RESO", "F.ENV", "DRIVE"};
/* an LXR setting's name in the list: those whose label the voice has twice say which they are */
static const char *lxr_tgt_name(int type, int i)
{
    switch (i) {
    case LXR_P_PDECAY: return "P.DECAY";
    case LXR_P_PAMOUNT: return "P.AMOUNT";
    case LXR_P_PSLOPE: return "P.SLOPE";
    case LXR_P_CWAVE: return "CLK WAVE";
    case LXR_P_CLEVEL: return "CLK LEVEL";
    case LXR_P_CPITCH: return "CLK PITCH";
    case LXR_P_FDRIVE: return "F.DRIVE";
    case LXR_P_VAMOUNT: return "VEL AMT";
    case LXR_P_VDEST: return "VEL DEST";
    case LXR_P_REPEAT: if (lxr_param(type, i)->label[0] == 'R') return "RETRIG";   /* (REPEAT is a punch-in) */
        return lxr_param(type, i)->label;
    default: return lxr_param(type, i)->label;
    }
}
/* the sounds LFO n covers, the one last played first: their i-th (0: no more) */
static const float *lfo_sound(int n0, int i)
{
    const int n = LFO_OF(n0);
    const int drum = n >= LFO_DRUM, trk = drum ? TRK_PERC : n - 1;
    if (n <= 0 || i >= (!drum && trk == TRK_PERC ? 4 : 1)) return 0;
    return KIT(trk, drum ? n - LFO_DRUM : trk == TRK_PERC ? (CH[trk].last.snd + i) & 3 : 0).p;
}
/* target t of LFO n: a track's own names an engine knob as the track's engine does */
static const char *lfo_tgt_name(int n, int t)
{
    n = LFO_OF(n);
    if (t == LT_DSEND) return "DLY SEND";
    if (t == LT_VERB) return "REV SEND";
    if (t >= LT_VCUT) {                              /* the common filter and envelope */
        static const char *const V[14] = {"FILTER", "FLT RESO", "A.DECAY", "FLT TYPE", "SUSTAIN", "RELEASE",
                                          "FILTER 2", "F2 RESO", "F2 TYPE", "F2 ENV", "ENV2 ATK", "ENV2 DEC", "ENV2 DEPTH", "ENV2 TO"};
        return V[t - LT_VCUT];
    }
    static const char *const KNOB[6] = {"KNOB 3", "KNOB 4", "KNOB 5", "KNOB 6", "KNOB 7", "KNOB 8"};
    static const char *const X[11] = {"CUTOFF", "ATTACK", "F.DECAY", "F.TYPE", "CHORUS", "PHASER",
                                      "MOD", "MOD RATE", "MOD AMT", "N.SHAPE", "N.ATTACK"};
    const float *p;
    int i;
    if (t < LT_FX) return LTGT[t];
    if (t == LT_FX + FX_MORPH) return "SND MORPH";                 /* (Plaits have a MORPH of their own) */
    if (t < LT_SYN) return FXNAME[(t - LT_FX) & 15];
    if (t < LT_ENG) return SYNAME[t - LT_SYN];
    if (t >= LT_LXR) {
        for (i = 0; (p = lfo_sound(n, i)) != 0; i++)
            if (lab_lxr(p) && lxr_param(lxr_type(p), t - LT_LXR)->label[0] != '-') return lxr_tgt_name(lxr_type(p), t - LT_LXR);
        for (i = 0; i < 3 && lxr_param(i, t - LT_LXR)->label[0] == '-'; i++) { }
        return lxr_tgt_name(i, t - LT_LXR);
    }
    if (t >= LT_CUTOFF) {
        p = lfo_sound(n, 0);
        if (t == LT_FDECAY && p && !lab_synth(p)) return "N.DECAY";
        return X[t - LT_CUTOFF];
    }
    for (i = 0; (p = lfo_sound(n, i)) != 0; i++) {   /* the sound last played, then D's others */
        const char *l = lab_engine(p) ? hort_knob(lab_model(p), t - LT_ENG + 2)->label
                        : lab_lxr(p) ? lxr_param(lxr_type(p), lxr_lfo_param(lxr_type(p), t - LT_ENG))->label : "-";
        if (l[0] != '-') return l;
    }
    return KNOB[(t - LT_ENG) % 6];
}

/* the picture for a knob by its name (engines and LXR voices): the first name that begins it */
static int label_icon(const char *s)
{
    static const struct { const char *l; uint8_t ic; } T[] = {
        {"WAVE", LI_WAVE}, {"FM WAV", LI_WAVE}, {"CLK WAVE", LI_CLICK}, {"CLK", LI_CLICK}, {"CLIC", LI_CLICK},
        {"TICK", LI_CLICK}, {"STICK", LI_CLICK}, {"PWM", LI_PWM}, {"VEL DEST", LI_DEST}, {"VEL", LI_DICEV},
        {"VOLMOD", LI_SWITCH}, {"DTYP", LI_SWITCH}, {"DIP", LI_SWITCH}, {"FM MOD", LI_SWITCH}, {"FBK", LI_FBK},
        {"FB", LI_FBK}, {"MFB", LI_FBK}, {"MFRQ", LI_MOD}, {"MDEC", LI_FDEC}, {"MOD", LI_MOD}, {"INDEX", LI_MOD},
        {"FM", LI_MOD}, {"SMOD", LI_MOD}, {"FREQ", LI_MOD}, {"GAIN", LI_AMT}, {"RATIO", LI_HARM}, {"RATE", LI_RATE},
        {"RATL", LI_RATE}, {"TFRQ", LI_RATE}, {"TREM", LI_TREM}, {"RETRIG", LI_RATE}, {"ROOM", LI_SPACE},
        {"RSIZ", LI_SIZE}, {"SIZE", LI_SIZE}, {"RTUN", LI_POS}, {"REV", LI_SPACE}, {"SPRD", LI_SPACE},
        {"P.DECAY", LI_FDEC}, {"P.AMOUNT", LI_BEND}, {"P.SLOPE", LI_BEND}, {"SWEEP", LI_BEND}, {"SWPT", LI_BEND},
        {"BEND", LI_BEND}, {"DROP", LI_BEND}, {"RAMP", LI_BEND}, {"PTCH", LI_BEND}, {"TTUN", LI_POS},
        {"TUNE2", LI_POS}, {"SPTC", LI_POS}, {"POS", LI_POS}, {"SDEC", LI_FDEC}, {"RDEC", LI_FDEC},
        {"NDEC", LI_FDEC}, {"CDEC", LI_FDEC}, {"CLOSED", LI_FDEC}, {"OPEN", LI_ENV}, {"TAIL", LI_FDEC},
        {"HOLD", LI_GATE}, {"GATE", LI_GATE}, {"GAP", LI_GATE}, {"LPG", LI_GATE}, {"ENV", LI_ENV},
        {"BENV", LI_ENV}, {"SLOPE", LI_ENV}, {"F.DRIVE", LI_CUT}, {"LPF", LI_CUT}, {"HPF", LI_FILT_H},
        {"SRATE", LI_RATE}, {"VEL AMT", LI_DICEV}, {"AMOUNT", LI_AMT}, {"MIX", LI_AMT}, {"BAL", LI_AMT},
        {"LEVEL", LI_AMT}, {"PITCH", LI_POS}, {"SNAP", LI_SNAP}, {"SNAR", LI_SNAP}, {"SLAP", LI_SNAP},
        {"PUNCH", LI_SNAP}, {"BUMP", LI_SNAP}, {"ACCNT", LI_SNAP}, {"ATT", LI_ATK}, {"BODY", LI_BODY},
        {"HEAD", LI_BODY}, {"CLPY", LI_BODY}, {"CLPS", LI_BODY}, {"SUB", LI_BODY}, {"DAMP", LI_DAMP},
        {"HARD", LI_DAMP}, {"DIRT", LI_NATK}, {"NTONE", LI_NATK}, {"HARM", LI_HARM}, {"RICH", LI_HARM},
        {"MTAL", LI_HARM}, {"TOP", LI_HARM}, {"PEAK", LI_FTYPE}, {"TIMBR", LI_TIMBR}, {"TONE", LI_TIMBR},
        {"BRITE", LI_TIMBR}, {"ENH", LI_PLUS}, {"AUX", LI_PLUS}, {"DUAL", LI_PLUS}, {"PATCH", LI_PATCH},
    };
    int k, j;
    for (k = 0; k < (int)(sizeof T / sizeof T[0]); k++) {
        for (j = 0; T[k].l[j] && s[j] == T[k].l[j]; j++) { }
        if (!T[k].l[j]) return T[k].ic;
    }
    return -1;
}
static const uint8_t *lfo_tgt_icon(int n, int t)
{
    n = LFO_OF(n);
    if (t == LT_DSEND || t == LT_VERB) return SNDIC[t == LT_DSEND ? LI_DSEND : LI_VERB];
    if (t == LT_VRES) return SYIC[SY_RESO];
    if (t >= LT_VCUT) {
        static const uint8_t V[14] = {LI_CUT, LI_CUT, LI_FDEC, LI_FTYPE, LI_ENV, LI_FDEC, LI_CUT, LI_CUT, LI_FTYPE, LI_ENV,
                                      LI_ATK, LI_FDEC, LI_ENV, LI_MOD};
        return SNDIC[V[t - LT_VCUT]];
    }
    static const uint8_t X[11] = {LI_CUT, LI_ATK, LI_FDEC, LI_FTYPE, LI_EQHZ, LI_EQDB, LI_MOD, LI_RATE, LI_AMT,
                                  LI_SHAPE, LI_NATK};
    const char *name;
    int i;
    if (t < LT_FX) return TGIC[t];
    if (t < LT_SYN) return FXIC[(t - LT_FX) & 15];
    if (t < LT_ENG) return SYIC[t - LT_SYN];
    if (t >= LT_CUTOFF && t < LT_LXR) return SNDIC[X[t - LT_CUTOFF]];
    name = lfo_tgt_name(n, t);
    if (name[0] == 'M' && name[1] == 'O' && name[2] == 'R') return FXIC[FX_MORPH];
    if (name[0] == 'N' && name[1] == 'O') return SYIC[SY_NOISE];
    if (pl_streq(name, "CLIP") || pl_streq(name, "DIST")) return SYIC[SY_DRIVE];
    i = label_icon(name);
    return SNDIC[i >= 0 ? i : LI_KNOB3 + (t - LT_ENG) % 6];   /* (the list for all tracks: a dial each) */
}

/* ------------------------------------------------------------ the knob bar */

typedef struct { char label[16]; char value[20]; float frac; int bi, empty, locked; } kslot_t;

static void fx_bar(kslot_t *s, int k)    /* an effect's amount as a bar (ECHO: from the middle) */
{
    s->bi = k == FX_ECHO;
    s->frac = s->bi ? pl_clampf((S.fxamt[k] - 0.5f) * 2.0f, -1.0f, 1.0f) : fx_frac(k);
}
static void fx_amount(kslot_t *s, int k)  /* its amount in words, and as a bar */
{
    fx_text(k, s->value, 20);
    upcase(s->value);
    fx_bar(s, k);
}

static void slot_label(kslot_t *k, const char *l) { pl_strncpy(k->label, l, sizeof k->label); sentence(k->label); }
static __attribute__((noinline)) void kval(kslot_t *k, const char *v) { pl_strncpy(k->value, v, sizeof k->value); }
static void kfmt(kslot_t *k, const char *fmt, ...)        /* a knob's value, formatted */
{
    va_list ap;
    va_start(ap, fmt);
    g_vfmt(k->value, sizeof k->value, fmt, ap);
    va_end(ap);
}
static __attribute__((noinline)) void kpct(kslot_t *k, int v)   /* 0: off */
{
    if (v) kfmt(k, "%d%%", v); else kval(k, "OFF");
}

static void fill_step_slots(kslot_t *k, char *cap, int capn)
{
    step_t buf[STEPS];
    const step_t *t = 0, *s = page_read(&TRK(cur_lane()), ui_page(cur_lane()), buf);
    const int base = ui_base(cur_lane());
    const track_t *tr = &TRK(cur_lane());
    int i, n = 0;
    if (U.held_steps) {
        for (i = 0; i < STEPS; i++)
            if (((U.held_steps >> i) & 1u) && s[i].on) { if (!t) t = &s[i]; n++; }
        if (n > 1) g_fmt(cap, capn, "%d steps on %s", n, lane_name(cur_lane()));
        else if (t) g_fmt(cap, capn, "Step %d on %s", base + (int)(t - s) + 1, lane_name(cur_lane()));
    } else if (s[U.cursor].on) {
        t = &s[U.cursor];
        g_fmt(cap, capn, "Step %d on %s", base + U.cursor + 1, lane_name(cur_lane()));
    }
    if (!t) { t = &CH[Q.cur].last; g_fmt(cap, capn, "Next note on %s", lane_name(cur_lane())); }
    switch (U.page) {
    case PG_TRACK: {
        const int muted = CH[Q.cur].mute != 0;
        slot_label(&k[0], "Steps"); g_itoa(tr->len, k[0].value); k[0].frac = (tr->len - 1) / (float)(MAXSTEPS - 1);
        slot_label(&k[1], "Speed"); kfmt(&k[1], "1/%d", trk_note(tr));
        k[1].frac = tr->div == DIV_32 ? 0.0f : tr->div == 4 ? 1.0f : tr->div == 2 ? 0.67f : 0.33f;
        slot_label(&k[2], "Plays"); kval(&k[2], muted ? "MUTE" : "PLAY"); k[2].frac = (float)muted;
        k[3].empty = 1;
        g_fmt(cap, capn, "Track: %s", trk_name(Q.cur));
        break;
    }
    default: {
        int r = 0;
        while (r < 4 && RATCHETS[r] != t->rat) r++;
        slot_label(&k[0], "Length"); g_itoa(t->len, k[0].value); k[0].frac = (t->len - 1) / 11.0f;
        slot_label(&k[1], "Ratchet"); kfmt(&k[1], "%dX", t->rat > 0 ? t->rat : 1); k[1].frac = r / 4.0f;
        slot_label(&k[2], "Chance"); kfmt(&k[2], "%d%%", t->prob); k[2].frac = (t->prob - 10) / 90.0f;
        slot_label(&k[3], "Subseq");
        if (t->met <= 1) kval(&k[3], "ALL");
        else sub_text(t, k[3].value);
        k[3].frac = cond_index(t) / (float)(NSUBS - 1);
    }
    }
}

/* a track's clock against the sixteenths: x2 (1/32), x1 (1/16), /2 (1/8), /4 (1/4) */
static const char *clk_tag(const track_t *t) { return t->div == DIV_32 ? "x2" : t->div == 2 ? "/2" : t->div == 4 ? "/4" : "x1"; }

static void verb_slot(kslot_t *k, const char *off)   /* ROOM to the right, SPACE to the left, from the middle */
{
    const int v = mix_verb();
    slot_label(k, v < 0 ? "Space" : v > 0 ? "Room" : off);
    if (v) g_fmt(k->value, 20, "%d%%", v < 0 ? -v : v); else kval(k, "OFF");
    k->frac = (float)v / 100.0f; k->bi = 1;
}

static void page_slots(kslot_t *k, char *cap, int capn, const char **hint)
{
    int i, snd = CH[Q.cur].last.snd & 3;
    for (i = 0; i < 4; i++) { k[i].label[0] = 0; k[i].value[0] = 0; k[i].frac = 0; k[i].bi = 0; k[i].empty = 0; }
    cap[0] = 0;
    *hint = "";
    switch (U.page) {
    case PG_STEP:
        fill_step_slots(k, cap, capn);
        *hint = ui_keys() ? "play the keys" : U.held_steps ? "" : "hold a step, turn";
        break;
    case PG_LFO: case PG_LFO2: {
        const lfo_t *l = lfo_cur(ui_lfo_sel());
        const int who = LFO_OF(ui_lfo_sel());
        slot_label(&k[1], "Shape"); kval(&k[1], LSHAPE[l->shape % NLSHAPE]); k[1].frac = l->shape / (float)(NLSHAPE - 1);
        slot_label(&k[2], "Rate"); kval(&k[2], l->shape == LS_HIT ? "EVERY HIT" : LRATE[l->rate % NLRATE]);
        k[2].frac = l->rate / (float)(NLRATE - 1);
        slot_label(&k[0], "Target"); kval(&k[0], lfo_tgt_name(ui_lfo_sel(), l->tgt)); k[0].frac = lfo_tgt_pos(l->tgt) / (float)(NLTGT - 1);
        slot_label(&k[3], "Depth"); kfmt(&k[3], "%+d", l->dep); k[3].frac = l->dep / 100.0f; k[3].bi = 1;
        if (who) g_fmt(cap, capn, "LFO %d %s", ui_lfo_set() + 1, lfo_name(who)); else g_fmt(cap, capn, "LFO %d all tracks", ui_lfo_set() + 1);
        break;
    }
    case PG_MATRIX: {
        static const char *const SRC[NMS] = {"LFO 1", "LFO 2", "VELOCITY", "NOTE", "RANDOM"};
        const int lane = mtx_lane(ui_lfo_sel()), n = lane < TRK_PERC ? lane + 1 : LFO_DRUM + lane_snd(lane);
        const mtx_t *x = mtx_at(lane, ui_mtx_slot());
        g_fmt(k[0].label, 20, "Slot"); g_itoa(ui_mtx_slot() + 1, k[0].value); k[0].frac = ui_mtx_slot() / (float)(NMTX - 1);
        slot_label(&k[1], "Source"); kval(&k[1], SRC[x->src % NMS]); k[1].frac = x->src / (float)(NMS - 1);
        slot_label(&k[2], "Target"); kval(&k[2], x->tgt ? lfo_tgt_name(n, x->tgt) : "OFF"); k[2].frac = lfo_tgt_pos(x->tgt) / (float)(NLTGT - 1);
        slot_label(&k[3], "Amount"); kfmt(&k[3], "%+d", mtx_pct(x)); k[3].frac = mtx_pct(x) / 100.0f; k[3].bi = 1;
        g_fmt(cap, capn, "%s matrix", lane_name(lane));
        break;
    }
    case PG_TRACK: {                                  /* TRACKS: the selected lane's length and speed */
        const track_t *t = &TRK(cur_lane());
        int l, mix_len = 0, mix_div = 0, mix_sl = 0;
        const int sl = LMX(cur_lane()).slide[cur_lane()];
        for (l = TRK_PERC; all_drums() && l < NLANE; l++) {
            mix_sl |= LMX(l).slide[l] != sl;
            mix_len |= TRK(l).len != t->len;
            mix_div |= TRK(l).div != t->div;
        }
        g_fmt(k[0].label, 20, "%s steps", all_drums() ? trk_name(TRK_PERC) : lane_name(cur_lane()));
        if (mix_len) kval(&k[0], "MIX"); else g_itoa(t->len, k[0].value);
        k[0].frac = (t->len - 1) / (float)(MAXSTEPS - 1);
        g_fmt(k[1].label, 20, "Speed");
        if (mix_div) kval(&k[1], "MIX"); else kfmt(&k[1], "%s 1/%d", clk_tag(t), trk_note(t));
        k[1].frac = t->div == DIV_32 ? 0.0f : t->div == 4 ? 1.0f : t->div == 2 ? 0.67f : 0.33f;
        slot_label(&k[2], "Slide");
        if (mix_sl) kval(&k[2], "MIX");
        else if (!sl) kval(&k[2], "OFF");
        else {                                         /* the time it takes (as eng_set_slide) */
            const int ms = (int)(10.0f * pl_exp2f(6.644f * (float)sl / 100.0f) + 0.5f);
            if (ms >= 1000) kfmt(&k[2], "%d.%dS", ms / 1000, ms / 100 % 10); else kfmt(&k[2], "%dMS", ms);
        }
        k[2].frac = (float)sl / 100.0f;
        slot_label(&k[3], "Swing");
        if (MX.swing <= 50) kval(&k[3], "OFF"); else kfmt(&k[3], "%d%%", MX.swing);
        k[3].frac = (MX.swing - 50) / 25.0f;
        *hint = "pick: B S M D, K S H P";
        break;
    }
    case PG_FILTER: case PG_ADSR: case PG_FILTER2: case PG_ENV2:
        for (i = 0; i < 4; i++) {
            const int e = (U.page == PG_ADSR ? EV_ATK : U.page == PG_FILTER2 ? EV_CUT2 : U.page == PG_ENV2 ? EV_E2ATK : EV_CUT) + i;
            slot_label(&k[i], env_label(&KIT(Q.cur, snd), e));
            env_text(&KIT(Q.cur, snd), e, k[i].value, 20);
            upcase(k[i].value);
            k[i].frac = env_frac(&KIT(Q.cur, snd), e, &k[i].bi);
            k[i].empty = !k[i].label[0];
        }
        g_fmt(cap, capn, "%s: %s", snd_name(Q.cur, snd), KIT(Q.cur, snd).name);
        *hint = "hold ENV: new";
        break;
    case PG_SYNTH:
        for (i = 0; i < 4; i++) {
            int p = lab_col(Q.cur, snd, U.sub, i);
            if (p == 255) { k[i].empty = 1; continue; }
            slot_label(&k[i], lab_rowname(Q.cur, snd, p));
            lab_text(Q.cur, snd, p, k[i].value, 20);
            upcase(k[i].value);
            k[i].frac = lab_frac(Q.cur, snd, p, &k[i].bi);
        }
        g_fmt(cap, capn, "%s: %s", snd_name(Q.cur, snd), KIT(Q.cur, snd).name);
        *hint = "EDIT: next, hold+turn";
        break;
    case PG_RANDOM:
        slot_label(&k[0], "Style"); kval(&k[0], style_name(SET.rnd_style)); upcase(k[0].value);
        k[0].frac = SET.rnd_style / (float)(NSTYLES - 1);
        slot_label(&k[1], "Density"); g_itoa(SET.rnd_density, k[1].value); k[1].frac = (SET.rnd_density - 1) / 7.0f;
        slot_label(&k[2], "Evolve");
        kpct(&k[2], Q.ev_amt);
        k[2].frac = Q.ev_amt / 100.0f;
        slot_label(&k[3], "Every");
        kfmt(&k[3], "%d BAR%s", 1 << Q.ev_every, Q.ev_every ? "S" : "");
        k[3].frac = Q.ev_every / 3.0f;
        g_fmt(cap, capn, "ARP: roll %s", all_drums() && parts_held() < 0 ? trk_name(TRK_PERC) : lane_name(cur_lane()));
        *hint = all_drums() && parts_held() < 0 ? "K S H P: one drum" : "hold ARP: sound, SAVE: new";
        break;
    case PG_FX: {
        int fx = Q.focus_fx < 0 ? 0 : Q.focus_fx;
        slot_label(&k[0], "Effect");
        kval(&k[0], FXDEF[fx].name);
        k[0].frac = fx / 15.0f;
        k[1].empty = k[2].empty = 1;
        slot_label(&k[3], FXDEF[fx].label);
        fx_amount(&k[3], fx);
        pl_strncpy(cap, ui_rec_armed() ? (Q.erasing ? "Erasing the lane" : "REC: hold effects") : "Hold keys for effects",
                   (size_t)capn);
        *hint = "C: clear lane";
        break;
    }
    case PG_COMP: {
        const comp_t *c = &S.comp;
        const int atk = COMP_ATK_DEF + c->atk, rel = COMP_REL_DEF + c->rel;
        const int ta = (int)(comp_atk_ms(atk) * 100.0f + 0.5f), tr = (int)(comp_rel_ms(rel) * 10.0f + 0.5f);
        slot_label(&k[0], "Comp");
        kpct(&k[0], S.mix.comp);
        k[0].frac = S.mix.comp / 100.0f;
        slot_label(&k[1], "Attack");                       /* (a dB of reduction) */
        if (ta < 100) kfmt(&k[1], ".%02dMS", ta);
        else if (ta < 1000) kfmt(&k[1], "%d.%dMS", ta / 100, ta / 10 % 10);
        else kfmt(&k[1], "%dMS", ta / 100);
        k[1].frac = atk / 100.0f;
        slot_label(&k[2], "Release");
        if (tr < 100) kfmt(&k[2], "%d.%dMS", tr / 10, tr % 10);
        else if (tr < 10000) kfmt(&k[2], "%dMS", tr / 10);
        else kfmt(&k[2], "%d.%dS", tr / 10000, tr / 1000 % 10);
        k[2].frac = rel / 100.0f;
        slot_label(&k[3], "Gain");
        kfmt(&k[3], "%s%dDB", c->gain > 0 ? "+" : "", c->gain);
        k[3].frac = c->gain / 35.0f; k[3].bi = 1;
        pl_strncpy(cap, "Attack, release: a dB", (size_t)capn);
        *hint = "GLO: spectrum";
        break;
    }
    case PG_DIST: case PG_CHORUS: case PG_PHASER: {
        static const char *const TYPE[MFX_NDIST + 1] = {"OFF", "SOFT", "WARM", "TUBE", "FUZZ", "CLIP", "FOLD", "RECT", "BITS", "RATE"};
        static const char *const NAMES[3][4] = {{"Type", "Amount", "Mix", "Level"}, {"Return", "Rate", "Depth", "Feedback"}, {"Return", "Rate", "Depth", "Feedback"}};
        const uint8_t *v = S.mfx[U.page - PG_DIST];
        const int fx = U.page - PG_DIST;
        int i;
        for (i = 0; i < 4; i++) {
            slot_label(&k[i], NAMES[fx][i]);
            k[i].frac = v[i] / 127.0f;
            if (i == 3 && fx > 0) { kfmt(&k[i], v[i] == 64 ? "OFF" : "%s%d%%", v[i] > 64 ? "+" : "-", (v[i] > 64 ? v[i] - 64 : 64 - v[i]) * 100 / 64); k[i].bi = 1; k[i].frac = (v[i] - 64) / 64.0f; }
            else if (i == 3) { kfmt(&k[i], "%s%dDB", v[i] > 64 ? "+" : "", (v[i] - 64) * 12 / 32); k[i].bi = 1; k[i].frac = (v[i] - 64) / 64.0f; }
            else if (fx == 0 && i == 0) { kval(&k[i], TYPE[v[0]]); k[i].frac = v[0] / (float)MFX_NDIST; }
            else if (fx > 0 && i == 1) kfmt(&k[i], "%d.%02dHZ", (int)(0.05f * pl_exp2f(v[i] * (9.5f / 127.0f))), (int)(100.0f * 0.05f * pl_exp2f(v[i] * (9.5f / 127.0f))) % 100);
            else kfmt(&k[i], "%d%%", v[i] * 100 / 127);
        }
        pl_strncpy(cap, fx == 0 ? "Distortion: master" : fx == 1 ? "Chorus: sends" : "Phaser: sends", (size_t)capn);
        *hint = fx == 0 ? "Before the reverb" : fx == 1 ? "Sounds send: EDIT page" : "Sounds send: EDIT page";
        break;
    }
    case PG_DELAY: case PG_VERB: {
        const int verb = U.page == PG_VERB;
        const int tone = verb ? S.space.vtone : S.space.dtone, amt = verb ? S.space.vsend : S.space.damt;
        if (verb) {
            verb_slot(&k[0], "Room");
            slot_label(&k[1], "Decay");
            if (S.space.vdec) {
                const int ds = (int)(verb_rt(S.space.vdec, mix_verb() < 0) * 10.0f + 0.5f);
                kfmt(&k[1], "%d.%dS", ds / 10, ds % 10);
            } else kval(&k[1], "AUTO");
            k[1].frac = S.space.vdec / 100.0f;
        } else {
            slot_label(&k[0], "Time");
            fx_amount(&k[0], FX_ECHO);
            slot_label(&k[1], "Feedback");
            kfmt(&k[1], "%d%%", S.space.dfb);
            k[1].frac = S.space.dfb / (float)DFB_MAX;
        }
        slot_label(&k[2], "Tone");
        if (tone == 50) kval(&k[2], "0");
        else kfmt(&k[2], "%s %d", tone < 50 ? "LP" : "HP", tone < 50 ? (50 - tone) * 2 : (tone - 50) * 2);
        k[2].frac = (tone - 50) / 50.0f; k[2].bi = 1;
        slot_label(&k[3], "Amount");
        kpct(&k[3], amt);
        k[3].frac = amt / 100.0f;
        pl_strncpy(cap, verb ? "Reverb: master" : "Delay: master", (size_t)capn);
        *hint = "Track sends: MIX";
        break;
    }
    case PG_MIX: {
        static const char *const L[4] = {"Level", "BPM", "Drive", "Scale"};
        const uint8_t v[3] = {S.mix.vol, 0, S.mix.drive};
        const int sel = ui_mix_sel(), part = sel >= LFO_DRUM ? sel - LFO_DRUM : -1;
        if (sel) {                                    /* a track or drum picked: its place in the mix */
            const tmix_t *t = part >= 0 ? &LMX(TRK_PERC + part).pmix[part] : &LMX(lane_of(sel - 1, CH[TRK_PERC].last.snd)).tmix[sel - 1];
            const char *who = part >= 0 ? part_name(part) : trk_name(sel - 1);
            slot_label(&k[0], "Pan");
            if (sel == TRK_PERC + 1) kval(&k[0], "-");   /* (D as a whole: no pan) */
            else if (!t->pan) kval(&k[0], "C");
            else kfmt(&k[0], "%c%d", t->pan < 0 ? 'L' : 'R', t->pan < 0 ? -t->pan : t->pan);
            k[0].frac = sel == TRK_PERC + 1 ? 0.0f : t->pan / 8.0f; k[0].bi = 1;
            slot_label(&k[1], "Drive");
            kpct(&k[1], t->drive);
            k[1].frac = t->drive / 100.0f;
            slot_label(&k[2], "Delay");
            kpct(&k[2], t->dly);
            k[2].frac = t->dly / 100.0f;
            slot_label(&k[3], "Reverb");
            kpct(&k[3], t->verb);
            k[3].frac = t->verb / 100.0f;
            g_fmt(cap, capn, part >= 0 ? "Drum: %s" : "Track: %s", who);
            *hint = part >= 0 ? "turn: this drum" : "turn: this track";
            break;
        }
        for (i = 0; i < 3; i++) {
            slot_label(&k[i], L[i]);
            if (i == 1) { g_itoa(S.bpm, k[i].value); k[i].frac = (S.bpm - 40) / 200.0f; continue; }
            if (i && v[i] == 0) kval(&k[i], "OFF");
            else if (i) kfmt(&k[i], "%d%%", v[i]);
            else g_itoa(v[i], k[i].value);
            k[i].frac = v[i] / 100.0f;
        }
        slot_label(&k[3], L[3]);
        ui_scale_text(k[3].value, 20, &k[3].frac);
        pl_strncpy(cap, U.load_txt, (size_t)capn);
        *hint = "GLO: compressor";
        break;
    }
    case PG_PATTERN:
        {   /* when a launched clip comes in */
            static const char *const qn[7] = {"INSTANT", "BEAT", "1/2 BAR", "1 BAR", "2 BARS", "4 BARS", "CLIP END"};
            slot_label(&k[0], "Launch"); kval(&k[0], qn[SET.quant < 7 ? SET.quant : 6]); k[0].frac = SET.quant / 6.0f;
        }
        slot_label(&k[1], "Copy clip"); kfmt(&k[1], "%c%d", "BSMKSHP"[cur_lane()], CL.cursor + 1);
        slot_label(&k[2], "Track"); kval(&k[2], lane_name(cur_lane()));
        slot_label(&k[3], "Row"); g_itoa(CL.cursor + 1, k[3].value);
        k[1].frac = k[3].frac = CL.cursor / 15.0f; k[2].frac = cur_lane() / 6.0f;
        g_fmt(cap, capn, "Clips, row %d", CL.cursor + 1);
        *hint = ui_pattern_held() >= 0 ? "tap: copy, ENV: kit to all" : "hold a part, tap: copy";
        break;
    case PG_SONG: {
        const songrow_t *r = song_row(U.sel_slot);
        const int w = row_clip(r, CL.part);
        slot_label(&k[1], lane_name(CL.part)); kfmt(&k[1], "%c%d", "BSMKSHP"[CL.part], w + 1); k[1].frac = w / 15.0f;
        slot_label(&k[0], "Repeat"); kfmt(&k[0], "%dX", r->rep);
        k[0].frac = (r->rep - 1) / (float)(SONG_REP_MAX - 1);
        slot_label(&k[2], "Track"); kval(&k[2], lane_name(CL.part));
        k[2].frac = CL.part / 6.0f;
        slot_label(&k[3], "Row"); kfmt(&k[3], "%d/%d", U.sel_slot + 1, S.list.n); k[3].frac = S.list.n > 1 ? U.sel_slot / (float)(S.list.n - 1) : 0.0f;
        g_fmt(cap, capn, "Row %d of %d", U.sel_slot + 1, S.list.n);
        *hint = S.list.n > 1 ? "C: add, hold: delete" : "hold SEQ: fill song";
        break;
    }
    case PG_LIB: {
        int bpm, pats;
        for (i = 0; i < 4; i++) k[i].empty = 1;
        if (plat_slot_info(U.lib_sel + 1, &bpm, &pats)) g_fmt(cap, capn, "Song %d, %d bpm, %d patterns", U.lib_sel + 1, bpm, pats);
        else g_fmt(cap, capn, "Slot %d is empty", U.lib_sel + 1);
        *hint = SET.lib_open == U.lib_sel + 1 ? "open" : "";
        break;
    }
    case PG_GONIO: {                                  /* the imager: pan, width, Stereoize, the readout (the master: no pan) */
        int pan, wd, sz;
        ui_gonio_values(&pan, &wd, &sz);
        slot_label(&k[0], "Pan");
        if (!ui_imager_sel()) {                       /* the master: no pan, the bass mono crossover instead */
            slot_label(&k[0], "Bass mono");
            if (S.mix.bmono) kfmt(&k[0], "%dHZ", bm_hz(S.mix.bmono)); else kval(&k[0], "OFF");
            k[0].frac = S.mix.bmono / (float)(BM_N - 1);
        }
        else if (!pan) kval(&k[0], "C");
        else kfmt(&k[0], "%c%d", pan < 0 ? 'L' : 'R', pan < 0 ? -pan : pan);
        if (ui_imager_sel()) { k[0].frac = pan / 8.0f; k[0].bi = 1; }
        slot_label(&k[1], "Mid/Side"); kfmt(&k[1], "%d%%", wd); k[1].frac = wd / 200.0f;
        slot_label(&k[2], "Stereoize"); kfmt(&k[2], "%d%%", sz); k[2].frac = sz / 100.0f;
        slot_label(&k[3], "View"); kval(&k[3], ui_scope_view() == SV_POLAR ? "POLAR" : "LISSAJ"); k[3].frac = 0.0f;
        cap[0] = 0; *hint = "";
        break;
    }
    case PG_SETUP:
        /* COLORS: the palettes, each plain then inverted (the screen shows which); USB: BOTH plays on the
         * device and over USB, ONLY silences the device while a computer records, STEMS gives the computer 6
         * channels (B S M D, the master L R; the FM-1 shows up anew) */
        slot_label(&k[0], "Colors"); kval(&k[0], PALETTE_SHORT[SET.palette % PL_NPAL]);
        k[0].frac = (SET.palette * 2 + SET.invert) / (float)(PL_NPAL * 2 - 1);
        slot_label(&k[1], "USB out");
        kval(&k[1], SET.usb_only == 4 ? "DRUM" : SET.usb_only == 3 ? "GRID" : SET.usb_only == 2 ? "STEMS" : SET.usb_only ? "ONLY" : "BOTH");
        k[1].frac = SET.usb_only / 4.0f;
        slot_label(&k[2], "LEDs"); kval(&k[2], SET.leds == 0 ? "OFF" : SET.leds == 1 ? "DIM" : "BRIGHT");
        k[2].frac = SET.leds / 2.0f;
        {   /* Sync: the pulse (MIDI IN, OFF, PULSE), or an outside MIDI clock (Bluetooth: BT OUT, BT IN) */
            static const char *const SY[6] = {"OFF", "PULSE", "", "MIDI IN", "BT OUT", "BT IN"};
            int top = plat_bt_avail() ? 4 : 2;
            float b = seq_ext_bpm();
            slot_label(&k[3], "Sync"); kval(&k[3], SY[SET.sync % 6]); k[3].frac = (float)sync_pos(SET.sync) / (float)top;
            if (SET.sync >= 4) {
                static const char *const BS[6] = {"off", "starting", "looking", "connecting", "", "failed"};
                int bs = plat_bt_state();
                if (bs == 4 && SET.sync == 5 && b > 0.0f) g_fmt(cap, capn, "%s, %d bpm", plat_bt_peer(), (int)(b + 0.5f));
                else if (bs == 4) g_fmt(cap, capn, "Linked: %s", plat_bt_peer());
                else g_fmt(cap, capn, "Bluetooth %s", BS[bs % 6]);
            } else if (SET.sync == 3) {
                if (b > 0.0f) g_fmt(cap, capn, "MIDI clock, %d bpm", (int)(b + 0.5f));
                else pl_strncpy(cap, "No clock yet", (size_t)capn);
            } else {
                pl_strncpy(cap, plat_version(), (size_t)capn);
            }
        }
        if (tracks_held() >= 0) {      /* a track key held: KNOB 4 the notes in channel */
            slot_label(&k[3], "Notes in");
            kval(&k[3], SET.notes_ch ? "ON" : "OFF");
            k[3].frac = SET.notes_ch ? 1.0f : 0.0f;
            pl_strncpy(cap, "Pads: MIDI IN jack or USB", (size_t)capn);
        }
        break;
    }
    {   /* an effect held: KNOB 4 is its amount, on every page */
        int fx = Q.focus_fx, any = 0;
        for (i = 0; i < NFX; i++) any |= Q.fx_live[i];
        if (any && fx >= 0) {
            k[3].empty = 0; k[3].bi = 0;
            slot_label(&k[3], FXDEF[fx].label);
            fx_amount(&k[3], fx);
        }
    }
}
static void knob_slots(kslot_t *k, char *cap, int capn, const char **hint)
{
    int i;
    page_slots(k, cap, capn, hint);
    for (i = 0; i < 4; i++) k[i].locked = 0;
    for (i = 0; i < 4; i++) {
        const int r = ui_lock_slot(i, k[i].label, k[i].value, &k[i].frac, &k[i].bi, &k[i].locked);
        if (!r) break;
        upcase(k[i].value);
        k[i].empty = !k[i].label[0];
        pl_strncpy(cap, "Step locks", (size_t)capn);
        *hint = "C: clear";
    }
}

/* the knob bar: a caption row, then one card per knob: label, value, and the value as a bar */
static void draw_knob_bar_at(int KB_Y0, int rest)
{
    kslot_t k[4];
    char cap[48];
    const char *hint;
    int i, capw;
    knob_slots(k, cap, sizeof cap, &hint);
    for (i = 0; i < 4; i++) {                          /* the bars glide to their values (a new page: at once) */
        float tgt = k[i].bi ? k[i].frac : pl_clampf(k[i].frac, 0, 1);
        if (U.kb_page != U.page || k[i].empty) { U.kb_x[i] = tgt; U.kb_v[i] = 0.0f; }
        else ui_spring(&U.kb_x[i], &U.kb_v[i], tgt, 28.0f, U.dt);
        k[i].frac = U.kb_x[i];
    }
    U.kb_page = U.page;
    g_fill_ink(0, KB_Y0, GW, 1);
    if (rest) {                                        /* at rest: the four values as hairline bars, no words */
        for (i = 0; i < 4; i++) {
            int x = i * 60 + 4, w = 52, y = KB_Y0 + 3;
            if (k[i].empty) { int j; for (j = x; j < x + w; j += 4) g_pixel(j, y + 1, C_INK); continue; }
            g_fill_ink(x, y + 1, w, 1);
            if (k[i].bi) {
                int mid = x + w / 2, bw = (int)(k[i].frac * (w / 2));
                g_fill_ink(mid, y - 1, 1, 5);
                if (bw > 0) g_fill_ink(mid, y, bw, 3); else if (bw < 0) g_fill_ink(mid + bw, y, -bw, 3);
            } else {
                int bw = (int)(pl_clampf(k[i].frac, 0, 1) * w + 0.5f);
                if (bw > 0) g_fill_ink(x, y, bw, 3);
            }
        }
        return;
    }
    capw = g_text_w(cap);
    if (capw > GW - 6) {                               /* (a long name: cut, never over the hint) */
        while (g_text_w(cap) > GW - 6 && pl_strlen(cap) > 1) cap[pl_strlen(cap) - 1] = 0;
        capw = g_text_w(cap);
    }
    g_text(cap, 3, KB_Y0 + 1, C_INK);
    if (hint[0] && capw + g_text_w(hint) + 14 <= GW) g_text_r(hint, GW - 3, KB_Y0 + 1, C_INK);
    for (i = 0; i < 4; i++) {
        int x = i * 60, y = KB_Y0 + 17, w = 58;
        char lab[16];
        if (k[i].empty) {                              /* nothing on this knob: a quiet slot */
            int j;
            for (j = x + 6; j < x + w - 4; j += 4) g_pixel(j, y + 20, C_INK);
            continue;
        }
        g_rect(x + 1, y, w, 40, C_INK);
        g_notch(x + 1, y, w, 6, C_INK);
        pl_strncpy(lab, k[i].label, sizeof lab);
        while (g_text_w(lab) > w - 4 && pl_strlen(lab) > 1) lab[pl_strlen(lab) - 1] = 0;
        g_text(lab, x + 3, y + 1, C_INK);
        fit_value(k[i].value, x + 3, y + 18, y + 15, w - 6, 2, C_INK);
        /* the value as a bar along the bottom */
        g_fill_ink(x + 4, y + 35, w - 6, 1);
        if (k[i].bi) {
            int mid = x + 1 + w / 2, bw = (int)(k[i].frac * (w / 2 - 4));
            g_fill_ink(mid, y + 32, 1, 5);
            if (bw > 0) g_fill_ink(mid + 1, y + 33, bw, 3);
            else if (bw < 0) g_fill_ink(mid + bw, y + 33, -bw, 3);
        } else {
            int bw = (int)(pl_clampf(k[i].frac, 0, 1) * (w - 6) + 0.5f);
            if (bw > 0) g_fill_ink(x + 4, y + 33, bw, 3);
        }
        if (k[i].locked) g_fill(x + 2, y + 1, w - 2, 38, C_XOR);   /* the step's own: inverted */
    }
}

/* ------------------------------------------------------------ the keyboard */

/* a black key's letter. M gets 7 wide of its own: the small font's reads as the H next to it */
static void key_label(const char *l, int x, int y, int c)
{
    static const uint8_t EM[10] = {0x63, 0x77, 0x7F, 0x6B, 0x63, 0x63, 0x63, 0x63, 0x63, 0x63};
    int r, k;
    if (*l != 'M') { g_caps(l, x, y, 2, c); return; }
    for (r = 0; r < 10; r++)
        for (k = 0; k < 7; k++)
            if (EM[r] >> (6 - k) & 1) g_fill(x - 1 + k, y + r, 1, 1, c);
}

/* ------------------------------------------------------------ overlays */

static void card(int x, int y, int w, int h)
{
    g_fill_paper(x - 3, y - 3, w + 6, h + 6);
    g_fill_ink(x, y, w, h);
    g_notch(x, y, w, 10, -1);
    g_hazard(x, y + h + 3, w, 4);
}

static int toast_y = CY1, zone_on;      /* (the grid shows its messages in its band) */

/* tempo, a track's level, a sound: a layer over the whole screen, ink, the value as big as it goes. It slides up
 * when it comes; it goes when the encoder rests (1.4 s). */
static void scene_big(int fx, float b, int y0);
static float fx_clock[NFX];

static void draw_layer(int kind)
{
    static int last;
    static uint32_t t0;
    char b[40];
    int off = 0;
    (void)last; (void)t0;                              /* (it just appears) */
    g_clip(0, off, GW, GH - off);
    g_fill_ink(0, off, GW, GH);
    if (kind == 1) {                                   /* tempo */
        uint32_t now = eng_now(), sp = pl_f2u(seq_step_samples() * 4.0f);
        int on = Q.playing && now - Q.beat_at < sp / 4u;
        g_caps_paper("TEMPO", 12, off + 14, 3);
        g_caps_r("BPM", GW - 12, off + 14, 3, C_PAPER);
        g_itoa(shown_bpm(), b);
        g_caps_c(b, GW / 2, off + 52, g_caps_w(b, 14) <= GW - 24 ? 14 : 11, C_PAPER);
        g_fill_paper(12, off + 150, GW - 24, 1);
        if (MX.swing <= 50) pl_strncpy(b, "Swing off", sizeof b); else g_fmt(b, sizeof b, "Swing %d%%", MX.swing);
        g_text(b, 12, off + 160, C_PAPER);
        g_disc(GW - 24, off + 167, on ? 9 : 4, C_PAPER);
        g_text("Turn SELECT", 12, off + 214, C_PAPER);
    } else if (kind == 3) {                            /* a sound browsed */
        int snd = CH[Q.cur].last.snd & 3;
        g_fmt(b, sizeof b, "SOUND %s", snd_name(Q.cur, snd));
        upcase(b);
        g_caps_paper(b, 12, off + 14, 3);
        /* its place in the list, then its name: one size for every name (the longest, 11 letters, fits at 5), so
         * turning only changes the letters, never the type (2.0.2) */
        if (!lab_browse_tag(Q.cur, snd, b, sizeof b)) pl_strncpy(b, "UNSAVED", sizeof b);
        g_caps_paper(b, 12, off + 84, 3);
        {                                              /* what it is for, and where it comes from */
            const int role = lab_role(&KIT(Q.cur, snd));
            if (role >= 0) {
                const int w = g_caps_w(lab_role_name(role), 3);
                g_fill_paper(GW - 18 - w, off + 80, w + 8, 21);
                g_caps_ink(lab_role_name(role), GW - 14 - w, off + 84, 3);
            }
            lab_source(&KIT(Q.cur, snd), b, sizeof b);
            upcase(b);
            g_caps_paper(b, 12, off + 158, 2);
        }
        pl_strncpy(b, KIT(Q.cur, snd).name, sizeof b);
        upcase(b);
        if (g_caps_w(b, 5) <= GW - 24) g_caps_paper(b, 12, off + 106, 5);
        else fit_value(b, 12, off + 106, off + 112, GW - 24, 5, C_PAPER);
        g_text("Turn PRESETS to browse", 12, off + 214, C_PAPER);
    }
    g_noclip();
}

static void draw_overlay(void)
{
    char b[40];
    if (hdr_kind()) {
        draw_layer(hdr_kind());
    } else if (U.overlay == OV_ASK) {
        int x = 14, y = 40, w = 212;
        card(x, y, w, 84);
        g_caps_paper(U.ask_title, x + 10, y + 10, 3);
        g_text(U.ask_a, x + 10, y + 40, C_PAPER);
        g_fill_paper(x + 10, y + 56, w - 20, 1);
        g_text(U.ask_b, x + 10, y + 61, C_PAPER);
    }
    if (U.hold_kind == 1 && !(U.page == PG_SONG && U.hold_frac < 0.35f)) {   /* CLEAR held: a bar fills, then it clears
                                                        * (SONG: a tap adds a row, no bar for it) */
        int w = (int)(200 * pl_clampf(U.hold_frac, 0, 1));
        card(20, 96, 200, 34);
        g_caps_paper("HOLD TO CLEAR", 30, 104, 2);
        g_fill_paper(20, 122, w, 5);
    }
    if (U.toast_on && !zone_on) {                      /* black label, no slide (the grid: in its band) */
        char t[44];
        int w;
        pl_strncpy(t, U.toast, sizeof t);
        first_up(t);
        w = g_text_w(t) + 26;
        if (w > GW) w = GW;
        g_fill_ink(0, toast_y - 18, w, 18);
        g_caps_paper(">>", 4, toast_y - 12, 1);
        g_text(t, 14, toast_y - 16, C_PAPER);
    }
    if (U.uboot_left) {
        g_fill_ink(0, 0, GW, GH);
        g_caps_paper("UPDATE MODE IN", 20, 80, 2);
        g_itoa(U.uboot_left, b);
        g_caps_c(b, 120, 104, 8, C_PAPER);
        g_text_c("Let go to cancel", 120, 160, C_PAPER);
    }
}

/* ------------------------------------------------------------ help */

static void draw_help(void)
{
    static const char *const T[5] = {"KEYS", "KNOBS", "BUTTONS", "PERFORM", "ABOUT"};
    static const char *const L[5][8] = {
        {"White keys: the 16 steps", "Tap: note on or off", "Hold a step + knob: lock it", "B S M D: track, listen",
         "K S H P keys: kick snare hat perc", "X: mute, again: play", "X + B S M D: mute that track", "C held: clear   U: undo"},
        {"KNOB 1-4: values of the page", "SELECT: tempo (HOME held: page)", "ALGORITHM: level (step held: its)", "PRESETS: sound (step held: its)",
         "MASTER: volume", "Step held + C: clear its locks", "OCT: screens (over 16: steps)", "OCT- + OCT+: this help"},
        {"HOME steps, again: tracks", "SCL pitch, held: keys", "ENV 2 filters, 2 envelopes", "EDIT synth   ARP random",
         "FX effects, again: delay, verb", "SEQ patterns, again: song", "SAVE library   GLO mix, setup", "PLAY start   REC record"},
        {"FX held + white keys: effects", "Effect held: KNOB 4 its amount", "REC: B S M D drum, C held erase", "Clips: hold a row key, tap another", "MIX, B S M D held: track mix",
         "Library: hold a key to load", "SAVE twice: save the song", "B S M D held + ARP: humanize"},
        {"PlayLoop by Perplex On", "On the Felucca base (Hugelton)", "Font: Roobert by Panic, CC BY 4.0",
         "All sounds are synthesized live", "Two pips: press again for more", "Hold both OCT 5 s: update mode",
         "C held at power-on: screen", "FAST (60 MHz) or SAFE (12)"},
    };
    int i, p = U.help - 1;
    char b[8];
    g_clear(C_PAPER);
    g_fill_ink(0, 0, GW, 24);
    g_caps_paper("HELP", 6, 5, 3);
    g_caps_paper(T[p], 62, 8, 2);
    g_fmt(b, sizeof b, "%d/5", U.help);
    g_caps_r(b, GW - 6, 8, 2, C_PAPER);
    for (i = 0; i < 8; i++) {
        if (!L[p][i][0]) continue;
        g_text(L[p][i], 6, 30 + i * 22, C_INK);
        g_fill_ink(6, 30 + i * 22 + 16, 228, 1);
    }
    g_text("OCT- / OCT+: page", 6, 210, C_INK);
    g_text_r("any key: close", GW - 6, 210, C_INK);
    g_hazard(0, 234, GW, 6);
}

/* ------------------------------------------------------------ one frame for every page */
/* Every page has the same five parts, as on the Playdate:
 *
 *    0 +------------------------------------+   the header: the page, its pips, pattern, tempo, transport
 *   19 +------+------+------+------+  +-----+
 *      | 44 x 42 cells, gaps 4     |  |  K  |   the grid (step pages: the steps; FX: the effects; patterns,
 *      |                           |  |  S  |   songs, library: the slots; MIX, SETUP: one row per knob;
 *      |                           |  |  H  |   SYNTH: the picture, then the four knobs)   the track rail
 *      |                           |  |  P  |
 *  203 +---------------------------+  +-----+
 *      | the band: one thing at a  |  | ico |   the band (the keyboard at rest)   the page's icon
 *      | time                      |  |     |
 *  237 +---------------------------+  +-----+
 */
#define HH 16
#define GX 3
#define GY 19
#define CW g_cw                              /* 44 beside the track rail, 55 without it */
#define CHT 42
#define GP 4
#define ROW_W (4 * CW + 3 * GP)
#define RAIL_X 195
#define PART_W 13                        /* D's tab: the strip of its four drum squares */
#define RAIL_W 42
#define BAND_X 3
#define BAND_Y 203
#define BAND_H 34
#define BAND_W 188
#define BAND_MS 160u


static const uint16_t *const ICONS[NPAGES] = {IC_VOL, IC_CHN, IC_FLT, IC_ENV, IC_FLT, IC_ENV, IC_SYN, IC_RND, IC_FX, IC_FX, IC_FX, IC_FX, IC_FX, IC_FX, IC_FX, IC_MIX,
                                                 IC_PAT, IC_SNG, IC_LIB, IC_CHN, IC_LFO, IC_LFO, IC_LFO, IC_MIX, IC_MIX};

static int g_cw = 44;

/* the track rail only where you program the sequencer; elsewhere the grid takes the whole width */
static int rail_page(void)
{
    switch (U.page) {
    case PG_STEP: case PG_FILTER: case PG_ADSR: case PG_FILTER2: case PG_ENV2: case PG_RANDOM: case PG_MIX: return !U.nav;
    default: return 0;
    }
}

/* a finger on the mirrored screen (the viewer's touch): the key under it, as a bit of pl_input_t.keys. The grid's
 * cells are the white keys (a step, a punch-in, a pattern: what the key does on this page), the rail's tabs the
 * track pads; elsewhere nothing. Gaps count to the nearer cell. */
uint32_t ui_touch_keys(int x, int y)
{
    int cw = rail_page() ? 44 : 55, c, r;
    if (U.help || U.nav || y < GY || y >= GY + 4 * CHT + 3 * GP) return 0;
    if (U.page == PG_MIX || U.page == PG_SETUP || U.page == PG_SYNTH || U.page == PG_SONG || IS_SCOPE(U.page)) return 0;
    if (IS_ENV_PAGE(U.page) && x < RAIL_X - GP / 2 && !ui_keys() && !ui_fx_held()) return 0;
    if (IS_MFX(U.page)) return 0;                    /* (knobs: nothing under a finger) */
    r = (y - GY + GP / 2) / (CHT + GP); if (r > 3) r = 3;
    if (rail_page() && x >= RAIL_X - GP / 2 && x < RAIL_X + RAIL_W) return 1u << BLACK_KEY[BK_K + r];
    if (x < GX || x >= GX + 4 * cw + 3 * GP) return 0;
    c = (x - GX + GP / 2) / (cw + GP); if (c > 3) c = 3;
    return 1u << WHITE_KEY[r * 4 + c];
}

static int cells_dy;                                 /* the bottom row of cells moved down (the imager's, to the screen's foot) */
static void cell_xy(int s, int *x, int *y) { *x = GX + (s % 4) * (CW + GP); *y = GY + (s / 4) * (CHT + GP) + (s >= 12 ? cells_dy : 0); }
static int row_y(int r) { return GY + r * (CHT + GP); }

/* pages that share a button: one pip each, the one you are on filled (LFO, GLO, SEQ: two; EDIT: the five
 * synth rows). They sit in the middle of the room between the title and the marks on the right (die, LFO,
 * pattern, tempo, transport), so the marks never run into them. The left edge of that room is the longest title
 * of the pages on this button: switching between them, the pips stay put. A mark coming or going: they glide
 * over. Little room (the synth's long names and both marks): smaller pips. */
static int pip_count(int p, int *at)
{
    switch (p) {
    case PG_FX: case PG_DELAY: case PG_VERB: case PG_DIST: case PG_CHORUS: case PG_PHASER: *at = U.page - PG_FX - (U.page > PG_COMP); return 6;
    case PG_LFO: case PG_LFO2: case PG_MATRIX: *at = U.page == PG_MATRIX ? 2 : ui_lfo_set(); return 3;
    case PG_STEP: case PG_PATTERN: *at = 0; return 2;
    case PG_MIX: *at = 0; return 5;
    case PG_COMP: *at = 1; return 5;
    case PG_SCOPE: *at = 2; return 5;
    case PG_GONIO: *at = 3; return 5;
    case PG_FILTER: case PG_ADSR: case PG_FILTER2: case PG_ENV2: *at = U.page - PG_FILTER; return 4;
    case PG_TRACK: case PG_SONG: *at = 1; return 2;
    case PG_SETUP: *at = 4; return 5;
    case PG_SYNTH: {
        int n = lab_ncols(Q.cur, CH[Q.cur].last.snd & 3);
        *at = pl_mini(U.sub, n - 1);
        return n;
    }
    default: *at = 0; return 0;
    }
}

static int pip_left(void)                /* the room's left edge: after the longest title on this button */
{
    char b[24];
    int p, w = 0, tw, dummy;
    const char *btn = page_button(U.page, &tw);
    if (U.page == PG_SYNTH) {
        for (p = 0; p < 7; p++) {
            g_fmt(b, sizeof b, "SYNTH %s", p < 4 ? LAB_COLNAME[p] : LAB_COLNAME_S[p - 4]);
            w = g_caps_w(b, 2) > w ? g_caps_w(b, 2) : w;
        }
    } else for (p = 0; p < NPAGES; p++)
        if (pip_count(p, &dummy) && page_button(p, &tw) == btn) {
            int pw = g_caps_w(page_name(p), 2);
            if (pw > w) w = pw;
        }
    return 4 + w + 6;
}

static void pips(int xl, int xr, int y, int fg)
{
    int n, at, i, sz = 4, pitch = 7, w;
    static const char *last_btn;
    static float pos, vel, cx, cvel;
    int tw;
    const char *btn;
    n = pip_count(U.page, &at);
    if (!n) return;
    if (n > 7) {                                    /* an LXR voice's many pages: "3/13", not a row of pips */
        char b[8];
        g_fmt(b, sizeof b, "%d/%d", at + 1, n);
        g_caps_r(b, xr - 6, y - 1, 1, fg);
        return;
    }
    w = n * pitch - (pitch - sz);
    if (w > xr - xl - 8) { sz = 3; pitch = 4; w = n * pitch - (pitch - sz); y++; }   /* little room */
    btn = page_button(U.page, &tw);
    {
        float want = (float)(xl + xr) * 0.5f - (float)w * 0.5f;
        if (btn != last_btn) { last_btn = btn; pos = (float)at; vel = 0.0f; cx = want; cvel = 0.0f; }   /* new: at once */
        ui_spring(&pos, &vel, (float)at, 30.0f, U.dt);       /* the filled pip glides to its place */
        ui_spring(&cx, &cvel, want, 22.0f, U.dt);            /* the row glides when a mark comes or goes */
    }
    {
        int x = (int)(cx + 0.5f);
        for (i = 0; i < n; i++) g_rect(x + i * pitch, y, sz, sz, fg);
        g_fill(x + (int)(pos * (float)pitch + 0.5f), y, sz, sz, fg);
    }
}

/* SONG: how long the list runs once through, m:ss. Every time through a row is its pattern's loop: one bar of 16
 * sixteenths (a shorter track goes round inside it), or as many bars as its longest track over 16 steps takes */
static void song_time(char *b, int cap)
{
    const int bpm = shown_bpm();
    int i, bars = 0, s;
    for (i = 0; i < S.list.n; i++) bars += song_row(i)->rep * row_bars(song_row(i));
    s = (bars * 240 + bpm / 2) / bpm;
    g_fmt(b, cap, "%d:%02d", s / 60, s % 60);
}

static void draw_top(const char *title, int with_pips)
{
    char b[24];
    int x = GW - 4;
    g_fill_ink(0, 0, GW, HH);
    g_caps_paper(title, 4, 3, 2);
    if (U.page == PG_SONG && with_pips) {
        song_time(b, sizeof b);
        g_caps_paper(b, 4 + g_caps_w(title, 2) + 8, 3, 2);
    }
    if (Q.playing) g_tri(x - 8, 3, x - 8, 12, x, 7, C_PAPER);
    else g_fill_paper(x - 8, 4, 8, 8);
    if (ui_rec_armed() && (frame / 12) % 2 == 0) g_disc(x - 15, 7, 3, C_PAPER);
    else if (ui_rec_armed()) g_circle(x - 15, 7, 3, C_PAPER);
    x -= 24;
    g_itoa(shown_bpm(), b);
    g_caps_r(b, x, 3, 2, C_PAPER);
    x -= g_caps_w(b, 2) + 8;
    clip_name(b, sizeof b, cur_lane());
    g_caps_r(b, x, 3, 2, C_PAPER);
    x -= g_caps_w(b, 2);                           /* x: the left edge of what is drawn so far */
    if (Q.ev_amt) { x -= 7 + 12; draw_die(x, 2); }
    if (lfo_any()) { x -= (Q.ev_amt ? 3 : 7) + 12; g_icon(IC_LFO, 12, x, 2, 1, C_PAPER); }   /* an LFO is at work (1.5) */
    if (with_pips) pips(pip_left(), x, 6, C_PAPER);
}

static void page_title(char *b, int n)
{
    if (U.page == PG_SYNTH) g_fmt(b, n, "%s %s", edit_word(), lab_colname(Q.cur, CH[Q.cur].last.snd & 3, U.sub));
    else pl_strncpy(b, page_name(U.page), (size_t)n);
}

/* ---- motion: the steps move with the music. A step that plays punches out into its gaps for a moment
 * (harder the louder it is), its value square dips and springs back, the playhead's frame closes in.
 * The playhead on an empty step is a band of stripes running. Each track's tab in the rail pulses on
 * its own hits. All of it is an instant attack and a short decay: it follows the drums, it never
 * lingers. */
static uint32_t hit_t[STEPS], trk_hit[NLANE];
static float hit_lv[STEPS], trk_lv[NLANE];

static void watch_hits(void)
{
    static int last[NLANE] = {-1, -1, -1, -1, -1, -1, -1};
    int t;
    for (t = 0; t < NLANE; t++) {
        int h = Q.playing ? CH[t].shown : -1;
        if (h != last[t] && h >= 0 && h < MAXSTEPS) {
            const step_t *st = trk_step(&TRK(t), h);
            if (st->on && !CH[lane_trk(t)].mute && !lane_silent(t)) {
                float lv = 0.45f + 0.55f * (float)(st->vol - 1) / 7.0f;
                trk_hit[t] = now_ms; trk_lv[t] = lv;
                if (t == cur_lane() && h / STEPS == ui_page(t)) { hit_t[h % STEPS] = now_ms; hit_lv[h % STEPS] = lv; }
            }
        }
        last[t] = h;
    }
}

static float decay(uint32_t at, float ms) { uint32_t d = now_ms - at; return d > (uint32_t)(ms * 5.0f) ? 0.0f : pl_expf(-(float)d / ms); }

static void stripes_running(int x, int y, int w, int h)   /* the hazard band, moving left, one step a frame */
{
    int r, c, ph = (int)(now_ms / 40u);
    for (r = 0; r < h; r++)
        for (c = 0; c < w; c++)
            if (((c + r + ph) / 3) % 2 == 0) g_pixel(x + c, y + r, C_INK);
}

/* ---- a note's name in the step's square: the letter, and a sharp sign drawn as one (the font's # reads as an H) */
static int note_name_w(const char *nm) { return nm[1] == '#' ? 22 : 14; }
static void note_name(const char *nm, int pit, int x, int y)   /* (the octave: pitch 0 is C4) */
{
    const int sharp = nm[1] == '#';
    const char oc = (char)('0' + pl_clampi((pit + 48) / 12, 0, 9)), s[4] = {nm[0], sharp ? ' ' : oc, sharp ? oc : 0, 0};
    g_caps_ink(s, x, y, 2);                       /* (a sharp leaves a gap for its sign, drawn here) */
    if (sharp) {
        g_fill_ink(x + 10, y, 1, 7); g_fill_ink(x + 12, y, 1, 7);
        g_fill_ink(x + 9, y + 2, 5, 1); g_fill_ink(x + 9, y + 4, 5, 1);
    }
}

/* ---- the step pages: one cell per step of the current track */
static void draw_cell(int s, const track_t *tr, int head, int silent)
{
    const int at = ui_base(cur_lane()) + s;          /* s: the cell, at: its step */
    const step_t *st = trk_step(tr, at);
    int x, y;
    cell_xy(s, &x, &y);
    if (at >= tr->len) {                                /* beyond the track: a small cross, no cell */
        g_fill_ink(x + CW / 2 - 3, y + CHT / 2, 7, 1);
        g_fill_ink(x + CW / 2, y + CHT / 2 - 3, 1, 7);
        return;
    }
    if (st->on && U.pop[s] >= 0) {
        int bi, ins = U.pop[s] < 4 ? (3 - U.pop[s]) * 3 : 0;
        float f = lane_frac(st, &bi);
        float e = decay(hit_t[s], 70.0f) * hit_lv[s];
        int pu = (int)(2.0f * e + 0.5f);               /* the punch: into the gaps, 2 px at most */
        uint32_t dt = now_ms - hit_t[s];
        if (ins) { g_fill_ink(x + ins, y + ins, CW - 2 * ins, CHT - 2 * ins); return; }   /* the pop */
        if (silent) { g_rect(x, y, CW, CHT, C_INK); g_dither(x + 1, y + 1, CW - 2, CHT - 2); }
        else g_fill_ink(x - pu, y - pu, CW + 2 * pu, CHT + 2 * pu);
        g_notch(x - pu, y - pu, CW + 2 * pu, 8 + pu, -1);
        {   /* the page's value: a paper square that travels up (pitch: from the middle up or down) */
            const int sh = st->met > 1 ? 11 : 0;       /* (a sub-sequence takes the bottom of the square) */
            const char *nm = NOTE_NAMES[((st->pit % 12) + 12) % 12];   /* the note's name and octave in it, on every lane */
            const int bh = 13, bw = note_name_w(nm) + 4;
            int my = bi ? y + (CHT - sh) / 2 - 4 - (int)(f * ((CHT - sh) / 2 - 8))
                        : y + CHT - sh - 5 - bh - (int)(f * (CHT - sh - 13 - bh) + 0.5f);
            if (dt < 500u) {                           /* the square dips on the hit and springs back */
                float k = (float)dt / 1000.0f;
                my += (int)(4.0f * hit_lv[s] * pl_expf(-k / 0.09f) * pl_cosf(k * 6.2832f * 7.0f) + 0.5f);
            }
            /* sideways: a nudged note, early to the left, late to the right (3..12 px) */
            const int nx = st->dly ? (st->dly < 0 ? -1 : 1) * (2 + (st->dly < 0 ? -st->dly : st->dly) * 3 / 2) : 0;
            int mx = x + CW / 2 - bw / 2 + nx;
            g_fill_paper(mx, my, bw, bh);
            note_name(nm, st->pit, mx + (bw - note_name_w(nm)) / 2, my + 2);
        }
        if (st->prob < 100) {                          /* chance: a meter up the left edge */
            int mh = (CHT - 18) * st->prob / 100;
            g_fill_paper(x + 2, y + CHT - 5 - (CHT - 18), 3, CHT - 18);
            g_fill_ink(x + 3, y + CHT - 5 - mh, 1, mh);
        }
        if (st->rat > 1) { int k; for (k = 0; k < st->rat; k++) g_fill_paper(x + 4 + k * 4, y + 3, 2, 4); }
        if (lk_any(CL.row[cur_lane()], cur_lane(), at))           /* parameter locks: a cut corner, bottom right */
            g_tri(x + CW - 2, y + CHT - 10, x + CW - 2, y + CHT - 2, x + CW - 10, y + CHT - 2, C_PAPER);
        if (st->met > 1) {                             /* its sub-sequence: a diamond plays, an underscore rests */
            char m[5];
            sub_text(st, m);
            sub_marks(m, x + (CW - sub_w(m, 1)) / 2, y + CHT - 11, 1, C_PAPER);
        }
        if (head) {                                    /* the playhead: a paper frame, closing in after the hit */
            int in = 5 - (int)(3.0f * decay(hit_t[s], 90.0f) + 0.5f);
            g_frame(x + in, y + in, CW - 2 * in, CHT - 2 * in, 2, C_PAPER);
        }
    } else {
        g_rect(x, y, CW, CHT, C_INK);
        g_notch(x, y, CW, 8, C_INK);
        if (head) stripes_running(x + 3, y + 11, CW - 6, CHT - 14);
        else if (U.ghost[s] < 5) { int g = U.ghost[s] * 4; g_dither(x + 2 + g, y + 2 + g, CW - 4 - 2 * g, CHT - 4 - 2 * g); }
    }
}

static void cursor_brackets(int s, int t) { int x, y; cell_xy(s, &x, &y); g_brackets(x, y, CW, CHT, 2, 8, t, C_INK); }

static void draw_steps(void)
{
    watch_hits();
    const track_t *tr = &TRK(cur_lane());
    int s, head = Q.playing ? CH[cur_lane()].shown : -1, silent = lane_silent(cur_lane());
    for (s = 0; s < STEPS; s++) draw_cell(s, tr, ui_base(cur_lane()) + s == head, silent);
    for (s = 0; s < STEPS; s++)
        if (((U.held_steps >> s) & 1u) || (s == U.cursor && !U.held_steps)) cursor_brackets(s, 3);
}

/* ---- the effects as pictures: 16 little scenes on a 24 x 24 grid. Nothing loops: each scene is a pose
 * that moves; held, it fills the screen, blown up 7 times. */
static float SN(float x) { return pl_fsin01(pl_wrap01(x)); }   /* sin(2 pi x) */
static uint32_t hash2(uint32_t a, uint32_t b) { uint32_t h = a * 2654435761u ^ (b + 0x9E3779B9u) * 2246822519u; h ^= h >> 15; return h * 2654435761u; }

/* each scene runs on its own clock; the effect's amount sets its speed (a quarter of the tempo at 0, twice
 * the tempo at full), so turning KNOB 4 makes the picture race or crawl with the sound. On the PUNCH-IN page an effect at rest shows its scene still, at a pose that reads. */
static float fx_clock[NFX];
static const float FX_POSE[NFX] = {0.6f, 0.3f, 0.6f, 0.45f, 0.5f, 0.1f, 0.3f, 0.5f, 1.0f, 0.4f, 1.2f, 0.2f,
                                       0.9f, 0.5f, 1.3f, 1.0f};

static void fx_clocks_run(void)                       /* once a frame */
{
    float bps = (float)S.bpm / 60.0f;
    int i;
    for (i = 0; i < NFX; i++) {
        float a = S.fxamt[i];
        fx_clock[i] += U.dt * bps * (0.25f + 1.75f * pl_clampf(a, 0.0f, 1.0f));
        if (fx_clock[i] > 1000.0f) fx_clock[i] -= 1000.0f;
    }
}

static void fx_anim(int fx, int x, int y, float b, int fg)
{
    float ph = pl_wrap01(b);
    int i;
    g_clip(x, y, 24, 24);
    switch (fx) {
    case 0: {                                          /* REPEAT: a bar stamped again and again */
        int n = (int)(pl_wrap01(b) * 4.0f) + 1;
        for (i = 0; i < 4; i++) {
            if (i < n) g_fill(x + 1 + i * 6, y + 5, 4, 14, fg);
            else g_rect(x + 1 + i * 6, y + 5, 4, 14, fg);
        }
        break;
    }
    case 1: {                                          /* ROLL: a wheel rolling to and fro */
        float u = pl_wrap01(b * 0.5f) * 2.0f, p = u < 1.0f ? u : 2.0f - u;
        int cx = x + 7 + (int)(p * 10.0f + 0.5f), cy = y + 12;
        float a = p * 10.0f / 6.0f / 6.2832f;
        g_circle(cx, cy, 6, fg);
        g_line(cx, cy, cx + (int)(SN(a + 0.25f) * 6.0f), cy + (int)(SN(a) * 6.0f), fg);
        g_line(cx, cy, cx - (int)(SN(a + 0.25f) * 6.0f), cy - (int)(SN(a) * 6.0f), fg);
        g_fill(x, y + 19, 24, 1, fg);
        break;
    }
    case 2: {                                          /* HALF: a ball bouncing at half speed, squashing */
        float h = pl_absf(SN(b * 0.25f));
        if (h < 0.12f) g_fill(x + 8, y + 16, 8, 3, fg);
        else g_disc(x + 12, y + 15 - (int)(h * 11.0f), 3, fg);
        g_fill(x, y + 19, 24, 1, fg);
        break;
    }
    case 3: {                                          /* SKIP: a stone skipping over the water */
        static const float W[4] = {0.4f, 0.3f, 0.2f, 0.1f}, H[4] = {10.0f, 6.0f, 3.0f, 1.5f};
        float u = pl_wrap01(b * 0.5f), s0 = 0.0f;
        int sx = x + 2 + (int)(u * 20.0f), sy = y + 17;
        for (i = 0; i < 4; i++) {
            if (u < s0 + W[i]) { sy = y + 17 - (int)(H[i] * SN((u - s0) / W[i] * 0.5f)); break; }
            s0 += W[i];
            g_fill(x + 2 + (int)(s0 * 20.0f) - 1, y + 18, 3, 1, fg);   /* the rings it left */
        }
        g_fill(sx - 1, sy - 1, 3, 3, fg);
        for (i = 0; i < 24; i += 3) g_fill(x + i, y + 20, 2, 1, fg);
        break;
    }
    case 4:                                            /* REVERSE: arrows running backwards */
        for (i = 0; i < 3; i++) {
            int ax = x + i * 11 + 11 - (int)(pl_wrap01(b) * 11.0f);
            g_tri(ax, y + 12, ax + 7, y + 6, ax + 7, y + 18, fg);
        }
        break;
    case 5: {                                          /* TAPE: two reels turning, the tape sagging */
        for (i = 0; i < 2; i++) {
            int cx = x + 6 + i * 12, cy = y + 9, k;
            g_circle(cx, cy, 4, fg);
            for (k = 0; k < 3; k++) {
                float a = b * 0.5f + k / 3.0f;
                g_line(cx, cy, cx + (int)(SN(a + 0.25f) * 3.5f), cy + (int)(SN(a) * 3.5f), fg);
            }
        }
        {
            int sag = 2 + (int)(SN(b * 0.5f) * 1.5f + 0.5f);
            g_line(x + 2, y + 9, x + 4, y + 18 + sag / 2, fg);
            g_line(x + 4, y + 18 + sag / 2, x + 19, y + 18 + sag / 2, fg);
            g_line(x + 19, y + 18 + sag / 2, x + 22, y + 9, fg);
        }
        break;
    }
    case 6:                                            /* ECHO: a square sending out echoes */
        g_fill(x + 10, y + 10, 4, 4, fg);
        for (i = 0; i < 3; i++) {
            float s = pl_wrap01(ph + i / 3.0f);
            int h = 3 + (int)(s * 9.0f);
            if (s < 0.75f || ((int)(b * 16.0f) & 1)) g_rect(x + 12 - h, y + 12 - h, 2 * h, 2 * h, fg);
        }
        break;
    case 7: {                                          /* SPEW: a spiral winding out and back in, turning */
        float sc = 0.6f + 0.4f * (0.5f + 0.5f * SN(b * 0.5f)), rot = b * 0.25f;
        int lx = 0, ly = 0, k;
        for (k = 0; k <= 72; k++) {                    /* three turns, the radius growing with the angle */
            float t = (float)k / 24.0f, r = t / 3.0f * 11.0f * sc;
            int px = x + 12 + (int)(SN(t + rot + 0.25f) * r + 0.5f), py = y + 12 + (int)(SN(t + rot) * r + 0.5f);
            if (k) g_line(lx, ly, px, py, fg);
            lx = px; ly = py;
        }
        g_fill(x + 11, y + 11, 2, 2, fg);
        break;
    }
    case 8: {                                          /* FILTER: a wave, its peaks shaved by a moving lid */
        int lid = 5 + (int)((0.5f + 0.5f * SN(b * 0.25f)) * 7.0f), ly = 0;
        for (i = 0; i < 24; i++) {
            int wy = 12 - (int)(SN(i / 12.0f + b * 0.5f) * 8.0f);
            if (wy < lid) wy = lid;
            if (i) g_line(x + i - 1, ly, x + i, y + wy, fg);
            ly = y + wy;
        }
        for (i = 0; i < 24; i += 4) g_fill(x + i, y + lid - 2, 2, 1, fg);
        break;
    }
    case 9: {                                          /* SWEEP: a beam sweeping, a trail behind it */
        float u = 0.5f - 0.5f * SN(b * 0.25f + 0.25f);
        int bx = x + 1 + (int)(u * 20.0f), dir = SN(b * 0.25f) > 0.0f ? -1 : 1;
        g_fill(bx, y + 2, 2, 20, fg);
        for (i = 1; i < 6; i++) if (i % 2) g_fill(bx - dir * (i * 2), y + 4 + i, 1, 16 - 2 * i, fg);
        break;
    }
    case 10: {                                         /* CRUSH: a wave crushed to stairs, coarser each beat */
        static const int BW[4] = {2, 3, 4, 6};
        int bw = BW[(int)b & 3];
        for (i = 0; i < 24; i += bw) {
            int h = (int)(SN(i / 24.0f) * 4.0f + (SN(i / 24.0f) > 0 ? 0.5f : -0.5f)) * 2;
            if (h > 0) g_fill(x + i, y + 12 - h, bw - 1, h, fg); else if (h < 0) g_fill(x + i, y + 12, bw - 1, -h, fg);
            else g_fill(x + i, y + 12, bw - 1, 1, fg);
        }
        break;
    }
    case 11: {                                         /* FUZZ: a hairy ball, every hair restless */
        uint32_t f = (uint32_t)(b * 8.0f);
        g_disc(x + 12, y + 12, 4, fg);
        for (i = 0; i < 16; i++) {
            float a = i / 16.0f;
            int len = 5 + (int)(hash2((uint32_t)i, f) % 6u);
            g_line(x + 12 + (int)(SN(a + 0.25f) * 4.0f), y + 12 + (int)(SN(a) * 4.0f),
                   x + 12 + (int)(SN(a + 0.25f) * len), y + 12 + (int)(SN(a) * len), fg);
        }
        break;
    }
    case 12: {                                         /* RING: a bell swinging, ringing at each end */
        float sw = SN(b * 0.5f);
        int top = x + 12, bl = x + 5 + (int)(sw * 3.0f), br = x + 19 + (int)(sw * 3.0f);
        g_tri(top, y + 4, bl, y + 17, br, y + 17, fg);
        g_fill(top - 1, y + 2, 3, 2, fg);
        g_disc((bl + br) / 2 - (int)(sw * 2.0f), y + 19, 2, fg);
        if (pl_absf(sw) > 0.8f) {
            int sx = sw > 0 ? x + 22 : x + 1;
            g_fill(sx, y + 8, 1, 3, fg); g_fill(sx, y + 13, 1, 3, fg);
        }
        break;
    }
    case 13: {                                         /* FM: a wave squeezed and stretched by another */
        float p = 0.0f;
        int ly = 0;
        for (i = 0; i < 24; i++) {
            int wy;
            p += (1.6f + 1.4f * SN(i / 24.0f + b * 0.5f)) / 12.0f;
            wy = 12 - (int)(SN(p) * 8.0f);
            if (i) g_line(x + i - 1, ly, x + i, y + wy, fg);
            ly = y + wy;
        }
        break;
    }
    case 14: {                                         /* PITCH: a note hopping up the stairs */
        int st = (int)(pl_wrap01(b * 0.5f) * 4.0f), nx, ny;
        float hop = SN(pl_wrap01(b * 2.0f) * 0.5f);
        for (i = 0; i < 4; i++) g_fill(x + i * 6, y + 21 - i * 4, 6, 1, fg);
        nx = x + 2 + st * 6; ny = y + 18 - st * 4 - (int)(hop * 3.0f);
        g_disc(nx, ny, 2, fg);
        g_fill(nx + 2, ny - 7, 1, 7, fg);
        g_fill(nx + 3, ny - 7, 2, 2, fg);
        break;
    }
    default: {                                         /* MORPH: a square melting into a circle and back */
        float m = 0.5f - 0.5f * SN(b * 0.25f + 0.25f);
        int dy;
        for (dy = -8; dy <= 8; dy++) {
            float r2 = 64.0f - (float)(dy * dy), c = 0.0f;
            int hw;
            if (r2 > 0.0f) { c = r2; { float g = 4.0f; int k; for (k = 0; k < 4; k++) g = 0.5f * (g + c / g); c = g; } }
            hw = (int)(pl_lerpf(8.0f, c, m) + 0.5f);
            if (hw > 0) g_fill(x + 12 - hw, y + 12 + dy, 2 * hw, 1, fg);
        }
    }
    }
    g_noclip();
}

/* a scene blown up 7 times (6 x 6 dots) onto an ink screen: drawn 1:1 in the top corner, read back */
static uint8_t pix[24][24];                            /* the scene, 24 x 24 (the Launchpad shows it too) */
static uint32_t pix_frame;
const uint8_t *ui_fx_pixels(void) { return frame - pix_frame <= 2u ? &pix[0][0] : 0; }
static float fx_clock[NFX];
float ui_fx_clock(int fx) { return fx_clock[fx < 0 || fx >= NFX ? 0 : fx]; }

static void scene_big(int fx, float b, int y0)
{
    int xx, yy;
    pix_frame = frame;
    g_fill_paper(0, 0, 24, 24);
    fx_anim(fx, 0, 0, b, C_INK);
    for (yy = 0; yy < 24; yy++)
        for (xx = 0; xx < 24; xx++) pix[yy][xx] = (g_fb[yy * GSTRIDE + (xx >> 3)] >> (7 - (xx & 7))) & 1u;
    g_fill_ink(0, 0, GW, GH);
    for (yy = 0; yy < 24; yy++)
        for (xx = 0; xx < 24; xx++)
            if (pix[yy][xx]) g_fill_paper(36 + xx * 7, y0 + yy * 7, 6, 6);
}

/* an effect held: the whole screen is its scene, its name, what it does */
static void draw_fx_layer(void)
{
    int fx = Q.focus_fx, i, n = 0;
    char b[8];
    for (i = 0; i < NFX; i++) n += Q.fx_live[i] != 0;
    if (fx < 0 || fx >= NFX || !Q.fx_live[fx]) for (fx = 0; fx < NFX && !Q.fx_live[fx]; fx++) {}
    if (fx >= NFX) return;
    scene_big(fx, fx_clock[fx], 33);
    g_caps_paper(FXNAME[fx], 8, 8, 4);
    if (n > 1) { g_fmt(b, sizeof b, "+%d", n - 1); g_caps_r(b, GW - 8, 12, 2, C_PAPER); }
    {   /* what KNOB 4 does to it, right now */
        char lab[20], val[24];
        pl_strncpy(lab, FXDEF[fx].label, sizeof lab);
        upcase(lab);
        fx_text(fx, val, sizeof val);
        upcase(val);
        g_caps_paper(lab, 8, 209, 2);
        g_caps_r(val, GW - 8, 206, 3, C_PAPER);
        g_rect(8, 225, GW - 16, 8, C_PAPER);
        g_fill_paper(10, 227, (int)((GW - 20) * fx_frac(fx) + 0.5f), 4);
    }
}

/* ---- the effects: one cell each, as the white keys read; under the name, its lane of the pattern */
static void draw_fx_grid(void)
{
    const pattern_t *pat = &S.pat[Q.cur_slot];
    int i, s;
    for (i = 0; i < NFX; i++) {
        int x, y, live = Q.fx_live[i] != 0, shown = (Q.shown_bits >> i) & 1u;
        cell_xy(i, &x, &y);
        g_rect(x, y, CW, CHT, C_INK);
        g_notch(x, y, CW, 8, C_INK);
        fx_anim(i, x + CW / 2 - 12, y + 1, (live || shown) ? fx_clock[i] : FX_POSE[i], C_INK);   /* still at rest */
        g_caps_c(FXNAME[i], x + CW / 2, y + 27, 1, C_INK);
        for (s = 0; s < STEPS; s++) {                  /* the lane: a tick where the effect is recorded */
            int tx = x + CW / 2 - 16 + s * 2;
            if ((pat->fx[s].mask >> i) & 1u) g_fill_ink(tx, y + 34, 2, 4);
            else if (s % 4 == 0) g_pixel(tx, y + 37, C_INK);
        }
        if (Q.playing) g_fill(x + CW / 2 - 16 + Q.bar_shown * 2, y + 33, 2, 6, C_XOR);
        if (live || shown) g_fill(x, y, CW, CHT, C_XOR);
        if (U.page == PG_FX && i == (Q.focus_fx < 0 ? 0 : Q.focus_fx)) cursor_brackets(i, 3);
    }

    if (ui_rec_armed() && (frame / 15) % 3 != 0) g_frame(GX - 2, GY - 2, ROW_W + 4, 4 * CHT + 3 * GP + 4, 1, C_INK);
}

/* ---- TRACKS: all four at once, each a little 4 x 4 of its steps; past its length a dot, so tracks of
 * different lengths drift apart and meet again (polymeter at a glance). The selected one: its letter inverted. */
static void draw_tracks(void)                        /* every lane a row: B S M, then D's drums K S H P */
{
    static const char NM[] = TRK_LETTERS, PM[] = PART_LETTERS;
    int l, i;
    for (l = 0; l < NLANE; l++) {
        const track_t *t = &TRK(l);
        const int y = GY + 3 + l * 26 + (l >= TRK_PERC ? 2 : 0), head = Q.playing ? CH[l].shown : -1;
        const int sil = lane_silent(l), cur = lane_picked(l), base = ui_base(l);
        char b[8];
        b[0] = l < TRK_PERC ? NM[l] : PM[l - TRK_PERC]; b[1] = 0;
        g_rect(3, y, 16, 20, C_INK);                 /* the pick: brackets, as round the step cursor */
        trk_caps(b, 11, y + 5, 2, C_INK);
        if (sil) { g_line_ink(4, y + 18, 16, y + 1); g_line_ink(5, y + 18, 17, y + 1); }
        if (cur) g_brackets(3, y, 16, 20, 2, 6, 2, C_INK);
        for (i = 0; i < STEPS; i++) {                /* the STEP page's cells, small: the cut corner, its playhead */
            const int x = 23 + i * 12 + (i / 4) * 2;
            if (base + i >= t->len) {                /* beyond the track: a small cross, no cell */
                g_fill_ink(x + 3, y + 10, 5, 1);
                g_fill_ink(x + 5, y + 8, 1, 5);
                continue;
            }
            if (trk_step(t, base + i)->on) {
                if (sil) { g_rect(x, y + 1, 11, 18, C_INK); g_dither(x + 1, y + 2, 9, 16); }
                else g_fill_ink(x, y + 1, 11, 18);
                g_notch(x, y + 1, 11, 4, -1);
                if (base + i == head) g_frame(x + 2, y + 6, 7, 11, 1, C_PAPER);   /* an outline, nothing inside */
            } else {
                g_rect(x, y + 1, 11, 18, C_INK);
                g_notch(x, y + 1, 11, 4, C_INK);
                if (base + i == head) stripes_running(x + 2, y + 7, 7, 10);
            }
        }
        g_itoa(t->len, b);
        {
            const int big = t->len > 99 ? 1 : 2;     /* (three digits at the large size would run into the cells) */
            if (trk_note(t) == 16) g_caps_c(b, 229, y + (big == 2 ? 5 : 8), big, C_INK);
            else g_caps_c(b, 229, y + (big == 2 ? 0 : 4), big, C_INK);
        }
        if (trk_note(t) != 16) {                     /* its clock under the length: x2 /2 /4 */
            pl_strncpy(b, clk_tag(t), sizeof b); upcase(b);
            g_caps_c(b, 229, y + 14, 1, C_INK);
        }
    }
    g_fill_ink(1, GY + 3 + TRK_PERC * 26 - 3, GW - 2, 1);   /* (the drum machine below) */
}

/* ---- SONG: the rows, seven at a time. A row: its number, repeats (playing: which time through), and for B S M and
 * D's four drums a square with the clip it plays in it (B1, S2), filled where it plays. In the selected row the part
 * KNOB 1 sets has a bar under its name */
#define SG_N 7
#define SG_H 25
#define SG_X(l) (48 + (l) * 26 + ((l) >= TRK_PERC ? 3 : 0))
#define SG_B 24                          /* (a clip's name at 2 x: up to 22 wide) */
static void draw_song(void)
{
    static int top;
    const int n = S.list.n, sel = U.sel_slot, play = song_row_playing();
    int v, l, to_row = -1, to_lane = 0, from_lane = 0;
    const int carry = ui_song_drag(&to_row, &to_lane, &from_lane);   /* a clip carried: the view follows it */
    char b[12];
    if (sel < top) top = sel;
    if (sel >= top + SG_N) top = sel - SG_N + 1;
    if (carry) {
        if (to_row < top) top = to_row;
        if (to_row >= top + SG_N) top = to_row - SG_N + 1;
    }
    top = pl_clampi(top, 0, n > SG_N ? n - SG_N : 0);
    for (v = 0; v < SG_N && top + v < n; v++) {
        const int at = top + v, y = GY + 3 + v * SG_H, fg = at == sel ? C_PAPER : C_INK;
        const songrow_t *r = song_row(at);
        if (at == sel) g_fill_ink(1, y - 1, 233, SG_H + 1);
        if (at == play) g_tri(2, y + 8, 2, y + 16, 5, y + 12, fg);
        g_itoa(at + 1, b); g_caps_r(b, 19, y + 7, 2, fg);
        if (at == play) g_fmt(b, sizeof b, "%d/%d", Q.song_play, r->rep);
        else g_fmt(b, sizeof b, "X%d", r->rep);
        g_caps_r(b, 44, y + 10, 1, fg);             /* (small: kept clear of the row's number) */
        for (l = 0; l < NLANE; l++) {
            const int muted = (r->mute >> (l < TRK_PERC ? l : NTRK + l - TRK_PERC)) & 1, x = SG_X(l);
            const int in = muted ? C_INK : C_PAPER;
            if (muted) g_fill_paper(x, y, SG_B, SG_B);
            else g_fill_ink(x, y, SG_B, SG_B);
            g_rect(x, y, SG_B, SG_B, at == sel ? C_PAPER : C_INK);   /* (the same look on the black) */
            g_fmt(b, sizeof b, "%c%d", "BSMKSHP"[l], row_clip(r, l) + 1);
            g_caps_c(b, x + SG_B / 2, y + 7, 2, in);
            if (at == sel && l == CL.part) g_fill(x + 4, y + 19, SG_B - 8, 3, in);
            if (carry && at == sel && l == from_lane) g_frame(x + 1, y + 1, SG_B - 2, SG_B - 2, 1, in);   /* (where it was picked up: an inner frame) */
            if (carry && at == to_row && l == to_lane) {                                                  /* (where it will land: both) */
                g_frame(x - 2, y - 2, SG_B + 4, SG_B + 4, 2, at == sel ? C_PAPER : C_INK);
                g_frame(x + 1, y + 1, SG_B - 2, SG_B - 2, 1, in);
            }
        }
    }
    if (n > SG_N) {                                    /* where the seven shown sit in the list */
        const int h = SG_N * SG_H;
        g_fill_ink(237, GY + 2, 1, h);
        g_fill_ink(235, GY + 2 + top * h / n, 5, SG_N * h / n);
    }
}

/* ---- CLIPS: 16 rows of seven, eight at a time, the cursor's row and the picked column framed. A clip: its name, filled if it has notes;
 * a bar along its foot while it plays, as long as it is through; a blinking frame while it waits for its turn */
#define SR_N 8                          /* rows shown */
#define SR_H 22
#define CC_X(l) (25 + (l) * 29 + ((l) >= TRK_PERC ? 4 : 0))
#define CC_W 27
/* 0..3 and back, smooth, a breath of about 1.1 s as the keys' lights have */
static int breath3(void)
{
    const uint32_t ph = now_ms % 1130u;
    const float t = ph < 565u ? (float)ph / 565.0f : (float)(1130u - ph) / 565.0f;
    return (int)(t * t * (3.0f - 2.0f * t) * 3.0f + 0.5f);
}

static void draw_clips(void)
{
    static int top;
    int to_row = 0, to_lane = 0, from_row = 0, from_lane = 0;
    const int carry = ui_clip_drag(&to_row, &to_lane, &from_row, &from_lane);   /* a clip carried: the view follows it */
    const int cur = carry ? to_row : CL.cursor;
    int v, l;
    char b[8];
    if (cur < top) top = cur;
    if (cur >= top + SR_N) top = cur - SR_N + 1;
    for (v = 0; v < SR_N; v++) {
        const int row = top + v, y = GY + 2 + v * SR_H;
        if (row == cur) g_frame(1, y - 1, 233, SR_H + 1, 2, C_INK);
        g_itoa(row + 1, b); g_caps_r(b, 19, y + 5, 2, C_INK);
        for (l = 0; l < NLANE; l++) {
            const int x = CC_X(l), full = clip_has_notes(row, l);
            g_fmt(b, sizeof b, "%c%d", "BSMKSHP"[l], row + 1);
            if (full) g_fill_ink(x, y + 1, CC_W, SR_H - 3);
            else g_rect(x, y + 1, CC_W, SR_H - 3, C_INK);
            g_caps_c(b, x + CC_W / 2 + 1, y + 4, 2, full ? C_PAPER : C_INK);
            if (CL.row[l] == row && full && !lane_muted(l) && !((CL.stop >> l) & 1 && (frame / 10) % 2)) {   /* (to stop: blinking) */
                const int len = trk_len(&TRK(l)), at = Q.playing && CH[l].shown >= 0 ? CH[l].shown % len + 1 : len;
                g_fill_paper(x + 2, y + SR_H - 6, pl_maxi(3, (CC_W - 4) * at / len), 3);
            }
            if (CL.next[l] == row) {                         /* waiting to come in: a frame breathing in and out, as the key's light does */
                const int b = breath3();
                g_frame(x + b, y + 1 + b, CC_W - 2 * b, SR_H - 3 - 2 * b, 1, full ? C_PAPER : C_INK);
            }
            g_notch(x, y + 1, CC_W, 5, full ? -1 : C_INK);   /* the top-right corner cut, as the step squares' */
            if (carry && row == from_row && l == from_lane) {                              /* (picked up: an empty socket) */
                g_fill_paper(x, y + 1, CC_W, SR_H - 3);
                g_rect(x, y + 1, CC_W, SR_H - 3, C_INK);
                g_dither(x + 3, y + 4, CC_W - 6, SR_H - 9);
            }
            if (carry && row == to_row && l == to_lane) g_frame(x - 2, y - 1, CC_W + 4, SR_H + 1, 2, C_INK);   /* (where it will land) */
        }
    }
    if (carry && to_row >= top && to_row < top + SR_N) {                                  /* the clip in the hand: lifted out of its socket, a shadow under it */
        const int x = CC_X(to_lane), y = GY + 2 + (to_row - top) * SR_H, full = clip_has_notes(from_row, from_lane);
        g_fmt(b, sizeof b, "%c%d", "BSMKSHP"[from_lane], from_row + 1);
        g_fill_ink(x + 2, y + 4, CC_W, SR_H - 3);
        g_fill_paper(x - 3, y - 2, CC_W + 2, SR_H - 1);
        if (full) g_fill_ink(x - 2, y - 1, CC_W, SR_H - 3);
        else g_rect(x - 2, y - 1, CC_W, SR_H - 3, C_INK);
        g_caps_c(b, x - 2 + CC_W / 2 + 1, y + 2, 2, full ? C_PAPER : C_INK);
        g_notch(x - 2, y - 1, CC_W, 5, full ? -1 : C_INK);
    }
    g_frame(CC_X(carry ? to_lane : cur_lane()) - 2, GY, CC_W + 4, SR_N * SR_H + 4, 2, C_INK);   /* the picked part's column (a carried clip: where it would land) */
    g_fill_ink(237, GY + 2, 1, SR_N * SR_H);        /* where the eight shown sit among the sixteen */
    g_fill_ink(235, GY + 2 + top * SR_H / 2, 5, SR_N * SR_H / 2);
}

/* ---- the library: one numbered cell per slot */
static void draw_slots(void)
{
    int i;
    for (i = 0; i < 16; i++) {
        int x, y, filled = 0, ring = 0, pulse = 0, num = i + 1;
        char b[8];
        cell_xy(i, &x, &y);
        {
            int bpm, pats;
            filled = plat_slot_info(i + 1, &bpm, &pats);
            ring = SET.lib_open == i + 1;
            pulse = U.lib_sel == i;
        }
        if (filled) {
            int ins = U.pop[i] < 4 ? (3 - U.pop[i]) * 3 : 0;
            g_fill_ink(x + ins, y + ins, CW - 2 * ins, CHT - 2 * ins);
            g_notch(x, y, CW, 8, -1);
            g_fmt(b, sizeof b, "%02d", num);
            g_caps_c(b, x + CW / 2, y + CHT / 2 - 7, 3, C_PAPER);
        } else {
            g_rect(x, y, CW, CHT, C_INK);
            g_notch(x, y, CW, 8, C_INK);
            g_fmt(b, sizeof b, "%02d", num); g_caps_c(b, x + CW / 2, y + CHT / 2 - 5, 2, C_INK);
            if (U.ghost[i] < 5) { int g = U.ghost[i] * 4; g_dither(x + 2 + g, y + 2 + g, CW - 4 - 2 * g, CHT - 4 - 2 * g); }
        }
        if (ring) g_frame(x + 4, y + 4, CW - 8, CHT - 8, 2, filled ? C_PAPER : C_INK);
        if (pulse) cursor_brackets(i, (frame / 10) % 2 == 0 ? 3 : 1);
    }
    if (U.page == PG_LIB && U.hold_kind == 2) {      /* hold to load: a bar fills under the slot */
        int x, y;
        cell_xy(U.hold_arg, &x, &y);
        g_fill(x, y + CHT - 5, (int)(CW * pl_clampf(U.hold_frac, 0, 1)), 5, C_XOR);
    }
}

/* ---- MIX, SETUP: one row per knob, knob 1 on top */
/* ---- LFO (1.5): a row each, all tracks first, then B S M D; the one the knobs set framed. A row: the wave as it
 * runs (a dot where the music is), what it aims at (an effect: inverted, with its key's picture), the depth, the
 * shape and rate. The rail beside: ALL B S M D, a little wave under each one that moves. */
#define LF_H 33
#define LF_G 4
#define LF_W 188
static int lf_y(int r) { return GY + r * (LF_H + LF_G); }

static void lfo_scope(int n, int x, int y, int w, int h, int fg)
{
    const lfo_t *l = lfo_cur(n);
    float pos = seq_pos_now(), rs = (float)LFO_RATE[l->rate % NLRATE], span, start, d = (float)l->dep / 100.0f;
    int i, py = 0, mid = y + h / 2, amp = h / 2 - 3;
    if (pos >= 0.0f) pos = pl_clampf(pos - (float)seq_lfo_zero(n), 0.0f, 1.0e9f);   /* (from its last unmute) */
    span = l->shape == LS_SH || l->shape == LS_DRIFT ? 4.0f : 1.0f;     /* cycles in view */
    if (l->shape == LS_HIT) { rs = 1.0f; span = 8.0f; }                 /* per hit: a step each */
    start = seq_pos_now() < 0.0f ? 0.0f : pl_floorf(pos / rs / span) * span;
    for (i = x + 2; i < x + w - 2; i += 3) g_pixel(i, mid, fg);
    for (i = 0; i < w - 4; i++) {
        float ph = start + (float)i / (float)(w - 5) * span;
        int v = mid - (int)(lfo_wave(n, ph * rs) * d * (float)amp + (d < 0 ? -0.5f : 0.5f));
        if (l->shape == LS_HIT) {
            if (i % ((w - 4) / 8) == 0) { g_line(x + 2 + i, mid, x + 2 + i, v, fg); g_fill(x + 1 + i, v - 1, 3, 3, fg); }
            continue;
        }
        if (i) g_line(x + 1 + i, py, x + 2 + i, v, fg); else g_pixel(x + 2, v, fg);
        py = v;
    }
    if (seq_pos_now() >= 0.0f) {
        float f = (pos / rs - start) / span;
        int px = x + 2 + (int)(pl_clampf(f, 0.0f, 1.0f) * (float)(w - 5));
        int v = mid - (int)(lfo_wave(n, pos) * d * (float)amp + (d < 0 ? -0.5f : 0.5f));
        for (i = y + 2; i < y + h - 2; i += 2) g_pixel(px, i, fg);
        g_disc(px, v, 3, fg);
        g_disc(px, v, 1, fg == C_INK ? C_PAPER : C_INK);
    }
}

/* five rows: all, B S M D. With a drum's LFO picked or held, D's row is that drum's */
static int lfo_row(int r) { const int n = ui_lfo_sel(), m = LFO_OF(n); return (r == TRK_PERC + 1 && m >= LFO_DRUM ? m : r) + n - m; }
static void draw_parts(int y, int tall, int tab_on);

static void draw_lfo(void)
{
    int row, sel = ui_lfo_sel();
    char b[24];
    for (row = 0; row < LFO_DRUM; row++) {
        const int r = lfo_row(row);
        const lfo_t *l = lfo_cur(r);
        int x = GX, y = lf_y(row), on = l->tgt != LT_OFF && l->dep != 0, tx = x + 60;
        g_rect(x, y, LF_W, LF_H, C_INK);
        g_notch(x, y, LF_W, 7, C_INK);
        if (r == sel) { g_frame(x, y, LF_W, LF_H, 2, C_INK); g_notch(x, y, LF_W, 7, C_INK); }
        g_rect(x + 3, y + 3, 52, LF_H - 6, C_INK);
        if (!on) {
            g_dither(x + 5, y + 5, 48, LF_H - 10);
            g_caps_ink("OFF", tx, y + 5, 2);
            g_text(r == sel ? "Knob 1: aim it" : (row ? "its own: none" : "all tracks: none"), tx, y + 16, C_INK);
        } else {
            int fx = l->tgt >= LT_FX && l->tgt < LT_SYN, nw = g_caps_w(lfo_tgt_name(r, l->tgt), 2);
            lfo_scope(r, x + 3, y + 3, 52, LF_H - 6, C_INK);
            if (fx) g_fill_ink(tx - 2, y + 3, nw + 15, 12);          /* an effect: inverted, as a key held */
            g_icon(lfo_tgt_icon(r, l->tgt), 8, tx, y + 5, 1, fx ? C_PAPER : C_INK);
            g_caps(lfo_tgt_name(r, l->tgt), tx + 11, y + 4, 2, fx ? C_PAPER : C_INK);
            g_fmt(b, sizeof b, "%+d", l->dep);
            g_caps_r(b, x + LF_W - 6, y + 4, 2, C_INK);
            if (l->shape == LS_HIT) pl_strncpy(b, "Per hit", sizeof b);
            else g_fmt(b, sizeof b, "%s, %s", LSHAPE_T[l->shape % NLSHAPE], LRATE_T[l->rate % NLRATE]);
            g_text(b, tx, y + 16, C_INK);
        }
    }
    for (row = 0; row < LFO_DRUM; row++) {             /* the rail: ALL B S M D, D with its four drums */
        const int r = lfo_row(row), drums = row == TRK_PERC + 1;
        int y = lf_y(row), cur = r == sel, fg = cur ? C_PAPER : C_INK, cx = RAIL_X + (drums ? RAIL_W - PART_W : RAIL_W) / 2;
        char L[4];
        if (row) { L[0] = TRK[row - 1]; L[1] = 0; } else pl_strncpy(L, "ALL", sizeof L);
        if (cur) g_fill_ink(RAIL_X, y, RAIL_W, LF_H); else g_rect(RAIL_X, y, RAIL_W, LF_H, C_INK);
        trk_caps(L, cx, y + (row ? 4 : 6), row ? 3 : 2, fg);
        {
            const lfo_t *own = lfo_cur(row + sel - LFO_OF(sel));   /* (D's tab: D's own; each square says its drum's) */
            if (own->tgt != LT_OFF && own->dep != 0) g_icon(IC_LFO, 12, cx - 6, y + 19, 1, fg);   /* it is on */
        }
        if (drums) draw_parts(y, LF_H, cur);
    }
}

/* the matrix: six slots (source, target, amount), the lane's tabs beside */
#define MX_H 27
#define MX_G 4
static void draw_matrix(void)
{
    static const char *const SRC[NMS] = {"LFO 1", "LFO 2", "Velocity", "Note", "Random"};
    const int lane = mtx_lane(ui_lfo_sel()), n = lane < TRK_PERC ? lane + 1 : LFO_DRUM + lane_snd(lane), sel = ui_mtx_slot();
    const int pick = LFO_OF(ui_lfo_sel());
    int i, row;
    char b[24];
    for (i = 0; i < NMTX; i++) {
        const mtx_t *x = mtx_at(lane, i);
        const int xx = GX, y = GY + i * (MX_H + MX_G), on = x->tgt != LT_OFF;
        g_rect(xx, y, LF_W, MX_H, C_INK);
        g_notch(xx, y, LF_W, 7, C_INK);
        if (i == sel) { g_frame(xx, y, LF_W, MX_H, 2, C_INK); g_notch(xx, y, LF_W, 7, C_INK); }
        g_fill_ink(xx + 3, y + 3, 14, MX_H - 6);
        g_fmt(b, sizeof b, "%d", i + 1);
        g_caps_c(b, xx + 10, y + (MX_H - 5) / 2, 1, C_PAPER);
        if (!on) {
            g_dither(xx + 20, y + 5, LF_W - 26, MX_H - 10);
            g_text(i == sel ? "Knob 3: aim it" : "free", xx + 24, y + 9, C_INK);
            continue;
        }
        {
            const int fx = 0;
            g_icon(lfo_tgt_icon(n, x->tgt), 8, xx + 22, y + 3, 1, fx ? C_PAPER : C_INK);
            g_caps(lfo_tgt_name(n, x->tgt), xx + 33, y + 2, 2, C_INK);
        }
        g_fmt(b, sizeof b, "%+d", mtx_pct(x));
        g_caps_r(b, xx + LF_W - 6, y + 2, 2, C_INK);
        g_fmt(b, sizeof b, "from %s", SRC[x->src % NMS]);
        g_text(b, xx + 22, y + 13, C_INK);
    }
    for (row = 1; row < 5; row++) {                    /* the rail: B S M D, D with its four drums */
        const int cur = pick == row || (row == TRK_PERC + 1 && pick >= TRK_PERC + 1), drums = row == TRK_PERC + 1;
        const int y = lf_y(row - 1), fg = cur ? C_PAPER : C_INK, cx = RAIL_X + (drums ? RAIL_W - PART_W : RAIL_W) / 2;
        char L[4];
        L[0] = TRK[row - 1]; L[1] = 0;
        if (cur) g_fill_ink(RAIL_X, y, RAIL_W, LF_H); else g_rect(RAIL_X, y, RAIL_W, LF_H, C_INK);
        trk_caps(L, cx, y + 4, 3, fg);
        if (!drums && mtx_lane_any(row - 1)) g_icon(IC_LFO, 12, cx - 6, y + 19, 1, fg);   /* it has a slot set */
        if (drums) draw_parts(y, LF_H, cur);
    }
}

static void draw_knob_rows(const char *const info[4], int meters)
{
    kslot_t k[4];
    char cap[48];
    const char *hint;
    int r;
    knob_slots(k, cap, sizeof cap, &hint);
    for (r = 0; r < 4; r++) {
        int x = GX, y = row_y(r), w = IS_MFX(U.page) ? RAIL_X + RAIL_W - GX : ROW_W, h = CHT, bw;
        char lab[20];
        pl_strncpy(lab, k[r].label, sizeof lab);
        upcase(lab);
        g_rect(x, y, w, h, C_INK);
        g_notch(x, y, w, 8, C_INK);
        g_caps_ink(lab, x + 6, y + 5, 2);
        if (info) g_text(r == 3 && U.page == PG_SETUP && SET.sync >= 3 ? cap : info[r], x + 6, y + 17, C_INK);   /* (the clock's state) */
        fit_value(k[r].value, x + w - 6 - (g_caps_w(k[r].value, 3) <= 90 ? g_caps_w(k[r].value, 3) : 90), y + 5, y + 3, 90, 3, C_INK);
        if (k[r].locked) g_fill(x + 1, y + 1, w - 2, h - 12, C_XOR);   /* the step's own: inverted */
        g_fill_ink(x + 4, y + h - 5, w - 8, 1);    /* the setting, as a bar along the bottom */
        if (k[r].bi) {                                 /* (pan: from the middle) */
            int mid = x + w / 2;
            bw = (int)(pl_clampf(k[r].frac, -1, 1) * (w / 2 - 4));
            g_fill_ink(mid, y + h - 9, 1, 7);
            if (bw > 0) g_fill_ink(mid, y + h - 7, bw, 4); else if (bw < 0) g_fill_ink(mid + bw, y + h - 7, -bw, 4);
            continue;
        }
        bw = (int)(pl_clampf(k[r].frac, 0, 1) * (w - 8) + 0.5f);
        if (bw > 0) g_fill_ink(x + 4, y + h - 7, bw, 4);
        if (meters) {                                  /* the live meter, a thin line above it, and its peak */
            int mw = (int)(pl_clampf(U.meter_disp[r], 0, 1) * (w - 8) + 0.5f);
            int pk = (int)(pl_clampf(U.meter_pk[r], 0, 1) * (w - 8) + 0.5f);
            if (mw > 0) g_fill_ink(x + 4, y + h - 10, mw, 2);
            if (pk > 2) g_fill_ink(x + 4 + pk - 2, y + h - 11, 2, 3);
        }
    }
}

/* ---- an engine's picture: its level over time (DECAY's law, Hortator's: 5 ms .. 4 s), its name, its knobs */
/* the spectrum behind the filter curve and the waveform: what the shown sound's voice puts out (after its
 * filters), 20 Hz to 20 kHz, 60 dB of it. A 1024 point transform (43 Hz a bin, so the lowest notes are broad),
 * done as 512 complex ones: the even samples real, the odd imaginary. In 16 bit, halved each stage: the pool
 * has no room for floats */
#define SP_N 1024
#define SP_M (SP_N / 2)
#define SP_OCT 9.966f                                /* log2(20000 / 20): the frequency axis */
static int16_t sp_re[SP_M] PL_POOL, sp_im[SP_M] PL_POOL;
static uint8_t sp_h[120] PL_POOL;                    /* each drawn column's height now: up at once, down slowly */
static int16_t sp_q(float v) { return (int16_t)pl_clampf(v, -32767.0f, 32767.0f); }

static int16_t sp_level(float re, float im) { return (int16_t)(3.0103f * pl_log2f(pl_maxf(re * re + im * im, 1.0f)) * 64.0f); }

static void spectrum_fft(void)
{
    const int head = eng_scope_head() + ENG_SCOPE_N - SP_N;
    int i, j, len;
    for (i = 0; i < SP_N; i++) {                     /* the newest samples, Hann windowed */
        const float hann = 0.5f - 0.5f * pl_fsin01((float)i / (float)SP_N + 0.25f);
        const int16_t v = sp_q((float)eng_scope_at(head + i) * hann * (U.page == PG_SCOPE ? 1.0f : 4.0f));
        /* (a voice's full is about 8000; the final mix goes well over it: 12 dB of room, or it clips and smears) */
        if (i & 1) sp_im[i >> 1] = v; else sp_re[i >> 1] = v;
    }
    for (i = 1, j = 0; i < SP_M; i++) {              /* bit-reversed order */
        int bit = SP_M >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j |= bit;
        if (i < j) {
            int16_t t = sp_re[i]; sp_re[i] = sp_re[j]; sp_re[j] = t;
            t = sp_im[i]; sp_im[i] = sp_im[j]; sp_im[j] = t;
        }
    }
    for (len = 2; len <= SP_M; len <<= 1)
        for (j = 0; j < len / 2; j++) {
            const float wi = -pl_fsin01((float)j / (float)len), wr = pl_fsin01((float)j / (float)len + 0.25f);
            for (i = j; i < SP_M; i += len) {
                const int k = i + len / 2;
                const float re = sp_re[k] * wr - sp_im[k] * wi, im = sp_re[k] * wi + sp_im[k] * wr;
                const float ar = (float)sp_re[i], ai = (float)sp_im[i];
                sp_re[k] = sp_q(0.5f * (ar - re)); sp_im[k] = sp_q(0.5f * (ai - im));
                sp_re[i] = sp_q(0.5f * (ar + re)); sp_im[i] = sp_q(0.5f * (ai + im));
            }
        }
    /* the two halves apart again, two bins at a time (k and M - k), leaving each one's level in sp_re: dB, Q6 */
    sp_re[0] = sp_level((float)sp_re[0] + (float)sp_im[0], 0.0f);
    for (i = 1; i <= SP_M / 2; i++) {
        const int k = SP_M - i;
        const float ar = (float)sp_re[i], br = (float)sp_re[k], ai = (float)sp_im[i], bi = (float)sp_im[k];
        const float er = 0.5f * (ar + br), ei = 0.5f * (ai - bi), orr = 0.5f * (ai + bi), oi = -0.5f * (ar - br);
        const float wr = pl_fsin01((float)i / (float)SP_N + 0.25f), wi = -pl_fsin01((float)i / (float)SP_N);
        const float tr = orr * wr - oi * wi, ti = orr * wi + oi * wr;
        sp_re[i] = sp_level(er + tr, ei + ti);
        sp_re[k] = sp_level(er - tr, ei - ti);
    }
}

/* the level of the band from x to x + 2 of `cols` across 20 Hz .. 20 kHz, dB under a full-scale sine */
static float sp_db(int x, int cols)
{
    const float hz_bin = eng_sr() / (float)SP_N;
    const float b0 = 20.0f * pl_exp2f(SP_OCT * (float)x / (float)cols) / hz_bin;
    const float b1 = 20.0f * pl_exp2f(SP_OCT * (float)(x + 2) / (float)cols) / hz_bin;
    float lv = 0.0f;
    int n = (int)b0;
    if (b1 < (float)(SP_M - 1)) {
        if ((int)b1 == n) lv = (float)sp_re[n] + (float)(sp_re[n + 1] - sp_re[n]) * (b0 - (float)n);   /* between two */
        else for (; n <= (int)b1; n++) lv = pl_maxf(lv, (float)sp_re[n]);
    }
    /* 0 dB comes out as 84 (the final mix is taken 12 dB lower) */
    return lv / 64.0f - (U.page == PG_SCOPE ? 72.0f : 84.0f);
}
static float sp_col(int x, int cols) { return pl_clampf((sp_db(x, cols) + 60.0f) / 60.0f, 0.0f, 1.0f); }   /* 60 dB shown */

static void draw_spectrum(int bx, int by, int bw, int bh)
{
    const int cols = bw - 4, hmax = bh - 16, floor_y = by + bh - 12;
    const int fall = 1 + (int)(U.dt * 90.0f);
    int x, y;
    spectrum_fft();
    for (x = 0; x < cols && x < 240; x += 2) {       /* every other column is drawn */
        const int h = (int)(sp_col(x, cols) * (float)hmax);
        sp_h[x / 2] = (uint8_t)pl_maxi(h, sp_h[x / 2] - fall);
        for (y = floor_y - sp_h[x / 2]; y < floor_y; y += 2) g_pixel(bx + 2 + x, y, C_INK);
    }
}

/* the shown sound's voice, live: two periods or so from a rising crossing, so a steady note stands still */
static void draw_scope(int bx, int by, int bw, int bh)
{
    const int head = eng_scope_head(), mid = by + bh / 2, hh = bh / 2 - 5, wide = bw - 4;
    int i, x, peak = 0, low = 0, n = 0, first = 0, last = 0, w = 800, from, ylast = mid;
    g_rect(bx, by, bw, bh, C_INK);
    g_notch(bx, by, bw, 8, C_INK);
    draw_spectrum(bx, by, bw, bh);
    for (x = bx + 4; x < bx + bw - 4; x += 6) g_pixel(x, mid, C_INK);
    for (i = 0; i < ENG_SCOPE_N; i++) { const int v = eng_scope_at(head + i); if (v > peak) peak = v; if (-v > peak) peak = -v; }
    for (i = 0; i < ENG_SCOPE_N; i++) {                 /* rising crossings (i: from the oldest) */
        const int v = eng_scope_at(head + i);
        if (v < -peak / 6) low = 1;
        else if (low && v > peak / 6) { low = 0; if (!n++) first = i; last = i; }
    }
    if (n > 1) w = pl_clampi(2 * (last - first) / (n - 1), 180, 900);
    from = ENG_SCOPE_N - w;
    for (i = from, low = 0; i > 0; i--) {               /* back to the crossing before */
        const int v = eng_scope_at(head + i);
        if (v > peak / 6) low = 1;
        else if (low && v < 0) { from = i; break; }
    }
    if (peak < 600) peak = 600;                         /* (near silence stays small) */
    for (x = 0; x < wide; x++) {
        const int a = from + x * w / wide, b = from + (x + 1) * w / wide;
        int lo = 32767, hi = -32768, y0, y1;
        for (i = a; i <= b && i < ENG_SCOPE_N; i++) { const int v = eng_scope_at(head + i); if (v < lo) lo = v; if (v > hi) hi = v; }
        if (hi < lo) lo = hi = 0;
        /* the audio writes on while this draws, over samples the peak was taken from: stay in the box */
        lo = pl_clampi(lo, -peak, peak); hi = pl_clampi(hi, -peak, peak);
        y0 = mid - hi * hh / peak;
        y1 = mid - lo * hh / peak;
        if (x) { if (ylast < y0) y0 = ylast; else if (ylast > y1) y1 = ylast; }
        g_fill_paper(bx + 2 + x, y0 - 2, 1, y1 - y0 + 6);   /* (clear of the spectrum) */
        g_fill_ink(bx + 2 + x, y0, 1, y1 - y0 + 2);
        ylast = mid - pl_clampi(eng_scope_at(head + (b < ENG_SCOPE_N ? b : ENG_SCOPE_N - 1)), -peak, peak) * hh / peak;
    }
}
static void draw_knob_cells(void)                   /* four knobs, one cell each, along the bottom of the grid */
{
    kslot_t k[4];
    char cap[48];
    const char *hint;
    int i;
    knob_slots(k, cap, sizeof cap, &hint);
    for (i = 0; i < 4; i++) {
        int cx, cy, bw;
        char lab[16];
        const char *val;
        cell_xy(12 + i, &cx, &cy);
        g_rect(cx, cy, CW, CHT, C_INK);
        g_notch(cx, cy, CW, 8, C_INK);             /* (as the step cells) */
        if (k[i].empty) continue;
        pl_strncpy(lab, k[i].label, sizeof lab);
        val = k[i].value;
        if (val[0] == 'F' && val[1] == 'O' && val[2] == 'R' && val[3] == 'M' && val[4] == '-') {   /* too wide: FORM above, */
            pl_strncpy(lab, "form", sizeof lab);                                              /* the vowel big */
            val += 5;
        } else if ((val[0] == 'L' && val[1] == 'O' && val[2] == ' ') || (val[0] == 'H' && val[1] == 'I' && val[2] == ' ')) {
            pl_strncpy(lab, "shelf", sizeof lab);                                             /* (SHELF above, LO or HI) */
            val = val[0] == 'L' ? "LO" : "HI";
        }
        upcase(lab);
        while (g_caps_w(lab, 1) > CW - 6 && pl_strlen(lab) > 1) lab[pl_strlen(lab) - 1] = 0;
        g_caps_ink(lab, cx + 3, cy + 4, 1);
        fit_value(val, cx + 3, cy + 16, cy + 14, CW - 6, 2, C_INK);
        g_fill_ink(cx + 3, cy + CHT - 5, CW - 6, 1);
        if (k[i].bi) {
            const int mid = cx + CW / 2;
            bw = (int)(pl_clampf(k[i].frac, -1, 1) * (CW / 2 - 4));
            g_fill_ink(mid, cy + CHT - 8, 1, 5);
            if (bw > 0) g_fill_ink(mid, cy + CHT - 7, bw, 3); else if (bw < 0) g_fill_ink(mid + bw, cy + CHT - 7, -bw, 3);
        } else {
            bw = (int)(pl_clampf(k[i].frac, 0, 1) * (CW - 6) + 0.5f);
            if (bw > 0) g_fill_ink(cx + 3, cy + CHT - 7, bw, 3);
        }
        if (k[i].locked) g_fill(cx + 1, cy + 1, CW - 2, CHT - 2, C_XOR);
        if (k[i].locked) g_notch(cx, cy, CW, 8, -1);   /* (the fill keeps the cut) */
    }
}

/* ---- COMPRESSOR: its curve (in along, out up, -42 .. +12 dB of the bus; the limiter's ceiling is +9.5), where the sound is on it, and what it took lately */
#define CG_X 3
#define CG_Y 19
#define CG_S 134
static int cg_at(float db) { return (int)((pl_clampf(db, -42.0f, 12.0f) + 42.0f) * ((CG_S - 3) / 54.0f) + 0.5f); }
static void draw_comp_graph(void)
{
    const float amt = S.mix.comp / 100.0f, thr = comp_threshold(amt);
    const float slope = S.mix.comp ? comp_slope(amt) : 0.0f, knee = COMP_KNEE;
    const float mk = (S.mix.comp ? comp_makeup(amt) : 0.0f) + S.comp.gain;
    const int bx = CG_X + 1, by = CG_Y + CG_S - 2, on = S.mix.comp || S.comp.gain;
    int i, py = 0;
    char b[24];
    g_rect(CG_X, CG_Y, CG_S, CG_S, C_INK);
    for (i = 0; i < CG_S - 2; i += 4) g_pixel(bx + i, by - i, C_INK);   /* unity: as it came in */
    for (i = 0; i < CG_S - 2; i++) {
        const float in = -42.0f + i * (54.0f / (CG_S - 3));
        const float out = on ? pl_minf(in - comp_gr_db(in, thr, slope) + mk, 9.5f) : in;   /* (the limiter) */
        const int y = by - cg_at(out);
        if (i) g_line_ink(bx + i - 1, py, bx + i, y);
        if (i) g_line_ink(bx + i - 1, py - 1, bx + i, y - 1 > CG_Y ? y - 1 : y);
        py = y;
    }
    if (on && S.mix.comp) {
        const int tx = bx + cg_at(thr);
        const int k0 = bx + cg_at(thr - knee * 0.5f), k1 = bx + cg_at(thr + knee * 0.5f);
        for (i = CG_Y + 3; i < by; i += 6) g_fill_ink(tx, i, 1, 2);   /* the threshold */
        g_fill_ink(k0, by - 4, 1, 5); g_fill_ink(k1, by - 4, 1, 5); g_fill_ink(k0, by - 2, k1 - k0 + 1, 1);   /* the knee */
    }
    if (U.comp_in > -42.0f) {                     /* where the sound is now */
        const float out = on ? pl_minf(U.comp_in - U.comp_gr + mk, 9.5f) : U.comp_in;
        const int x = bx + pl_clampi(cg_at(U.comp_in), 4, CG_S - 7), y = by - pl_clampi(cg_at(out), 4, CG_S - 7);
        g_fill_ink(bx, y, x - bx, 1);
        g_fill_ink(x, y, 1, by - y);
        g_disc(x, y, 4, C_INK);
    }
    g_caps_ink("OUT", CG_X + 4, CG_Y + 4, 1);
    g_caps_ink("IN", CG_X + CG_S - g_caps_w("IN", 1) - 4, CG_Y + CG_S - 12, 1);
    {   /* what it took: now, and the last few seconds, hanging from the top; 0 .. 24 dB */
        const int x0 = CG_X + CG_S + 4, w = RAIL_X + RAIL_W - x0, top = CG_Y + 20, h = CG_S - 22;
        const int gr = (int)(U.comp_gr * 10.0f + 0.5f);
        g_rect(x0, CG_Y, w, CG_S, C_INK);
        g_caps_ink("GR", x0 + 4, CG_Y + 4, 2);
        if (on) g_fmt(b, sizeof b, "%d.%d", gr / 10, gr % 10); else pl_strncpy(b, "OFF", sizeof b);
        g_caps_ink(b, x0 + w - g_caps_w(b, 2) - 4, CG_Y + 4, 2);
        g_fill_ink(x0, CG_Y + 18, w, 1);
        for (i = 0; i < (int)sizeof U.comp_hist; i++) {
            const int v = pl_mini(U.comp_hist[i] * h / 96, h);
            if (v) g_fill_ink(x0 + 2 + i * (w - 4) / (int)sizeof U.comp_hist, top, 2, v);
        }
        for (i = 6; i < 24; i += 6) {              /* a line each 6 dB */
            int x;
            for (x = x0 + 2; x < x0 + w - 2; x += 4) g_pixel(x, top + i * h / 24, C_XOR);
        }
    }
}

/* ---- FILTER: the response from 20 Hz to 20 kHz, +-dB; where the envelope takes it, dotted */
/* the response drawn, in dB at f. type: low, band, high, bell, comb, the vowels U O A E I, lpg, shelves, off */
static float filter_db(int type, float f, float hz, float res)
{
    const float q = type == 3 ? 1.0f + 3.0f * pl_absf(2.0f * res - 1.0f) : 0.5f * pl_exp2f(res * 4.585f);
    const float w = f / hz, a = 1.0f - w * w, b = w / q, den = pl_maxf(a * a + b * b, 1e-9f);
    float num;
    if (type == 13) return 0.0f;
    if (type == 11 || type == 12) {                    /* the shelves: resonance is their gain */
        const float g = pl_exp2f((res - 0.5f) * 5.98f), n2 = type == 11 ? g * g + w * w : 1.0f + g * g * w * w;
        return 3.0103f * pl_log2f(pl_maxf(n2 / (1.0f + w * w), 1e-9f));
    }
    if (type == 3) {                                   /* bell */
        const float g = pl_exp2f((2.0f * res - 1.0f) * 5.9829f);      /* the gain: below 1 a cut */
        num = a * a + b * g * b * g;
    } else if (type == 4) {                            /* comb: peaks at hz and its multiples */
        const float fb = 0.5f + 0.46f * res, c = pl_cosf(PL_TWO_PI * (w - pl_floorf(w)));
        return 3.0103f * pl_log2f((1.0f - 0.5f * fb) * (1.0f - 0.5f * fb) / (1.0f - 2.0f * fb * c + fb * fb));
    } else if (type >= 5 && type <= 9) {               /* a vowel: its three peaks, slid down by the cutoff */
        static const float F[5][3] = {{325, 700, 2700}, {450, 800, 2830}, {800, 1150, 2900}, {400, 2000, 2800},
                                      {270, 2300, 3000}};
        static const float G[3] = {5.0f, 3.2f, 1.6f};
        const float shift = pl_exp2f((pl_clampf(pl_log2f(hz / 30.0f) * (1.0f / 9.06f), 0.0f, 1.0f) - 1.0f) * 1.5f);
        const float k = 1.0f / (5.0f + 15.0f * res);
        float sum = 0.0f;
        int n;
        for (n = 0; n < 3; n++) {
            const float x = f / (F[type - 5][n] * shift), c = 1.0f - x * x, d = x * k;
            sum += G[n] * G[n] * d * d / pl_maxf(c * c + d * d, 1e-9f);
        }
        return 3.0103f * pl_log2f(pl_maxf(sum, 1e-9f));
    } else num = type == 0 || type == 10 ? 1.0f : type == 1 ? w * w : type == 14 ? a * a : w * w * w * w;
    return 3.0103f * pl_log2f(pl_maxf(num / den, 1e-9f));
}
/* style 0: solid; 1: dotted; 2: the other filter's, thin and dashed, with room cleared round it so it reads over
 * the spectrum */
static void filter_curve(const envview_t *v, float hz, int bx, int by, int bw, int bh, int style)
{
    int x, last = 0;
    for (x = 0; x < bw - 4; x++) {
        const float f = 20.0f * pl_exp2f(SP_OCT * (float)x / (float)(bw - 5));
        const float db = filter_db(v->type, f, hz, v->res);
        const int y = by + 4 + (int)((24.0f - pl_clampf(db, -36.0f, 24.0f)) * (float)(bh - 16) / 60.0f);
        if (style == 1) { if (x % 4 == 0) g_pixel(bx + 2 + x, y, C_INK); }
        else if (x && (!style || x % 7 < 4)) {
            if (style) {
                g_line_paper(bx + 1 + x, last - 1, bx + 2 + x, y - 1);
                g_line_paper(bx + 1 + x, last + 1, bx + 2 + x, y + 1);
                g_line_ink(bx + 1 + x, last, bx + 2 + x, y);
            } else {
                g_line_ink(bx + 1 + x, last, bx + 2 + x, y);
                g_line_ink(bx + 1 + x, last + 1, bx + 2 + x, y + 1);
            }
        }
        last = y;
    }
}
static float env_level(const envview_t *v, float t, float gate)
{
    const float a = v->atk, d = pl_maxf(v->dec, 0.005f);
    float at_gate;
    if (t < a) return t / a;
    if (v->sus <= 0.0f) return pl_expf(-6.908f * (t - a) / d);
    if (t < gate) return v->sus + (1.0f - v->sus) * pl_expf(-6.908f * (t - a) / d);
    at_gate = gate < a ? 1.0f : v->sus + (1.0f - v->sus) * pl_expf(-6.908f * (gate - a) / d);
    return at_gate * pl_expf(-6.908f * (t - pl_maxf(gate, a)) / pl_maxf(v->rel, 0.005f));
}
/* the note sounding on the shown sound's voice: where it is on the ADSR picture (whose note is held for `gate`),
 * and its level. 0: none */
static int env_now(const envview_t *v, float gate, float *at, float *level)
{
    float t, ng;
    if (!eng_voice_age(cur_lane(), CH[Q.cur].last.snd & 3, &t, &ng)) return 0;   /* (ng: how long its gate lasts, a held key's: until let go) */
    *level = pl_clampf(env_level(v, t, ng), 0.0f, 1.0f);
    if (*level < 0.01f && t > v->atk) return 0;
    /* a note held longer than the picture's waits at its HELD line; the release starts from there */
    *at = v->sus <= 0.0f ? t : t < ng ? pl_minf(t, gate) : gate + (t - ng);
    return 1;
}

/* where the cutoff is now: while a note sounds, where the envelope takes it */
static float cutoff_now(const envview_t *v, int len)
{
    float at, level;
    if (v->type != 13 && (v->oct != 0.0f || v->type == 10) && env_now(v, len_steps(len) * 15.0f / (float)(S.bpm ? S.bpm : 120), &at, &level))
        return pl_clampf(v->hz * pl_exp2f(v->oct * level - (v->type == 10 ? 7.0f * (1.0f - level) : 0.0f)), 30.0f, 16000.0f);
    return v->hz;
}

static void draw_filter_page(void)
{
    sound_t s;
    envview_t v;
    const int bx = GX, by = GY, bw = ROW_W, bh = 3 * CHT + 2 * GP;
    int len, i;
    char b[24];
    ui_shown_sound(&s, &len);
    if (U.page == PG_FILTER2) env_view2(&s, &v); else env_view(&s, &v);
    g_rect(bx, by, bw, bh, C_INK);
    g_notch(bx, by, bw, 8, C_INK);
    draw_spectrum(bx, by, bw, bh);
    for (i = 0; i < 3; i++) {                          /* 100, 1k, 10k */
        static const char *const N[3] = {"100", "1K", "10K"};
        static const float F[3] = {100.0f, 1000.0f, 10000.0f};
        const int x = bx + 2 + (int)(pl_log2f(F[i] / 20.0f) / SP_OCT * (float)(bw - 5));
        int y;
        for (y = by + 14; y < by + bh - 12; y += 4) g_pixel(x, y, C_INK);
        g_caps_c(N[i], x, by + bh - 9, 1, C_INK);
    }
    {   /* the other filter, when it is on: both at a glance */
        envview_t o;
        if (U.page == PG_FILTER2) env_view(&s, &o); else env_view2(&s, &o);
        if (o.type != 13) {
            filter_curve(&o, cutoff_now(&o, len), bx, by, bw, bh, 2);
        }
    }
    if (v.type != 13 && v.oct != 0.0f)
        filter_curve(&v, pl_clampf(v.hz * pl_exp2f(v.oct), 30.0f, 16000.0f), bx, by, bw, bh, 1);
    filter_curve(&v, cutoff_now(&v, len), bx, by, bw, bh, 0);
    env_text(&s, U.page == PG_FILTER2 ? EV_TYPE2 : EV_TYPE, b, sizeof b);
    upcase(b);
    g_fill_paper(bx + 3, by + 3, g_caps_w(b, 2) + 4, 18);   /* (clear of the spectrum) */
    g_caps_ink(b, bx + 5, by + 5, 2);
    if (U.page == PG_FILTER2 && !lab_synth(s.p) && !lab_lxr(s.p) && !lab_engine(s.p))   /* a drum's: on its noise only */
        g_caps_r("NOISE", bx + bw - 12, by + 5, 1, C_INK);
}

/* ---- ADSR: the level over time; the dashed line is where the step lets go */
static void draw_adsr_page(void)
{
    sound_t s;
    envview_t v;
    const int bx = GX, by = GY, bw = ROW_W, bh = 3 * CHT + 2 * GP, y0 = by + bh - 12, hh = bh - 28;
    int len, x, last = y0, gx;
    float gate, total;
    char b[16];
    ui_shown_sound(&s, &len);
    if (U.page == PG_ENV2) env_view_e2(&s, &v); else env_view(&s, &v);
    gate = len_steps(len) * 15.0f / (float)(S.bpm ? S.bpm : 120);
    total = v.sus > 0.0f ? pl_maxf(gate, v.atk) + v.rel : v.atk + v.dec;
    total = pl_clampf(total * 1.1f, 0.1f, 6.0f);
    g_rect(bx, by, bw, bh, C_INK);
    g_notch(bx, by, bw, 8, C_INK);
    g_fill_ink(bx + 2, y0 + 1, bw - 4, 1);
    for (x = 0; x < bw - 4; x++) {
        const float t = total * (float)x / (float)(bw - 5);
        const int h = (int)(pl_clampf(env_level(&v, t, gate), 0.0f, 1.0f) * (float)hh + 0.5f), y = y0 - h;
        if (h > 0 && x % 2 == 0) { int j; for (j = y + 3; j < y0; j += 3) g_pixel(bx + 2 + x, j, C_INK); }
        if (x) {
            g_line_ink(bx + 1 + x, last, bx + 2 + x, y);
            g_line_ink(bx + 1 + x, last + 1, bx + 2 + x, y + 1);
        }
        last = y;
    }
    if (v.sus > 0.0f) {                                /* (without sustain the step's end changes nothing) */
        gx = bx + 2 + (int)(gate / total * (float)(bw - 5));
        if (gx < bx + bw - 3) {
            int y;
            for (y = by + 14; y < y0; y += 5) g_fill_ink(gx, y, 1, 3);
            g_caps_c("HELD", pl_clampi(gx, bx + 16, bx + bw - 16), by + bh - 9, 1, C_INK);
        }
    }
    {   /* the sounding note: a line up to a dot on the curve */
        float at, level;
        if (env_now(&v, gate, &at, &level) && at <= total) {
            const int px = bx + 2 + (int)(at / total * (float)(bw - 5));
            const int py = y0 - (int)(pl_clampf(env_level(&v, at, gate), 0.0f, 1.0f) * (float)hh + 0.5f);
            g_fill_ink(px, py, 2, y0 - py);
            g_fill_ink(px - 2, py - 3, 6, 8);
            g_fill_ink(px - 3, py - 2, 8, 6);
        }
    }
    {
        const int ms = (int)(total * 1000.0f + 0.5f);
        if (ms >= 1000) g_fmt(b, sizeof b, "%d.%dS", ms / 1000, ms / 100 % 10); else g_fmt(b, sizeof b, "%dMS", ms);
        g_caps_r(b, bx + bw - 12, by + 5, 1, C_INK);
    }
    if (U.page == PG_ENV2) {                           /* where it goes */
        env_text(&s, EV_E2DEST, b, sizeof b);
        upcase(b);
        g_caps_ink(b, bx + 5, by + 5, 2);
        if (env_e2_idle(&s)) g_caps_ink(env_e2_idle(&s) == 2 ? "EQ GAIN IS 0" : "THAT FILTER IS OFF", bx + 5, by + 18, 1);
    }
}

static void draw_synth(void)                         /* the voice live, its name, and the knobs */
{
    static const char *const KIND[LXR_NKIND] = {"DRUM", "SNARE", "CYMBAL", "HIHAT", "OPENHAT"};
    const float *p = KIT(Q.cur, CH[Q.cur].last.snd & 3).p;
    const char *name = lab_engine(p) ? hort_name(lab_model(p)) : lab_lxr(p) ? KIND[lxr_kind(p)] : 0;
    draw_scope(GX, GY, ROW_W, 3 * CHT + 2 * GP);
    if (name) {
        g_fill_paper(GX + 3, GY + 3, g_caps_w(name, 2) + 5, 14);
        g_caps_ink(name, GX + 5, GY + 5, 2);
    }
    draw_knob_cells();
}
/* ---- the rail: the four tracks */
/* D's four parts, K S H P down the right side of its tab: the picked one filled, on the mixer the held one;
 * a hit flashes it, a muted one is crossed. */
static void draw_parts(int y, int tall, int tab_on)
{
    int k, sel = IS_SEL_PAGE(U.page) ? ui_mix_sel() - LFO_DRUM : ui_on_lfo() ? LFO_OF(ui_lfo_sel()) - LFO_DRUM
                 : Q.cur == TRK_PERC ? cur_lane() - TRK_PERC : -1;
    const int fg = tab_on ? C_PAPER : C_INK, bg = tab_on ? C_INK : C_PAPER;
    for (k = 0; k < 4; k++) {
        const int x = RAIL_X + RAIL_W - PART_W, py = y + 1 + k * (tall - 2) / 4, h = (tall - 2) / 4;
        char L[2] = {PART_LETTERS[k], 0};
        const int on = sel == k || (IS_SEL_PAGE(U.page) ? ui_mix_sel() == TRK_PERC + 1 : !ui_on_lfo() && all_drums());
        g_rect(x, py, PART_W - 1, h + 1, fg);
        if (on) g_fill(x, py, PART_W - 1, h + 1, fg);
        g_caps_c(L, x + (PART_W - 1) / 2, py + (h + 1 - 5) / 2, 1, on ? bg : fg);
        if (snd_muted(TRK_PERC, k)) g_line(x + 1, py + h - 1, x + PART_W - 3, py + 1, on ? bg : fg);
        if (ui_on_lfo() && (U.page == PG_MATRIX ? mtx_lane_any(TRK_PERC + k)
                            : lfo_cur(LFO_DRUM + k + ui_lfo_set() * NLFO)->tgt != LT_OFF && lfo_cur(LFO_DRUM + k + ui_lfo_set() * NLFO)->dep != 0))
            g_fill(x + 1, py + h / 2, 2, 2, on ? bg : fg);              /* its LFO (the matrix) is on */
        if (decay(trk_hit[TRK_PERC + k], 110.0f) * trk_lv[TRK_PERC + k] * LMX(TRK_PERC + k).pmix[k].lev / 100.0f > 0.2f)
            g_fill(x + 1, py + 1, PART_W - 3, h - 1, C_XOR);
    }
}

static void draw_rail(void)
{
    int i;
    watch_hits();                                     /* (also where no step grid is drawn: MIX) */
    for (i = 0; i < NTRK; i++) {
        int y = row_y(i), cur = IS_SEL_PAGE(U.page) ? ui_mix_sel() == i + 1 : i == Q.cur && (i != TRK_PERC || Q.drums_all);
        int fg = cur ? C_PAPER : C_INK, cx = RAIL_X + (i == TRK_PERC ? (RAIL_W - PART_W) / 2 : RAIL_W / 2);
        char L[2] = {TRK[i], 0};
        if (cur) g_fill_ink(RAIL_X, y, RAIL_W, CHT); else g_rect(RAIL_X, y, RAIL_W, CHT, C_INK);
        trk_caps(L, cx, y + (CHT - (cur ? 20 : 15)) / 2, cur ? 4 : 3, fg);
        if (CH[i].mute) { g_line(RAIL_X + 4, y + CHT - 5, RAIL_X + RAIL_W - 5, y + 4, fg);
                               g_line(RAIL_X + 5, y + CHT - 5, RAIL_X + RAIL_W - 4, y + 4, fg); }
        if (U.pad_flash[i] > 0) g_fill(RAIL_X + 2, y + 2, RAIL_W - 4, CHT - 4, C_XOR);
        {   /* the track's hits: a bar along the bottom of its tab, as long as the hit is loud, fading */
            float e = decay(trk_hit[i], 110.0f) * trk_lv[i] * LMX(lane_of(i, CH[TRK_PERC].last.snd)).tmix[i].lev / 100.0f;   /* (after its fader) */
            int bw = (int)((RAIL_W - 10) * e + 0.5f);
            if (i == TRK_PERC) bw = 0;                /* (D: each part's square flashes) */
            if (bw > 1) g_fill(RAIL_X + RAIL_W / 2 - bw / 2, y + CHT - 7, bw, 3, fg);
        }
        if (i == TRK_PERC) draw_parts(y, CHT, cur);
    }
}

/* ---- the corner: where you are, the page's icon */
static void draw_corner(void)
{
    g_fill_ink(RAIL_X, BAND_Y, RAIL_W, BAND_H);
    g_icon(ICONS[U.page], 12, RAIL_X + (RAIL_W - 24) / 2, BAND_Y + (BAND_H - 24) / 2, 2, C_PAPER);
    icon_num(U.page, RAIL_X + (RAIL_W - 24) / 2, BAND_Y + (BAND_H - 24) / 2, 2, C_PAPER);
}

/* ---- the band: one thing at a time. At rest the keyboard; it changes only for what you are doing with intent:
 * a message, FX held, a knob turned (1.5 s), a step held on purpose (0.4 s, its values while held), a sound /
 * clear / undo key (1.2 s), a new page (its knobs, 3 s). A step tapped in leaves it alone. */
enum { BD_REST, BD_KNOB, BD_STEP, BD_KEY, BD_TOAST, BD_FX, BD_PAGE };

/* pages that show their knobs' values on the screen already: no second readout in the band */
static int knob_cells_shown(void)
{
    switch (U.page) {
    case PG_MIX: case PG_GONIO: case PG_SETUP: case PG_COMP: case PG_DELAY: case PG_VERB: case PG_DIST: case PG_CHORUS: case PG_PHASER:
    case PG_SYNTH: case PG_FILTER: case PG_ADSR: case PG_FILTER2: case PG_ENV2: return 1;
    default: return 0;
    }
}

static int band_kind(void)
{
    if (U.toast_on) return BD_TOAST;
    if (ui_fx_held() && !IS_FX_PAGE(U.page)) return BD_FX;
    if (U.kb_focus_t && now_ms - U.kb_focus_t < 1500u && !knob_cells_shown()) return BD_KNOB;   /* (a step held: its knob, its value) */
    if (U.held_steps && now_ms - U.steps_t >= 400u) return BD_STEP;
    if (U.ks_focus_t && now_ms - U.ks_focus_t < 1200u) return BD_KEY;
    {   /* a page or a pattern just changed: what it is for, what its button does again */
        static int pg = -1, slot = -1;
        static uint32_t at;
        if (pg != U.page || slot != Q.cur_slot) { pg = U.page; slot = Q.cur_slot; at = now_ms; }
        if (now_ms - at < 3000u) return BD_PAGE;
    }
    return BD_REST;
}

/* the keyboard as it lies under your hands: 16 white keys with their lights, the 11 black ones with what
 * they do (B S M D tracks, K S H P D's kick snare hat perc, X mute, C clear, U undo). In keyboard mode the white
 * keys name their notes (key 7 is C) and the black ones are blank */
static void draw_keymap(int y)
{
    static const char *const BL[NBK] = {"B", "S", "M", "D", "K", "S", "H", "P", "X", "C", "U"};
    const int notes = ui_keys();
    int w, b, kw = 11, x0 = BAND_X + (BAND_W - 16 * kw - 1) / 2;
    for (w = 0; w < 16; w++) {
        int x = x0 + w * kw, lv = pl_leds[NBTN + WHITE_KEY[w]];
        g_rect(x, y, kw + 1, BAND_H, C_INK);
        if (notes) {
            if (lv == LED_ON) g_fill_ink(x + 2, y + BAND_H - 12, kw - 3, 11);
            g_caps_c(NOTE_NAMES[(WHITE_KEY[w] + 5) % 12], x + kw / 2 + 1, y + BAND_H - 11, 2, lv == LED_ON ? C_PAPER : C_INK);
        } else if (lv == LED_ON) g_fill_ink(x + 3, y + BAND_H - 8, kw - 5, 5);
        else if (lv == LED_MID || lv == LED_BREATH) g_dither(x + 3, y + BAND_H - 8, kw - 5, 5);
    }
    for (b = 0; b < NBK; b++) {
        int k = BLACK_KEY[b], wl = 0, x, lv;
        for (w = 0; w < 16; w++) if (WHITE_KEY[w] < k) wl = w;
        x = x0 + (wl + 1) * kw - 4;
        lv = pl_leds[NBTN + k];
        g_fill_ink(x, y, 9, 21);
        if (lv == LED_ON) g_frame(x, y + 13, 9, 8, 1, C_PAPER);
        if (!notes) key_label(BL[b], x + 2, y + 2, C_PAPER);   /* (keyboard mode: the white keys name the notes) */
    }
}

/* a knob, small: a ring with a pointer at the top and its number inside */
static void knob_icon(int cx, int cy, int n)
{
    char d[2] = {(char)('0' + n), 0};
    g_circle(cx, cy, 6, C_INK);
    g_fill_ink(cx, cy - 6, 1, 3);
    g_caps_ink(d, cx - 1, cy - 2, 1);
}

/* what the four knobs do on this page: 1 and 2 above, 3 and 4 below, as the knobs sit */
static void draw_knob_legend(int y)
{
    kslot_t k[4];
    char cap[48], lab[20];
    const char *hint;
    int i;
    knob_slots(k, cap, sizeof cap, &hint);
    for (i = 0; i < 4; i++) {
        int x = BAND_X + (i % 2) * 96, yy = y + 1 + (i / 2) * 17;
        knob_icon(x + 7, yy + 7, i + 1);
        if (k[i].empty) { g_fill_ink(x + 18, yy + 7, 8, 1); continue; }
        pl_strncpy(lab, k[i].label, sizeof lab);
        while (g_text_w(lab) > 74 && pl_strlen(lab) > 1) lab[pl_strlen(lab) - 1] = 0;
        g_text(lab, x + 17, yy, C_INK);
    }
}

static int nav_slot_of(int p) { int i; for (i = 0; i < 16; i++) if (NAV_SLOT[i] == p) return i; return 15; }

#define TGT_GROUP(t) ((t) < LT_FX ? 0 : (t) < LT_SYN ? 2 : 1)   /* notes, punch-ins, the sound */
static void draw_knob_pairs(const kslot_t *k, int y, int lw)   /* the four knobs, two by two, as they sit; lw: the left column */
{
    char b[48], c[24];
    int i;
    for (i = 0; i < 4; i++) {
        int x = BAND_X + (i % 2) * (lw + 6), yy = y + 2 + (i / 2) * 16, vw;
        const int w = i % 2 ? BAND_W - lw - 6 : lw;
        if (k[i].empty) continue;
        pl_strncpy(b, k[i].value, sizeof b);
        vw = is_sub(b) ? sub_w(b, 1) : g_text_w(b);
        pl_strncpy(c, k[i].label, sizeof c);
        while (g_text_w(c) + vw + 4 > w && pl_strlen(c) > 1) c[pl_strlen(c) - 1] = 0;
        g_text(c, x, yy, C_INK);
        if (is_sub(b)) sub_marks(b, x + w - vw, yy + 4, 1, C_INK);
        else g_text_r(b, x + w, yy, C_INK);
    }
    g_fill_ink(BAND_X + lw + 3, y + 3, 1, BAND_H - 6);
}

static void draw_band_content(int kind, int y)
{
    char b[48], c[24];
    int i;
    switch (kind) {
    case BD_KNOB: case BD_STEP: {
        kslot_t k[4];
        char cap[48];
        const char *hint;
        knob_slots(k, cap, sizeof cap, &hint);
        if (kind == BD_KNOB && ui_on_lfo() && U.page != PG_MATRIX && (U.kb_last & 3) == 0) {   /* LFO target: the row of them, as pictures */
            int n = ui_lfo_sel(), t = lfo_cur(n)->tgt, o, cx = BAND_X + BAND_W / 2, nb[9], j, u;
            for (j = 0; j < 9; j++) nb[j] = -1;      /* the targets this LFO may have, four each side */
            nb[4] = t;
            for (j = 3, u = t; j >= 0 && (u = lfo_tgt_next(n, u, -1)) >= 0; ) nb[j--] = u;
            for (j = 5, u = t; j < 9 && (u = lfo_tgt_next(n, u, 1)) >= 0; ) nb[j++] = u;
            for (o = -4; o <= 4; o++) {
                int ix = cx - 8 + o * 21;
                u = nb[o + 4];
                if (u < 0) continue;
                if (o == 0) { g_fill_ink(ix - 3, y, 22, 20); g_icon(lfo_tgt_icon(n, u), 8, ix, y + 2, 2, C_PAPER); }
                else g_icon(lfo_tgt_icon(n, u), 8, ix, y + 2, 2, C_INK);
                if (o > -4 && nb[o + 3] >= 0 && TGT_GROUP(u) != TGT_GROUP(nb[o + 3])) g_fill_ink(ix - 6, y + 1, 1, 18);   /* where a group begins */
            }
            g_caps_ink(lfo_tgt_name(n, t), BAND_X, y + 24, 2);
            g_caps_r(t == LT_OFF ? "" : TGT_GROUP(t) == 2 ? "PUNCH-IN" : TGT_GROUP(t) ? "SOUND" : "NOTES", BAND_X + BAND_W, y + 26, 1, C_INK);
            break;
        }
        if (kind == BD_KNOB) {                         /* the knob you turn: its name, its value, a bar */
            kslot_t *q = &k[U.kb_last & 3];
            int sc = g_caps_w(q->value, 3) <= BAND_W - 8 - g_text_w(q->label) ? 3 : 2;
            g_text(q->label, BAND_X, y + 1, C_INK);
            if (is_sub(q->value))
                sub_marks(q->value, BAND_X + BAND_W - sub_w(q->value, 3), y + 3, 3, C_INK);   /* a sub-sequence */
            else g_caps_r(q->value, BAND_X + BAND_W, y + 3, sc, C_INK);
            g_fill_ink(BAND_X, y + 29, BAND_W, 1);
            if (q->bi) {
                int mid = BAND_X + BAND_W / 2, bw = (int)(U.kb_x[U.kb_last & 3] * (BAND_W / 2));
                g_fill_ink(mid, y + 24, 1, 7);
                if (bw > 0) g_fill_ink(mid, y + 25, bw, 4); else if (bw < 0) g_fill_ink(mid + bw, y + 25, -bw, 4);
            } else {
                int bw = (int)(pl_clampf(U.kb_x[U.kb_last & 3], 0, 1) * BAND_W + 0.5f);
                if (bw > 0) g_fill_ink(BAND_X, y + 25, bw, 4);
            }
        } else draw_knob_pairs(k, y, 91);   /* a step held */
        break;
    }
    case BD_KEY: {                                     /* a black key: what it does */
        int bk = U.bk_last, t = Q.cur, snd = CH[Q.cur].last.snd & 3;
        const int whole = bk == BK_P && all_drums();
        if (bk >= BK_K && bk <= BK_P) { t = bk; snd = CH[t].last.snd & 3; pl_strncpy(c, trk_name(t), sizeof c); }
        else if (bk >= BK_S1 && bk <= BK_S4) { snd = bk - BK_S1; g_fmt(c, sizeof c, "%s sound", snd_name(t, snd)); }
        else if (bk == BK_MUTE && t == TRK_PERC && !CH[t].mute && !all_drums()) g_fmt(c, sizeof c, "Mute %s", snd_name(t, snd));
        else if (bk == BK_MUTE) g_fmt(c, sizeof c, "Mute %s", trk_name(t));
        else if (bk == BK_CLEAR && U.page == PG_PATTERN) {
            const int h = tracks_held(), d = parts_held(), row = CL.cursor + 1;   /* (a part key held: that clip only) */
            if (h < 0 && d < 0) g_fmt(c, sizeof c, "Clear row %d", row);
            else g_fmt(c, sizeof c, "Clear %c%d", h >= 0 ? "BSMD"[h] : "KSHP"[d], row);
        }
        else if (bk == BK_CLEAR && U.page == PG_SONG) g_fmt(c, sizeof c, "Delete row %d", U.sel_slot + 1);
        else if (bk == BK_CLEAR) g_fmt(c, sizeof c, "Clear %s", t != Q.cur || (U.page == PG_TRACK && all_drums()) ? trk_name(t) : lane_name(cur_lane()));
        else pl_strncpy(c, "Undo", sizeof c);
        g_text(c, BAND_X, y + 1, C_INK);
        if (bk == BK_MUTE) pl_strncpy(b, CH[t].mute || (!all_drums() && snd_muted(t, snd)) ? "MUTED" : "PLAYS", sizeof b);
        else if (bk == BK_CLEAR) pl_strncpy(b, "HOLD", sizeof b);
        else if (bk == BK_UNDO) pl_strncpy(b, "HOLD: REDO", sizeof b);
        else if (whole) pl_strncpy(b, "ALL FOUR", sizeof b);
        else { lab_browse_name(t, snd, b, sizeof b); upcase(b); }
        g_caps_ink(b, BAND_X, y + 17, g_caps_w(b, 3) <= BAND_W ? 3 : 2);
        break;
    }
    case BD_FX: {                                      /* FX held: what it does, and how many run */
        int n = 0;
        for (i = 0; i < 16; i++) n += Q.fx_live[i] != 0;
        g_caps_ink("PUNCH-IN", BAND_X, y + 3, 3);
        g_text(ui_rec_armed() ? "Recording the effects" : "Hold white keys", BAND_X, y + 19, C_INK);
        if (n) { g_itoa(n, c); g_caps_r(c, BAND_X + BAND_W, y + 3, 3, C_INK); g_text_r("on", BAND_X + BAND_W, y + 19, C_INK); }
        break;
    }
    case BD_TOAST:
        pl_strncpy(b, U.toast, sizeof b);
        first_up(b);
        g_fill_ink(BAND_X, y, BAND_W, BAND_H);
        g_text(b, BAND_X + 6, y + (BAND_H - 14) / 2, C_PAPER);
        break;
    case BD_PAGE:                                      /* a page just came: what its four knobs do */
        draw_knob_legend(y);
        break;
    default:
        if (U.page == PG_MIX) {                        /* MIX at rest: how hard the audio works, any dropouts */
            uint32_t late, fl;
            plat_audio_stats(&late, &fl);
            const int sl = ui_mix_sel();
            if (sl) {                                  /* a track or drum: whose knobs these are, how to get back */
                if (sl >= LFO_DRUM) g_fmt(b, sizeof b, "Drum: %s", part_name(sl - LFO_DRUM));
                else g_fmt(b, sizeof b, "Track: %s", trk_name(sl - 1));
                g_text(b, BAND_X, y + 2, C_INK);
                g_text("tap again: master", BAND_X, y + 18, C_INK);
                break;
            }
            g_text(U.load_txt[0] ? U.load_txt : "DSP", BAND_X, y + 2, C_INK);
            {   /* the two cores, each its own share of a buffer's time */
                int n;
                for (n = 0; n < 2; n++) {
                    const int by = y + 18 + n * 8, w = 96;
                    g_caps_ink(n ? "2" : "1", BAND_X, by, 1);
                    g_rect(BAND_X + 8, by - 1, w, 7, C_INK);
                    g_fill_ink(BAND_X + 10, by + 1, (int)(pl_clampf(U.core_load[n], 0.0f, 1.0f) * (float)(w - 4) + 0.5f), 3);
                    g_fmt(b, sizeof b, "%d%%", (int)(U.core_load[n] * 100.0f + 0.5f));
                    g_caps_ink(b, BAND_X + 8 + w + 4, by, 1);
                }
            }
            if (late || fl) {                          /* dropouts, and those after a flash write */
                g_fmt(b, sizeof b, "LOST %d/%d", (int)late, (int)fl);
                g_caps_ink(b, BAND_X + 140, y + 18, 1);
            }
        } else if (IS_MFX(U.page)) {
            kslot_t k[4];
            char cap[48];
            const char *hint;
            knob_slots(k, cap, sizeof cap, &hint);
            g_text(cap, BAND_X, y + 2, C_INK);
            g_text(hint, BAND_X, y + 18, C_INK);
        } else if (U.page == PG_MATRIX) {               /* the matrix at rest: whose, how to pick */
            g_fmt(b, sizeof b, "%s: matrix", lane_name(mtx_lane(ui_lfo_sel())));
            g_text(b, BAND_X, y + 2, C_INK);
            g_text(parts_held() < 0 && tracks_held() < 0 ? "tap B S M D: another track" : "turn a knob", BAND_X, y + 18, C_INK);
        } else if (ui_on_lfo()) {                      /* LFO at rest: whose LFO the knobs set, how to change it */
            int sl = LFO_OF(ui_lfo_sel());
            if (sl) g_fmt(b, sizeof b, "%s: its own LFO", lfo_name(sl)); else pl_strncpy(b, "All tracks", sizeof b);
            g_text(b, BAND_X, y + 2, C_INK);
            if (sl >= LFO_DRUM) g_text(parts_held() < 0 ? "tap again: all drums" : "turn a knob", BAND_X, y + 18, C_INK);
            else if (sl == TRK_PERC + 1) g_text("hold K S H P: one drum", BAND_X, y + 18, C_INK);
            else g_text(sl && tracks_held() < 0 ? "tap again: all tracks" : "tap B S M D: one track", BAND_X, y + 18, C_INK);
        } else if (U.page == PG_TRACK) {               /* TRACKS at rest: how to pick, what the knobs do */
            g_text("Pick: B S M D, K S H P", BAND_X, y + 2, C_INK);
            g_text("Steps, speed, slide, swing", BAND_X, y + 18, C_INK);
        } else if (U.page == PG_SETUP) {               /* SETUP at rest: who made it */
            if (SET.usb_only >= 3) {                   /* GRID: what the port sees, all the time */
                g_fmt(b, sizeof b, "%s: %s", plat_grid_model() == 4 ? "Grid" : "Launchpad", plat_grid_detail());
                g_text(b, BAND_X, y + 2, C_INK);
                g_text(plat_grid_why()[0] ? plat_grid_why() : plat_grid_model() == 3 ? grid_pad_line()
                       : plat_grid_model() == 4 ? (plat_grid_cols() >= 16 ? "right half: morph, play, rec" : "play, rec: FM-1 keys") : "needs a powered hub", BAND_X, y + 18, C_INK);
            } else {
                if (notes_last[2] && SET.notes_ch)       /* the last note in: what it played */
                    g_fmt(b, sizeof b, "Note %d vel %d: %s", notes_last[0], notes_last[1], snd_name((notes_last[2] - 1) / 4, (notes_last[2] - 1) % 4));
                else pl_strncpy(b, "Dreamloop FM", sizeof b);
                g_text(b, BAND_X, y + 2, C_INK);
                if (tracks_held() >= 0) pl_strncpy(b, "KNOB 4: notes in channel", sizeof b);
                else if (!notes_last[2]) pl_strncpy(b, "by Sleepy Circuits", sizeof b);
                else if (SET.notes_ch) pl_strncpy(b, "Notes in: ch 1-8, hold B: set", sizeof b);
                else pl_strncpy(b, "hold B S M D: notes in", sizeof b);
                g_text(b, BAND_X, y + 18, C_INK);
            }
        } else draw_keymap(y);                         /* at rest: the keyboard and what its keys do */
    }
}

static void draw_band(int kind)
{
    static int last = -1;
    static uint32_t t0;
    int off = 0;
    if (kind != last) { last = kind; t0 = now_ms; }
    {   /* new content slides up into the band, eased out */
        float t = pl_u2f(now_ms - t0) / (float)BAND_MS;
        if (t < 1.0f) { float e = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); off = (int)((1.0f - e) * BAND_H + 0.5f); }
    }
    g_clip(BAND_X, BAND_Y, BAND_W, BAND_H);
    if (kind >= 100) {                                 /* the page map's pick */
        int t = NAV_SLOT[U.nav_sel & 15], twice = 0, yy = BAND_Y + off;
        const char *btn = t >= 0 ? page_button(t, &twice) : t == NAV_TEMPO ? "SELECT" : "OCT- +";
        char b[24];
        g_caps_ink(t >= 0 ? page_name(t) : t == NAV_TEMPO ? "TEMPO" : "HELP", BAND_X, yy + 3, 3);
        if (twice >= 2) g_fmt(b, sizeof b, "%s X%d", btn, twice); else pl_strncpy(b, btn, sizeof b);
        g_caps_r(b, BAND_X + BAND_W, yy + 5, 2, C_INK);
        g_text(nav_info(U.nav_sel), BAND_X, yy + 19, C_INK);
    } else draw_band_content(kind, BAND_Y + off);
    g_noclip();
}

/* ---- the page map (HOME held): every page in a cell, the one you are on inverted; SELECT picks,
 * letting go of HOME goes there (a white key: at once) */
static void draw_nav(void)
{
    static const char *const SHORT[NPAGES] = {"STEP", "TRACKS", "FILTER", "ENV 1", "FILTER 2", "ENV 2", "SYNTH", "RANDOM", "FX", "DELAY", "REVERB", "COMP", "DIST", "CHORUS", "PHASER",
                                              "MIX", "PATTERN", "SONG", "LIBRARY", "SETUP", "LFO 1", "LFO 2", "MATRIX", "SCOPE", "IMAGER"};
    char b[12];
    int i;
    for (i = 0; i < 16; i++) {
        int x, y, p = NAV_SLOT[i], here = p == U.page, fg = here ? C_PAPER : C_INK;
        cell_xy(i, &x, &y);
        if (p == NAV_EMPTY) continue;
        if (here) g_fill_ink(x, y, CW, CHT); else g_rect(x, y, CW, CHT, C_INK);
        if (p >= 0) {
            g_icon(ICONS[p], 12, x + CW / 2 - 12, y + 5, 2, fg);
            icon_num(p, x + CW / 2 - 12, y + 5, 2, fg);
            g_caps_c(SHORT[p], x + CW / 2, y + CHT - 10, 1, fg);
        } else if (p == NAV_TEMPO) {
            g_itoa(shown_bpm(), b);
            g_caps_c(b, x + CW / 2, y + 9, 3, fg);
            g_caps_c("TEMPO", x + CW / 2, y + CHT - 10, 1, fg);
        } else {
            g_caps_c("?", x + CW / 2, y + 6, 5, fg);
            g_caps_c("HELP", x + CW / 2, y + CHT - 10, 1, fg);
        }
    }
    cursor_brackets(U.nav_sel & 15, 3);
}

/* ------------------------------------------------------------ the frame */

/* GLO's last two pages: the final mix as a spectrum, as a goniometer. The goniometer's trail lives in the screen itself:
 * what is there stays and fades, and only the new part is drawn (no memory of its own) */
#define SC_Y0 GY
#define SC_Y1 (GH - 4 - CHT - GP)                    /* the imager's box, above its cells at the foot (spectrum: the whole screen) */
#define SC_X0 GX
#define SC_W ROW_W
static uint8_t sc_live, sc_row;                      /* 1 + the view whose picture is on the screen; its rows drawn */
static int sc_keep(void)                             /* (the spectrum is drawn whole each frame) */
{
    return U.page == PG_GONIO && !U.help && !U.nav && sc_live == ui_scope_view() + 1;
}

static int gonio_source(void)                        /* the scope's source: the master, a voice, or all of D */
{
    const int sel = ui_imager_sel();
    return !sel ? ENG_SCOPE_LR : sel >= LFO_DRUM ? ENG_SCOPE_CHLR + TRK_PERC + sel - LFO_DRUM
         : sel == TRK_PERC + 1 ? ENG_SCOPE_DLR : ENG_SCOPE_CHLR + sel - 1;
}

/* the IMAGER page's readouts. Both keep their trail in the screen (see sc_keep): what is there fades by half a frame */
static void imager_fade(void)
{
    int i, y;
    for (y = SC_Y0; y < SC_Y1; y++) {
        const uint8_t m = (y + sc_row) & 1 ? 0xAA : 0x55;
        for (i = 0; i < GSTRIDE; i++) g_fb[y * GSTRIDE + i] &= m;
    }
    sc_row++;
}

static int imager_peak(void)                         /* (silence is not blown up) */
{
    int i, peak = 600;
    for (i = 0; i < ENG_SCOPE_N; i++) { const int v = eng_scope_at(i); if (v > peak) peak = v; if (-v > peak) peak = -v; }
    return peak;
}

/* whose sound (a track or drum picked, or the master): its name in the box's corner, as the edit page's voice name */
static void imager_name(void)
{
    const int sel = ui_imager_sel();
    char b[20];
    pl_strncpy(b, !sel ? "Master" : sel >= LFO_DRUM ? part_name(sel - LFO_DRUM) : trk_name(sel - 1), sizeof b);
    upcase(b);
    g_fill_paper(SC_X0 + 3, SC_Y0 + 3, g_caps_w(b, 2) + 5, 14);
    g_caps_ink(b, SC_X0 + 5, SC_Y0 + 5, 2);
}

static void draw_goniometer(void)                    /* Lissajous: a line through the samples */
{
    const int head = eng_scope_head(), cx = SC_X0 + SC_W / 2, cy = (SC_Y0 + SC_Y1) / 2, h = (SC_Y1 - SC_Y0) / 2 - 4;
    int i, peak, px = 0, py = 0;
    imager_fade();
    peak = imager_peak();
    for (i = 0; i < ENG_SCOPE_N; i += 2) {           /* mid up, side across: mono stands upright, */
                                                      /* left only leans to L, out of phase lies flat */
        const int l = eng_scope_at(head + i), r = eng_scope_at(head + i + 1);
        const int x = cx + (r - l) * h / (2 * peak), yy = cy - (l + r) * h / (2 * peak);
        if (i) g_line_ink(px, py, x, yy);
        px = x; py = yy;
    }
    for (i = 8; i <= h; i += 6) {                    /* where the left and the right channel alone lie */
        g_pixel(cx - i, cy - i, C_INK); g_pixel(cx + i, cy - i, C_INK);
        g_pixel(cx - i, cy + i, C_INK); g_pixel(cx + i, cy + i, C_INK);
    }
    g_text("L", cx - h - 12, cy - h + 18, C_INK);      /* (below the name) */
    g_text("R", cx + h + 4, cy - h + 18, C_INK);
}

/* Polar Sample: a dot for every sample on a half disc, as iZotope's: the angle is the stereo image, the distance the
 * level; in phase lies inside the 45 degree lines, out of phase outside them (a sample with a negative mid is turned
 * half way round, so it shows on the same half) */
static void draw_polar(void)
{
    const int head = eng_scope_head(), cx = SC_X0 + SC_W / 2, cy = SC_Y1 - 10;
    const int h = pl_mini(SC_W / 2 - 14, cy - SC_Y0 - 8);
    int i, peak, t;
    imager_fade();
    peak = imager_peak();
    for (i = 0; i < ENG_SCOPE_N; i += 2) {
        const int l = eng_scope_at(head + i), r = eng_scope_at(head + i + 1);
        int m = (l + r) * h / (2 * peak), s = (r - l) * h / (2 * peak);
        if (m < 0) { m = -m; s = -s; }
        g_pixel(cx + s, cy - m, C_INK);
    }
    for (t = 0; t <= 60; t += 1) {                   /* the rim, dotted: the level of a full scale mono signal */
        const float u = (float)t / 120.0f;
        if (t & 1) g_pixel(cx + (int)(h * pl_fsin01(u + 0.25f)), cy - (int)(h * pl_fsin01(u)), C_INK);
    }
    for (i = 6; i <= h; i += 6) {                    /* the safe lines at 45 degrees, and the middle */
        g_pixel(cx - i, cy - i, C_INK); g_pixel(cx + i, cy - i, C_INK);
        g_pixel(cx, cy - i, C_INK);
    }
    for (i = -h; i <= h; i += 4) g_pixel(cx + i, cy, C_INK);
    g_text("L", cx - h - 10, cy - 6, C_INK);
    g_text("R", cx + h + 4, cy - 6, C_INK);
}

/* the final mix as a studio meter shows it: a line over log frequency; about a sixth of an octave smoothed; 4.5 dB
 * an octave of tilt about 1 kHz, so a balanced mix reads about level; up in ~30 ms, down in ~300 ms. 60 dB, a grid
 * line every 12, dotted lines filled in under the curve */
#define SM_N (GW / 2)                                /* a point every 2 px */
static void draw_master_spectrum(void)
{
    static const char *const HZ[3] = {"100", "1K", "10K"};
    static const float OCT[3] = {2.3219f, 5.6439f, 8.9658f};   /* log2(f / 20) */
    const int floor_y = GH - 2, hmax = floor_y - SC_Y0 - 30;   /* (room on top: the labels, and air) */
    const float up = 1.0f - pl_exp2f(-U.dt / (0.030f * 0.6931f)), down = 1.0f - pl_exp2f(-U.dt / (0.300f * 0.6931f));
    float raw[SM_N];
    int i, x, y, px = 0, py = 0;
    spectrum_fft();
    for (i = 0; i < SM_N; i++) {
        const float oct = SP_OCT * (float)(2 * i) / (float)GW;
        const float db = sp_db(2 * i, GW);
        raw[i] = db > -70.0f ? db + 4.5f * (oct - OCT[1]) : -80.0f;   /* (nothing there: the tilt must not lift it) */
    }
    for (i = 0; i < 4; i++) {
        y = floor_y - hmax * (4 - i) / 5;
        for (x = 0; x < GW; x += 6) g_pixel(x, y, C_INK);
    }
    for (i = 0; i < 3; i++) {
        x = (int)((float)GW * OCT[i] / SP_OCT);
        for (y = SC_Y0; y < floor_y; y += 6) g_pixel(x, y, C_INK);
        g_text(HZ[i], i == 2 ? x - g_text_w(HZ[i]) - 2 : x + 3, SC_Y0 + 2, C_INK);
    }
    for (i = 0; i < SM_N; i++) {
        const float a = raw[i > 0 ? i - 1 : i], b = raw[i < SM_N - 1 ? i + 1 : i];
        const int to = (int)(pl_clampf((0.25f * (a + 2.0f * raw[i] + b) + 60.0f) / 60.0f, 0.0f, 1.0f) * (float)hmax);
        int h = sp_h[i], step = (int)((float)(to - h) * (to > h ? up : down));
        if (!step && to != h) step = to > h ? 1 : -1;
        h += step;
        sp_h[i] = (uint8_t)h;
        y = floor_y - h;
        for (x = y + 3; x < floor_y; x += 2) g_pixel(2 * i, x, C_INK);   /* the lines under it, down to the floor */
        if (i) { g_line_ink(px, py, 2 * i, y); g_line_ink(px, py + 1, 2 * i, y + 1); }
        px = 2 * i; py = y;
    }
}

static void draw_scope_page(void)
{
    const int view = ui_scope_view();
    if (view == SV_SPECTRUM) {
        draw_master_spectrum();
    } else if (view == SV_POLAR) draw_polar();
    else draw_goniometer();
}

/* a track over 16 steps picked: along the very bottom, a part a page, the one shown lit. Lit on dark in every
 * palette, plain or inverted, so it stands out from the screen's edge; a dark line above it parts it from the page */
static void draw_page_bar(void)
{
    const track_t *tr = &TRK(cur_lane());
    const int n = trk_npages(tr), pg = ui_page(cur_lane()), len = trk_len(tr), at = Q.playing ? CH[cur_lane()].shown : -1;
    g_noclip();                                      /* (like the top bar: ink strip, the page you are on in paper; two rows thin) */
    g_fill_ink(0, GH - 2, GW, 2);
    g_fill_paper(pg * GW / n, GH - 2, (pg + 1) * GW / n - pg * GW / n, 2);
    if (Q.playing && at >= 0 && at < len)            /* the track's playhead: an ink mark in the page, a paper dot on the strip outside it */
        g_fill(at * GW / len, GH - 2, pl_maxi(GW / len, 2), 2, at / STEPS == pg ? C_INK : C_PAPER);
}

/* the same along the very top while it plays: where the pattern is in its loop (its longest track round, a bar to a segment).
 * The bar it is in is lit, a small dark mark moves along it; the bottom bar says which page you are looking at */
static void draw_play_bar(void)
{
    const int bars = clips_bars(), total = bars * STEPS;
    const int lit = C_PAPER, dark = C_INK;           /* (the theme's paper on its ink: light on dark on a light theme, so dark on light on a dark one) */
    int at, x0, x1, mx;
    if (!Q.playing) return;
    at = (int)((Q.tick_count - Q.pat_tick + (uint32_t)total - 1) % (uint32_t)total);   /* (the tick that is sounding) */
    g_noclip();
    g_fill(0, 0, GW, 3, dark);
    x0 = (at / STEPS) * GW / bars; x1 = (at / STEPS + 1) * GW / bars;
    g_fill(x0, 0, x1 - x0, 2, lit);
    mx = at * GW / total;                                         /* (its sixteenth, as wide as one on this bar) */
    g_fill(mx, 0, pl_maxi(GW / total, 2), 2, dark);
}

static void scope_over(void)                     /* what lies over a full-width scope: message, punch-ins, overlay */
{
    int i, any = 0;
    if (U.toast_on) { draw_band(BD_TOAST); draw_corner(); }
    for (i = 0; i < NFX; i++) any |= Q.fx_live[i];
    if (any) draw_fx_layer();
    draw_overlay();
    if (!any && !hdr_kind() && U.overlay != OV_ASK && U.hold_kind != 1) sc_live = (uint8_t)(ui_scope_view() + 1);
}

static void draw_screen(void)
{
    fx_clocks_run();
    eng_set_scope(U.help || U.nav ? -1 : IS_SCOPE(U.page) ? (U.page == PG_GONIO ? gonio_source() : ENG_SCOPE_MIX)
                  : U.page == PG_SYNTH || U.page == PG_FILTER || U.page == PG_FILTER2 ? cur_lane() : -1);
    static const char *const SETUP_INFO[4] = {"Screen colours", "Stems, grid or drum pads", "Key lights", "Midi In, PO, Volca"};
    static const char *const SETUP_INFO_N[4] = {"Screen colours", "Stems, grid or drum pads", "Key lights", "Pads play B S M D"};
    char t[24];
    g_noclip();
    if (U.help) { sc_live = 0; draw_help(); return; }
    if (sc_keep()) {                                 /* (its picture stays: clear only above and below) */
        g_fill_paper(0, 0, GW, SC_Y0);
        g_fill_paper(0, SC_Y1, GW, GH - SC_Y1);
    } else { g_clear(C_PAPER); sc_row = 0; }
    sc_live = 0;
    zone_on = 1;
    if (U.nav) {
        g_cw = 55;
        draw_top("ALL PAGES", 0);
        draw_nav();
        draw_band(100 + U.nav_sel);
        g_fill_ink(RAIL_X, BAND_Y, RAIL_W, BAND_H);      /* the corner: the way out */
        g_caps_c("LET", RAIL_X + RAIL_W / 2, BAND_Y + 5, 1, C_PAPER);
        g_caps_c("GO", RAIL_X + RAIL_W / 2, BAND_Y + 13, 2, C_PAPER);
        draw_overlay();
        return;
    }
    g_cw = rail_page() ? 44 : 55;
    page_title(t, sizeof t);
    draw_top(t, 1);
    if (U.page == PG_GONIO) {                        /* a box as the edit page's scope, its name in the corner, the knobs below */
        g_clip(SC_X0 + 1, SC_Y0 + 1, SC_W - 2, SC_Y1 - SC_Y0 - 2);
        draw_scope_page();
        g_noclip();
        g_rect(SC_X0, SC_Y0, SC_W, SC_Y1 - SC_Y0, C_INK);
        g_notch(SC_X0, SC_Y0, SC_W, 8, C_INK);
        imager_name();
        cells_dy = GH - 4 - CHT - (GY + 3 * (CHT + GP));
        draw_knob_cells();
        cells_dy = 0;
        scope_over();
        return;
    }
    if (IS_SCOPE(U.page)) {                          /* the whole screen: no rail; a message has the band, as anywhere */
        draw_scope_page();
        scope_over();
        return;
    }
    switch (U.page) {
    case PG_FX: draw_fx_grid(); break;
    case PG_COMP: draw_comp_graph(); draw_knob_cells(); break;
    case PG_DIST: case PG_CHORUS: case PG_PHASER: {
        static const char *const NONE[4] = {"", "", "", ""};
        draw_knob_rows(NONE, 0);
        break;
    }
    case PG_DELAY: case PG_VERB: {
        static const char *const DLY_INFO[4] = {"", "", "", ""};
        static const char *const VERB_INFO[4] = {"Right room, left space", "", "", ""};
        draw_knob_rows(U.page == PG_VERB ? VERB_INFO : DLY_INFO, 0);
        break;
    }
    case PG_MIX: {                                    /* the sum; a track picked: that track (its tab lit) */
        static const char *const MIX_INFO[4] = {"Master level", "Tempo", "Warm saturation", ""};
        static const char *const TRK_INFO[4] = {"Left or right", "Its own saturation", "Its echo send", "Its reverb send"};
        static const char *const LOCK_INFO[4] = {"This step's pan", "This step's drive", "This step's echo", "This step's reverb"};
        const int one = ui_mix_sel() != 0;
        char a[20], b[20];
        float f;
        int bi, lk;
        if (ui_lock_slot(0, a, b, &f, &bi, &lk)) draw_knob_rows(LOCK_INFO, 0);
        else draw_knob_rows(one ? TRK_INFO : MIX_INFO, !one);   /* (meters: the sum's) */
        break;
    }
    case PG_SETUP: draw_knob_rows(tracks_held() >= 0 ? SETUP_INFO_N : SETUP_INFO, 0); break;
    case PG_LFO: case PG_LFO2: draw_lfo(); break;
    case PG_MATRIX: draw_matrix(); break;
    case PG_SYNTH: draw_synth(); break;
    case PG_FILTER: case PG_ADSR: case PG_FILTER2: case PG_ENV2:
        if (ui_fx_held()) draw_fx_grid();
        else {
            if (U.page == PG_ADSR || U.page == PG_ENV2) draw_adsr_page(); else draw_filter_page();
            draw_knob_cells();
        }
        break;
    case PG_PATTERN: draw_clips(); break;
    case PG_LIB: draw_slots(); break;
    case PG_SONG: draw_song(); break;
    case PG_TRACK: draw_tracks(); break;
    default: if (ui_fx_held()) draw_fx_grid(); else draw_steps();
    }
    if (rail_page()) draw_rail();
    draw_band(band_kind());
    draw_corner();
    {   int i, any = 0; for (i = 0; i < NFX; i++) any |= Q.fx_live[i]; if (any) draw_fx_layer(); }
    draw_overlay();
}

void ui_draw(void)
{
    draw_screen();
    draw_page_bar();
    draw_play_bar();
}
