/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: the randomizer. One weight per 16th note (9 = always, 0 = never); each style has a
 * few variants per channel, its own kit (four sound slots per channel, each a short list of
 * factory sounds) and a sound shape (tune, decay and tone ranges). Transcribed from main.lua.
 * 1.1: ratchets per style, the CLICKS style (hard edits, blips that leap an octave), kick tails that fit
 * the gap to the next kick (hip hop, trap, clicks). */
#include "pl_plaits.h"
#include "pl_app.h"
#include "pl_env.h"
#include "pl_port.h"

typedef struct {
    const char *name;
    const char *w[NTRK];                 /* 0: euclidean */
    const char *alt[NTRK][2];
    int8_t snd[NTRK][3];                 /* 1-based slots, 0 ends */
    float ohat, fill, chance, burst, vary, poly;
    int8_t burst_pitch, burst_hats_only, wide, kbend, walk, jitter, bend, swing;
    int8_t short_lo, short_hi;
    int8_t lvl[NTRK];
    int8_t lens[NTRK][4];                /* 0 ends */
    const char *kit[NTRK][4][3];
    int8_t tune[NTRK][2], dec[NTRK][2], tone[2];
    /* 1.1 */
    float rat_p;                         /* ratchets: chance per note */
    int8_t rat_n[4], rat_on[NTRK];       /* hit counts to pick from (0 ends), which tracks */
    float cut, kfit;                     /* hard edits: chance; kick tails: fraction of the gap */
    int8_t octave;                       /* perc blips leap up an octave */
} style_t;

#define NOFILL 0.0f
static const style_t STYLES[] = {
    {"four",
     {"9001900090019012", "0000900101009002", "1181118111811183", "0203013003020231"},
     {{"9000900090009000", "9000900090009302"}, {"0000900000009000", "0000900200009030"},
      {"0090009000900090", "5959595959595959"}, {"0030003000300033", "3000030000300300"}},
     {{1}, {1, 2}, {1}, {1, 2, 3}}, 0.55f, 0.15f, 0, 0, 0.4f, 0,
     3, 0, 0, 0, 0, 0, 0, 0, 0, 0, {0, 0, 0, 0}, {{0}, {0}, {0}, {0}},
     {{{"kick", "punch", "hard kick"}, {"long kick"}, {"click kick"}, {"sub"}},
      {{"clap", "big clap"}, {"snare", "tight"}, {"rim"}, {"snap"}},
      {{"hat", "pedal"}, {"open hat"}, {"shaker"}, {"ride"}},
      {{"cowbell", "clave"}, {"conga"}, {"bell"}, {"blip"}}},
     {{-1, 1}, {0, 2}, {0, 0}, {-2, 2}}, {{-2, 1}, {-2, 1}, {-3, 0}, {-1, 1}}, {0, 3},
     0, {0}, {0}, 0, 0, 0},
    {"break",
     {"9002003401700210", "0000900203009003", "7172717271727273", "0102002020030122"},
     {{"9000000090200000", "9000002000900100"}, {"0000900000009000", "0000900200009020"},
      {"9090909090909090", "7777777777777777"}, {"0000300000030020", 0}},
     {{1, 2}, {1, 2}, {1}, {1, 2, 3}}, 0.2f, 0.5f, 0.3f, 0, 0.4f, 0,
     3, 0, 0, 0, 0, 0, 0, 0, 0, 0, {0, 0, 0, 0}, {{0}, {0}, {0}, {0}},
     {{{"punch", "kick"}, {"tom"}, {"click kick"}, {"low tom"}},
      {{"crisp", "snare", "tight"}, {"rim"}, {"snap"}, {"brush"}},
      {{"hat", "dust hat"}, {"open hat"}, {"ride"}, {"tick"}},
      {{"conga", "bongo"}, {"clave"}, {"timbale"}, {"wood"}}},
     {{0, 2}, {0, 3}, {0, 1}, {-2, 3}}, {{-3, 0}, {-1, 2}, {-2, 1}, {-1, 1}}, {1, 4},
     0.06f, {2}, {0, 1, 1, 0}, 0, 0, 0},
    {"euclid",
     {0, 0, 0, 0}, {{0}},
     {{0}, {0}, {0}, {0}}, 0.15f, 0.1f, 0, 0, 0.4f, 0,
     3, 0, 1, 0, 0, 0, 0, 0, 0, 0, {0, 0, 0, 0}, {{0}, {0}, {0}, {0}},
     {{{"tom", "kick"}, {"low tom"}, {"boom"}, {"sub"}},
      {{"rim", "snap"}, {"clap"}, {"brush"}, {"crisp"}},
      {{"shaker", "tambo"}, {"tick"}, {"pedal"}, {"hat"}},
      {{"conga", "bongo"}, {"clave", "wood"}, {"bell"}, {"timbale"}}},
     {{-2, 2}, {-1, 2}, {-2, 2}, {-3, 3}}, {{-1, 2}, {-2, 1}, {-2, 2}, {-1, 3}}, {-3, 1},
     0, {0}, {0}, 0, 0, 0},
    {"electro",
     {"9000009000900030", "0000900000009000", "9595959595959595", "0030000300300030"},
     {{"9000000090009000", "9000009000009000"}, {"0000900000009002", 0},
      {"9090909090909090", "9393939393939393"}, {"0300030003000300", 0}},
     {{1, 2}, {1, 2}, {1}, {1, 2, 3}}, 0.1f, NOFILL, 0, 0, 0.4f, 0.4f,
     3, 0, 0, 1, 0, 0, 0, 0, 0, 0, {0, 0, 0, 0}, {{0}, {0}, {0}, {12, 6}},
     {{{"fm kick", "zap kick"}, {"kick"}, {"click kick"}, {"sub"}},
      {{"snare", "crisp"}, {"clap"}, {"noise hit"}, {"snap"}},
      {{"fm hat", "hat"}, {"open hat"}, {"metal"}, {"tick"}},
      {{"blip", "zap"}, {"cowbell"}, {"laser"}, {"clave"}}},
     {{-2, 1}, {0, 2}, {0, 2}, {-3, 3}}, {{0, 3}, {-2, 0}, {-3, 0}, {-1, 2}}, {2, 6},
     0, {0}, {0}, 0, 0, 0},
    {"hip hop",
     {"9020000909000002", "0000900000009020", "9292929292929292", "0000000200000030"},
     {{"9000000090090000", "9000002090000020"}, {"0000900000009000", "0000900200009000"},
      {"9090909090909090", "9090909090909290"}, {"0000002000000200", 0}},
     {{1, 2}, {1, 2}, {1}, {1, 2}}, 0.1f, 0.2f, 0, 0, 0.4f, 0,
     3, 0, 0, 0, 0, 0, 0, 3, 0, 0, {0, -1, -2, 0}, {{0}, {0}, {0}, {0}},
     {{{"boom", "long kick", "kick"}, {"sub"}, {"punch"}, {"grit kick"}},
      {{"lofi", "dirty", "snare"}, {"clap"}, {"rim"}, {"brush"}},
      {{"dust hat", "hat"}, {"open hat"}, {"shaker"}, {"pedal"}},
      {{"bell", "conga"}, {"wood"}, {"rise"}, {"bongo"}}},
     {{-3, 0}, {-2, 0}, {-1, 0}, {-3, 2}}, {{-3, 0}, {0, 2}, {-2, 0}, {0, 2}}, {-6, -2},
     0, {0}, {0}, 0, 0.9f, 0},                   /* kick tails end before the next kick */
    {"glitch",
     {"9000300090020300", "0000900030009040", "3060306036063060", "0302003020300203"},
     {{"9000000300900003", 0}, {"0000900000309000", 0}, {"6060606060606060", 0}, {"3003003003003000", 0}},
     {{1, 3}, {1, 2}, {1, 3}, {1, 2, 3}}, 0.15f, NOFILL, 0.5f, 0.16f, 0.5f, 0.6f,
     3, 0, 1, 0, 0, 0, 1, 0, 1, 4, {0, 0, 0, 0}, {{0}, {16, 12}, {12, 14, 15}, {5, 7, 9, 11}},
     {{{"grit kick", "click kick"}, {"zap kick"}, {"fm kick"}, {"hard kick"}},
      {{"noise hit", "snap"}, {"lofi"}, {"dirty"}, {"trap snare"}},
      {{"tick", "air hat"}, {"metal"}, {"fm hat"}, {"dust hat"}},
      {{"glitch", "laser"}, {"blip"}, {"zap"}, {"rise"}}},
     {{-4, 4}, {-4, 4}, {-6, 6}, {-8, 8}}, {{-4, 2}, {-4, 2}, {-4, 4}, {-3, 3}}, {-2, 6},
     0.14f, {2, 3, 4, 6}, {0, 1, 1, 1}, 0, 0, 0},
    {"idm",
     {"9000300090030020", "0000900020009003", "7373737373737373", "0302020302030202"},
     {{"9000002000300020", 0}, {"0000900000020090", 0}, {"7070737070707373", 0}, {"0230020302030020", 0}},
     {{1, 2}, {1, 2}, {1, 2, 3}, {1, 2, 4}}, 0.15f, NOFILL, 0.5f, 0, 0.5f, 0.7f,
     3, 0, 1, 0, 1, 2, 0, 0, 3, 6, {0, 0, 0, 0}, {{0}, {16, 12}, {11, 13, 15}, {7, 9, 10, 13}},
     {{{"fm kick", "kick"}, {"click kick"}, {"tom"}, {"sub"}},
      {{"rim", "crisp"}, {"snap"}, {"brush"}, {"noise hit"}},
      {{"tick", "fm hat"}, {"pedal"}, {"metal"}, {"air hat"}},
      {{"bell", "blip"}, {"wood"}, {"clave"}, {"glitch"}}},
     {{-2, 2}, {-2, 3}, {-3, 3}, {-5, 5}}, {{-2, 1}, {-3, 1}, {-3, 2}, {-1, 3}}, {-1, 4},
     0.1f, {3, 4, 6}, {0, 1, 1, 1}, 0, 0, 0},
    {"trap",
     {"9000000000900000", "0000000090000000", "9592959295929592", "0000300000000300"},
     {{"9000000090000020", "9000002000900000"}, {"0000000090000002", 0},
      {"9090909090909990", "9292929299929292"}, {"0000000000300000", 0}},
     {{1}, {1, 2}, {1}, {1, 2}}, 0.05f, 0.25f, 0, 0, 0.4f, 0,
     0, 1, 0, 1, 0, 0, 0, 0, 0, 0, {0, 0, 0, 0}, {{0}, {0}, {0}, {0}},
     {{{"sub", "boom"}, {"long kick"}, {"punch"}, {"kick"}},
      {{"trap snare", "big clap"}, {"clap"}, {"snap"}, {"rim"}},
      {{"hat", "tick"}, {"open hat"}, {"pedal"}, {"shaker"}},
      {{"bell", "rise"}, {"blip"}, {"wood"}, {"cowbell"}}},
     {{-4, -1}, {0, 2}, {0, 3}, {-2, 2}}, {{-1, 2}, {-1, 1}, {-3, -1}, {0, 2}}, {-2, 2},
     0.22f, {2, 2, 3, 4}, {0, 0, 1, 0}, 0, 1.4f, 0},   /* hat rolls; the 808 sings up to the next kick */
    {"clicks",                                       /* 1.1, clicks & cuts: sharp artifacts, hard edits */
     {"9000003090000020", "0000900200309002", "9393939393939393", "0302030020302003"},
     {{"9000000090000000", "9000020090002000"}, {"0020900000209030", "0300000903000090"},
      {"3939393939393939", "9333933393339333"}, {"3000302003000302", "0030300300303000"}},
     {{1, 2}, {1, 2, 3}, {1, 2, 3}, {1, 2, 3}}, 0, NOFILL, 0.4f, 0, 0.4f, 0.5f,
     3, 0, 1, 0, 0, 1, 0, 0, 1, 2, {0, 0, 0, 0}, {{0}, {16, 15}, {12, 15, 16}, {7, 9, 11, 13}},
     {{{"click kick", "kick"}, {"fm kick"}, {"zap kick"}, {"punch"}},
      {{"noise hit", "snap"}, {"rim"}, {"tight"}, {"lofi"}},
      {{"tick", "air hat"}, {"fm hat"}, {"dust hat"}, {"metal"}},
      {{"blip", "glitch"}, {"clave", "wood"}, {"zap"}, {"bell"}}},
     {{-1, 3}, {0, 6}, {0, 8}, {0, 12}}, {{-5, -2}, {-6, -3}, {-6, -2}, {-5, -1}}, {3, 8},
     0.2f, {2, 3, 4, 6}, {1, 1, 1, 1}, 0.8f, 0.5f, 1},
    {"dnb",                                          /* 1.3: two-step, ghost snares, rolls */
     {"9000000002900000", "0000900200009002", "7272727272727272", "0002000300020030"},
     {{"9000000000909000", "9020000000900000"}, {"0000900000009000", "0000900300009030"},
      {"9090909090909090", "7777777777777777"}, {"0000003000000300", 0}},
     {{1, 2}, {1, 2}, {1}, {1, 2}}, 0.15f, 0.4f, 0.2f, 0, 0.4f, 0,
     3, 0, 0, 0, 0, 0, 0, 0, 0, 0, {0, 0, -1, -1}, {{0}, {0}, {0}, {0}},
     {{{"punch", "kick"}, {"click kick"}, {"hard kick"}, {"sub"}},
      {{"crisp", "snare", "tight"}, {"rim"}, {"snap"}, {"noise hit"}},
      {{"hat", "tick"}, {"ride"}, {"shaker"}, {"open hat"}},
      {{"conga", "bongo"}, {"clave"}, {"timbale"}, {"blip"}}},
     {{0, 2}, {1, 4}, {0, 2}, {-2, 3}}, {{-3, 0}, {-2, 1}, {-3, 0}, {-1, 1}}, {2, 5},
     0.12f, {2, 3}, {0, 1, 1, 0}, 0, 0, 0},
    {"dub",                                          /* 1.3: one drop and steppers, air for the echo */
     {"9000000090000000", "0000000090000000", "0030003000300030", "0000020000000200"},
     {{"9000900090009000", "0000000090000000"}, {"0000900000009000", "0000000090000030"},
      {"0090009000900090", "3030303030303030"}, {"0200000002000000", 0}},
     {{1, 2}, {1, 2}, {1, 2}, {1, 2}}, 0.3f, 0.1f, 0.2f, 0, 0.3f, 0,
     3, 0, 1, 0, 0, 0, 0, 2, 0, 0, {0, 0, -1, 0}, {{0}, {0}, {0}, {0}},
     {{{"boom", "long kick"}, {"sub"}, {"kick"}, {"tom"}},
      {{"rim", "snap"}, {"snare"}, {"clap"}, {"brush"}},
      {{"hat", "shaker"}, {"open hat"}, {"tambo"}, {"pedal"}},
      {{"wood", "bell"}, {"conga"}, {"rise"}, {"clave"}}},
     {{-3, 0}, {-1, 2}, {-1, 1}, {-3, 2}}, {{0, 3}, {0, 3}, {-1, 2}, {0, 3}}, {-5, -1},
     0, {0}, {0}, 0, 0, 0},
    {"garage",                                       /* 1.3: two-step, shuffled hats, skipped kicks */
     {"9020000000900000", "0000900030009003", "3939393939393939", "0030000300030000"},
     {{"9000000000900000", "9000002000090000"}, {"0000900000009000", "0000900200009020"},
      {"0090009000900090", "9393939393939393"}, {"0300030000300300", 0}},
     {{1, 2}, {1, 2}, {1, 2}, {1, 2}}, 0.25f, 0.3f, 0.2f, 0, 0.4f, 0,
     3, 0, 0, 0, 0, 0, 0, 5, 0, 0, {0, 0, -1, -1}, {{0}, {0}, {0}, {0}},
     {{{"kick", "punch"}, {"sub"}, {"long kick"}, {"click kick"}},
      {{"clap", "snare"}, {"rim"}, {"snap"}, {"tight"}},
      {{"hat", "shaker"}, {"open hat"}, {"tick"}, {"tambo"}},
      {{"bell", "wood"}, {"conga"}, {"blip"}, {"clave"}}},
     {{-1, 1}, {0, 2}, {0, 2}, {-2, 3}}, {{-2, 1}, {-1, 1}, {-3, 0}, {-1, 1}}, {0, 3},
     0.05f, {2}, {0, 0, 1, 0}, 0, 0, 0},
    {"footwork",                                     /* 1.3: juke, dotted kicks, stuttered claps */
     {"9002009002009020", "0000000090000000", "3030303030303030", "0000300300003003"},
     {{"9009009009000900", "9000090000900900"}, {"0000000090000300", "0000900000009000"},
      {"0303030303030303", "9090909090909090"}, {"0300003000300003", 0}},
     {{1, 2}, {1, 2}, {1}, {1, 2, 3}}, 0.1f, 0.3f, 0.3f, 0, 0.5f, 0.3f,
     3, 0, 0, 0, 0, 2, 0, 0, 0, 0, {0, 0, -1, -1}, {{0}, {0}, {0}, {0}},
     {{{"boom", "sub"}, {"long kick"}, {"kick"}, {"punch"}},
      {{"clap", "big clap"}, {"snap"}, {"trap snare"}, {"rim"}},
      {{"hat", "tick"}, {"pedal"}, {"open hat"}, {"shaker"}},
      {{"rise", "zap"}, {"blip"}, {"wood"}, {"conga"}}},
     {{-3, 0}, {0, 2}, {0, 2}, {-3, 3}}, {{-1, 2}, {-2, 0}, {-3, 0}, {-1, 1}}, {-2, 2},
     0.25f, {2, 3, 4}, {0, 1, 0, 1}, 0, 0.9f, 0},
    {"ambient",                                      /* 1.3, ambient & minimal: sparse, soft, wide */
     {"5000000030000000", "0000000020000000", "2020202020202020", "1001001000100100"},
     {{"5000000000000000", "3000000000300000"}, {"0000000000000000", "0000000030000000"},
      {"0020002000200020", "1111111111111111"}, {"0100100010001000", 0}},
     {{1, 2}, {1, 2}, {1, 2}, {1, 2, 3}}, 0.3f, NOFILL, 0.4f, 0, 0.6f, 0.5f,
     3, 0, 1, 0, 1, 2, 0, 0, 0, 0, {-1, -1, -1, 0}, {{0}, {0}, {12, 14, 15}, {5, 7, 9, 11}},
     {{{"sub", "boom"}, {"tom"}, {"low tom"}, {"long kick"}},
      {{"rim", "brush"}, {"snap"}, {"tight"}, {"noise hit"}},
      {{"tick", "air hat"}, {"shaker"}, {"ride"}, {"pedal"}},
      {{"bell", "blip"}, {"wood"}, {"clave"}, {"rise"}}},
     {{-3, 0}, {-2, 2}, {-2, 2}, {-5, 5}}, {{1, 4}, {0, 3}, {0, 3}, {1, 4}}, {-6, -2},
     0, {0}, {0}, 0, 0, 0},
    /* 2.2: the tonal styles, synths only (see "the tonal styles" below; nothing of the drum fields is read) */
    {.name = "melody"}, {.name = "minimal"}, {.name = "drone"},
    {"techno",                                       /* 2.4: a kick on every beat, the off-beat open hat, a clap on 2 and 4, rolling perc */
     {"9000900090009001", "0000900000009000", "2090209020902090", "0200030002003000"},
     {{"9000900090009000", "9000900090009030"}, {"0000900000009003", "0000000090000000"},
      {"0090009000900090", "3290329032903290"}, {"0030003000300030", "0302030203020302"}},
     {{1, 2}, {1, 2}, {1, 2}, {1, 2, 3}}, 0.6f, 0.2f, 0, 0, 0.4f, 0.25f,
     3, 0, 0, 0, 0, 0, 0, 0, 0, 0, {0, 0, -1, 0}, {{0}, {0}, {15, 14}, {11, 14, 10}},
     {{{"hard kick", "kick", "punch"}, {"fm kick"}, {"click kick"}, {"sub"}},
      {{"clap", "big clap", "snare"}, {"crisp"}, {"rim"}, {"snap"}},
      {{"hat", "fm hat"}, {"open hat"}, {"metal"}, {"shaker"}},
      {{"cowbell", "conga"}, {"clave"}, {"bongo"}, {"blip"}}},
     {{-2, 1}, {0, 2}, {0, 2}, {-3, 3}}, {{-1, 2}, {-2, 1}, {-3, 0}, {-1, 1}}, {1, 3},
     0.06f, {2, 3}, {0, 0, 1, 1}, 0, 0, 0},
};
const int NSTYLES = (int)(sizeof STYLES / sizeof STYLES[0]);
const char *style_name(int i) { return STYLES[i < 0 ? 0 : i >= NSTYLES ? NSTYLES - 1 : i].name; }

