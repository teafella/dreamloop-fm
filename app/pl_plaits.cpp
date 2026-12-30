/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: Plaits' engines (app/plaits/: Mutable Instruments, Emilie Gillet, MIT; made by
 * tools/vendor_plaits.py) as drum-machine voices. The voice around an engine follows plaits/dsp/voice.cc with
 * TRIGGER patched: a hit pings the low-pass gate, DECAY sets its time; the engines that envelope themselves
 * play as they are, and on the physical ones and drums DECAY is their MORPH.
 * One unit on purpose: a small build, no static constructors (engines are placed when first played). */
#define TEST 1                                   /* stmlib: plain C++, no ARM assembly */
#include <stddef.h>
#include <stdint.h>
struct pl_place_t {};                    /* our own placement new: there is no <new> on the device */
inline void *operator new(__SIZE_TYPE__, void *p, pl_place_t) noexcept { return p; }
#include "pl_plaits.h"
#include "pl_port.h"

#include "plaits/dsp/engine/additive_engine.h"
#include "plaits/dsp/engine/bass_drum_engine.h"
#include "plaits/dsp/engine/chord_engine.h"
#include "plaits/dsp/engine/fm_engine.h"
#include "plaits/dsp/engine/grain_engine.h"
#include "plaits/dsp/engine/hi_hat_engine.h"
#include "plaits/dsp/engine/modal_engine.h"
#include "plaits/dsp/engine/noise_engine.h"
#include "plaits/dsp/engine/particle_engine.h"
#include "plaits/dsp/engine/snare_drum_engine.h"
#include "plaits/dsp/engine/speech_engine.h"
#include "plaits/dsp/engine/string_engine.h"
#include "plaits/dsp/engine/swarm_engine.h"
#include "plaits/dsp/engine/virtual_analog_engine.h"
#include "plaits/dsp/engine/waveshaping_engine.h"
#include "plaits/dsp/engine/wavetable_engine.h"
#include "plaits/dsp/engine2/chiptune_engine.h"
#include "plaits/dsp/engine2/phase_distortion_engine.h"
#include "plaits/dsp/engine2/six_op_engine.h"
#include "plaits/dsp/engine2/string_machine_engine.h"
#include "plaits/dsp/engine2/virtual_analog_vcf_engine.h"
#include "plaits/dsp/engine2/wave_terrain_engine.h"
#include "plaits/dsp/envelope.h"
#include "plaits/resources.h"
#include "stmlib/dsp/limiter.h"
#include "stmlib/dsp/filter.h"

using namespace plaits;

namespace {

enum { SELF = 1,          /* envelopes itself: DECAY is its MORPH */
       SIXOP = 2 };       /* envelopes itself, DECAY holds its gate */

struct def_t {
    const char *name;
    uint8_t flags, base;                 /* base: the MIDI note at TUNE 0 */
    uint8_t harm, timbre, morph;         /* the knobs' defaults */
    float out, aux;                      /* voice.cc's gains: negative = through the limiter */
};
const def_t DEF[PLTS_N] = {
    {"VA", 0, 48, 20, 64, 64, 0.8f, 0.8f},     {"WSHAPE", 0, 48, 50, 64, 64, 0.7f, 0.6f},
    {"FM", 0, 48, 30, 50, 64, 0.6f, 0.6f},     {"GRAIN", 0, 48, 50, 60, 64, 0.7f, 0.6f},
    {"ADDTV", 0, 48, 40, 64, 40, 0.8f, 0.8f},  {"WTABLE", 0, 48, 30, 40, 40, 0.6f, 0.6f},
    {"CHORD", 0, 48, 40, 60, 50, 0.8f, 0.8f},  {"SPEECH", 0, 48, 40, 64, 64, -0.7f, 0.8f},
    {"SWARM", 0, 48, 40, 60, 64, -3.0f, 1.0f}, {"NOISE", 0, 60, 40, 64, 40, -1.0f, -1.0f},
    {"PARTCL", 0, 60, 60, 64, 40, -2.0f, 1.0f},{"STRING", SELF, 45, 40, 70, 64, -1.0f, 0.8f},
    {"MODAL", SELF, 52, 50, 60, 64, -1.0f, 0.8f},{"BD", SELF, 33, 40, 50, 64, 0.8f, 0.8f},
    {"SD", SELF, 50, 60, 50, 64, 0.8f, 0.8f},  {"HH", SELF, 66, 50, 60, 64, 0.8f, 0.8f},
    {"VAVCF", 0, 36, 40, 70, 40, 1.0f, 1.0f},  {"PDIST", 0, 48, 30, 60, 40, 0.7f, 0.7f},
    {"6OP-A", SIXOP, 48, 0, 64, 64, 1.0f, 1.0f},{"6OP-B", SIXOP, 48, 0, 64, 64, 1.0f, 1.0f},
    {"6OP-C", SIXOP, 48, 0, 64, 64, 1.0f, 1.0f},{"TERRN", 0, 48, 30, 64, 40, 0.7f, 0.7f},
    {"STRMCH", 0, 48, 20, 64, 40, 0.8f, 0.8f}, {"CHIP", 0, 48, 30, 40, 64, 0.5f, 0.5f},
};

#define NONE {"-", HF_INT, 0, 0, 0}
#define PCT(l, d) {l, HF_PCT, 0, 127, d}
#define TUNE {"TUNE", HF_SEMI, -24, 24, 0}
#define OSC(h, t, m) {TUNE, PCT("DECAY", 60), PCT("HARM", h), PCT("TIMBR", t), PCT("MORPH", m), PCT("AUX", 0), \
                      PCT("LPGTONE", 64), {"T.SWEEP", HF_INT, -64, 63, 0}}
