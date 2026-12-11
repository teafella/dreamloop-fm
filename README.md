# PlayLoop FM

PlayLoop, the drum machine for the Playdate, as a standalone firmware for the **M-VAVE FM-1**, built on
top of [Felucca](https://github.com/hugelton/Felucca) (boot, drivers, flash, USB, OTA update entry point).
Four tracks × 16 steps, 48 drum and 12 synth sounds, 176 engine sounds (Hortator, Plaits), the LXR voices, 16 punch-in effects, patterns, song mode,
a random generator and a library of 16 songs in the internal flash.

Graphics: 1-bit like on the Playdate, redrawn for the FM-1's 240 × 240 display, with a selectable colour palette
(Playdate, Paper, Night, Amber, Mint, Blueprint). Sixteen steps, four tracks, zero crank. Loop responsibly.

## Operation

The short manual and the mirror page (the FM-1's screen big on an iPad or computer, over USB) are in
[`docs/`](docs/index.html), online at [perplexon.github.io/playloop-fm](https://perplexon.github.io/playloop-fm/); the manual is also a PDF:
[`docs/playloop-fm-manual.pdf`](docs/playloop-fm-manual.pdf).

The display is laid out so that every column sits exactly above its key: the 16 steps of a track are above
the 16 white keys, and the knob bar at the bottom shows what KNOB 1–4 currently do.

| Control | Function |
|---|---|
| White keys | the 16 steps: tap = note on/off, hold + KNOB 1–4 = edit length, ratchet, chance, sub-sequence … |
| Black keys B S M D | select a track: bass, synth, melody, drum machine (stopped: you hear it; running: silent); with REC play live (lands on the next step, one recording = one undo) |
| Black keys 1 2 3 4 | the drum machine's four drums, D-K D-S D-H D-P (kick, snare, hat, perc), from any track; each has its own steps (with steps held on D: move them to that drum) |
| X (dimly lit) | mute, press again: plays (X + track key: mute that track); fully lit when muted. On D a tap mutes only the selected drum (X held + 1..4: the same; X + D: all of D) |
| C (fully lit) | hold: clear the current page (track, pattern, effect track …); blinks while clearing |
| U (breathing) | undo, hold = redo |
| SELECT | tempo |
| ALGORITHM | the level of the picked track or drum; past 100, its drive. With OCT- held: its delay send; with OCT+ held: its reverb send |
| PRESETS | browse the sound bank (factory, then your own) |
| OCT− / OCT+ | previous / next page; both together: help (4 pages) |
| HOME held | page overview (4×4): SELECT chooses, releasing HOME jumps there (or press a white key) |
| PLAY / REC | start/stop, record |
| FX held | white keys become 16 effects, on any page; KNOB 4 sets the strength of the held effect |

**Parameter locks:** hold a step and turn: ALGORITHM sets its level; on Sound its note, length and tone; on Edit any
value of its sound (voice or model, or PRESETS anywhere: the step plays another sound); on Mix its pan, drive, delay
and reverb. Locks show as a cut corner on the step; hold it and press CLEAR to remove them. Notes stay in the
pattern's key and are shown by name. 64 locks per pattern.

**Pages:** HOME steps (trigger length, ratchet, chance, hold a step + OCT-/OCT+ to nudge it earlier or later, its square moves that way, sub-sequence: which passes round the pattern a step plays on, ◆ plays and _ rests, 2, 3 or 4 passes long; HOME again: Tracks, all seven lanes a row each; press B/S/M or K/S/H/P to pick one (D picks all four drums), KNOB 1 = its length, KNOB 2 = its speed x2, x1, /2 or /4 (1/32 to 1/4, shown under its length), KNOB 3 = its slide (portamento, 10 ms to 1 s), KNOB 4 = swing (both per pattern), white key = end it there) · SCL pitch (note, octave) · LFO 1
(one for all, one per track, and one per drum, held with its drum key; again: LFO 2, the same set once more) · ENV filter 1 (cutoff, resonance, type, envelope amount, with its curve; ENV again steps to filter 2, a second one (a classic drum's noise filter);
the ADSR envelope with its shape comes between them (ENV 1), and ENV 2, a second attack-decay with a depth and a destination, comes last; the same on every sound; hold ENV: another preset of the track's role; PRESETS shows each sound's role) · EDIT synth parameters (again: next page; held, a knob picks the page) · ARP random (styles: four, break, euclid, electro, hip hop, glitch, idm, trap, clicks, dnb, dub, garage, footwork, ambient; tap: re-roll the track or drum by its role (bass, chords, melody, kick, snare, hat, perc),
hold: everything including the kit) · FX punch-in effects (again: Delay: time, feedback, tone, send; again: Reverb: amount (right ROOM, left SPACE), decay, tone, send; B S M D and K S H P pick whose send) · GLO mix (the sum, with the B S M D rail beside it; tap B/S/M/D and KNOB 1–4 set that track’s pan, drive, delay send and reverb send (its level: ALGORITHM); tap it again for the sum, or tap K/S/H/P for one drum of D (again: the sum); holding a key does the same only while held; saved per pattern) (again: Setup: COLORS 7 palettes (NIGHT, AMBER and one for each FM-1 case colour: TEAL, BLUE, LILAC, FLAME, BONE), each normal and inverted · USB BOTH/ONLY/STEMS/GRID/DRUM (GRID: a pad controller plays the punch-ins; DRUM: the four middle pads play the tracks K S / H P, with velocity; pressing both lower corner pads together switches live); Launchpad and grid: hold a track pad and tap a step = the track ends there; monome grid (FTDI and CDC models, 64 or 128) directly on the FM-1 port: set GRID, it is the left 8×8 as with the Launchpad, on the 128 the right half holds play and REC (top) · LEDS · SYNC OFF, MIDI IN, PULSE (Pocket Operator / Volca clock on the left, only with headphones), BT OUT, BT IN: see “Syncing”) · SEQ patterns (hold one,
tap another = copy; again: song, a list of rows: KNOB 1 or a white key = the row’s pattern, KNOB 2 = repeats, KNOB 3 = move it, KNOB 4 = pick a row (past the last: two clicks add a copy, the first says so), B S M D and K S H P = the row’s mutes, tap C = insert a copy below, hold C = delete it; the song or the pattern plays, whichever page you opened last; on the song page hold SEQ: fill song, SEQ = patterns with notes, SAVE = all 16) · SAVE library (SAVE again: save, hold a key: load).

**Effects (FX + white key):** REP, ROLL, HALF, SKIP · REV, TAPE, ECHO, SPEW · FILTER, SWEEP, CRUSH, FUZZ ·
RING, FM, PITCH, MORPH. The knobs bend the effects live; with REC they are recorded
into the effect track.

Every pattern has its own kit: rolling the dice on a new pattern leaves the others as they are. An empty
pattern takes over the kit that is currently playing the first time you open it. Songs from version 1.0 are
converted on load (every pattern gets a copy of the old kit).

Saving is automatic: 4 seconds after the last change the current song lands in the autosave and
is loaded again the next time you power on. Saving or loading a song in the library makes it the autosave at once
(since 1.3: before, switching off right after a save could bring back an older state). This also works while the song is playing: the FM-1
writes in small pieces between two audio blocks and erases nothing, so the sound keeps running undisturbed (a song
needs up to 1 second for this). It prepares the space for it while everything is stopped and nothing has been
pressed for 4 seconds. If the prepared space is used up, it saves at the next stop. While a
computer is recording over USB audio, saving likewise waits for the stop.

USB: the FM-1 shows up as a USB audio and MIDI device, on the Mac and on iPhone / iPad (camera adapter or
USB-C). The building blocks are in the same order that Felucca 1.8 and the original firmware use: audio
first, MIDI last.

## Voices

Knob 1 of the Synth page (VOICE) picks the kind of sound, knob 2 what it offers:

| VOICE | Knob 2 |
|---|---|
| sine, tri, saw | the drum voice |
| synth | the synth voice |
| analog | K808 K909 S808 S909 C808 C909 HATC HATO CYMB COWB TOM CONGA RIM CLAVE ACID SKIN |
| trx | BDTRX B2TRX SDTRX TMTRX CGTRX CPTRX RSTRX CBTRX CLTRX CHTRX OHTRX CYTRX SHTRX |
| efm | BDEFM SDEFM TMEFM CPEFM RSEFM CBEFM HHEFM CYEFM FM |
| plaits | VA WSHAPE FM GRAIN ADDTV WTABLE CHORD SPEECH · SWARM NOISE PARTCL STRING MODAL BD SD HH · VAVCF PDIST 6OP-A 6OP-B 6OP-C TERRN STRMCH CHIP |
| lxr | drum, snare, cymbal, hihat, openhat (its settings on their own pages, each an LFO target) |

The LXR kits and its sampled attack clicks are not part of this repository. `python3 -I tools/gen_lxr.py <Elixir
checkout>` writes them to `app/lxr_private/` (ignored by git); without them there are no LXR drum presets and the
sampled clicks are silent. With them, the preset knob (PRESETS) holds every drum of the 117 kits one by one, after the
factory sounds: bass drums, snares, closed and open hats, cymbals, then the other two drums (copies left out). The browser build never includes them.

## Track mixer (new in 1.3)

GLO (MIX) keeps its four rows for the sum (level, compressor, drive, reverb) and gets the track rail on the right,
as on the step page, with the hits flashing in each tab. **Hold a track key** (B, S, M or D), or **1..4** for one drum of D: its tab or square lights up and
the four rows become that track's: KNOB 1 pan, KNOB 2 its own drive, KNOB 3 its delay send, KNOB 4 its reverb
send (its level is on ALGORITHM). The delay is the ECHO punch-in's, at the time set there. Let go and the rows are the sum again. Holding the key plays the track once, so you hear
what you are setting. The hit bars in the rail follow the track's level, on every page.

- Every pattern has its own mix (level, pan, drive, delay and reverb sends, slide, swing), like its sounds. A pattern
  with nothing of its own yet takes the one in use; copying a pattern copies it. The sum (volume, compressor, drive,
  reverb) is the song's. ALGORITHM turns the same values as the mix page.
- Defaults: level 100, centre, drive off, delay send off, reverb send 100 %. Songs from older versions load with these and sound
  exactly as before; older versions can still load songs saved by 1.3 (they skip the mixer).
- STEMS carry each track's level and drive; pan, the delay and the reverb happen on the sum.
- Simulator: `tmix` prints the mixer; tests `t_mix.txt`, `t_mixload.txt`.

Sixteen faders would be nicer, but the FM-1 has four knobs. Mix responsibly.

## Syncing (new in 1.2)

PlayLoop FM now sends **MIDI clock** (24 ppqn) with start/stop over USB, and can follow an external clock.
Setting: GLO twice (Setup), KNOB 4 **SYNC**:

| SYNC | what happens |
| --- | --- |
| OFF | normal stereo; MIDI clock goes out over USB |
| **MIDI IN** | follows a clock over USB or the 3.5 mm MIDI IN jack (TRS type A): start, stop and tempo come from outside |
| PULSE | a Pocket Operator or Volca clock on the left channel, only while headphones are in (the drums are mono on the right then, so the headphones sound lopsided; use OFF for normal stereo); MIDI clock goes out over USB |
| **BT OUT** | (Bluetooth build) connects to the other FM-1 and sends it the clock: PlayLoop leads |
| **BT IN** | (Bluetooth build) connects to the other FM-1 and follows its clock |

- With MIDI IN / BT IN only the position of the steps is tracked; the sound is never stretched. PlayLoop measures
  the tempo over about one beat (like FOMAJAM's `clock.c`), and a small control loop keeps the steps on the external clock,
  so bursty arrival over Bluetooth does no harm. If no clock arrives for 1 s, it keeps running at the last tempo.
  The header and Setup then show the external tempo. Continue starts from the beginning.
- With MIDI IN / BT IN, PlayLoop does not send a clock itself (no loops).

**Bluetooth build** (`playloop-bt.fwsc`): everything as in the normal build, no sound and no feature is missing. The
Bluetooth part (`firmware/ble/`) is Hortator's BLE MIDI by **DEADACTIVE** ([Hortator](https://github.com/DeadActive/hortator)),
as ported by [ORBIT](https://github.com/dspaudio/orbit) 0.10.B (dspaudio), here with
Hortator's central role (PlayLoop connects by itself). Its memory sits where PlayLoop needs none
(`firmware/app_ble.ld`: behind the RAM code and in the NOINIT area); RAM and pool are the same size as in the normal
build. It looks for the radio calibration in the flash on every start, otherwise it uses fallback values. To build:
`tools/ci_fetch_bt_sdk.sh ~/.jieli/ac79-bt-sdk`, `export AC79_BT_SDK=~/.jieli/ac79-bt-sdk`, `python3 tools/build.py --ble`.

Simulator: `xclock BPM [bt]`, `xstart`, `xstop`, `xcheck`, `midiclk`, `bt 1`; test `t_sync.txt`.

## New in 1.1 (from PlayLoop 1.1 for the Playdate)

- **Spew** replaces Gate: a short feedback delay in the style of Dedalus, every beat rolls a new
  loop length (5–15 ms); the knob sets the feedback (0–125 %)
- **Ratchets** per step (1, 2, 3, 4 or 6 hits), **swing** for the whole groove (50–75 %)
- **Repeats** per song position (up to 8), **kit per pattern**
- new random style **Clicks** (clicks & cuts), ratchets in Break, Glitch, IDM, Trap and Clicks; the kick tail
  in Hip-Hop, Trap and Clicks fits into the gap before the next kick
- safety net in the engine: invalid values (NaN) reset the sound within one block instead of leaving it
  silent
- reworked interface: labels in normal capitalisation, values fit their fields, no more overlapping
  text, the tempo window shows the swing

## Sound: what is better than on the Playdate

- all voices run at the full sample rate (44.1 kHz), band-limited sawtooth (PolyBLEP), soft 3 ms transitions
  on retrigger instead of clicks
- new stereo reverb: 4-line FDN with diffusion and low-cut, denser and without metallic flutter
- ping-pong echo from a single delay line, tape effect with Hermite interpolation (no zipper noise)
- stereo capture for REP/ROLL/REV, noise level matched to the full rate
- 24-bit output over I²S, plus USB audio interface (UAC) to the computer; Setup > USB ONLY mutes
  speaker and headphones while the computer is recording over USB

## Browser emulator

`web/` contains the same app code as WebAssembly with a rebuilt FM-1 panel (mouse, touch, keyboard,
LEDs, Web Audio, storage in the browser). To start it:

```sh
cd web && python3 -m http.server 8000
# then open http://localhost:8000 and click "Power on"
```

Keyboard: `1`–`8` and `Q`–`I` steps, `A S D F` tracks, `G H J K` sounds, `L` mute, `;` clear, `'` undo,
space PLAY, Enter REC, Shift = FX, `Z X C V B N M , .` pages, `9`/`0` OCT−/OCT+, arrows KNOB 1 / SELECT.
(On a German keyboard the `Y` key replaces `Z`, and `Ö` / `Ä` replace `;` / `'`.)

## Releases

Signed releases are built by GitHub Actions from this repository (push a tag such as `v1.2.0`) and are
listed on [The Firmware Hub](https://thefirmwarehub.com/), where they install in one click from Chrome or
Edge over USB. What changed in each version: [CHANGELOG.md](CHANGELOG.md). The package identity carries the version (1.2.0 = `FM-1_97010200`), so players update in place.

## Building and installing the firmware

See [BUILDING.md](BUILDING.md). Short version:

```sh
tools/get_toolchain.sh                  # JieLi toolchain to ~/.jieli
export JIELI_TOOLCHAIN=~/.jieli/toolchain
export AC79_SDK=/path/to/AC79NN_SDK_V1.2.1
./build.sh                              # → build/playloop.fwsc
python3 tools/fm1_install.py build/playloop.fwsc
```

Back to the original firmware: flash the official `FM-1.fwsc` (V15/V16) from M-VAVE with the same installer
or through the Felucca web installer. Emergency: holding OCT− and OCT+ for 5 seconds while powering on
starts update mode (UBOOT); after two failed starts the device goes there by itself.

## Layout

| Folder | Contents |
|---|---|
| `app/` | platform-independent C code: audio engine, sequencer, UI, graphics, storage, intro |
| `firmware/playloop/` | FM-1 platform: audio/timer interrupts, display driver, LEDs, keys, flash, OTA |
| `firmware/bsp/`, `firmware/loader/` | taken over from Felucca/felucca-bsp |
| `host/` | simulator for the computer (scripts, screenshots, WAV output), engine comparison with the original |
| `web/` | browser emulator (WebAssembly) |
| `docs/` | mirror page and manual (GitHub Pages), PDF manual; decoder tests in `tools/mirror/` |
| `tools/` | build, packaging, USB installer, font generator |

## License and credits

GPL-3.0-only (see `LICENSE`).

- PlayLoop for Playdate: Perplex On – original sounds, sequencer concept and design
- Felucca and felucca-bsp: Leo Kuroshita (@kurogedelic), Hügelton Instruments – boot, drivers, build and
  installation tools, the MIDI IN jack (`firmware/playloop/fm1_trs.c`, from Felucca's `midi_uart.c`); licence notes in
  `firmware/bsp/LICENSING.md` and `NOTICE`
- Drum engines and their presets (`app/pl_hort.c`, `app/hort/`): [Hortator](https://github.com/DeadActive/hortator)
  drum-v1.0.1 by DEADACTIVE, built on Felucca by Hügelton Instruments, GPL-3.0-only. They include ports of drum
  algorithms from Mutable Instruments' Plaits and stmlib (Emilie Gillet) and of DaisySP physical models
  (Electrosmith and Emilie Gillet), both MIT (`LICENSES/`). Its samples are not included. The TRX and EFM voices
  were tuned by their author against measurements of an emulator; no Machinedrum code or data is in them, and
  neither Hortator nor PlayLoop is affiliated with Elektron.
- Plaits and stmlib (`app/plaits/`, made by `tools/vendor_plaits.py`): Emilie Gillet, MIT (`LICENSES/`)
- LXR voices (`app/pl_lxr.c`, `app/lxr/`): ported from [Elixir](https://github.com/dmajka/elixir) (GPL-3.0), itself a
  port of the LXR-02 firmware, Copyright (C) 2012-2026 Erica Synths, which builds on Julian Schmidt's Sonic Potions
  LXR
- Second core (`firmware/bsp/chip/fm1_cpu1.*`): Kerem Kilic (Melodee), Charles Vestal, Leo Kuroshita, MPL-2.0
- Roobert font (Playdate version): Panic Inc., CC BY 4.0