static const int8_t SCALE[8] = {0, 3, 5, 7, 10, 12, -2, -5};      /* minor pentatonic */
static const int8_t LADDER[8] = {-5, -2, 0, 3, 5, 7, 10, 12};    /* the same notes in order */

static int rnd(int lo, int hi) { return pl_rng_range(&RNG, lo, hi); }
static float rndf(void) { return pl_rng_unit(&RNG); }

static int count8(const int8_t *a, int cap)
{
    int n = 0;
    while (n < cap && a[n]) n++;
    return n;
}

/* hard edits: the same holes in every track of a roll, made once per roll of everything */
static int8_t cut_at[2], cut_len[2], ncuts = -1;
void rnd_new_cuts(void) { ncuts = -1; }

static void euclid_plan(int role, int d, int *hits, int *rot)      /* role 0..3 */
{
    if (role == 0) { *hits = 2 + d / 2; *rot = 0; }
    else if (role == 1) { *hits = 1 + d / 3; *rot = 4; }
    else if (role == 2) { *hits = 4 + d; *rot = rnd(0, 1) * 2; }
    else { *hits = 1 + d / 2; *rot = rnd(0, STEPS - 1); }
}

static int find_factory(const char *name)
{
    int n;
    for (n = 0; n < LAB_NF; n++)
        if (pl_streq(lab_f(n).name, name)) return n;
    return -1;
}
static int find_synth(const char *name)          /* a synth preset by name ("bell" is also a drum) */
{
    int n;
    for (n = 0; n < LAB_NF; n++)
        if (lab_f(n).fam == 'T' && pl_streq(lab_f(n).name, name)) return n;
    return find_factory(name);
}

/* ------------------------------------------------------------ synth lines (2.2)
 * B gets a bass, S chords or stabs, M a melody; D's parts are the drums (see roll_drum). Each style has a few
 * recipes a producer would reach for: a part (what the line does in the groove), a preset, how it is voiced, and
 * the scale. The line is written against the kick on D-K, and the gates fit the gaps at the tempo. One key per
 * pattern (every slot's TUNE) and one scale (the bass recipe's), so a roll of one track still fits the others. */
enum { R_OFFBASS, R_KICKBASS, R_ACID, R_STAB, R_LEAD, R_ARP, R_PAD, R_REESE, R_EUCLID, R_SKANK, R_ROLL, R_SKIP };
enum { SC_MINOR, SC_DORIAN, SC_PHRYG, SC_PENT, SC_HMINOR, SC_MAJOR, SC_LYDIAN, SC_MIXO, SC_MAJPENT };
static const int8_t SCALES[9][7] = {
    {0, 2, 3, 5, 7, 8, 10}, {0, 2, 3, 5, 7, 9, 10}, {0, 1, 3, 5, 7, 8, 10}, {0, 3, 5, 7, 10, 12, 15}, {0, 2, 3, 5, 7, 8, 11},
    {0, 2, 4, 5, 7, 9, 11}, {0, 2, 4, 6, 7, 9, 11}, {0, 2, 4, 5, 7, 9, 10}, {0, 2, 4, 7, 9, 12, 14},
};
typedef struct {
    uint8_t role, scale;
    const char *preset;
    int8_t root[2];                      /* the key, semitones from the preset's C */
    int8_t oct;                          /* the line an octave up (12) or down */
    float cut[2], col[2], dec[2], drive, glide;   /* cutoff and decay as factors, colour as values, glide (-1: the preset's) */
    float legato;                        /* the gate: 0.6 short .. 2 tied into the next note */
    uint8_t weight;
} srecipe_t;
typedef struct { const char *style; float p; srecipe_t r[4]; } sstyle_t;

static const sstyle_t SSTYLES[] = {
    {"four", 0.45f, {
        {R_OFFBASS, SC_MINOR, "rubber", {-3, 5}, 0, {0.8f, 1.2f}, {0.22f, 0.4f}, {0.7f, 0.9f}, 0, -1, 0.7f, 4},
        {R_OFFBASS, SC_DORIAN, "fm bass", {-3, 5}, 0, {0.9f, 1.3f}, {0.38f, 0.55f}, {0.8f, 1}, 0, -1, 0.7f, 2},
        {R_STAB, SC_DORIAN, "stab", {-2, 5}, 0, {0.8f, 1.3f}, {0.45f, 0.65f}, {0.8f, 1.1f}, 0, -1, 0.7f, 3},
        {R_ACID, SC_PENT, "acid", {-2, 5}, 0, {0.8f, 1.2f}, {0.05f, 0.2f}, {0.9f, 1.1f}, 0, -1, 1, 3}}},
    {"break", 0.4f, {
        {R_KICKBASS, SC_MINOR, "rubber", {-3, 5}, 0, {0.8f, 1.2f}, {0.25f, 0.4f}, {0.9f, 1.2f}, 0.1f, -1, 1.1f, 4},
        {R_STAB, SC_DORIAN, "e.piano", {-5, 2}, 0, {0.9f, 1.2f}, {0.25f, 0.38f}, {0.7f, 1}, 0, -1, 0.8f, 3},
        {R_ACID, SC_PENT, "acid", {-2, 5}, 0, {0.8f, 1.2f}, {0.05f, 0.2f}, {0.9f, 1.1f}, 0, -1, 1, 2}}},
    {"euclid", 0.45f, {
        {R_EUCLID, SC_PENT, "bell", {-5, 2}, 0, {0.8f, 1}, {0.75f, 0.95f}, {0.5f, 0.8f}, 0, -1, 1.3f, 3},
        {R_EUCLID, SC_DORIAN, "e.piano", {-5, 2}, 0, {0.9f, 1.2f}, {0.25f, 0.4f}, {0.6f, 0.9f}, 0, -1, 1, 3},
        {R_EUCLID, SC_PENT, "fm bass", {-3, 5}, 0, {0.8f, 1.2f}, {0.4f, 0.55f}, {0.8f, 1}, 0, -1, 0.9f, 2}}},
    {"electro", 0.5f, {
        {R_ACID, SC_PENT, "acid", {-2, 5}, 0, {0.8f, 1.2f}, {0.0f, 0.15f}, {0.9f, 1.1f}, 0.05f, -1, 1, 3},
        {R_KICKBASS, SC_PHRYG, "fm bass", {-3, 5}, 0, {1, 1.4f}, {0.45f, 0.6f}, {0.7f, 0.9f}, 0, -1, 0.7f, 3},
        {R_LEAD, SC_PHRYG, "sync", {-5, 2}, 0, {0.9f, 1.2f}, {0.75f, 0.95f}, {0.6f, 0.9f}, 0, -1, 1, 2}}},
    {"hip hop", 0.45f, {
        {R_KICKBASS, SC_DORIAN, "rubber", {-3, 5}, 0, {0.6f, 0.9f}, {0.2f, 0.32f}, {1.6f, 2.2f}, 0, 0.05f, 1.6f, 3},
        {R_STAB, SC_DORIAN, "e.piano", {-5, 2}, 0, {0.7f, 1}, {0.22f, 0.36f}, {0.9f, 1.3f}, 0.05f, -1, 1.2f, 4},
        {R_LEAD, SC_MINOR, "bell", {-5, 0}, 0, {0.6f, 0.9f}, {0.6f, 0.85f}, {0.5f, 0.8f}, 0, -1, 1.2f, 2},
        {R_PAD, SC_DORIAN, "pad", {-3, 4}, 0, {0.6f, 0.9f}, {0.25f, 0.4f}, {0.8f, 1}, 0, -1, 2, 1}}},
    {"glitch", 0.45f, {
        {R_ARP, SC_PENT, "chip", {-5, 2}, 0, {0.5f, 0.9f}, {0.6f, 0.9f}, {0.6f, 1}, 0, -1, 0.6f, 3},
        {R_KICKBASS, SC_PHRYG, "grit", {-3, 5}, 0, {0.8f, 1.3f}, {0.85f, 1}, {0.6f, 0.9f}, 0, -1, 0.7f, 3},
        {R_EUCLID, SC_PHRYG, "bell", {-5, 2}, 0, {0.7f, 1}, {0.85f, 1}, {0.3f, 0.5f}, 0.1f, -1, 0.8f, 2}}},
    {"idm", 0.5f, {
        {R_EUCLID, SC_PENT, "bell", {-5, 2}, 0, {0.8f, 1}, {0.7f, 0.92f}, {0.5f, 0.9f}, 0, -1, 1.2f, 3},
        {R_ARP, SC_DORIAN, "chip", {-5, 2}, 0, {0.4f, 0.7f}, {0.15f, 0.4f}, {0.7f, 1}, 0, -1, 0.7f, 3},
        {R_KICKBASS, SC_DORIAN, "fm bass", {-3, 5}, 0, {0.9f, 1.3f}, {0.38f, 0.55f}, {0.8f, 1.1f}, 0, -1, 0.9f, 2},
        {R_ARP, SC_DORIAN, "e.piano", {-5, 2}, 0, {0.9f, 1.2f}, {0.25f, 0.4f}, {0.4f, 0.6f}, 0, -1, 0.9f, 2}}},
    {"trap", 0.45f, {
        {R_LEAD, SC_HMINOR, "bell", {-5, 2}, 0, {0.7f, 1}, {0.75f, 0.95f}, {0.6f, 0.9f}, 0, -1, 1.2f, 4},
        {R_PAD, SC_MINOR, "pad", {-3, 4}, 0, {0.6f, 0.9f}, {0.25f, 0.4f}, {0.9f, 1.1f}, 0, -1, 2, 2},
        {R_STAB, SC_HMINOR, "brass", {-3, 4}, 0, {0.7f, 1}, {0.55f, 0.7f}, {0.6f, 0.8f}, 0.1f, -1, 0.9f, 2}}},
    {"clicks", 0.4f, {
        {R_EUCLID, SC_PENT, "chip", {-5, 2}, 0, {0.6f, 1}, {0.55f, 0.85f}, {0.2f, 0.35f}, 0, -1, 0.5f, 3},
        {R_KICKBASS, SC_PHRYG, "grit", {-3, 5}, 0, {0.9f, 1.3f}, {0.8f, 1}, {0.3f, 0.5f}, 0, -1, 0.5f, 2},
        {R_LEAD, SC_PENT, "sync", {-5, 2}, 0, {1, 1.3f}, {0.85f, 1}, {0.2f, 0.35f}, 0, -1, 0.5f, 2}}},
    {"dnb", 0.5f, {
        {R_REESE, SC_MINOR, "reese", {-3, 5}, 0, {0.8f, 1.2f}, {0.45f, 0.6f}, {1, 1.3f}, 0.1f, -1, 1.6f, 4},
        {R_PAD, SC_DORIAN, "pad", {-3, 4}, 0, {0.7f, 1}, {0.25f, 0.4f}, {0.9f, 1.1f}, 0, -1, 2, 2},
        {R_STAB, SC_DORIAN, "e.piano", {-5, 2}, 0, {0.9f, 1.2f}, {0.25f, 0.38f}, {0.7f, 1}, 0, -1, 0.9f, 2},
        {R_SKIP, SC_MINOR, "fm bass", {-3, 5}, 0, {0.8f, 1.1f}, {0.35f, 0.5f}, {0.9f, 1.2f}, 0, -1, 1.2f, 2}}},
    {"dub", 0.55f, {
        {R_KICKBASS, SC_MINOR, "rubber", {-3, 5}, 0, {0.5f, 0.7f}, {0.15f, 0.25f}, {1.6f, 2.2f}, 0, 0.03f, 1.6f, 4},
        {R_SKANK, SC_MINOR, "stab", {-2, 5}, 0, {0.6f, 0.9f}, {0.5f, 0.65f}, {0.5f, 0.7f}, 0, -1, 0.6f, 3},
        {R_SKANK, SC_DORIAN, "e.piano", {-5, 2}, 0, {0.8f, 1.1f}, {0.25f, 0.35f}, {0.5f, 0.7f}, 0, -1, 0.6f, 2}}},
    {"garage", 0.5f, {
        {R_SKIP, SC_DORIAN, "fm bass", {-3, 5}, 0, {0.8f, 1.1f}, {0.4f, 0.55f}, {0.9f, 1.2f}, 0, -1, 1, 3},
        {R_STAB, SC_DORIAN, "stab", {-2, 5}, 0, {0.8f, 1.2f}, {0.45f, 0.6f}, {0.7f, 1}, 0, -1, 0.7f, 3},
        {R_STAB, SC_DORIAN, "e.piano", {-5, 2}, 0, {0.9f, 1.2f}, {0.25f, 0.38f}, {0.7f, 1}, 0, -1, 0.8f, 3}}},
    {"footwork", 0.45f, {
        {R_KICKBASS, SC_MINOR, "rubber", {-3, 5}, 0, {0.6f, 0.9f}, {0.2f, 0.32f}, {1.4f, 2}, 0.1f, 0.04f, 1.5f, 3},
        {R_STAB, SC_MINOR, "stab", {-2, 5}, 0, {0.8f, 1.2f}, {0.5f, 0.65f}, {0.5f, 0.7f}, 0, -1, 0.6f, 3},
        {R_PAD, SC_DORIAN, "pad", {-3, 4}, 0, {0.7f, 1}, {0.25f, 0.4f}, {0.8f, 1}, 0, -1, 2, 2}}},
    {"ambient", 0.6f, {
        {R_PAD, SC_DORIAN, "pad", {-3, 4}, 0, {0.6f, 1}, {0.25f, 0.45f}, {1, 1.3f}, 0, -1, 2, 4},
        {R_EUCLID, SC_PENT, "bell", {-5, 2}, 0, {0.6f, 0.9f}, {0.6f, 0.85f}, {1, 1.4f}, 0, -1, 1.6f, 3},
        {R_LEAD, SC_DORIAN, "e.piano", {-5, 2}, 0, {0.7f, 1}, {0.2f, 0.32f}, {1.2f, 1.6f}, 0, -1, 1.8f, 3}}},
    {"techno", 0.5f, {                           /* rolling sixteenths under the kick, Detroit chord stabs, a 303, a hypnotic riff */
        {R_ROLL, SC_PHRYG, "fm bass", {-3, 5}, 0, {0.7f, 1.1f}, {0.3f, 0.5f}, {0.5f, 0.8f}, 0.1f, -1, 0.8f, 4},
        {R_ACID, SC_PHRYG, "acid", {-2, 5}, 0, {0.8f, 1.2f}, {0.05f, 0.2f}, {0.9f, 1.1f}, 0.05f, -1, 1, 2},
        {R_STAB, SC_MINOR, "stab", {-2, 5}, 0, {0.7f, 1.2f}, {0.5f, 0.7f}, {0.4f, 0.7f}, 0.1f, -1, 0.5f, 3},
        {R_LEAD, SC_PHRYG, "sync", {-5, 2}, 0, {0.8f, 1.2f}, {0.55f, 0.8f}, {0.3f, 0.6f}, 0, -1, 0.8f, 2}}},
};
#define NSSTYLES ((int)(sizeof SSTYLES / sizeof SSTYLES[0]))

static const sstyle_t *sstyle(void)
{
    const char *nm = style_name(SET.rnd_style % NSTYLES);
    int k;
    for (k = 0; k < NSSTYLES; k++) if (pl_streq(SSTYLES[k].style, nm)) return &SSTYLES[k];
    return 0;
}
static int nrecipes(const sstyle_t *ss) { int n = 0; while (n < 4 && ss->r[n].preset) n++; return n; }
static float rlerp(const float *r) { return r[0] + (r[1] - r[0]) * rndf(); }

/* the three synth tracks: what a recipe does decides whose it is */
static int part_of(int role)
{
    return role == R_OFFBASS || role == R_KICKBASS || role == R_REESE || role == R_ACID || role == R_ROLL || role == R_SKIP ? 0
         : role == R_STAB || role == R_SKANK || role == R_PAD ? 1 : 2;
}
static const srecipe_t PLAIN[3] = {              /* (a style without one for that track) */
    {R_KICKBASS, SC_MINOR, "rubber", {-3, 5}, 0, {0.8f, 1.2f}, {0.25f, 0.4f}, {0.9f, 1.2f}, 0.1f, -1, 1.1f, 1},
    {R_STAB, SC_MINOR, "stab", {-2, 5}, 0, {0.8f, 1.2f}, {0.45f, 0.65f}, {0.8f, 1.1f}, 0, -1, 0.7f, 1},
    {R_LEAD, SC_MINOR, "bell", {-5, 2}, 0, {0.7f, 1}, {0.7f, 0.9f}, {0.6f, 0.9f}, 0, -1, 1.2f, 1},
};
static const srecipe_t *syn_rec[3];              /* each track's recipe of the last roll (a roll of one keeps it) */
static uint8_t syn_sc PL_POOL;                   /* the pattern's scale */