#define SLF(h, t) {TUNE, PCT("DECAY", 64), PCT("HARM", h), PCT("TIMBR", t), NONE, PCT("AUX", 0), NONE, \
                   {"T.SWEEP", HF_INT, -64, 63, 0}}
#define SIX {TUNE, PCT("DECAY", 60), PCT("PATCH", 0), PCT("TIMBR", 64), PCT("MORPH", 64), NONE, NONE, NONE}
const hort_knob_t KNOB[PLTS_N][HORT_NKNOB] = {
    OSC(20, 64, 64), OSC(50, 64, 64), OSC(30, 50, 64), OSC(50, 60, 64), OSC(40, 64, 40), OSC(30, 40, 40),
    OSC(40, 60, 50), OSC(40, 64, 64), OSC(40, 60, 64), OSC(40, 64, 40), OSC(60, 64, 40),
    SLF(40, 70), SLF(50, 60), SLF(40, 50), SLF(60, 50), SLF(50, 60),
    OSC(40, 70, 40), OSC(30, 60, 40), SIX, SIX, SIX, OSC(30, 64, 40), OSC(20, 64, 40), OSC(30, 40, 64),
};

/* the memory a channel's engine lives in: the object and its buffers */
template <class A, class B> struct bigger { static const size_t v = sizeof(A) > B::v ? sizeof(A) : B::v; };
struct zero_t { static const size_t v = 0; };
const size_t OBJ = bigger<VirtualAnalogEngine, bigger<WaveshapingEngine, bigger<FMEngine, bigger<GrainEngine,
    bigger<AdditiveEngine, bigger<WavetableEngine, bigger<ChordEngine, bigger<SpeechEngine, bigger<SwarmEngine,
    bigger<NoiseEngine, bigger<ParticleEngine, bigger<StringEngine, bigger<ModalEngine, bigger<BassDrumEngine,
    bigger<SnareDrumEngine, bigger<HiHatEngine, bigger<VirtualAnalogVCFEngine, bigger<PhaseDistortionEngine,
    bigger<SixOpEngine, bigger<WaveTerrainEngine, bigger<StringMachineEngine, bigger<ChiptuneEngine,
    zero_t> > > > > > > > > > > > > > > > > > > > > >::v;
/* a channel's memory holds the object with its buffers behind it: the six-op has the largest object (and 732 B
 * of buffers), the string the largest buffers (5.3 KB). hort_test plays every engine: too small would crash. */
const size_t MEM = OBJ + 768 > 5600 ? OBJ + 768 : 5600, SHARED = 16384;

#define BLK ((int)kBlockSize)            /* 12: Plaits' envelope times assume it */

struct channel_t {
    uint8_t mem[MEM] __attribute__((aligned(8)));
    Engine *e;
    DecayEnvelope decay;
    LPGEnvelope lpg;
    stmlib::Limiter lim_out, lim_aux;
    stmlib::Svf gate_filter;
    float buf[BLK], vca;
    float note, harm, timbre, morph, aux, colour, dec, env, accent;
    float m_add; uint8_t m_knob;         /* envelope 2, from the engine */
    int32_t gate, age, quiet;
    uint8_t model, trig, rd, active;
};
#define M_(j) (c.m_knob == (j) ? c.m_add : 0.0f)
channel_t ch_[HORT_NCH] PL_POOL;
uint8_t shared_[SHARED] PL_RAMBUF;       /* the particle engine's diffuser */
int owner_ PL_POOL;                      /* .. the channel that last struck it */

