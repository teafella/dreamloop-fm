import sys,re,shutil
from pathlib import Path
mi=Path(sys.argv[1]); dst=Path(sys.argv[2])
E=mi/'eurorack'; S=mi/'stmlib'
shutil.rmtree(dst,ignore_errors=True)
for f in (E/'plaits/dsp').rglob('*'):
    if f.suffix in('.h','.cc') and str(f.relative_to(E)) not in('plaits/dsp/voice.cc','plaits/dsp/voice.h') and f.name!='lpc_speech_synth_words.cc':
        o=dst/f.relative_to(E); o.parent.mkdir(parents=True,exist_ok=True); shutil.copy(f,o)
for n in ('resources.h','resources.cc'): shutil.copy(E/'plaits'/n,dst/'plaits'/n)
for pat in ('stmlib.h','dsp/*.h','dsp/units.cc','dsp/atan.cc','utils/*.h','utils/random.cc'):
    for f in S.glob(pat):
        o=dst/'stmlib'/f.relative_to(S); o.parent.mkdir(parents=True,exist_ok=True); shutil.copy(f,o)
def edit(f,old,new,count=1):
    p=dst/f; s=p.read_text(); n=s.count(old); assert n==count,(f,old,n); p.write_text(s.replace(old,new))
edit('plaits/dsp/dsp.h','kSampleRate = 48000.0f','kSampleRate = 44100.0f')
edit('plaits/dsp/dsp.h','kCorrectedSampleRate = 47872.34f','kCorrectedSampleRate = 44100.0f /* PlayLoop: the FM-1 */')
edit('plaits/dsp/engine/string_engine.h','kNumStrings = 3','kNumStrings = 1 /* PlayLoop: one, for memory */')
# six op: only the patch that plays is unpacked
h='plaits/dsp/engine2/six_op_engine.cc'
edit(h,'patches_ = allocator->Allocate<fm::Patch>(kNumPatchesPerBank);','patches_ = allocator->Allocate<fm::Patch>(1);   /* PlayLoop: the one playing */')
s=(dst/h).read_text()
a=s.index('void SixOpEngine::LoadUserData'); b=s.index('void SixOpEngine::Render')
s=s[:a]+'''void SixOpEngine::LoadUserData(const uint8_t* user_data) {
  bank_ = user_data;
  loaded_ = -1;
  for (int i = 0; i < kNumSixOpVoices; ++i) {
    voice_[i].UnloadPatch();
  }
}

'''+s[b:]
s=s.replace('      parameters.harmonics * 1.02f);\n  \n','''      parameters.harmonics * 1.02f);
  if (patch_index != loaded_) {
    loaded_ = patch_index;
    patches_[0].Unpack(bank_ + patch_index * fm::Patch::SYX_SIZE);
    for (int i = 0; i < kNumSixOpVoices; ++i) {
      voice_[i].UnloadPatch();
    }
  }
  
''',1)
assert s.count('&patches_[patch_index]')==2; s=s.replace('&patches_[patch_index]','&patches_[0]')
(dst/h).write_text(s)
edit('plaits/dsp/engine2/six_op_engine.h','fm::Patch* patches_;','fm::Patch* patches_;\n  const uint8_t* bank_;\n  int loaded_;')
# speech: the vowels and consonants, no spoken words
h='plaits/dsp/engine/speech_engine.cc'
edit(h,'''      word_banks_,
      LPC_SPEECH_SYNTH_NUM_WORD_BANKS,''','''      NULL,
      0,''')