static const srecipe_t *syn_pick(int t)
{
    const sstyle_t *ss = sstyle();
    int n = ss ? nrecipes(ss) : 0, k, tot = 0, pick;
    for (k = 0; k < n; k++) if (part_of(ss->r[k].role) == t) tot += ss->r[k].weight;
    if (!tot) return &PLAIN[t];
    pick = rnd(0, tot - 1);
    for (k = 0; k < n; k++) {
        if (part_of(ss->r[k].role) != t) continue;
        if (pick < ss->r[k].weight) return &ss->r[k];
        pick -= ss->r[k].weight;
    }
    return &PLAIN[t];
}

/* track t's four sounds: the recipe's synth, a brighter take (the morph target), another one and a darker take */
static void syn_kit(int t, int key)
{
    const srecipe_t *r = syn_rec[t] = syn_pick(t), *other = syn_pick(t);
    int f = find_synth(r->preset), f2 = find_synth(other->preset), slot;
    sound_t a, b;
    float *p;
    if (f < 0) return;
    if (t == 0) syn_sc = r->scale;
    a = lab_factory(f);
    p = a.p;
    p[8] = pl_clampf(p[8] * rlerp(r->cut), 40.0f, 16000.0f);
    p[5] = pl_clampf(rlerp(r->col), 0.0f, 1.0f);
    p[3] = pl_clampf(p[3] * rlerp(r->dec), 0.02f, 8.0f);
    p[14] = pl_clampf(p[14] + r->drive, 0.0f, 1.0f);
    if (r->glide >= 0.0f) p[11] = r->glide;
    for (slot = 0; slot < 4; slot++) {
        b = slot == 2 && f2 >= 0 ? lab_factory(f2) : a;
        if (slot == 1) {                         /* open, a little more colour and bite */
            b.p[8] = pl_clampf(p[8] * 2.2f, 40.0f, 16000.0f);
            b.p[5] = pl_clampf(p[5] + 0.15f, 0.0f, 1.0f);
            b.p[14] = pl_clampf(p[14] + 0.15f, 0.0f, 1.0f);
            b.p[10] = pl_clampf(b.p[10] + 0.5f, -4.0f, 6.0f);
        } else if (slot == 3) {                  /* darker */
            b.p[8] = pl_clampf(p[8] * 0.5f, 40.0f, 16000.0f);
        }
        KIT(t, slot) = b;
        SHAPE(t, slot).tune = (int8_t)key;
        SHAPE(t, slot).dec = 0;
        SHAPE(t, slot).tone = 0;
        SHAPE(t, slot).to = (int8_t)(slot ^ 1);
    }
}

/* a scale degree (any, also below 0 and past the octave) to semitones */
static int deg(int scale, int d)
{
    int n = scale == SC_PENT || scale == SC_MAJPENT ? 5 : 7, o = 0;
    while (d < 0) { d += n; o -= 12; }
    while (d >= n) { d -= n; o += 12; }
    return SCALES[scale][d] + o;
}

/* how long a sound rings at len 6 (s), and how much faster than len's 1.3 a step its time grows */
static float sound_decay(const float *p, float *grow)
{
    *grow = 1.0f;
    if (lab_lxr(p)) return env_s(lxr_get(p, lxr_decay_param(lxr_kind(p))));
    if (lab_engine(p)) {                          /* len moves its DECAY knob, 16 an octave of len's factor */
        *grow = 16.0f * 9.64f / 127.0f;
        return env_s(pl_clampi((int)p[3], 0, 127));
    }
    return pl_maxf(p[3], 0.001f);                 /* classic and synth: seconds */
}

/* the gate: the note rings for about legato x the gap to the next one (a synth's decay is its T60, heard to
 * about a third of it); len 1..12 is the decay x 1.3^(len - 6) */
static int8_t fit_gate(const float *p, int gap, float legato)
{
    float step_sec = 15.0f / (float)S.bpm, grow, x;
    if (legato < 1.0f && gap > 2) gap = 2;         /* short parts stay short however far the next note is */
    if (lab_engine(p) && lab_model(p) == HORT_ACID)    /* ACID: len is its GATE (64 = one step), not the decay */
        x = (float)gap * legato * 64.0f / pl_maxf(p[9], 1.0f);
    else {
        const float d = sound_decay(p, &grow);
        x = pl_powf((float)gap * step_sec * legato * 2.5f / d, 1.0f / grow);
    }
    return (int8_t)pl_clampi(6 + (int)pl_floorf(pl_log2f(x) / pl_log2f(1.3f) + 0.5f), 1, 12);
}

/* a drum or a perc on a synth track: it keeps its own length, shorter if need be, never stretched */
static void drum_gates(int t)
{
    track_t *tr = &S.pat[Q.cur_slot].t[t];
    const int role = lab_role(&KIT(t, 0));
    int s;
    if (role < 0 || role > ROLE_PERC) return;
    for (s = 0; s < STEPS; s++) if (tr->s0[s].len > 6) tr->s0[s].len = 6;
}

static int syn_voff;                             /* the part's place in the mix: basses under the kick, bells up */
static int gen_page;                             /* a long track: the page being made */
static void syn_put(track_t *tr, int s, int pit, int vol, int acc)
{
    step_t x = step_default(0);
    x.pit = (int8_t)pl_clampi(pit, -24, 24);
    x.vol = (int8_t)pl_clampi(vol + syn_voff, 1, 8);
    x.bnd = (int8_t)(acc ? rnd(6, 8) : rnd(2, 4));  /* a synth's bend: how far the note opens the filter */
    x.bln = (int8_t)(acc ? rnd(5, 6) : rnd(5, 7));
    tr->s0[s] = x;
}

static int groove_line(track_t *tr, const srecipe_t *r);
static void syn_line(track_t *tr, int t, const srecipe_t *r)
{
    int sc = r->scale, s, len = STEPS, dens = SET.rnd_density, o = r->oct;
    for (s = 0; s < STEPS; s++) tr->s0[s].on = 0;
    syn_voff = r->role == R_OFFBASS || r->role == R_KICKBASS || r->role == R_REESE || r->role == R_ACID || r->role == R_ROLL || r->role == R_SKIP ? -1
             : pl_streq(r->preset, "chip") || pl_streq(r->preset, "e.piano") || pl_streq(r->preset, "bell") ? 1 : 0;
    switch (r->role) {
    case R_EUCLID: {                                  /* hits spread evenly, a pentatonic walk */
        static const int8_t LENS[4] = {16, 16, 12, 10};
        int hits, rot, d = 0;
        len = LENS[rnd(0, 3)];
        hits = pl_clampi(3 + dens / 2 + rnd(-1, 1), 2, len - 2);
        rot = rnd(0, len - 1);
        for (s = 0; s < len; s++) if ((((s - rot) % len + len) % len * hits) % len < hits) {
            syn_put(tr, s, o + deg(sc, d), d == 0 ? 7 : 5, d == 0);
            d = pl_clampi(d + rnd(-2, 2) + (d < 0 ? 1 : d > 4 ? -1 : 0), -1, 5);   /* a walk that leans home */
        }
        break;
    }
    default: len = groove_line(tr, r); break;
    }
    tr->len = (uint8_t)len;
    {   /* the gates: each note rings into the gap to the next */
        int hit[STEPS], nh = 0, h;
        for (s = 0; s < len; s++) if (tr->s0[s].on) hit[nh++] = s;
        for (h = 0; h < nh; h++) {
            int gap = h < nh - 1 ? hit[h + 1] - hit[h] : hit[0] + len - hit[h];
            tr->s0[hit[h]].len = fit_gate(KIT(t, 0).p, gap, r->legato);
            if (tr->s0[hit[h]].vol <= 3 && tr->s0[hit[h]].len > 3) tr->s0[hit[h]].len = 3;      /* a ghost is short */
        }
    }
}


/* ------------------------------------------------------------ the tonal styles (2.2): MELODY, MINIMAL, DRONE
 * Four synths, no drums. One key and one mode for the pattern (every slot's TUNE), a chord for each half bar.
 * MELODY   a soft bass, chords, a small singing tune called and answered, a few sparkles above it.
 * MINIMAL  after Steve Reich's phase pieces: a short cell of marimba-like notes on S, the same cell a step
 *          longer on H, so the two drift apart and meet again; a pulse below, a second cell in an odd length.
 * DRONE    few and very long notes: a root, a fifth, colours above, on slow tracks (a quarter note a step) of
 *          different lengths, so the chord turns slowly. Long attacks, long tails, glide.
 * A roll of everything picks the key, the mode, the chords (and MINIMAL's cell); a roll of one track keeps them,
 * so the new line still fits the others. */
enum { TS_NONE, TS_MELODY, TS_MINIMAL, TS_DRONE };
static int tonal(void)
{
    const char *nm = style_name(SET.rnd_style % NSTYLES);
    return pl_streq(nm, "melody") ? TS_MELODY : pl_streq(nm, "minimal") ? TS_MINIMAL : pl_streq(nm, "drone") ? TS_DRONE : TS_NONE;
}
static int8_t t_sc PL_POOL, t_ch[4] PL_POOL, t_cell[16] PL_POOL, t_clen PL_POOL, t_all PL_POOL, t_have PL_POOL;

static int nearest_tone(int sc, int chord, int d)    /* the chord tone (a degree) nearest to degree d */
{
    int best = chord, j, o;
    for (o = -1; o <= 2; o++)
        for (j = 0; j < 3; j++) {
            int c = chord + 2 * j + o * (sc == SC_MAJPENT || sc == SC_PENT ? 5 : 7);
            if (pl_absf((float)(c - d)) < pl_absf((float)(best - d))) best = c;
        }
    return best;
}

static void t_harmony(int fresh)                    /* the mode, the two chords, the cell */
{
    /* IDM: a dark mode over a pedal, four chords a bar each, moving little (i - VI, i - iv - i - v, phrygian II) */
    static const int8_t IDM_SC[6] = {SC_DORIAN, SC_MINOR, SC_PHRYG, SC_LYDIAN, SC_HMINOR, SC_DORIAN};
    static const int8_t IDM_CH[6][4] = {{0, 0, 5, 5}, {0, 3, 0, 4}, {0, 6, 5, 6}, {0, 1, 0, 6}, {0, 5, 3, 6}, {0, 2, 5, 4}};
    static const int8_t MIN_SC[5] = {SC_MAJPENT, SC_DORIAN, SC_MAJOR, SC_MIXO, SC_LYDIAN};
    static const int8_t DRN_SC[4] = {SC_DORIAN, SC_LYDIAN, SC_MINOR, SC_MIXO};
    static const int8_t PROG[8][2] = {{0, 4}, {0, 3}, {5, 3}, {0, 5}, {3, 0}, {0, 1}, {5, 4}, {3, 4}};
    int k = tonal(), i, prev = -1;
    if (!fresh && t_have) return;
    t_have = 1;
    if (k == TS_MELODY) {
        int j;
        const int8_t *pg = IDM_CH[rnd(0, 5)];
        t_sc = IDM_SC[rnd(0, 5)];
        if (t_sc == SC_PHRYG && rnd(0, 1)) pg = IDM_CH[3];
        for (j = 0; j < 4; j++) t_ch[j] = pg[j];
        return;
    }
    t_sc = k == TS_MINIMAL ? MIN_SC[rnd(0, 4)] : DRN_SC[rnd(0, 3)];
    i = rnd(0, 7);
    t_ch[0] = PROG[i][0]; t_ch[1] = PROG[i][1];
    if (t_sc == SC_MAJPENT) { t_ch[0] = 0; t_ch[1] = rnd(0, 1) ? 3 : 1; }
    {   /* the cell: 8 to 12 steps of four or five notes of the mode, rarely the same twice, a rest or two */
        static const int8_t CL[4] = {12, 12, 10, 8};
        int set[5], n = 5, j;
        t_clen = CL[rnd(0, 3)];
        set[0] = 0;
        for (j = 1; j < n; j++) set[j] = rnd(1, 6) + (rnd(0, 3) == 0 ? 7 : 0);
        for (j = 0; j < t_clen; j++) {
            int d;
            if (j && rnd(0, 5) == 0) { t_cell[j] = -99; continue; }
            do d = set[rnd(0, n - 1)]; while (d == prev && rnd(0, 3));
            t_cell[j] = (int8_t)d; prev = d;
        }
    }
}

/* a style's sound for track t: the preset, then its take for the morph (slot 2), another preset (3) and a
 * darker take (4). The key is every slot's TUNE. */
static void t_voice(int t, const char *const *pre, int npre, float cut, float dec, float atk, float col, float glide,
                    float noise, int key)
{
    int a = rnd(0, npre - 1), b = npre > 1 ? (a + rnd(1, npre - 1)) % npre : a, slot;
    for (slot = 0; slot < 4; slot++) {
        int f = find_synth(pre[slot == 2 ? b : a]);
        sound_t x;
        float *p;
        if (f < 0) continue;
        x = lab_factory(f);
        p = x.p;
        p[8] = pl_clampf(p[8] * cut, 40.0f, 16000.0f);
        p[3] = pl_clampf(p[3] * dec, 0.02f, 8.0f);
        if (atk >= 0.0f) p[2] = atk;
        if (col >= 0.0f) p[5] = col;
        if (glide >= 0.0f) p[11] = glide;
        if (noise >= 0.0f) p[13] = noise;
        if (slot == 1) {                                 /* the morph take: open, a little more colour */
            p[8] = pl_clampf(p[8] * 2.2f, 40.0f, 16000.0f);
            p[5] = pl_clampf(p[5] + 0.2f, 0.0f, 1.0f);
            p[10] = pl_clampf(p[10] + 0.5f, -4.0f, 6.0f);
        } else if (slot == 3) {                          /* darker, rounder */
            p[8] = pl_clampf(p[8] * 0.5f, 40.0f, 16000.0f);
            p[5] = pl_clampf(p[5] - 0.15f, 0.0f, 1.0f);
        }
        KIT(t, slot) = x;
        SHAPE(t, slot).tune = (int8_t)key;
        SHAPE(t, slot).dec = 0;
        SHAPE(t, slot).tone = 0;
        SHAPE(t, slot).to = (int8_t)(slot ^ 1);
    }
}

static void t_kit(int t, int key)
{
    static const char *const MB[3] = {"acid", "fm bass", "reese"}, *const MH[3] = {"pad", "sync", "brass"},
                      *const MM[4] = {"bell", "sync", "e.piano", "stab"}, *const MS[3] = {"bell", "e.piano", "pad"};
    static const char *const NB[2] = {"stab", "fm bass"}, *const NC[3] = {"e.piano", "bell", "chip"},
                      *const NP[2] = {"bell", "chip"};
    static const char *const DB[2] = {"reese", "pad"}, *const DM[2] = {"pad", "sync"},
                      *const DH[3] = {"pad", "sync", "brass"}, *const DP[2] = {"bell", "e.piano"};
    switch (tonal()) {
    case TS_MELODY:
        /* IDM: an acid / FM / reese bass, a slow pad, a bright arp with glide, a sad line above */
        /* no glide anywhere: the notes stay clear */
        if (t == 0) t_voice(t, MB, 3, 0.8f, 0.8f, -1, -1, 0.0f, -1, key);
        else if (t == 1) t_voice(t, MH, 3, 0.45f, 3.0f, 0.4f + rndf() * 0.5f, -1, 0.0f, 0.05f, key);
        else if (t == 2) t_voice(t, MM, 4, 0.9f, 0.5f + rndf() * 0.3f, -1, -1, 0.0f, -1, key);
        else t_voice(t, MS, 3, 0.6f, 1.6f, 0.05f, -1, 0.0f, -1, key);
        break;
    case TS_MINIMAL:                                     /* short and woody: marimba, vibraphone, a soft pulse */
        if (t == 0) t_voice(t, NB, 2, 0.6f, 0.5f, -1, -1, -1, -1, key);
        else if (t == 3) t_voice(t, NP, 2, 0.8f, 0.35f, -1, 0.1f, -1, -1, key);
        else t_voice(t, NC, 3, 0.9f, 0.35f + rndf() * 0.15f, -1, -1, -1, -1, key);
        break;
    default:                                             /* DRONE: slow in, long out, sliding */
        if (t == 0) t_voice(t, DB, 2, 0.45f, 8.0f, 1.2f + rndf(), -1, 0.6f, 0.06f, key);
        else if (t == 1) t_voice(t, DM, 2, 0.5f, 8.0f, 1.5f + rndf(), -1, 0.8f, 0.08f, key);
        else if (t == 2) t_voice(t, DH, 3, 0.4f, 8.0f, 2.0f, -1, 1.0f, 0.12f, key);
        else t_voice(t, DP, 2, 0.6f, 8.0f, 0.3f, 0.2f, -1, 0.05f, key);
        break;
    }
    if (t == 0 && tonal() != TS_DRONE) {             /* the bass sits under the tune */
        int k;
        for (k = 0; k < 4; k++) KIT(0, k).p[17] *= 0.7f;
    }
}

static void tput(track_t *tr, int t, int s, int pit, int vol, int pan)
{
    step_t x = step_default(t);
    x.pit = (int8_t)pl_clampi(pit, PIT_LO, PIT_HI);
    x.vol = (int8_t)pl_clampi(vol, 1, 8);
    x.bnd = (int8_t)rnd(1, 3);                       /* soft: the filter opens only a little */
    x.bln = (int8_t)rnd(5, 7);
    x.pan = (int8_t)pan;
    tr->s0[s] = x;
}

static int together(const step_t *a, const step_t *b)   /* is there a pass on which both sound? */
{
    int k;
    for (k = 0; k < 12; k++) if (sub_plays(a, k) && sub_plays(b, k)) return 1;
    return 0;
}