template <class T> Engine *place(channel_t &c, uint8_t *buffers)
{
    T *e = new (c.mem, pl_place_t()) T;
    const size_t used = (sizeof(T) + 7) & ~(size_t)7;
    stmlib::BufferAllocator a(buffers ? buffers : c.mem + used, buffers ? SHARED : MEM - used);
    e->Init(&a);
    return e;
}

void load(channel_t &c, int m)
{
    pl_memset(c.mem, 0, sizeof c.mem);
    switch (m) {
    case 0: c.e = place<VirtualAnalogEngine>(c, 0); break;
    case 1: c.e = place<WaveshapingEngine>(c, 0); break;
    case 2: c.e = place<FMEngine>(c, 0); break;
    case 3: c.e = place<GrainEngine>(c, 0); break;
    case 4: c.e = place<AdditiveEngine>(c, 0); break;
    case 5: c.e = place<WavetableEngine>(c, 0); break;
    case 6: c.e = place<ChordEngine>(c, 0); break;
    case 7: c.e = place<SpeechEngine>(c, 0); break;
    case 8: c.e = place<SwarmEngine>(c, 0); break;
    case 9: c.e = place<NoiseEngine>(c, 0); break;
    case 10: c.e = place<ParticleEngine>(c, shared_); break;
    case 11: c.e = place<StringEngine>(c, 0); break;
    case 12: c.e = place<ModalEngine>(c, 0); break;
    case 13: c.e = place<BassDrumEngine>(c, 0); break;
    case 14: c.e = place<SnareDrumEngine>(c, 0); break;
    case 15: c.e = place<HiHatEngine>(c, 0); break;
    case 16: c.e = place<VirtualAnalogVCFEngine>(c, 0); break;
    case 17: c.e = place<PhaseDistortionEngine>(c, 0); break;
    case 18: case 19: case 20: c.e = place<SixOpEngine>(c, 0); break;
    case 21: c.e = place<WaveTerrainEngine>(c, 0); break;
    case 22: c.e = place<StringMachineEngine>(c, 0); break;
    default: {
        ChiptuneEngine *e;
        c.e = place<ChiptuneEngine>(c, 0);
        e = static_cast<ChiptuneEngine *>(c.e);
        e->set_envelope_shape(ChiptuneEngine::NO_ENVELOPE);
        break;
    }
    }
    c.e->LoadUserData(m >= 18 && m <= 20 ? fm_patches_table[m - 18] : NULL);
    c.e->Reset();
    c.lim_out.Init();
    c.lim_aux.Init();
    c.gate_filter.Init();
    c.decay.Init();
    c.lpg.Init();
    c.model = (uint8_t)m;
}

float clip01(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }

void block(channel_t &c, int n)          /* the next BLK samples into buf */
{
    const def_t &d = DEF[c.model];
    float out[BLK], aux[BLK], peak = 0.0f;
    EngineParameters p;
    bool enveloped = d.flags != 0;
    const float short_decay = (200.0f * BLK) / kSampleRate * stmlib::SemitonesToRatio(-96.0f * c.dec);
    int i;
    c.decay.Process(short_decay * 2.0f);
    p.trigger = c.trig ? TRIGGER_RISING_EDGE | TRIGGER_HIGH : c.age < c.gate ? TRIGGER_HIGH : TRIGGER_LOW;
    c.trig = 0;
    p.note = c.note;
    p.harmonics = clip01(c.harm + M_(2));
    p.timbre = clip01(c.timbre + c.env * c.decay.value() + M_(3));
    p.morph = clip01(c.morph + M_(4));
    p.accent = c.accent;
    if (c.model == 10) static_cast<ParticleEngine *>(c.e)->diffuse_ = owner_ == n;
    /* the 2 op FM engine renders its sub only when the AUX mix lets it be heard (what it does not render is not read) */
    const bool aux_heard = !(c.model == 2 && clip01(c.aux + M_(5)) <= 0.0f);
    c.e->Render(p, out, aux_heard ? aux : NULL, BLK, &enveloped);
    if (c.model == 23) enveloped = false;     /* CHIP without its own envelope sustains: gate it */
    if (d.out < 0.0f) c.lim_out.Process(-d.out, out, BLK);
    if (aux_heard && d.aux < 0.0f) c.lim_aux.Process(-d.aux, aux, BLK);
    {
        const float a = (d.out < 0.0f ? 1.0f : d.out) * (1.0f - clip01(c.aux + M_(5))), b = (d.aux < 0.0f ? 1.0f : d.aux) * clip01(c.aux + M_(5));
        if (aux_heard) for (i = 0; i < BLK; i++) c.buf[i] = (out[i] * a + aux[i] * b) * 0.6f;
        else for (i = 0; i < BLK; i++) c.buf[i] = (out[i] * a) * 0.6f;
    }
    if (!enveloped) {                    /* the low-pass gate (plaits/dsp/fx/low_pass_gate.h, in float) */
        const float tail = (20.0f * BLK) / kSampleRate * stmlib::SemitonesToRatio(-72.0f * c.dec + 12.0f * clip01(c.colour + M_(6))) - short_decay;
        float g, step;
        c.lpg.ProcessPing(NoteToFrequency(p.note) * (float)BLK * 2.0f, short_decay, tail, clip01(c.colour + M_(6)));
        g = c.vca;
        step = (c.lpg.gain() - g) / (float)BLK;
        c.gate_filter.set_f_q<stmlib::FREQUENCY_DIRTY>(c.lpg.frequency(), 0.4f);
        for (i = 0; i < BLK; i++) {
            const float s = c.buf[i] * g, lp = c.gate_filter.Process<stmlib::FILTER_MODE_LOW_PASS>(s);
            c.buf[i] = lp + (s - lp) * c.lpg.hf_bleed();
            g += step;
        }
        c.vca = c.lpg.gain();
    }
    for (i = 0; i < BLK; i++) {
        const float x = c.buf[i] < 0.0f ? -c.buf[i] : c.buf[i];
        if (x > peak) peak = x;
    }
    c.age += BLK;
    c.quiet = peak < 0.0005f ? c.quiet + 1 : 0;
    if (c.age > c.gate && (c.quiet > 400 || (!enveloped && c.age > 2000 && c.vca < 0.0005f))) c.active = 0;
    if (c.age > 44100 * 8) {             /* nothing rings for ever */
        const float g = 1.0f - (float)(c.age - 44100 * 8) * (1.0f / 22050.0f);
        for (i = 0; i < BLK; i++) c.buf[i] *= g > 0.0f ? g : 0.0f;
        if (g <= 0.0f) c.active = 0;
    }
    c.rd = 0;
}

}  // namespace

extern "C" {

const char *plts_name(int e) { return DEF[(unsigned)e < PLTS_N ? e : 0].name; }
int plts_base(int e) { return DEF[(unsigned)e < PLTS_N ? e : 0].base; }
const hort_knob_t *plts_knob(int e, int i) { return &KNOB[(unsigned)e < PLTS_N ? e : 0][(unsigned)i < HORT_NKNOB ? i : 0]; }

void plts_mod(int n, int knob, float add)
{
    channel_t &c = ch_[n % HORT_NCH];
    c.m_knob = (uint8_t)knob; c.m_add = add;
}

void plts_trigger(int n, int m, const int16_t *k, int nt, int vel)
{
    channel_t &c = ch_[n % HORT_NCH];
    const def_t *d;
    if ((unsigned)m >= PLTS_N) return;
    d = &DEF[m];
    if (!c.e || c.model != m) load(c, m);
    if (m == 10) {
        if (owner_ != n) static_cast<ParticleEngine *>(c.e)->Reset();
        owner_ = n;
    }
    c.note = (float)(d->base + k[0] + nt);
    c.dec = (float)k[1] * (1.0f / 127.0f);
    c.harm = (float)k[2] * (1.0f / 127.0f);
    if (m == 6 || m == 22 || m == 23) {                 /* a chord's HARM: Plaits holds on to its last chord within 0.075 of
                                                         * a step's edge; kept clear of it, so the one named is the one heard */
        const float x = c.harm * 11.22f;                /* (pl_app.h lab_chord) */
        const int i = (int)x;
        if (i <= 10) {
            const float f = x - (float)i;
            c.harm = ((float)i + (i && f < 0.08f ? 0.08f : i < 10 && f > 0.92f ? 0.92f : f)) * (1.0f / 11.22f);
        }
    }
    c.timbre = (float)k[3] * (1.0f / 127.0f);
    c.morph = d->flags & SELF ? c.dec : (float)k[4] * (1.0f / 127.0f);
    c.aux = d->flags & SIXOP ? 0.0f : (float)k[5] * (1.0f / 127.0f);
    c.colour = (float)k[6] * (1.0f / 127.0f);
    c.env = d->flags & SIXOP ? 0.0f : (float)k[7] * (1.0f / 64.0f);
    c.accent = (float)vel * (1.0f / 127.0f);
    c.m_knob = 0; c.m_add = 0.0f;
    c.gate = d->flags & SIXOP ? (int32_t)(2205.0f * stmlib::SemitonesToRatio((float)k[1] * (72.0f / 127.0f))) : 64;
    c.age = 0;
    c.quiet = 0;
    c.trig = 1;
    c.rd = BLK;                            /* (the new note from the first sample: pl_engine.c smooths the step) */
    c.active = 1;
    c.decay.Trigger();
    c.lpg.Trigger();
}

int plts_render(int n, float *out, int len)
{
    channel_t &c = ch_[n % HORT_NCH];
    int i;
    while (len > 0) {
        int m;
        if (c.rd >= BLK) {
            if (!c.active) {
                while (len--) *out++ = 0.0f;
                return 0;
            }
            block(c, n % HORT_NCH);
        }
        m = BLK - c.rd;
        if (m > len) m = len;
        for (i = 0; i < m; i++) out[i] = c.buf[c.rd + i];
        c.rd = (uint8_t)(c.rd + m);
        out += m;
        len -= m;
    }
    return c.active || c.rd < BLK;
}

void plts_reset(void)
{
    int i;
    pl_memset(shared_, 0, sizeof shared_);
    for (i = 0; i < HORT_NCH; i++) {
        pl_memset(&ch_[i], 0, sizeof ch_[i]);
        ch_[i].rd = BLK;
    }
    owner_ = 0;
}

}  // extern "C"