s=(dst/h).read_text()
s,n=re.subn(r'const int word_bank = word_bank_quantizer_\.Process\(\s*\(group - 2\.0f\) \* 0\.275f\) - 1;','const int word_bank = -1;   /* PlayLoop: no word banks */',s); assert n==1
(dst/h).write_text(s)
h='plaits/dsp/speech/lpc_speech_synth_controller.cc'
s=(dst/h).read_text()
a=s.index('  frames_ = allocator->Allocate<LPCSpeechSynth::Frame>('); b=s.index('\n}',a)
body=s[a:b]
s=s[:a]+'  frames_ = NULL;   /* PlayLoop: no word banks */\n  word_boundaries_ = NULL;\n  Reset();'+s[b:]
a=s.index('bool LPCSpeechSynthWordBank::Load(int bank) {'); b=s.index('\n}',a)
s=s[:a]+'bool LPCSpeechSynthWordBank::Load(int bank) {\n  (void)bank;\n  return false;'+s[b:]
(dst/h).write_text(s)
print('frames init was:',body.strip().replace('\n',' ')[:200])
# particle: the diffuser's buffer is shared; only its owner diffuses
edit('plaits/dsp/engine/particle_engine.cc','  diffuser_.Process(\n','  if (diffuse_) diffuser_.Process(\n')
edit('plaits/dsp/engine/particle_engine.h','Diffuser diffuser_;','Diffuser diffuser_;\n public:\n  bool diffuse_;\n private:')
# wavetables at half resolution
p=dst/'plaits/resources.cc'; s=p.read_text()
m=re.search(r'const int16_t wav_integrated_waves\[\] = \{(.*?)\};',s,re.S)
v=[int(x) for x in re.sub(r'//.*','',m[1]).split(',') if x.strip()]
assert len(v)%132==0
wr=max(abs(v[i*132+128+k]-v[i*132+k]) for i in range(len(v)//132) for k in range(4))
print('waves',len(v)//132,'wrap difference',wr)
out=[]
for i in range(len(v)//132):
    w=v[i*132:i*132+132]; h2=w[0:128:2]; out+=h2+h2[:4]
txt=',\n'.join('  '+', '.join(f'{x:6d}' for x in out[i:i+8]) for i in range(0,len(out),8))
s=s[:m.start()]+'const int16_t wav_integrated_waves[] = {   /* PlayLoop: every other sample (64 + 4 a wave) */\n'+txt+',\n};'+s[m.end():]
p.write_text(s)
edit('plaits/dsp/engine/wavetable_engine.cc','kTableSize = 128;','kTableSize = 64;')
edit('plaits/dsp/engine2/wave_terrain_engine.cc','const int table_size = 128;','const int table_size = 64;')
edit('plaits/dsp/engine/chord_engine.h','WavetableOscillator<128, 15>','WavetableOscillator<64, 15>')
edit('plaits/dsp/engine/chord_engine.cc','column) * 132]','column) * 68]')
# the C library the firmware does not have
sh=dst/'shim'; sh.mkdir()
(sh/'math.h').write_text("""/* PlayLoop: the two functions Plaits needs (no libm on the FM-1) */
#pragma once
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
static inline float fabsf(float x) { return __builtin_fabsf(x); }
static inline float sqrtf(float x)
{
    union { float f; unsigned u; } v;
    if (!(x > 0.0f)) return 0.0f;
    v.f = x; v.u = (v.u >> 1) + 0x1fbd1df5u;
    v.f = 0.5f * (v.f + x / v.f);
    v.f = 0.5f * (v.f + x / v.f);
    return 0.5f * (v.f + x / v.f);
}
""")
(sh/'math.h').open('a').write("""static inline float sinf(float x)              /* to 4e-6: filter set-up */
{
    float x2;
    x -= 6.2831853f * (float)(int)(x * 0.15915494f + (x < 0.0f ? -0.5f : 0.5f));
    if (x > 1.5707963f) x = 3.1415927f - x;
    else if (x < -1.5707963f) x = -3.1415927f - x;
    x2 = x * x;
    return x * (1.0f + x2 * (-0.16666667f + x2 * (0.0083333333f + x2 * (-0.00019841270f + x2 * 0.0000027557319f))));
}
static inline float cosf(float x) { return sinf(x + 1.5707963f); }
static inline float tanf(float x) { return sinf(x) / cosf(x); }
""")
(sh/'cmath').write_text('#pragma once\n#include <math.h>\n')
(sh/'algorithm').write_text("""#pragma once
namespace std {
template<class T> inline const T& min(const T& a, const T& b) { return b < a ? b : a; }
template<class T> inline const T& max(const T& a, const T& b) { return a < b ? b : a; }
template<class T> inline void swap(T& a, T& b) { T t = a; a = b; b = t; }
template<class I, class T> inline void fill(I a, I b, const T& v) { for (; a != b; ++a) *a = v; }
template<class I, class O> inline O copy(I a, I b, O o) { for (; a != b; ++a, ++o) *o = *a; return o; }
template<class I> inline void sort(I a, I b) { for (I i = a; i < b; ++i) for (I j = i; j > a && *j < *(j - 1); --j) swap(*j, *(j - 1)); }
}
""")
# an insertion sort of its own: no C++ library to link
edit('plaits/dsp/chords/chord_bank.h','std::sort(&sorted_ratios_[0], &sorted_ratios_[kChordNumNotes]);',
     'for (int i = 1; i < kChordNumNotes; ++i) {\n      for (int j = i; j > 0 && sorted_ratios_[j] < sorted_ratios_[j - 1]; --j) {\n        const float t = sorted_ratios_[j];\n        sorted_ratios_[j] = sorted_ratios_[j - 1];\n        sorted_ratios_[j - 1] = t;\n      }\n    }')
# no word boundaries to clear
h='plaits/dsp/speech/lpc_speech_synth_controller.cc'
s=(dst/h).read_text()
s,n=re.subn(r'\n[ \t]*(std::)?fill\([^;]*word_boundaries_[^;]*;','',s); assert n==1,n
(dst/h).write_text(s)
# do not read past the last frame (the next one is only used when blending towards it)
edit('plaits/dsp/speech/lpc_speech_synth.h','frames[frame_integral + 1],','frames[frame_integral + (interpolate ? 1 : 0)],')
# a negative phase must wrap too (wave terrain), not read in front of the table
p=dst/'stmlib/dsp/dsp.h'; s=p.read_text()
a=s.index('inline float InterpolateWrap('); b=s.index('index *= size;',a)
s=s[:b]+'if (index < 0.0f) index += 1.0f;\n  '+s[b:]
p.write_text(s)
# the toolchain has no inttypes.h of its own
(dst/'shim/inttypes.h').write_text('#pragma once\n#include <stdint.h>\n')
# one stored sine: Plaits reads app/pl_sine.h's instead of its own lut_sine
H='plaits/dsp/oscillator/sine_oscillator.h'
edit(H,'const float kSineLUTSize','''inline float SineAt(uint32_t i) {   // point i of 512 a cycle
  return static_cast<float>(PL_SINE[(i * 2) & 1023]) * (1.0f / 32767.0f);
}

const float kSineLUTSize''')
edit(H,'namespace plaits {','''extern "C" const int16_t PL_SINE[1024];   // PlayLoop: the one stored sine (app/pl_sine.h)

namespace plaits {''')
edit(H,'// Safe for phase >= 0.0f, will wrap.','''inline float SineNoWrap(float phase);

// Safe for phase >= 0.0f, will wrap.''')
edit(H,'  return stmlib::InterpolateWrap(lut_sine, phase, kSineLUTSize);','''  phase -= static_cast<float>(static_cast<int32_t>(phase));
  return SineNoWrap(phase);''')
edit(H,'  return stmlib::Interpolate(lut_sine, phase, kSineLUTSize);','''  phase *= kSineLUTSize;
  const int32_t i = static_cast<int32_t>(phase);
  const float a = SineAt(i);
  return a + (SineAt(i + 1) - a) * (phase - static_cast<float>(i));''')
edit(H,'  float a = lut_sine[integral];\n  float b = lut_sine[integral + 1];','  float a = SineAt(integral);\n  float b = SineAt(integral + 1);')
edit(H,'return lut_sine[phase >> (32 - kSineLUTBits)];','return SineAt(phase >> (32 - kSineLUTBits));')
p=dst/'plaits/resources.cc'; s=p.read_text()
a=s.index('const float lut_sine[] = {'); s=s[:a]+s[s.index('};',a)+3:]
p.write_text(s.replace('  lut_sine,\n','  0,  /* PlayLoop: lut_sine is app/pl_sine.h */\n'))