static void t_gates(track_t *tr, int t, float legato)
{
    int hit[STEPS], nh = 0, h, s, len = tr->len ? tr->len : STEPS, div = trk_div(tr);
    for (s = 0; s < len; s++) if (tr->s0[s].on) hit[nh++] = s;
    for (h = 0; h < nh; h++) {                       /* the next note heard after it (a loop's own notes: in that loop) */
        const step_t *a = &tr->s0[hit[h]];
        int gap = len, j;
        for (j = 1; j <= nh; j++) {
            const step_t *b = &tr->s0[hit[(h + j) % nh]];
            if (!together(a, b)) continue;
            gap = ((hit[(h + j) % nh] - hit[h]) % len + len) % len;
            if (!gap) gap = len;
            break;
        }
        tr->s0[hit[h]].len = fit_gate(KIT(t, 0).p, gap * div, legato);
    }
}

/* MELODY (2.2, IDM): after Aphex Twin, Orbital, Squarepusher. A pedal bass in sixteenths with octave jumps,
 * slides and the odd ratchet; a slow pad led through four chords over four bars; an arp of the mode's colours in
 * an odd length (12 .. 15 against the bass's 16: it turns against the beat, as Orbital's do); above it a sad,
 * slow line or a second arp in eighths. Some notes come only every other round. */
static int ctone(int sc, int c, int d, int dir)      /* the chord tone nearest to d, leaning in dir */
{
    int best = -99, j, o;
    for (o = -1; o <= 2; o++)
        for (j = 0; j < 3; j++) {
            int x = c + 2 * j + o * 7;
            if (dir && (x - d) * dir < 0) continue;
            if (best == -99 || pl_absf((float)(x - d)) < pl_absf((float)(best - d))) best = x;
        }
    return best == -99 ? nearest_tone(sc, c, d) : best;
}
static int pcl(int sc, int d) { return ((deg(sc, d) % 12) + 12) % 12; }
static int is_ct(int d, int c) { int r = ((d - c) % 7 + 7) % 7; return r == 0 || r == 2 || r == 4; }
static int mel_ok(int sc, int d, int c)              /* d sung over chord c: never a half step above one of its tones */
{
    int j;
    for (j = 0; j < 3; j++) if ((pcl(sc, d) - pcl(sc, c + 2 * j) + 12) % 12 == 1) return 0;
    return 1;
}
/* the tune's next note: near the contour's target, a chord tone on a beat (of chord a, and fitting b), steps
 * preferred, no three alike in a row */
static int mel_pick(int lo, int hi, float tg, int prev, int prev2, int a, int b, int strong)
{
    int d, best = lo;
    float bs = 1e9f;
    for (d = lo; d <= hi; d++) {
        float sc_ = pl_absf((float)d - tg);
        if (!mel_ok(t_sc, d, a) || !mel_ok(t_sc, d, b)) continue;
        if (strong && !is_ct(d, a)) continue;
        if (strong && !is_ct(d, b)) sc_ += 0.6f;
        if (prev != -99) {
            int st = d > prev ? d - prev : prev - d;
            if (st > 3) sc_ += (float)(st - 3) * 1.5f;   /* a leap of more than a fourth: rare */
            if (d == prev) sc_ += prev == prev2 ? 4.0f : 0.8f;
        }
        sc_ += rndf() * 0.9f;                        /* the composer's whim */
        if (sc_ < bs) { bs = sc_; best = d; }
    }
    return best;
}
/* ------------------------------------------------------------ grooves, chords and contours (2.4)
 * The synth lines of the drum styles are written the way a producer of the style would:
 *  - one chord for each beat of the bar, from the style's own progressions, chosen when everything is rolled and
 *    kept when one track is: B, S and M all follow it (the bass plays its roots and leans into the next one, the
 *    stabs voice-lead through its tones, the lead lands a chord tone on a beat)
 *  - the bass reads the drums: LOCK on the kick (hip hop, trap, breaks), OFF the off-beats (house), ROLL the
 *    sixteenths between the kicks (techno), SKIP the two-step's syncopations (garage, dnb)
 *  - rhythms are drawn from a weight for each sixteenth (the style's), not picked from a few fixed bars
 *  - the lead has a contour (arch, rise, fall, valley, hook) and a motif that is developed: repeated, sequenced,
 *    inverted or answered, ending on a root or a fifth
 *  - the small things of a sequencer: ghost notes (soft, sometimes), pickups, ratchets at the end of a bar,
 *    ping-pong stabs, notes that play most of the time */
typedef struct {
    const char *style;
    int8_t prog[4][4];                  /* four progressions: each beat's chord (its root's degree, 0 = i) */
    const char *stab, *lead;            /* a weight (0..9) per sixteenth of the stabs; per step of the lead's motif (8) */
    uint8_t rep;                        /* how often the lead's second half is the first again (of 8) */
} gfeel_t;
static const gfeel_t GFEEL[] = {
    {"four",     {{0, 0, 5, 3}, {0, 0, 6, 6}, {0, 0, 3, 3}, {0, 5, 3, 6}}, "0090006000900360", "91527143", 3},
    {"break",    {{0, 0, 3, 5}, {0, 0, 5, 6}, {0, 0, 0, 6}, {0, 3, 0, 4}}, "8020005003007020", "90304050", 2},
    {"euclid",   {{0, 0, 0, 0}, {0, 0, 3, 3}, {0, 2, 0, 4}, {0, 0, 5, 5}}, "9000500090005000", "92415231", 3},
    {"electro",  {{0, 0, 0, 0}, {0, 0, 3, 0}, {0, 0, 0, 1}, {0, 0, 5, 0}}, "9000009000900300", "93548354", 4},
    {"hip hop",  {{0, 0, 5, 5}, {0, 0, 3, 4}, {0, 5, 3, 6}, {0, 0, 6, 5}}, "8020005003007020", "90307020", 4},
    {"glitch",   {{0, 0, 1, 0}, {0, 0, 0, 5}, {0, 1, 0, 1}, {0, 0, 0, 0}}, "7050305040605050", "74365254", 1},
    {"idm",      {{0, 0, 5, 5}, {0, 3, 0, 4}, {0, 6, 5, 6}, {0, 1, 0, 6}}, "6040504060405040", "73545254", 1},
    {"trap",     {{0, 0, 5, 5}, {0, 0, 6, 5}, {0, 0, 3, 6}, {0, 5, 6, 4}}, "9000000500300000", "90030070", 5},
    {"clicks",   {{0, 0, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 6}, {0, 0, 5, 0}}, "7030507030507050", "73546354", 2},
    {"dnb",      {{0, 0, 5, 5}, {0, 0, 5, 6}, {0, 0, 3, 6}, {0, 0, 0, 5}}, "0040009000400900", "90503050", 3},
    {"dub",      {{0, 0, 0, 0}, {0, 0, 3, 3}, {0, 0, 5, 5}, {0, 0, 0, 3}}, "0000900000009000", "90204030", 5},
    {"garage",   {{0, 0, 5, 5}, {0, 3, 0, 6}, {0, 0, 3, 6}, {0, 5, 3, 4}}, "0090003009000509", "92516253", 3},
    {"footwork", {{0, 0, 5, 5}, {0, 0, 0, 5}, {0, 0, 3, 3}, {0, 0, 6, 6}}, "9000500090005000", "90405030", 3},
    {"ambient",  {{0, 0, 5, 5}, {0, 0, 3, 3}, {0, 5, 3, 6}, {0, 0, 0, 0}}, "9000000060000000", "90002000", 4},
    {"techno",   {{0, 0, 0, 0}, {0, 0, 0, 6}, {0, 0, 0, 1}, {0, 0, 5, 0}}, "0094006200940562", "90504030", 6},
};
static const gfeel_t *gfeel(void)
{
    const char *nm = style_name(SET.rnd_style % NSTYLES);
    unsigned k;
    for (k = 0; k < sizeof GFEEL / sizeof GFEEL[0]; k++) if (pl_streq(GFEEL[k].style, nm)) return &GFEEL[k];
    return &GFEEL[0];
}

static int8_t gch[4] PL_POOL;                    /* the chord of each beat */
static uint8_t gch_st PL_POOL, gch_new PL_POOL;  /* the style they are for; a roll of everything wants new ones */
static void gch_pick(const gfeel_t *f)
{
    const int me = SET.rnd_style % NSTYLES + 1;
    if (!gch_new && gch_st == me) return;
    pl_memcpy(gch, f->prog[rnd(0, 3)], 4);
    gch_st = (uint8_t)me; gch_new = 0;
}
/* the chord at step s (the answer page of a phrase starts on its second half) */
static int chord_at(int s) { return gch[((s >> 2) + (gen_page % 4 == 3 ? 2 : 0)) & 3]; }

static int sc7(int sc) { return sc == SC_PENT ? SC_MINOR : sc == SC_MAJPENT ? SC_MAJOR : sc; }
static int in_sc(int sc, int d)                  /* a pentatonic leaves two degrees of its seven out */
{
    const int r = ((d % 7) + 7) % 7;
    return sc == SC_PENT ? r != 1 && r != 5 : sc == SC_MAJPENT ? r != 3 && r != 6 : 1;
}
static int gp(int sc, int d) { return deg(sc7(sc), d); }        /* degree d (any) of the 7-note scale, in semitones */
static int broot(int c) { return c >= 4 ? c - 7 : c; }          /* a chord's root as a bass note: the high ones an octave down */

static void drum_mask(int lane, uint8_t *m)      /* which of the bar's sixteenths a drum plays (on the page being made) */
{
    const track_t *d = &S.pat[Q.cur_slot].t[lane];
    const int g = trk_len(d), base = gen_page % trk_npages(d) * STEPS;
    int s;
    for (s = 0; s < STEPS; s++) m[s] = (uint8_t)(base + s < g && trk_step(d, base + s)->on);
}

/* a rhythm of n steps from a weight (0..9) for each: 8 and 9 always play, the rest by chance, more at a higher
 * density. k: a drum's hits, which count kw/9 of their weight. At least `least` hits, the heaviest steps first. */
static int rgen(const char *w, const uint8_t *k, int kw, int n, uint8_t *out, int least)
{
    const float scale = 0.35f + (float)SET.rnd_density * 0.1f;
    int s, c = 0;
    for (s = 0; s < n; s++) {
        int x = w[s] - '0';
        if (k && k[s]) x = x * kw / 9;
        out[s] = (uint8_t)(x >= 8 || (x > 0 && rndf() < (float)x / 9.0f * scale));
        c += out[s];
    }
    while (c < least) {                          /* the heaviest step that is still free, a little shuffled */
        int best = -1, bx = -1;
        for (s = 0; s < n; s++) {
            int x = w[s] - '0';
            if (k && k[s]) x = x * kw / 9;
            x = x * 4 + rnd(0, 3);
            if (!out[s] && x > bx) { bx = x; best = s; }
        }
        if (best < 0 || bx < 4) break;
        out[best] = 1; c++;
    }
    if (!c) { out[0] = 1; c = 1; }
    return c;
}

/* a bass note on the beat's chord: its root, sometimes the octave or the fifth; the last note before a new
 * chord steps into its root from a degree away */
static int bass_pit(int sc, int s, int last, int octp)
{
    const int c = chord_at(s), cn = chord_at(s + 4), d = broot(c), x = rnd(0, 9);
    if (last && cn != c) return gp(sc, broot(cn) + (rnd(0, 1) ? -1 : 1));
    if (x < octp) return gp(sc, d) + 12;
    if (x < octp + 2) return gp(sc, d + 4);
    return gp(sc, d);
}

/* the bass's ghost notes and pickups are soft, the first note and the accents are not, and every hit knows its place */
static void ghost(track_t *tr, int s, int pit)
{
    syn_put(tr, s, pit, 2, 0);
    tr->s0[s].prob = (int8_t)rnd(55, 85);
}

/* the lead: a contour's height (in degrees) at note i of n */
static int shape_at(int shape, int i, int n, int amp)
{
    const int m = n > 1 ? n - 1 : 1;
    const int tri = 2 * i <= m ? 2 * i * amp / m : 2 * (m - i) * amp / m;
    switch (shape) {
    case 0: return tri;                          /* arch */
    case 1: return i * amp / m;                  /* rise */
    case 2: return amp - i * amp / m;            /* fall */
    case 3: return amp - tri;                    /* valley */
    default: return i == 0 ? 0 : amp - (i - 1) * amp / m;   /* hook: a leap, then down by steps */
    }
}

/* the next note: near the target, a chord tone on a beat, steps preferred, no three alike, never a half step above
 * a chord tone, and in the scale (a chord tone excepted) */
static int cn_pick(int sc, int lo, int hi, int tg, int prev, int prev2, int ca, int strong)
{
    int d, best = tg;
    float bs = 1e9f;
    for (d = lo; d <= hi; d++) {
        float x = pl_absf((float)(d - tg));
        if (!mel_ok(sc7(sc), d, ca)) x += 30.0f;
        if (!in_sc(sc, d)) x += 6.0f;
        if (strong && !is_ct(d, ca)) x += 40.0f;
        if (prev != -99) {
            const int st = d > prev ? d - prev : prev - d;
            if (st > 3) x += (float)(st - 3) * 1.5f;
            if (d == prev) x += prev == prev2 ? 4.0f : 0.8f;
        }
        x += rndf() * 0.9f;
        if (x < bs) { bs = x; best = d; }
    }
    return best;
}

static int lead_line(track_t *tr, const srecipe_t *r, const gfeel_t *f)
{
    const int sc = r->scale, o = r->oct;
    uint8_t h[8];
    int pos[8], dn[8], n = 0, i, s, tries = 8, shape = rnd(0, 4), amp = rnd(2, 4), base = rnd(0, 1) ? 0 : 2;
    int prev = -99, prev2 = -99, xf, sq, sum = 0, ch = 0;
    do n = rgen(f->lead, 0, 9, 8, h, 3); while (n > 6 && --tries);
    if (n > 6) { n = 0; for (s = 0; s < 8; s++) if (h[s] && n < 6) n++; else h[s] = 0; }
    if (rnd(0, 4) && !h[0]) { h[0] = 1; n++; }
    for (s = 0, i = 0; s < 8; s++) if (h[s]) pos[i++] = s;
    n = i;
    for (i = 0; i < n; i++) {                    /* the motif: its contour, a chord tone on each beat */
        const int tg = base + shape_at(shape, i, n, amp), at = pos[i];
        dn[i] = cn_pick(sc, -1, 9, tg, prev, prev2, chord_at(at), at % 4 == 0);
        prev2 = prev; prev = dn[i]; sum += dn[i];
        syn_put(tr, at, o + gp(sc, dn[i]), at == 0 ? 7 : at % 4 == 0 ? 6 : 5, i == 0 || dn[i] - base >= amp);
    }
    xf = rnd(0, 7) < f->rep ? 0 : rnd(1, 4);     /* the second half: again, a sequence, inverted, an answer falling home, or half of it */
    sq = rnd(0, 1) ? rnd(1, 2) : -rnd(1, 2);
    prev = prev2 = -99;
    for (i = 0; i < n; i++) {
        const int at = pos[i] + 8;
        int tg = dn[i];
        if (xf == 4 && i >= (n + 1) / 2) break;
        if (xf == 1) tg += sq;
        else if (xf == 2) tg = 2 * sum / n - dn[i];
        else if (xf == 3) tg = dn[i] - (i + 1) / 2;
        if (xf) { const int d = cn_pick(sc, -1, 9, tg, prev, prev2, chord_at(at), at % 4 == 0); tg = d; }
        else tg = cn_pick(sc, -1, 9, tg, -99, -99, chord_at(at), at % 4 == 0);
        prev2 = prev; prev = tg;
        syn_put(tr, at, o + gp(sc, tg), at % 4 == 0 ? 6 : 5, 0);
        if (xf == 0 && i && rnd(0, 2) == 0) tr->s0[at].prob = 85;     /* the repeat is not always the same */
        ch = at;
    }
    {                                             /* the end: home (the root, an octave off) or the fifth, nearest to where it was */
        const int c = chord_at(ch), cand[5] = {c - 7, c, c + 7, c - 3, c + 4};
        int k, bestd = c;
        float bs = 1e9f;
        for (k = 0; k < 5; k++) {
            const float x = pl_absf((float)(cand[k] - prev)) + (k >= 3 ? 1.5f : 0.0f);
            if (cand[k] >= -1 && cand[k] <= 9 && x < bs) { bs = x; bestd = cand[k]; }
        }
        tr->s0[ch].pit = (int8_t)pl_clampi(o + gp(sc, bestd), -24, 24);
    }
    return STEPS;
}

/* a stab or a skank: one chord tone at a time, each the nearest to the one before (the voices lead), the first a
 * root or a third, the last now and then the seventh; hits ping-pong across the stereo field */
static int stab_line(track_t *tr, const srecipe_t *r, const gfeel_t *f)
{
    const int sc = r->scale, o = r->oct;
    uint8_t h[STEPS], kk[STEPS];
    int s, nth = 0, prev = -99, lasts = -1, pp = rnd(0, 2) == 0;
    drum_mask(TRK_PERC, kk);
    if (r->role == R_SKANK) {
        const char *rh = rnd(0, 1) ? "0000100000001000" : "0010001000100010";
        for (s = 0; s < STEPS; s++) h[s] = rh[s] == '1';
    } else {
        int wsum = 0;
        for (s = 0; s < STEPS; s++) wsum += f->stab[s] - '0';
        rgen(f->stab, kk, 6, STEPS, h, wsum >= 28 ? 3 : 2);
    }
    for (s = 0; s < STEPS; s++) if (h[s]) {
        const int c = chord_at(s);
        int d = c, best = 1000, j, o2;
        for (o2 = -1; o2 <= 1; o2++)
            for (j = 0; j < 3; j++) {
                const int x = c + 2 * j + 7 * o2;
                const int dist = prev == -99 ? (j == 2 ? 1 : 0) : (int)pl_absf((float)(x - prev)) * 2 + (x == prev ? 9 : 0);
                const int sc_ = dist * 4 + rnd(0, 3) + (x < 0 || x > 8 ? 30 : 0);
                if (sc_ < best) { best = sc_; d = x; }
            }
        prev = d;
        syn_put(tr, s, o + gp(sc, d), s % 4 == 0 ? 7 : 6, s == 0 || rnd(0, 3) == 0);
        if (pp) tr->s0[s].pan = (int8_t)(nth & 1 ? 2 : -2);
        if (nth && rnd(0, 5) == 0) tr->s0[s].prob = 80;
        nth++; lasts = s;
    }
    if (lasts >= 12 && rnd(0, 2) == 0) tr->s0[lasts].pit = (int8_t)(o + gp(sc, chord_at(lasts) + 6));   /* a colour */
    return STEPS;
}

/* the acid line: a cell of eight steps with the accents and octave jumps of a 303, again with its last notes
 * changed and a step into the next chord; the 1 is always the root */