extern "C" __attribute__((weak)) void __cxa_pure_virtual(void) {}

/* the engines and what they use */
#include "plaits/dsp/chords/chord_bank.cc"
#include "plaits/dsp/engine/additive_engine.cc"
#include "plaits/dsp/engine/bass_drum_engine.cc"
#include "plaits/dsp/engine/chord_engine.cc"
#include "plaits/dsp/engine/fm_engine.cc"
#include "plaits/dsp/engine/grain_engine.cc"
#include "plaits/dsp/engine/hi_hat_engine.cc"
#include "plaits/dsp/engine/modal_engine.cc"
#include "plaits/dsp/engine/noise_engine.cc"
#include "plaits/dsp/engine/particle_engine.cc"
#include "plaits/dsp/engine/snare_drum_engine.cc"
#include "plaits/dsp/engine/speech_engine.cc"
#include "plaits/dsp/engine/string_engine.cc"
#include "plaits/dsp/engine/swarm_engine.cc"
#include "plaits/dsp/engine/virtual_analog_engine.cc"
#include "plaits/dsp/engine/waveshaping_engine.cc"
#include "plaits/dsp/engine/wavetable_engine.cc"
#include "plaits/dsp/engine2/chiptune_engine.cc"
#include "plaits/dsp/engine2/phase_distortion_engine.cc"
#include "plaits/dsp/engine2/six_op_engine.cc"
#define kRegistrationTableSize kStringMachineTableSize   /* chord_engine.cc has the same names */
#define registrations string_machine_registrations
#include "plaits/dsp/engine2/string_machine_engine.cc"
#undef kRegistrationTableSize
#undef registrations
#include "plaits/dsp/engine2/virtual_analog_vcf_engine.cc"
#include "plaits/dsp/engine2/wave_terrain_engine.cc"
#include "plaits/dsp/fm/algorithms.cc"
#include "plaits/dsp/fm/dx_units.cc"
#include "plaits/dsp/physical_modelling/modal_voice.cc"
#include "plaits/dsp/physical_modelling/resonator.cc"
#include "plaits/dsp/physical_modelling/string_voice.cc"
#include "plaits/dsp/physical_modelling/string.cc"
#include "plaits/dsp/speech/lpc_speech_synth_controller.cc"
#include "plaits/dsp/speech/lpc_speech_synth_phonemes.cc"
#include "plaits/dsp/speech/lpc_speech_synth.cc"
#include "plaits/dsp/speech/naive_speech_synth.cc"
#include "plaits/dsp/speech/sam_speech_synth.cc"
#include "plaits/resources.cc"
#include "stmlib/dsp/atan.cc"
#include "stmlib/dsp/units.cc"
#include "stmlib/utils/random.cc"