static int acid_line(track_t *tr, const srecipe_t *r)
{
    static const int8_t PENT_A[10] = {0, 0, 0, 0, 3, 5, 7, 10, 12, 12};
    const int sc = r->scale, o = r->oct;
    const float on = 0.45f + (float)SET.rnd_density * 0.05f;
    int cell[8], acc[8], s, k;
    for (s = 0; s < 8; s++) {
        int nn;
        if (s && rndf() > on) { cell[s] = -99; continue; }
        nn = sc == SC_PENT ? PENT_A[rnd(0, 9)] : gp(sc, rnd(-1, 4));
        if (nn <= 5 && rnd(0, 4) == 0) nn += 12;
        cell[s] = nn; acc[s] = rnd(0, 3) == 0;
    }
    cell[0] = 0; acc[0] = 1;
    for (k = 0; k < 2; k++)
        for (s = 0; s < 8; s++) {
            int nn = cell[s], a = acc[s];
            const int at = s + 8 * k;
            if (k && s >= 5 && rnd(0, 2) == 0) {       /* the answer: the last notes are others */
                nn = rndf() > on ? -99 : (sc == SC_PENT ? PENT_A[rnd(0, 9)] : gp(sc, rnd(-1, 4)));
                a = rnd(0, 2) == 0;
            }
            if (nn == -99) continue;
            if (chord_at(at) != 0) nn += gp(sc, broot(chord_at(at)));        /* the riff goes where the chord goes */
            syn_put(tr, at, o + nn, a ? 8 : rnd(0, 2) == 0 ? 6 : 5, a);
            if (!a && rnd(0, 7) == 0) tr->s0[at].prob = 85;
        }
    tr->s0[0].pit = (int8_t)o;
    return STEPS;
}

/* the bass of a drum style */
static int bass_line(track_t *tr, const srecipe_t *r)
{
    const int sc = r->scale, o = r->oct, dens = SET.rnd_density;
    uint8_t kk[STEPS], sn[STEPS], h[STEPS];
    int s, last = -1, any = 0;
    drum_mask(TRK_PERC, kk);
    drum_mask(TRK_PERC + 1, sn);
    for (s = 0; s < STEPS; s++) h[s] = 0;
    switch (r->role) {
    case R_OFFBASS:                              /* the house bass: the off-beat of every beat, the sixteenths around it now and then */
        rgen("0193019301930193", kk, 0, STEPS, h, 4);
        for (s = 0; s < STEPS; s++) if (h[s]) {
            syn_put(tr, s, o + bass_pit(sc, s, 0, 2), s % 4 == 2 ? (s == 14 ? 7 : 6) : 4, s % 4 == 2 && rnd(0, 5) == 0);
            last = s;
        }
        if (last >= 0 && last < 14 && rnd(0, 1)) { s = 14 + rnd(0, 1); syn_put(tr, s, o + bass_pit(sc, s, 1, 0), 5, 0); }
        break;
    case R_ROLL:                                 /* techno: three sixteenths between kicks, the "and" never missing; octave pops on the last */
        rgen("0596059605960596", kk, 0, STEPS, h, 4);
        if (rnd(0, 2) == 0) { const int q = rnd(1, 3); for (s = 4 * q; s < 4 * q + 4; s++) h[s] = 0; }   /* a beat of air */
        for (s = 0; s < STEPS; s++) if (h[s]) {
            syn_put(tr, s, o + bass_pit(sc, s, s % 4 == 3, s % 4 == 3 ? 4 : 1), s % 4 == 2 ? 6 : 4, s % 4 == 2 && rnd(0, 7) == 0);
            if (s % 4 != 2 && rnd(0, 3) == 0) tr->s0[s].prob = 80;
        }
        break;
    case R_SKIP:                                 /* the two-step: syncopated, the snare's beats left clear */
        rgen(pl_streq(style_name(SET.rnd_style % NSTYLES), "garage") ? "0090067080060506" : "9003004006008005", sn, 2, STEPS, h, 4);
        for (s = 0; s < STEPS; s++) if (h[s]) {
            syn_put(tr, s, o + bass_pit(sc, s, s >= 12 && s % 4 == 3, 2), s == 0 ? 7 : kk[s] ? 6 : 5, s == 0 || (s == 10 && rnd(0, 1)));
            if (s % 2 && rnd(0, 3) == 0) tr->s0[s].dly = -1;     /* an early pickup */
        }
        break;
    default: {                                   /* LOCK: on the kick, the step before it now and then, a ghost between; a turn at the end */
        for (s = 0; s < STEPS; s++) if (kk[s] && (s == 0 || rnd(0, 9) < 9)) {
            syn_put(tr, s, o + bass_pit(sc, s, s % 4 >= 2 && rnd(0, 1), s == 0 ? 0 : 1), s == 0 ? 7 : 6, s == 0);
            any = 1; last = s;
            if (s > 0 && !kk[s - 1] && rndf() < 0.1f + dens * 0.04f) syn_put(tr, s - 1, o + bass_pit(sc, s - 1, 1, 0), 4, 0);
        }
        if (!any) { syn_put(tr, 0, o + bass_pit(sc, 0, 0, 0), 7, 1); syn_put(tr, 10, o + bass_pit(sc, 10, 0, 1), 6, 0); last = 10; }
        if (last >= 8 && last < 15 && rnd(0, 1)) {                       /* a turn: into the next bar */
            s = last + 1 + rnd(0, 15 - last - 1);
            if (s < STEPS && !tr->s0[s].on) syn_put(tr, s, o + bass_pit(sc, s, 1, 0), 5, 0);
        }
        rgen("0020030002100302", kk, 0, STEPS, h, 0);                     /* syncopations in the gaps, by a rhythm of its own */
        for (s = 1; s < STEPS; s++) if (h[s] && !tr->s0[s].on && !kk[s]) syn_put(tr, s, o + bass_pit(sc, s, 0, 2), s % 4 == 2 ? 5 : 4, 0);
        for (s = 1; s < STEPS; s += 2) if (!tr->s0[s].on && !tr->s0[s - 1].on && !kk[s] && rndf() < 0.03f * dens) ghost(tr, s, o + bass_pit(sc, s, 0, 0));
        break;
    }
    }
    if (!tr->s0[0].on && r->role != R_OFFBASS && r->role != R_ROLL && r->role != R_SKIP) syn_put(tr, 0, o, 7, 1);
    return STEPS;
}

/* arps, pads and long basses on the chords */
static int chord_line(track_t *tr, const srecipe_t *r, const gfeel_t *f)
{
    const int sc = r->scale, o = r->oct;
    (void)f;
    if (r->role == R_REESE) {                    /* long notes that move with the chords, a step into the bar line */
        static const int8_t AT[4] = {6, 8, 10, 7};
        const int at = AT[rnd(0, 3)];
        syn_put(tr, 0, o + gp(sc, broot(chord_at(0))), 7, 0);
        { const int c2 = broot(chord_at(at)); syn_put(tr, at, o + (rnd(0, 1) ? gp(sc, c2 + 4) - 12 : gp(sc, c2)), 6, 0); }
        if (rnd(0, 1)) syn_put(tr, 14, o + gp(sc, broot(chord_at(0)) - 1), 5, 0);
        return STEPS;
    }
    if (r->role == R_PAD) {                      /* a chord tone held, the next one led from it */
        int d0 = chord_at(0) + (rnd(0, 2) ? 0 : 2), d1, best = 1000, j, o2;
        d1 = d0;
        syn_put(tr, 0, o + gp(sc, d0), 6, 0);
        if (rnd(0, 2)) {
            for (o2 = -1; o2 <= 0; o2++)
                for (j = 0; j < 3; j++) {
                    const int x = chord_at(8) + 2 * j + 7 * o2, sc_ = (int)pl_absf((float)(x - d0)) * 3 + rnd(0, 2) + (x == d0 ? 6 : 0);
                    if (sc_ < best) { best = sc_; d1 = x; }
                }
            syn_put(tr, 8, o + gp(sc, d1), 5, 0);
        }
        return STEPS;
    }
    {                                            /* R_ARP: the beat's chord, up or up and down, an odd length, a few rests */
        static const int8_t LENS[4] = {16, 12, 7, 5};
        static const int8_t TONES[6] = {0, 2, 4, 7, 9, 11};
        const int len = LENS[rnd(0, 3)], up = rnd(0, 1), every = rnd(0, 2) ? 1 : 2, nt = 4 + rnd(0, 2);
        int s, k;
        for (s = 0, k = 0; s < len; s += every, k++) {
            const int i = up ? k % nt : (k / (nt - 1)) % 2 ? nt - 1 - k % (nt - 1) : k % (nt - 1);
            if (s && rndf() < 0.15f) continue;
            syn_put(tr, s, o + gp(sc, chord_at(s) + TONES[i]), s == 0 ? 7 : 5, s == 0);
            if (pl_streq(r->preset, "chip") && rndf() < 0.1f) tr->s0[s].rat = 2;
        }
        return len;
    }
}

static int groove_line(track_t *tr, const srecipe_t *r)
{
    const gfeel_t *f = gfeel();
    gch_pick(f);
    switch (r->role) {
    case R_OFFBASS: case R_KICKBASS: case R_ROLL: case R_SKIP: return bass_line(tr, r);
    case R_ACID: return acid_line(tr, r);
    case R_STAB: case R_SKANK: return stab_line(tr, r, f);
    case R_LEAD: return lead_line(tr, r, f);
    default: return chord_line(tr, r, f);
    }
}

static void mput(track_t *tr, int t, int s, int d, int vol, int met, int mph, int lift)
{
    tput(tr, t, s, deg(t_sc, d) + lift, vol, 1);
    tr->s0[s].met = (int8_t)met; tr->s0[s].mph = (int8_t)mph;
    tr->s0[s].bnd = (int8_t)(vol >= 7 ? 4 : 2);
}

static void t_melody(track_t *tr, int t)
{
    int sc = t_sc, s, b;
    const int8_t *c = t_ch;
    switch (t) {
    case 0: {                                        /* the bass: the root, its octave, the fifth and seventh, sliding */
        static const char *const BR[6] = {"1001001000100100", "1000001010000010", "1000100100001000",
                                          "1001000000100010", "1000000010010000", "1000001000100100"};
        static const int8_t BX[6] = {0, 0, 0, 12, -2, 7 - 12};
        const char *br = BR[rnd(0, 5)];
        for (s = 0; s < STEPS; s++) if (br[s] == '1') {
            int d = s == 0 ? 0 : BX[rnd(0, 5)];
            tput(tr, t, s, d == -2 ? deg(sc, 6) - 12 : d, s % 4 == 0 ? 6 : 5, 0);
            tr->s0[s].bnd = (int8_t)rnd(2, 6);
            if (s && rnd(0, 15) == 0) tr->s0[s].rat = 2;
            if (s && rnd(0, 5) == 0) { tr->s0[s].met = 2; tr->s0[s].mph = (int8_t)rnd(0, 1); }
        }
        t_gates(tr, t, 0.9f);
        break;
    }
    case 1: {                                        /* the pad: one voice led through the four chords, slowly */
        int d = c[0] + 2 * rnd(1, 2);
        tr->div = 4;
        for (b = 0; b < 4; b++) { d = ctone(sc, c[b], d, 0); tput(tr, t, b * 4, deg(sc, d), 5, -1); }
        t_gates(tr, t, 2.0f);
        for (b = 0; b < 4; b++) tr->s0[b * 4].len = 12;
        break;
    }
    case 2: {                                        /* the arp, in eighths: the mode's colours, an odd length */
        static const int8_t LN[5] = {5, 6, 7, 7, 9};
        static const int8_t POOL[7] = {0, 2, 4, 6, 8, 9, 11};   /* root, 3rd, 5th, 7th, 9th, 3rd up, 5th up */
        int set[5], n = rnd(4, 5), i, j, shape = rnd(0, 3), len = LN[rnd(0, 4)], lift = KIT(t, 0).p[1] < 200.0f ? 12 : 0;
        int8_t cell[16];
        for (i = 0; i < n; i++) {                    /* distinct, sorted */
            int x, dup;
            do { x = POOL[rnd(0, 6)]; dup = 0; for (j = 0; j < i; j++) if (set[j] == x) dup = 1; } while (dup);
            set[i] = x;
        }
        for (i = 1; i < n; i++) for (j = i; j > 0 && set[j - 1] > set[j]; j--) { int x = set[j]; set[j] = set[j - 1]; set[j - 1] = x; }
        for (s = 0; s < len; s++) {
            int k;
            switch (shape) {
            case 0: k = s % n; break;                               /* up */
            case 1: k = s % (2 * n - 2); if (k >= n) k = 2 * n - 2 - k; break;   /* up and down */
            case 2: k = s % 2 ? 1 + (s / 2) % (n - 1) : 0; break;   /* the root between the others (Chime) */
            default: k = (s * 3) % n; break;                        /* leaping thirds of the cell */
            }
            cell[s] = (int8_t)set[k];
        }
        tr->div = 2;
        for (s = 0; s < len; s++) {
            if (s && rnd(0, 3) == 0) continue;       /* gaps: room to breathe */
            tput(tr, t, s, deg(sc, cell[s]) + lift + (shape == 2 && s % 2 == 0 && rnd(0, 1) ? -12 : 0), s == 0 ? 7 : (s % 4 == 0 ? 6 : 5), (s % 2) ? 2 : -2);
            tr->s0[s].bnd = (int8_t)rnd(2, 5);
            if (rnd(0, 19) == 0) tr->s0[s].rat = 2;
            if (rnd(0, 6) == 0) tr->s0[s].prob = 75;
            if (s && tr->s0[s].pit <= 19 && rnd(0, 7) == 0) { tr->s0[s].pit = (int8_t)(tr->s0[s].pit + 12); tr->s0[s].met = 2; tr->s0[s].mph = 1; }
        }
        tr->len = (uint8_t)len;
        t_gates(tr, t, 0.8f);
        break;
    }
    default:
        if (rnd(0, 9) < 4) break;                    /* often nothing: the arp alone is enough */
        if (rnd(0, 3)) {                             /* a sad slow line in eighths: falling, a step at a time */
            int d = rnd(4, 7), pd = -99, n = rnd(3, 4), k, at = 0;
            tr->div = 2;
            for (k = 0; k < n && at < STEPS; k++) {
                int ch = c[(at * 2 / 8) & 3], nd = mel_pick(1, 9, (float)(d - (k > n / 2 ? 1 : 0)), d, pd, ch, ch, at % 4 == 0);
                pd = d; d = nd;
                tput(tr, t, at, deg(sc, d) + 12, 4, rnd(-2, 2));
                at += rnd(3, 5);
            }
            t_gates(tr, t, 1.6f);
        } else {                                     /* a second arp, slower and shorter: three notes in 10 or 7 */
            int len = rnd(0, 1) ? 10 : 7, k;
            tr->div = 2;
            for (k = 0; k < 3; k++) {
                int at = (k * len) / 3;
                tput(tr, t, at, deg(sc, c[0] + 2 * k + (k == 2 ? 2 : 0)) + 12, 4, k - 1);
            }
            tr->len = (uint8_t)len;
            t_gates(tr, t, 1.2f);
        }
        break;
    }
}

static void t_minimal(track_t *tr, int t)
{
    int sc = t_sc, s, len = STEPS;
    if (t == 1 || t == 2) {                          /* the cell; H a step longer: it drifts a step a loop */
        int up = t == 2 && rnd(0, 2) == 0 ? 12 : 0;   /* the copy now and then an octave up */
        if (!t_all) t_harmony(1);
        len = t_clen + (t == 2);
        for (s = 0; s < t_clen; s++)
            if (t_cell[s] != -99) tput(tr, t, s, deg(sc, t_cell[s]) + up, s == 0 ? 6 : 5, t == 1 ? -2 : 2);
        tr->len = (uint8_t)len;
        t_gates(tr, t, 0.8f);
        return;
    }
    if (t == 0) {                                    /* the pulse: eighths on the root, then the second chord */
        int ev = rnd(0, 2) ? 2 : 4;
        for (s = 0; s < STEPS; s += ev) {
            int c = s < 8 ? t_ch[0] : t_ch[1], d = deg(sc, c);
            if (d > 7) d -= 12;
            tput(tr, t, s, d + (s % 8 == 4 && rnd(0, 2) == 0 ? 7 : 0), s % 8 ? 3 : 4, 0);
        }
        tr->len = STEPS;
        t_gates(tr, t, 0.7f);
        return;
    }
    {   /* a second cell in an odd length, two or three notes high */
        static const int8_t LN[4] = {5, 7, 9, 11};
        int n = rnd(2, 3), k;
        len = LN[rnd(0, 3)];
        for (k = 0; k < n; k++) {
            int at = rnd(0, len - 1);
            tput(tr, t, at, deg(sc, t_ch[0] + 2 * rnd(0, 2)) + 12, rnd(3, 5), rnd(-1, 1) * 3);
        }
        tr->len = (uint8_t)len;
        t_gates(tr, t, 0.9f);
    }
}

static void dput(track_t *tr, int t, int s, int pit, int vol, int pan, int met, int mph)
{
    tput(tr, t, s, pit, vol, pan);
    tr->s0[s].met = (int8_t)met; tr->s0[s].mph = (int8_t)mph;
}

/* DRONE (2.2): a quarter note a step, lengths 16, 15, 13, 11 (they meet again only after hundreds of bars), and
 * most notes only in one round of two or four: S turns between the fifth and a third or sixth, H sings four
 * colours, one a round (52 quarters a turn), P glints rarely. So nothing comes back for minutes. */
static void t_drone(track_t *tr, int t)
{
    static const int8_t COL[6][4] = {{2, 1, 2, 4}, {6, 4, 2, 1}, {1, 2, 4, 6}, {4, 3, 2, 1}, {8, 6, 4, 2}, {2, 4, 1, 0}};
    int sc = t_sc, len = STEPS, s, k;
    tr->div = 4;
    switch (t) {
    case 0:                                          /* the root, now and then a step aside and back */
        tput(tr, t, 0, deg(sc, 0), 5, 0);
        if (rnd(0, 1)) dput(tr, t, 8, deg(sc, rnd(0, 1) ? 5 : 3) - 12, 4, 0, 4, rnd(1, 3));
        if (rnd(0, 1)) dput(tr, t, 12, deg(sc, 4) - 12, 4, 0, 4, 3);
        break;
    case 1:                                          /* the fifth, then a third or a sixth: one each round */
        len = 15;
        dput(tr, t, 0, deg(sc, 4), 5, -2, 2, 0);
        dput(tr, t, rnd(5, 8), deg(sc, rnd(0, 1) ? 2 : 5), 4, -2, 2, 1);
        break;
    case 2: {                                        /* four colours, one a round */
        const int8_t *cl = COL[rnd(0, 5)];
        int at = rnd(0, 3);
        len = 13;
        for (k = 0; k < 4; k++) {
            dput(tr, t, at, deg(sc, cl[k]) + 12, 4, 2, 4, k);
            at = (at + rnd(3, 4)) % len;
            while (tr->s0[at].on) at = (at + 1) % len;
        }
        break;
    }
    default:                                         /* a glint, high, rarely */
        len = 11;
        for (k = 0; k < 3; k++) {
            int at = rnd(0, len - 1);
            if (tr->s0[at].on) continue;
            dput(tr, t, at, deg(sc, 2 * rnd(0, 3)) + 12, 3, rnd(-3, 3), 4, rnd(0, 3));
            tr->s0[at].prob = 70;
        }
        break;
    }
    tr->len = (uint8_t)len;
    t_gates(tr, t, 2.0f);
    for (s = 0; s < len; s++) if (tr->s0[s].on) tr->s0[s].len = 12;   /* as long as it goes */
}

static int factory_drum(const sound_t *v);
/* a synth track holding a drum that is not its own: M may keep a perc (the dice give it one) */
static int wrong_drum(int t)
{
    const int fam = factory_drum(&KIT(t, 0));
    return fam >= 0 && !(t == 2 && fam == 3);
}
static void t_track(int t)
{
    track_t *tr = &S.pat[Q.cur_slot].t[t];
    int s;
    t_harmony(0);
    if (wrong_drum(t)) {                             /* a drum still: this track gets its synths */
        t_kit(t, SHAPE(t == 0 ? 1 : 0, 0).tune);
        S.kown[Q.cur_slot] = 1;
        kit_send_slot(Q.cur_slot);
    }
    for (s = 0; s < STEPS; s++) tr->s0[s].on = 0;
    tr->len = STEPS;
    tr->div = 1;
    switch (tonal()) {
    case TS_MELODY: t_melody(tr, t); break;
    case TS_MINIMAL: t_minimal(tr, t); break;
    default: t_drone(tr, t); break;
    }
    if (t == 2) t_all = 0;                           /* (the roll of everything is through) */
}

/* ------------------------------------------------------------ sounds that suit a part */

/* the family of a factory drum preset (0 kick, 1 snare, 2 hat, 3 perc), -1: any other sound. A track or part
 * holding one of the wrong kind gets a fitting one when it is rolled; sounds chosen or edited by hand stay. */
static int factory_drum(const sound_t *v)
{
    int n, k;
    for (n = 0; n < LAB_NF; n++) {
        const factory_t f = lab_f(n);
        if (f.fam == 'T' || !pl_streq(f.name, v->name)) continue;
        for (k = 0; k < ENG_NPARAM; k++) if (f.p[k] != v->p[k]) break;
        if (k == ENG_NPARAM) return lab_family(f.fam);
    }
    return -1;
}

/* the style the drum parts follow (the tonal styles have no drums of their own: a plain or a sparse one) */
static const style_t *drum_style(void)
{
    const char *nm = tonal() == TS_MELODY ? "four" : "ambient";
    int k;
    if (!tonal()) return &STYLES[SET.rnd_style % NSTYLES];
    for (k = 0; k < NSTYLES; k++) if (pl_streq(STYLES[k].name, nm)) return &STYLES[k];
    return &STYLES[0];
}

static void drum_sound(int role)         /* D's part: one of the style's sounds for that role */
{
    const style_t *st = drum_style();
    const char *const *pal = st->kit[role][0];
    int np = pal[2] ? 3 : pal[1] ? 2 : 1, n = find_factory(pal[rnd(0, np - 1)]);
    shape_t *sh = &SHAPE(TRK_PERC, role);
    if (n >= 0) KIT(TRK_PERC, role) = lab_factory(n);
    sh->tune = (int8_t)rnd(st->tune[role][0], st->tune[role][1]);
    sh->dec = (int8_t)rnd(st->dec[role][0], st->dec[role][1]);
    sh->tone = (int8_t)rnd(st->tone[0], st->tone[1]);
    sh->to = (int8_t)((role + 2) & 3);           /* morph: towards another of D's four */
}

/* Sub-sequences in the style (2.3): after a lane is rolled, some of its notes get one of two patterns of the
 * style's own (bit k: SUBS[k]). What holds the groove plays every time: a line's first note, the kick on the
 * beats, the snare's backbeat. The hat and the perc always get at least one. MELODY writes its own. */
static const struct { const char *style; uint8_t pct; uint32_t pats; } SUBST[] = {
    {"four", 15, 69636u},        /* *--* ---* -* */
    {"break", 25, 266246u},       /* *- -* ---* **-* */
    {"euclid", 25, 120u},      /* *-- -*- --* **- */
    {"electro", 20, 133126u},     /* *- -* --*- ***- */
    {"hip hop", 15, 135172u},     /* ---* ***- -* */
    {"glitch", 45, 1328296u},      /* *-- --* *-* -*-- **-* -*** -**- */
    {"idm", 45, 631184u},         /* -*- *-* -** *--* **-- --** *-** */
    {"trap", 20, 167940u},        /* ---* --** ***- -* */
    {"clicks", 35, 1592u},      /* *-- -*- --* *--- -*-- */
    {"dnb", 25, 266246u},         /* *- -* ---* **-* */
    {"dub", 20, 6148u},         /* -* ---* --*- */
    {"garage", 25, 786438u},      /* *- -* **-* *-** */
    {"footwork", 30, 131520u},    /* **- *-* -** ***- */
    {"techno", 15, 69636u},       /* *--* ---* -* */
    {"ambient", 50, 7736u},     /* *--- -*-- --*- ---* *-- -*- --* */
    {"minimal", 20, 331776u},     /* *--* ---* **-* */
    {"drone", 20, 106496u},       /* **-- --** *--* */
};

static void sub_roll(int lane, const char *style)
{
    track_t *tr = &S.pat[Q.cur_slot].t[lane];
    const int len = tr->len ? tr->len : STEPS, role = lane - TRK_PERC;
    int list[NSUBS], n = 0, two[2], el[STEPS], ne = 0, first = 1, got = 0, k, s;
    for (k = 0; k < (int)(sizeof SUBST / sizeof SUBST[0]); k++)
        if (pl_streq(SUBST[k].style, style)) break;
    if (k == (int)(sizeof SUBST / sizeof SUBST[0])) return;
    {
        int c;
        for (c = 1; c < NSUBS; c++) if ((SUBST[k].pats >> c) & 1u) list[n++] = c;
    }
    two[0] = list[rnd(0, n - 1)];
    two[1] = list[rnd(0, n - 1)];
    for (s = 0; s < len; s++) {
        const step_t *x = &tr->s0[s];
        if (!x->on) continue;
        if (first) { first = 0; continue; }
        if (x->met > 1 || x->prob < 100 || (role == 0 && s % 4 == 0) || (role == 1 && (s == 4 || s == 12))) continue;
        el[ne++] = s;
    }
    for (s = 0; s < ne; s++)
        if (rnd(1, 100) <= SUBST[k].pct * (4 + SET.rnd_density) / 8) { cond_set(&tr->s0[el[s]], two[rnd(0, 1)]); got = 1; }
    if (!got && ne && role >= 2) cond_set(&tr->s0[el[rnd(0, ne - 1)]], two[0]);
}

static void roll_drum(int role);
static void key_fit(int lane);
static void roll_synth(int t)
{
    track_t *tr = &S.pat[Q.cur_slot].t[t];
    srecipe_t r;
    int s, swing = STYLES[SET.rnd_style % NSTYLES].swing;
    if (wrong_drum(t)) {                             /* a drum still: this track gets its synths */
        syn_kit(t, SHAPE(t == 0 ? 1 : 0, 0).tune);
        S.kown[Q.cur_slot] = 1;
        kit_send_slot(Q.cur_slot);
    }
    if (!syn_rec[t]) syn_rec[t] = syn_pick(t);
    r = *syn_rec[t];
    if (t) r.scale = syn_sc;
    else syn_sc = r.scale;
    tr->div = 1;
    syn_line(tr, t, &r);
    if (swing) for (s = 1; s < STEPS; s += 2) if (tr->s0[s].on) tr->s0[s].dly = (int8_t)swing;
}

static void gen_one(int lane)            /* a bar (or a shorter figure) on the first page */
{
    if (lane >= TRK_PERC) roll_drum(lane - TRK_PERC);
    else if (tonal()) t_track(lane);
    else roll_synth(lane);
    if (lane < TRK_PERC) drum_gates(lane);
    sub_roll(lane, lane >= TRK_PERC ? drum_style()->name : style_name(SET.rnd_style % NSTYLES));
}

/* the answer to a page: a few of its notes changed, nothing out of the key (dropped, repeated, an octave) */
/* the answer to a page of a synth line: the notes stay, their pitches are changed among themselves (so nothing
 * leaves the key): two swapped, the last ones lifted into the next phrase, the second half in another octave,
 * a pickup into a note, the end of the line backwards */
static void vary_synth(step_t *p)
{
    int idx[STEPS], n = 0, s, a, b, k;
    for (s = 0; s < STEPS; s++) if (p[s].on) idx[n++] = s;
    if (n < 2) return;
    switch (rnd(0, 4)) {
    case 0:
        a = idx[rnd(0, n - 1)]; b = idx[rnd(0, n - 1)];
        k = p[a].pit; p[a].pit = p[b].pit; p[b].pit = (int8_t)k;
        break;
    case 1:
        for (k = n - 2; k < n; k++) if (p[idx[k]].pit + 12 <= PIT_HI) { p[idx[k]].pit = (int8_t)(p[idx[k]].pit + 12); p[idx[k]].vol = (int8_t)pl_mini(p[idx[k]].vol + 1, 8); }
        p[idx[n - 1]].rat = 2;
        break;
    case 2: {
        const int up = rnd(0, 1);
        for (k = 0; k < n; k++) if (idx[k] >= 8) {
            const int x = p[idx[k]].pit + (up ? 12 : -12);
            if (x >= PIT_LO && x <= PIT_HI) p[idx[k]].pit = (int8_t)x;
        }
        break;
    }
    case 3:
        k = rnd(1, n - 1);
        if (idx[k] > 0 && !p[idx[k] - 1].on) {
            p[idx[k] - 1] = p[idx[k]];
            p[idx[k] - 1].vol = 3; p[idx[k] - 1].prob = 80; p[idx[k] - 1].len = 2;
            p[idx[k] - 1].met = 1; p[idx[k] - 1].mph = 0;
        }
        break;
    default:
        for (a = n > 4 ? n - 4 : 0, b = n - 1; a < b; a++, b--) { k = p[idx[a]].pit; p[idx[a]].pit = p[idx[b]].pit; p[idx[b]].pit = (int8_t)k; }
        break;
    }
}

/* the last page of a phrase on a synth: its last notes push into the next one */
static void lift_page(step_t *p)
{
    int s, last = -1, k = 0;
    for (s = 0; s < STEPS; s++) if (p[s].on) last = s;
    if (last < 0) return;
    for (s = last; s >= 0 && k < 2; s--) if (p[s].on) { p[s].vol = (int8_t)pl_mini(p[s].vol + 1, 8); k++; }
    if (rnd(0, 1)) p[last].rat = 2;
}

static void vary_page(step_t *p, int lane)
{
    int n = rnd(2, 4), tries = 24;
    if (lane < TRK_PERC) { vary_synth(p); return; }
    while (n > 0 && tries--) {
        const int a = rnd(1, STEPS - 1), b = rnd(0, STEPS - 1), kind = rnd(0, 2);
        if (!p[b].on) continue;
        if (p[a].on) {
            if (kind == 0) p[a].on = 0;
            else if (kind == 1 && lane < TRK_PERC && p[a].pit + 12 <= PIT_HI) p[a].pit = (int8_t)(p[a].pit + 12);
            else p[a].vol = (int8_t)pl_clampi(p[a].vol + (rnd(0, 1) ? 2 : -2), 1, 8);
        } else {
            p[a] = p[b];
            p[a].vol = (int8_t)pl_maxi(p[b].vol - 2, 1);
            p[a].len = (int8_t)pl_mini(p[b].len, 4);
        }
        n--;
    }
}

/* a drum's fill over the last beat, growing louder */
static void fill_page(step_t *p)
{
    int s, from = -1;
    for (s = 0; s < STEPS; s++) if (p[s].on) from = s;
    if (from < 0) return;
    {
        const step_t x = p[from];
        for (s = STEPS - 4; s < STEPS; s++) {
            if (p[s].on) { if (rnd(0, 2) == 0) p[s].rat = 2; }
            else if (rnd(0, 1)) {
                p[s] = x;
                p[s].met = 1; p[s].mph = 0; p[s].prob = 100;
                p[s].vol = (int8_t)pl_clampi(3 + (s - (STEPS - 4)) * 2, 1, 8);
            }
        }
    }
}

/* a track over 16 steps: its pages in phrases of four, A A' A B (B: another roll in the same style, key and
 * chords), a drum's phrase ending in a fill. A figure shorter than a bar just repeats to the end */
static void fill_long(int lane, int len)
{
    track_t *tr = &S.pat[Q.cur_slot].t[lane];
    const int g = trk_len(tr), pages = (len + STEPS - 1) / STEPS;
    const uint8_t div = tr->div;
    step_t a[STEPS], p[STEPS];
    int k, s;
    pl_memcpy(a, tr->s0, sizeof a);
    for (k = 1; k < pages; k++) {
        if (g < STEPS) {
            for (s = 0; s < STEPS; s++) p[s] = a[(k * STEPS + s) % g];
        } else if (k % 4 == 3) {
            const int all = t_all;
            gen_page = k;
            t_all = 1;                            /* (the chords stay) */
            gen_one(lane);
            t_all = all;
            gen_page = 0;
            pl_memcpy(p, tr->s0, sizeof p);
            for (s = trk_len(tr); s < STEPS; s++) p[s] = p[s % trk_len(tr)];
        } else {
            pl_memcpy(p, a, sizeof p);
            if (k % 4 == 1) vary_page(p, lane);
        }
        if (g == STEPS && lane > TRK_PERC && (k % 4 == 3 || k == pages - 1)) fill_page(p);
        else if (g == STEPS && lane < TRK_PERC && (k % 4 == 3 || k == pages - 1)) lift_page(p);
        for (s = 0; s < STEPS && !p[s].on; s++) {}
        if (s == STEPS) {                         /* nothing came of it: the first page again */
            pl_memcpy(p, a, sizeof p);
            for (s = 0; s < STEPS && !p[s].on; s++) {}
        }
        if (s < STEPS) (void)trk_page_put(tr, k, p);
    }
    if (g < STEPS) for (s = g; s < STEPS; s++) a[s] = a[s % g];
    pl_memcpy(tr->s0, a, sizeof a);
    tr->div = div;
    tr->len = (uint8_t)len;
}

void rnd_track(int lane)                 /* a lane, by its role; its length stays if it is over a bar */
{
    track_t *tr = &S.pat[Q.cur_slot].t[lane];
    const int len = trk_len(tr);
    lk_clear_lane(Q.cur_slot, lane);     /* (new notes: no old locks on them) */
    pl_memset(tr->pg, 0, sizeof tr->pg);
    gen_one(lane);
    if (len > STEPS) fill_long(lane, len);
    if (lane < TRK_PERC || lane == TRK_PERC + 3) key_fit(lane);   /* B S M and the tuned perc: in key with the rest */
}

static void roll_drum(int i)                    /* i: the role, 0 kick 1 snare 2 hat 3 perc */
{
    track_t *tr = &S.pat[Q.cur_slot].t[TRK_PERC + i];
    const style_t *st = drum_style();
    step_t base = step_default(i);
    int dens = SET.rnd_density, lvl = st->lvl[i], len = STEPS, use_euclid, hits = 0, rot = 0;
    int nlens = count8(st->lens[i], 4), pitch = 0;
    int degree = rnd(2, 6) - 1, s;                 /* 0-based into LADDER */
    const char *wstr = st->w[i];

    {
        const int fam = factory_drum(&KIT(TRK_PERC, i));
        if (fam >= 0 && fam != i) {                  /* the wrong kind of drum for this part */
            drum_sound(i);
            S.kown[Q.cur_slot] = 1;
            kit_send_slot(Q.cur_slot);
        }
    }
    base.snd = (int8_t)i;
    tr->div = 1;

    if (nlens && rndf() < st->poly) len = st->lens[i][rnd(0, nlens - 1)];   /* polymeter: hats, perc */
    use_euclid = !st->w[0] || (len != STEPS && i >= 2);
    if (!st->w[0]) {
        euclid_plan(i, dens, &hits, &rot);
    } else if (use_euclid) {
        float f = (i == 2) ? (0.3f + dens * 0.05f) : (0.18f + dens * 0.03f);
        hits = pl_clampi((int)(len * f + 0.5f), 2, len - 1);
        rot = rnd(0, len - 1);
    }
    if (wstr && st->alt[i][0] && rndf() < 0.6f) {
        int na = st->alt[i][1] ? 2 : 1;
        wstr = st->alt[i][rnd(0, na - 1)];
    }

    for (s = 0; s < STEPS; s++) tr->s0[s].on = 0;
    s = 1;
    while (s <= len) {
        int w;
        float p;
        if (use_euclid) w = (((s - 1 - rot) % len + len) % len * hits) % len < hits ? 9 : 0;
        else w = wstr[s - 1] - '0';
        p = (w == 9) ? 1.0f : pl_minf(0.95f, (float)w / 10.0f * (float)dens / 4.0f);
        if (rndf() < p) {
            step_t x = base;
            int beat = (s - 1) % 4;
            if (i == 2) {                                  /* hi-hat accents */
                int accent = beat == 2 ? 1 : (beat == 0 ? 0 : -2);
                x.vol = (int8_t)pl_clampi(base.vol + accent, 1, 8);
                if (beat == 2 && rndf() < st->ohat) x.len = 10;         /* an open one: it rings */
                if (st->wide) x.pan = (int8_t)rnd(-2, 2);
            } else if (w <= 3) {                           /* ghost note */
                x.vol = (int8_t)pl_clampi(base.vol - rnd(2, 3), 1, 8);
            }
            if (i == 3) {                                  /* melodic percussion */
                if (st->walk) {
                    degree = pl_clampi(degree + rnd(-2, 2), 0, 7);
                    pitch = LADDER[degree];
                } else if (rndf() < 0.5f) {
                    pitch = SCALE[rnd(0, 7)];
                    if (st->octave && rndf() < 0.4f) pitch += 12;   /* blips leap up */
                }
                x.pit = (int8_t)pitch;
                if (st->bend) x.bnd = (int8_t)rnd(-6, 6);
                if (st->wide) x.pan = (int8_t)rnd(-3, 3);
            }
            if (i == 0 && st->kbend && rndf() < 0.35f) x.bnd = (int8_t)rnd(1, 3);   /* 808 slide down */
            if (st->swing && s % 2 == 0) x.dly = st->swing;                        /* late off-16ths */
            if (st->jitter && i >= 2 && rndf() < 0.3f) x.dly = (int8_t)rnd(0, st->jitter);
            if (st->short_lo && i >= 1) x.len = (int8_t)rnd(st->short_lo, st->short_hi);
            if (w <= 2 && rndf() < st->vary) {             /* only every 2nd loop */
                x.met = 2; x.mph = 2;
            } else if (st->chance > 0.0f && w <= 4 && rndf() < st->chance) {
                static const int8_t CH3[3] = {30, 50, 70};
                x.prob = CH3[rnd(0, 2)];
            }
            if (lvl) x.vol = (int8_t)pl_clampi(x.vol + lvl, 1, 8);
            if (st->rat_p > 0.0f && st->rat_on[i] && s > 1 && rndf() < st->rat_p * (i == 0 ? 0.4f : 1.0f))
                x.rat = st->rat_n[rnd(0, count8(st->rat_n, 4) - 1)];   /* ratchets, never on the one */
            x.on = 1;
            tr->s0[s - 1] = x;
            if (st->burst > 0.0f && i >= 1 && (i == 2 || !st->burst_hats_only) && rndf() < st->burst) {
                int n = rnd(1, 3), up = st->burst_pitch, k;  /* stutter: glitch rises, trap rolls */
                for (k = 1; k <= n; k++) {
                    step_t b = x;
                    if (s + k > len) break;
                    b.len = 1;
                    b.vol = (int8_t)pl_clampi(x.vol - k, 1, 8);
                    b.pit = (int8_t)pl_clampi(x.pit + k * up, -24, 24);
                    b.dly = 0; b.met = 1; b.mph = 0;
                    tr->s0[s + k - 1] = b;
                }
                s += n;
            }
        }
        s++;
    }
    /* a fill in the last beat: the snare (or perc) runs into the next bar */
    if ((i == 1 || i == 3) && st->fill > 0.0f && len == STEPS && rndf() < st->fill * (i == 1 ? 1.0f : 0.5f)) {
        int n = rnd(2, 4), k;
        for (k = 0; k < n; k++) {
            step_t x = base;
            x.vol = (int8_t)pl_clampi(base.vol - (n - 1 - k) + lvl, 2, 8);
            x.len = 2;
            x.on = 1;
            tr->s0[STEPS - n + k] = x;
        }
    }
    /* hard edits: the same holes in every track, the note before each one chopped short */
    if (st->cut > 0.0f) {
        int c;
        if (ncuts < 0) {
            ncuts = 0;
            if (rndf() < st->cut) {
                int n = rnd(1, 2);
                for (c = 0; c < n; c++) { cut_at[c] = (int8_t)rnd(3, 14); cut_len[c] = (int8_t)rnd(2, 4); }
                ncuts = (int8_t)n;
            }
        }
        for (c = 0; c < ncuts; c++) {
            int a = cut_at[c], b = pl_mini(len, a + cut_len[c] - 1), k;
            for (k = a; k <= b; k++) tr->s0[k - 1].on = 0;
            for (k = a - 1; k >= 1; k--)
                if (tr->s0[k - 1].on) {
                    step_t *x = &tr->s0[k - 1];
                    x->len = 1; x->met = 1; x->mph = 0; x->prob = 100;
                    break;
                }
        }
    }
    tr->len = (uint8_t)len;
    /* kick tails fit the gap: each kick dies away (-60 dB) about when the next one comes */
    if (i == 0 && st->kfit > 0.0f) {
        int hit[STEPS], nh = 0, h;
        float step_sec = 15.0f / (float)S.bpm;
        for (s = 0; s < len; s++) if (tr->s0[s].on) hit[nh++] = s;
        for (h = 0; h < nh; h++) {
            step_t *x = &tr->s0[hit[h]];
            int gap = h < nh - 1 ? hit[h + 1] - hit[h] : hit[0] + len - hit[h];
            float grow, d = sound_decay(KIT(TRK_PERC, 0).p, &grow) * pl_powf(1.2f, (float)SHAPE(TRK_PERC, 0).dec);
            float want = (float)gap * step_sec * st->kfit;
            if (d > want)
                x->len = (int8_t)pl_clampi(6 + (int)pl_floorf(pl_log2f(want / d) / (grow * pl_log2f(1.3f)) + 0.5f), 1, 6);
        }
    }
}


void rnd_kit(void)                       /* a style's kit: drums on D's parts, synths on B S M */
{
    int t, key = rnd(-5, 6);
    gch_new = 1;                         /* (a roll of everything: new chords) */
    if (tonal()) {
        t_harmony(1); t_all = 1;
        if (tonal() == TS_DRONE) key = rnd(-5, 2);          /* drones sit low */
        for (t = 0; t < 3; t++) t_kit(t, key);
    } else {
        for (t = 0; t < 3; t++) syn_kit(t, key);
    }
    /* the sounds: any preset of each track's and drum's role (the style's synths above set the lines' recipes) */
    for (t = 0; t < NLANE; t++) {
        lab_roll(lane_trk(t), lane_snd(t));
        if (t < TRK_PERC) SHAPE(t, 0).tune = (int8_t)key;
    }
    S.kown[Q.cur_slot] = 1;
    kit_send_slot(Q.cur_slot);
}

/* ------------------------------------------------------------ evolve
 * A drummer, not a dice: every 1, 2, 4 or 8 bars the pattern gets a few small changes, as a layer over it
 * (the saved notes stay, edits are heard at once). Ghost notes come and go, a kick slips a step, hats
 * ratchet or thin out, accents move; the kick on 1 stays. The changes half carry over and half fade, and
 * now and then it all comes home to the pattern as written; the last bar of a phrase may be a fill. */
enum { EV_NONE, EV_GHOST, EV_DROP, EV_FROM_L, EV_FROM_R, EV_RAT, EV_ACC,
       EV_PITCH, EV_ADD };          /* B S M: a note moved by arg semitones; a new note at pitch arg */

static int ev_has_notes(const track_t *tr, int len)
{
    int s;
    for (s = 0; s < len; s++) if (tr->s0[s].on) return 1;
    return 0;
}

/* one change on track i (0 if none fitted) */
/* How a lane's voice sounds: *off, the pitch class (0: C) of its note 0, and the return value, the intervals it
 * plays on one note (bit 0 the note itself). Each voice has its own note 0; Plaits' CHORD, STRMCH and CHIP play
 * the chord their HARM picks (chord_bank.cc's table). */
static int pc_of(int semi) { return ((semi % 12) + 12) % 12; }
static uint32_t rot12(uint32_t m, int n) { return (m << n | m >> (12 - n)) & 0xFFFu; }
/* OCT 5 sus4 m m7 m9 m11 69 M9 M7 M */
static const uint16_t CHORD_TONES[11] = {0x001, 0x081, 0x0A1, 0x089, 0x489, 0x40D, 0x429, 0x215, 0x815, 0x891, 0x091};
static uint32_t voice_of(const float *p, int tune, int *note0)   /* ... *note0: the MIDI note its note 0 sounds */
{
    uint32_t iv = 1;
    int midi = 60;
    if (lab_engine(p)) {
        const int e = lab_model(p) - HORT_PLAITS, knob = (int)p[2];
        if (e >= 0) {
            midi = plts_base(e) + knob;
            if (lab_chord(p) >= 0) iv = CHORD_TONES[lab_chord(p)];
        } else midi += knob;
    } else if (!lab_lxr(p) && p[1] > 1.0f) {
        midi = 69 + (int)pl_floorf(12.0f * pl_log2f(p[1] * (1.0f / 440.0f)) + 0.5f);
    }
    *note0 = midi + tune;
    return iv;
}
static uint32_t ev_voice(int lane, int *off)
{
    int n;
    const uint32_t iv = voice_of(KIT(lane_trk(lane), lane_snd(lane)).p, (int)SHAPE(lane_trk(lane), lane_snd(lane)).tune, &n);
    *off = pc_of(n);
    return iv;
}
int rnd_note(const float *p, int tune, int pit)
{
    int n;
    (void)voice_of(p, tune, &n);
    return n + pit;
}

/* the key B, S and M are playing in, as the pitch classes (bit 0: C) that belong to it: of the twelve major and
 * minor scales the one holding most of what they sound (chords with all their notes), leaning to where the bass
 * starts and to a root and fifth that are played. One note counts at most three times a track, so a line hammering
 * one note does not decide alone. */
static uint32_t ev_key(const pattern_t *pat, int *tonic)
{
    static const uint16_t SC[2] = {0x5AD, 0xAB5};          /* minor (preferred on a tie), major */
    int hist[12] = {0}, l, s, pc, root, m, hint = -1, best = -100000;
    uint32_t mask = SC[0];
    for (l = 0; l < TRK_PERC; l++) {
        const track_t *tr = &pat->t[l];
        const int len = tr->len ? tr->len : STEPS;
        int count[12] = {0}, off;
        const uint32_t iv = ev_voice(l, &off);
        for (s = 0; s < len; s++) {
            uint32_t tones;
            if (!trk_step(tr, s)[0].on) continue;
            tones = rot12(iv, pc_of(trk_step(tr, s)[0].pit + off));
            for (pc = 0; pc < 12; pc++) if ((tones >> pc) & 1u && count[pc]++ < 3) hist[pc]++;
            if (l == 0 && hint < 0) hint = pc_of(trk_step(tr, s)[0].pit + off);
        }
    }
    for (m = 0; m < 2; m++)
        for (root = 0; root < 12; root++) {
            const uint32_t k = rot12(SC[m], root);
            int score = 2 * hist[root] + hist[(root + 7) % 12] + (root == hint ? 5 : 0);
            for (pc = 0; pc < 12; pc++) score += hist[pc] * ((k >> pc) & 1u ? 4 : -8);
            if (score > best) { best = score; mask = k; if (tonic) *tonic = root; }
        }
    return mask;
}

/* A rolled line brought into the key of the lines already there (B S M, the other ones with notes). The scale is
 * the major (so any church mode) or harmonic minor holding what they sound; of those the one the new line is
 * nearest to. The line is moved as a whole by the fewest semitones that fit it best, which keeps its shape, and
 * any note still outside goes to its neighbour inside. A line that already fits is left as rolled. */
static void key_fit(int lane)
{
    static const uint16_t FITS[2] = {0xAB5, 0x9AD};
    const pattern_t *pat = &S.pat[Q.cur_slot];
    track_t *tr = &S.pat[Q.cur_slot].t[lane];
    const int len = tr->len ? tr->len : STEPS;
    int hist[12] = {0}, l, s, pc, root, m, t, off, tonic = 0, first = -1, others = 0, lo = 99, hi = -99, best = 1000000, shift = 0;
    uint32_t iv, mask = 0xAB5, mine;
    for (l = 0; l < TRK_PERC; l++) {
        const track_t *o = &pat->t[l];
        if (l == lane) continue;
        iv = ev_voice(l, &off);
        for (s = 0; s < (o->len ? o->len : STEPS); s++) {
            uint32_t tones;
            if (!trk_step(o, s)[0].on) continue;
            tones = rot12(iv, pc_of(trk_step(o, s)[0].pit + off));
            for (pc = 0; pc < 12; pc++) hist[pc] += (tones >> pc) & 1u;
            others = 1;
        }
    }
    for (s = 0; s < len; s++) {
        if (!trk_step(tr, s)[0].on) continue;
        if (first < 0) first = s;
        lo = pl_mini(lo, trk_step(tr, s)[0].pit); hi = pl_maxi(hi, trk_step(tr, s)[0].pit);
    }
    if (!others || first < 0 || (lane >= TRK_PERC && lo == hi)) return;   /* (it sets the key; a perc on one pitch) */
    (void)ev_key(pat, &tonic);
    iv = ev_voice(lane, &off);
    for (m = 0; m < 2; m++)
        for (root = 0; root < 12; root++) {
            const uint32_t k = rot12(FITS[m], root);
            int base = m * 3;
            for (pc = 0; pc < 12; pc++) if (!((k >> pc) & 1u)) base += hist[pc] * 1000;
            for (t = -6; t <= 5; t++) {
                int score = base + (t < 0 ? -t : t);
                for (s = 0; s < len; s++)
                    if (trk_step(tr, s)[0].on && (rot12(iv, pc_of(trk_step(tr, s)[0].pit + t + off)) & ~k)) score += 10;
                if (lane == 0 && pc_of(trk_step(tr, first)[0].pit + t + off) != tonic) score += 4;   /* the bass starts at home */
                if (score < best) { best = score; shift = t; mask = k; }
            }
        }
    if (hi + shift > PIT_HI) shift -= 12;
    if (lo + shift < PIT_LO) shift += 12;
    for (s = 0; s < len; s++) {
        int p, d, pick, found = 0;
        if (!trk_step(tr, s)[0].on) continue;
        p = pl_clampi(trk_step(tr, s)[0].pit + shift, PIT_LO, PIT_HI);
        pick = p;
        for (m = 0; m < 2 && !found; m++)                  /* the whole chord in the scale; failing that, its root */
            for (d = 0; d <= 6 && !found; d++)
                for (t = -1; t <= 1 && !found; t += 2) {
                    const int q = p + t * d;
                    if (q < PIT_LO || q > PIT_HI) continue;
                    mine = rot12(m ? 1u : iv, pc_of(q + off));
                    if (!(mine & ~mask)) { pick = q; found = 1; }
                }
        trk_step_w(tr, s)->pit = (int8_t)pick;
    }
}

/* from pit, the n-th note up (n > 0) or down on which everything the voice sounds is in the key; pit itself if
 * there is none within a step's range */
static int key_move(int pit, int off, uint32_t iv, uint32_t key, int n)
{
    const uint32_t was = rot12(iv, pc_of(pit + off));
    int p = pit, d = n < 0 ? -1 : 1, left = n < 0 ? -n : n, k;
    for (k = 0; k < 36 && left; k++) {
        uint32_t t;
        p += d;
        t = rot12(iv, pc_of(p + off));
        if (!(t & ~key) && (iv == 1 || (t & was))) left--;    /* (a chord keeps a note of the one it replaces) */
    }
    return left || p < PIT_LO || p > PIT_HI ? pit : p;
}

/* for the LFOs: is there a key to keep to? (B, S or M has notes) */
static int has_line(const pattern_t *pat)
{
    int l, s;
    for (l = 0; l < TRK_PERC; l++)
        for (s = 0; s < (pat->t[l].len ? pat->t[l].len : STEPS); s++) if (trk_step(&pat->t[l], s)->on) return 1;
    return 0;
}
int rnd_key_snap(int lane, int pit, int off)
{
    const pattern_t *pat = &S.pat[Q.cur_slot];
    const int want = pit + off, dir = off < 0 ? -1 : 1;
    uint32_t key, iv;
    int o, m, d, t;
    if (!has_line(pat)) return want;
    key = ev_key(pat, 0);
    iv = ev_voice(lane, &o);
    for (m = 0; m < 2; m++)                        /* the whole chord in the key; failing that, its root */
        for (d = 0; d <= 6; d++)
            for (t = 0; t < 2; t++) {
                const int q = want + (t ? -dir : dir) * d;
                if (!(rot12(m ? 1u : iv, pc_of(q + o)) & ~key)) return q;
            }
    return want;
}
int rnd_chord_snap(int lane, int pit, int want)
{
    const pattern_t *pat = &S.pat[Q.cur_slot];
    const int at = pl_clampi((int)((float)want * (11.22f / 127.0f)), 0, 10);
    uint32_t key;
    int o, d, t;
    if (!has_line(pat)) return want;
    key = ev_key(pat, 0);
    (void)ev_voice(lane, &o);
    for (d = 0; d <= 10; d++)
        for (t = -1; t <= 1; t += 2) {
            const int c = at + t * d;
            if (c < 0 || c > 10) continue;
            if (!(rot12(CHORD_TONES[c], pc_of(pit + o)) & ~key)) return (int)(((float)c + 0.5f) * (127.0f / 11.22f));
        }
    return -1;
}

uint32_t rnd_key_of(int slot) { return has_line(&S.pat[slot]) ? ev_key(&S.pat[slot], 0) : 0u; }

int rnd_key_step(const float *p, int tune, uint32_t key, int pit, int dir)
{
    int o, m, d;
    uint32_t iv;
    if (!key) return pit + dir;
    iv = voice_of(p, tune, &o);
    for (m = 0; m < 2; m++)                        /* the whole chord in the key; failing that, its root */
        for (d = 1; d <= 12; d++) {
            const int q = pit + dir * d;
            if (!(rot12(m ? 1u : iv, pc_of(q + o)) & ~key)) return q;
        }
    return pit + dir;
}

int rnd_chord_step(const float *p, int tune, uint32_t key, int pit, int at, int dir)
{
    int o, c;
    (void)voice_of(p, tune, &o);
    for (c = at + dir; c >= 0 && c <= 10; c += dir)
        if (!key || !(rot12(CHORD_TONES[c], pc_of(pit + o)) & ~key)) return c;
    return at;
}

static const step_t *ev_model(const track_t *tr, int s, int len);

static int ev_set(int i, int s, int op, int arg) { Q.ev[i][s].op = (int8_t)op; Q.ev[i][s].arg = (int8_t)arg; return 1; }

/* B, S and M, each by its role. The first note of a line stays where and what it is for the bass, and is never
 * dropped for the others; no ratchets; every note brought in is in the key. */
static int ev_line(const pattern_t *pat, int i)
{
    const track_t *tr = &pat->t[i];
    const int len = pl_mini(trk_len(tr), STEPS);
    const uint32_t key = ev_key(pat, 0);
    int first = 0, off, tries, s;
    const uint32_t iv = ev_voice(i, &off);
    while (first < len && !tr->s0[first].on) first++;
    for (tries = 0; tries < 8; tries++) {
        const int kind = rnd(0, 99), near = (rnd(0, 1) ? 1 : -1) * (rnd(0, 3) ? 1 : 2);
        s = rnd(0, len - 1);
        if (Q.ev[i][s].op != EV_NONE) continue;
        if (tr->s0[s].on) {
            const int pit = tr->s0[s].pit, to = key_move(pit, off, iv, key, near);
            if (s == first) {                                 /* where the line lands: only its weight changes */
                if (i != 0 && kind < 30) return ev_set(i, s, EV_ACC, rnd(0, 1) ? 2 : -2);
                continue;
            }
            const int oct = pit + 12 <= PIT_HI && (i == 2 || rnd(0, 1) || pit - 12 < PIT_LO) ? 12 : -12;
            if (i == 0) {                                     /* bass: an octave jump, an accent, a breath */
                if (kind < 40) return ev_set(i, s, EV_PITCH, oct);
                if (kind < 75) return ev_set(i, s, EV_ACC, rnd(0, 1) ? 2 : -2);
                return ev_set(i, s, EV_DROP, 0);
            }
            if (i == 1) {                                     /* synth: accents, a stab dropped or pushed, a new voicing */
                if (kind < 30) return ev_set(i, s, EV_ACC, rnd(0, 1) ? 2 : -2);
                if (kind < 45 && s != first) return ev_set(i, s, EV_DROP, 0);
                if (kind < 60 && s != first) {                /* pushed a step */
                    const int d = rnd(0, 1) ? 1 : -1, t = (s + d + len) % len;
                    if (tr->s0[t].on || Q.ev[i][t].op != EV_NONE) continue;
                    Q.ev[i][s].op = EV_DROP;
                    return ev_set(i, t, d > 0 ? EV_FROM_L : EV_FROM_R, 0);
                }
            } else {                                          /* melody: neighbouring notes, an octave, accents */
                if (kind >= 55 && kind < 65 && pit + 12 <= PIT_HI) return ev_set(i, s, EV_PITCH, 12);
                if (kind >= 65 && kind < 82) return ev_set(i, s, EV_ACC, rnd(0, 1) ? 2 : -2);
                if (kind >= 82 && s != first) return ev_set(i, s, EV_DROP, 0);
                if (kind >= 55) continue;
            }
            if (to != pit) return ev_set(i, s, EV_PITCH, to - pit);
        } else {                                              /* a rest */
            const step_t *m = ev_model(tr, s, len);
            if (!m) continue;
            if (i == 0) {                                     /* bass: a pickup into the next time round */
                if (s < len - 4) continue;
                return ev_set(i, s, EV_ADD, key_move(tr->s0[first].pit, off, iv, key, rnd(0, 1) ? 1 : -1));
            }
            if (s < len - 4 && rnd(0, 2)) continue;           /* the others: mostly an answer at the bar's end */
            return ev_set(i, s, EV_ADD, i == 1 && rnd(0, 1) ? m->pit : key_move(m->pit, off, iv, key, near));
        }
    }
    return 0;
}

static int ev_mutate(const pattern_t *pat, int i)
{
    const track_t *tr = &pat->t[i];                        /* i: a lane */
    const int trk = i - TRK_PERC;                          /* a drum's role */
    int len = pl_mini(trk_len(tr), STEPS), tries, s;
    if (!ev_has_notes(tr, len)) return 0;
    if (i < TRK_PERC) return ev_line(pat, i);
    for (tries = 0; tries < 6; tries++) {
        int kind = rnd(0, 99);
        s = rnd(0, len - 1);
        if (Q.ev[i][s].op != EV_NONE) continue;
        if (trk == 0 && s == 0) continue;                     /* the kick on 1 holds the floor */
        if (tr->s0[s].on) {                                    /* a note: thin, ratchet, accent, slip */
            if (trk == 0 ? kind < 45 : trk == 2 ? kind < 25 : kind < 30) {   /* slip one step (kick, perc) or drop */
                int d = rnd(0, 1) ? 1 : -1, t = (s + d + len) % len;
                if ((trk == 0 || trk == 3) && !tr->s0[t].on && Q.ev[i][t].op == EV_NONE && !(trk == 0 && t == 0)) {
                    Q.ev[i][s].op = EV_DROP;
                    Q.ev[i][t].op = d > 0 ? EV_FROM_L : EV_FROM_R;
                    return 1;
                }
                if (trk != 0 || rnd(0, 2) == 0) { Q.ev[i][s].op = EV_DROP; return 1; }
            } else if (kind < 70 && (trk == 2 || (trk == 1 && s >= len - 4) || trk == 3)) {
                Q.ev[i][s].op = EV_RAT;                       /* hats roll, a snare flams at the bar's end */
                Q.ev[i][s].arg = (int8_t)(trk == 2 && rnd(0, 2) == 0 ? 3 : 2);
                return 1;
            } else {
                Q.ev[i][s].op = EV_ACC;
                Q.ev[i][s].arg = (int8_t)(rnd(0, 1) ? 2 : -2);
                return 1;
            }
        } else {                                              /* a rest: a ghost note */
            int near = tr->s0[(s + len - 1) % len].on || tr->s0[(s + 1) % len].on;
            if (trk == 0 && (s % 2 == 0 || rnd(0, 2))) continue;       /* a ghost kick only off the beat, seldom */
            if (trk == 1 && !near && rnd(0, 1)) continue;               /* snare ghosts hug the backbeat */
            Q.ev[i][s].op = EV_GHOST;
            Q.ev[i][s].arg = (int8_t)(trk == 0 ? rnd(3, 4) : rnd(2, 3));
            return 1;
        }
    }
    return 0;
}

static const int EV_WEIGHT[NLANE] = {10, 12, 18, 8, 16, 22, 14};   /* by lane (B S M, D-K S H P): where changes go */

void ev_bar(uint32_t bar)
{
    const pattern_t *pat = &S.pat[Q.cur_slot];
    int every = 1 << Q.ev_every, phrase = every < 4 ? 4 : every * 2, i, s, n;
    if (!Q.ev_amt) { Q.ev_fill = 0; Q.ev_sub = 0; return; }
    if (Q.ev_slot != Q.cur_slot) { pl_memset(Q.ev, 0, sizeof Q.ev); Q.ev_slot = Q.cur_slot; }
    /* the last bar of a phrase: a fill, the more evolve the likelier */
    Q.ev_fill = (int)(bar % (uint32_t)phrase) == phrase - 1 && Q.ev_amt >= 20 && rnd(1, 100) <= Q.ev_amt;
    /* past 60, now and then the phrase turns around (ev_turn): a tritone substitution, or past 85, where the key
     * is major and there are notes enough to carry four chords, Coltrane changes */
    Q.ev_sub = (int)(bar % (uint32_t)phrase) == phrase - 1 && Q.ev_amt > 60 && rnd(1, 100) <= (Q.ev_amt - 60) * 2;
    if (Q.ev_sub && ev_key(pat, &Q.ev_tonic) == rot12(0xAB5, Q.ev_tonic) && Q.ev_amt > 85) {
        int notes = 0;
        for (i = 0; i < TRK_PERC; i++) {
            const int len = trk_len(&pat->t[i]);
            for (s = len - 8; s < len; s++) notes += s >= 0 && trk_step(&pat->t[i], s)->on;
        }
        if (notes >= 3) Q.ev_sub = 2;
    }
    if (bar == 0 || bar % (uint32_t)every) return;
    /* home now and then (less, the more evolve); else half the changes carry on */
    if (rnd(1, 100) <= 30 - Q.ev_amt / 5) pl_memset(Q.ev, 0, sizeof Q.ev);
    else
        for (i = 0; i < NLANE; i++)
            for (s = 0; s < STEPS; s++)
                if (Q.ev[i][s].op != EV_NONE && rnd(0, 1)) {
                    int o = Q.ev[i][s].op;
                    Q.ev[i][s].op = EV_NONE;
                    if (o == EV_FROM_L || o == EV_FROM_R) {   /* a slip goes back as a whole */
                        int len = pl_mini(trk_len(&pat->t[i]), STEPS), f = (s + (o == EV_FROM_L ? -1 : 1) + len) % len;
                        if (Q.ev[i][f].op == EV_DROP) Q.ev[i][f].op = EV_NONE;
                    }
                }
    n = 1 + Q.ev_amt * 6 / 100;
    while (n-- > 0) {
        int r = rnd(0, 99), t = 0;
        while (t < NLANE - 1 && r >= EV_WEIGHT[t]) { r -= EV_WEIGHT[t]; t++; }
        if (CH[lane_trk(t)].mute || (t >= TRK_PERC && snd_muted(TRK_PERC, t - TRK_PERC))) continue;
        ev_mutate(pat, t);
    }
    {   /* the die shows a new face */
        int f = Q.ev_face;
        while (f == Q.ev_face) f = rnd(1, 6);
        Q.ev_face = f;
    }
}

/* the note before s on the track (a ghost's model), or 0 */
static const step_t *ev_model(const track_t *tr, int s, int len)
{
    int k;
    for (k = 1; k <= len; k++) { const step_t *m = trk_step(tr, (s - k + len * 2) % len); if (m->on) return m; }
    return 0;
}

/* The turnarounds at the end of a phrase, both pulling back onto the downbeat (Q.ev_sub):
 *  1  tritone substitution: bII7, half a step above home, over the last four steps
 *  2  Coltrane changes, round the key centres a major third apart: bVImaj7 VII7 IIImaj7 V7, two steps each
 * A substitute chord has to share a tone with what the lines are playing there (the original chord), so the
 * landing still sounds meant; where it shares none, the notes stay as written. The bass takes each chord's root
 * (and steps in where it has nothing there), a chord voice the root that fits best, the others the nearest tone
 * the two chords share, its guide tones (3rd, 7th) first. */
static uint32_t ev_held(int from, int wide)   /* the original chord: what B S M sound over those steps */
{
    uint32_t held = 0;
    int l, k;
    for (l = 0; l < TRK_PERC; l++) {
        const track_t *tr = &S.pat[Q.cur_slot].t[l];
        const int len = trk_len(tr);
        const step_t *m;
        int off, any = 0;
        const uint32_t iv = ev_voice(l, &off);
        for (k = from; k < from + wide && k < len; k++)
            if (trk_step(tr, k)->on) { held |= rot12(iv, pc_of(trk_step(tr, k)->pit + off)); any = 1; }
        if (!any && (m = ev_model(tr, from, len)) != 0) held |= rot12(iv, pc_of(m->pit + off));   /* (a note still ringing) */
    }
    return held;
}
static const step_t *ev_turn(int ch, const track_t *tr, const step_t *e, int play, int len)
{
    static const uint8_t ROOT[5] = {1, 8, 11, 4, 7};
    static const uint16_t TONES[5] = {0x922, 0x189, 0xA48, 0x918, 0x8A4};   /* from the tonic */
    static const uint16_t GUIDE[5] = {0x820, 0x081, 0x208, 0x108, 0x820};   /* their 3rds and 7ths */
    static step_t v;
    const int span = Q.ev_sub == 2 ? 8 : 4, at = play - (len - span);
    const int c = Q.ev_sub == 2 ? 1 + at / 2 : 0;
    const int wide = Q.ev_sub == 2 ? 2 : 4, from = Q.ev_sub == 2 ? len - span + (at & ~1) : len - span;
    int off, d, k, best = 100000, pick, lead = 0;
    uint32_t iv, chord, shared;
    if (at < 0) return e;
    chord = rot12(TONES[c], Q.ev_tonic);
    shared = chord & ev_held(from, wide);
    if (!shared) return e;                                    /* nothing in common: left as written */
    if (e && e->on) v = *e;
    else {                                                    /* the bass fills a chord it would leave out */
        const step_t *m;
        if (ch != 0 || play != from + (Q.ev_sub == 2 ? 0 : 2)) return e;
        for (k = from; k < from + wide; k++) if (tr->s0[k].on) return e;
        if (!(m = ev_model(tr, play, len))) return e;
        v = *m; v.on = 1; v.prob = 100; v.met = 1; v.mph = 0; v.rat = 1; v.dly = 0;
    }
    iv = ev_voice(ch, &off);
    for (d = 1; d < TRK_PERC; d++)                            /* is anyone above the bass playing here? */
        for (k = from; k < from + wide && k < len; k++) lead |= trk_step(&S.pat[Q.cur_slot].t[d], k)->on;
    pick = v.pit;
    for (d = -6; d <= 6; d++) {
        const int p = v.pit + d, pc = pc_of(p + off);
        uint32_t out;
        int score = d < 0 ? -d : d;
        if (p < PIT_LO || p > PIT_HI) continue;
        for (out = rot12(iv, pc) & ~chord; out; out &= out - 1) score += 100;
        if ((ch == 0 || iv != 1) && pc != (Q.ev_tonic + ROOT[c]) % 12) score += 10;
        if (!((chord >> pc) & 1u)) score += 1000;
        if (ch != 0 || !lead) {                               /* carry the common tone (a bass alone does) */
            if (!(rot12(iv, pc) & shared)) score += 50;
            if (iv == 1 && !((rot12(GUIDE[c], Q.ev_tonic) >> pc) & 1u)) score += 2;
        }
        if (score < best) { best = score; pick = p; }
    }
    v.pit = (int8_t)pick;
    return &v;
}

static const step_t *ev_varied(int ch, const track_t *tr, int play, int len);
const step_t *ev_step(int ch, const track_t *tr, int play, int len)
{
    const step_t *e = ev_varied(ch, tr, play, len);
    return Q.ev_sub && ch < TRK_PERC && len >= 8 ? ev_turn(ch, tr, e, play, len) : e;
}

static const step_t *ev_varied(int ch, const track_t *tr, int play, int len)
{
    static step_t v;
    const step_t *o = trk_step(tr, play);
    const int in_bar = play % STEPS;                          /* (the changes are a bar's: over a long track too) */
    const int fill_at = len > STEPS ? in_bar - (STEPS - 4) : play - (len - 4);
    int op = Q.ev_slot == Q.cur_slot ? Q.ev[ch][in_bar].op : EV_NONE, arg = Q.ev[ch][in_bar].arg;
    if (Q.ev_fill && fill_at >= 0 && (ch == TRK_PERC + 1 || ch == TRK_PERC + 2)) {   /* a fill: the snare builds, the hats roll */
        const step_t *m = o->on ? o : ev_model(tr, play, len);
        if (!m) return o;
        v = *m;
        v.on = 1; v.prob = 100; v.met = 1;
        if (ch == TRK_PERC + 1) { v.vol = (int8_t)pl_clampi(3 + fill_at * 2, 1, 8); v.rat = fill_at == 3 ? 2 : 1; }
        else if (o->on) v.rat = 2;
        else return o;
        return &v;
    }
    switch (op) {
    case EV_DROP: return 0;
    case EV_GHOST: {
        const step_t *m;
        if (o->on) return o;                                  /* (a note came since) */
        if (!(m = ev_model(tr, play, len))) return o;
        v = *m; v.on = 1; v.vol = (int8_t)arg; v.prob = 100; v.met = 1; v.rat = 1; v.dly = 0;
        return &v;
    }
    case EV_FROM_L: case EV_FROM_R: {
        const step_t *m = trk_step(tr, (play + (op == EV_FROM_L ? -1 : 1) + len) % len);
        return m->on && !o->on ? m : o;
    }
    case EV_RAT:
        if (!o->on) return o;
        v = *o; v.rat = (int8_t)arg;
        return &v;
    case EV_PITCH:
        if (!o->on) return o;
        v = *o; v.pit = (int8_t)pl_clampi(o->pit + arg, PIT_LO, PIT_HI);
        return &v;
    case EV_ADD: {
        const step_t *m;
        if (o->on || !(m = ev_model(tr, play, len))) return o;
        v = *m; v.on = 1; v.pit = (int8_t)arg; v.vol = (int8_t)pl_maxi(m->vol - 1, 1);
        v.len = (int8_t)pl_mini(m->len, 6); v.prob = 100; v.met = 1; v.mph = 0; v.rat = 1; v.dly = 0;
        return &v;
    }
    case EV_ACC:
        if (!o->on) return o;
        v = *o; v.vol = (int8_t)pl_clampi(o->vol + arg, 1, 8);
        return &v;
    default:
        return o;
    }
}

int ev_any(void)
{
    int i, s;
    if (!Q.ev_amt || Q.ev_slot != Q.cur_slot) return 0;
    for (i = 0; i < NLANE; i++) for (s = 0; s < STEPS; s++) if (Q.ev[i][s].op != EV_NONE) return 1;
    return 0;
}

static int ev_commit(int dst, int clear)
{
    const pattern_t *src = &S.pat[Q.cur_slot];
    pattern_t *out;
    static step_t nt[STEPS];
    int i, s, pg;
    if (!ev_any()) return 0;
    if (dst != Q.cur_slot) pattern_copy(dst, Q.cur_slot);   /* a new pattern: the notes and the kit, then the variation on top */
    out = &S.pat[dst];
    for (i = 0; i < NLANE; i++) {
        const track_t *tr = &src->t[i];
        int len = trk_len(tr), f = Q.ev_fill, sub = Q.ev_sub;
        Q.ev_fill = 0; Q.ev_sub = 0;                          /* a fill and a turnaround are moments, not the pattern */
        for (pg = 0; pg < trk_npages(tr); pg++) {
            int any = 0;
            for (s = 0; s < STEPS; s++) {
                const int at = pg * STEPS + s;
                const step_t *e = at < len ? ev_step(i, tr, at, len) : trk_step(tr, at);
                if (e) nt[s] = *e;
                else { nt[s] = *trk_step(tr, at); nt[s].on = 0; }
                any |= nt[s].on | trk_step(tr, at)->on;
            }
            if (any) (void)trk_page_put(&out->t[i], pg, nt);
        }
        Q.ev_fill = f; Q.ev_sub = sub;
    }
    if (clear) pl_memset(Q.ev, 0, sizeof Q.ev);
    return 1;
}

int ev_keep(void) { return ev_commit(Q.cur_slot, 1); }

int ev_save_new(void)                                         /* -1: nothing to keep, -2: no free pattern, -3: no room */
{
    int k, dst = -1;                                          /* the variation if one runs, else the pattern as it is
                                                               * (a roll on the RANDOM page, kept as a new pattern) */
    if (!ev_any() && !pattern_has_notes(Q.cur_slot)) return -1;
    for (k = 1; k < SLOTS; k++) {
        int c = (Q.cur_slot + k) % SLOTS;
        if (!pattern_has_notes(c)) { dst = c; break; }
    }
    if (dst < 0) return -2;
    undo_touch(U_PATTERN, dst, 0);
    if (ev_any()) return ev_commit(dst, 0) ? dst : -3;
    pattern_copy(dst, Q.cur_slot);
    return dst;
}
