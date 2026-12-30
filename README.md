# DreamLoop FM

A drum, bass and synth sequencer for the **M-VAVE FM-1**: a standalone firmware, built on
[Felucca](https://github.com/hugelton/Felucca) (boot, drivers, flash, USB, OTA update entry point).

DreamLoop FM is [Sleepy Circuits](https://github.com/teafella/dreamloop-fm)' fork of
[PlayLoop FM](https://github.com/PerplexOn/playloop-fm) by Perplex On, which began as PlayLoop for the Playdate. The
firmware still calls itself PlayLoop FM in its version string, files and package names; the boot screen is DreamLoop's.

What you get: seven lanes of 16 steps (bass, synth, melody and four drums), 24 Plaits engines, the Hortator drum
engines, LXR drums, four synth machines, a filter and two envelopes on every sound, two LFOs on every track, per-step parameter locks,
16 punch-in effects, a delay and a reverb with pages of their own, per-pattern mixes, a song list, a pattern dice with
a dozen styles, a keyboard, a Launchpad / monome mode and a library of 16 songs in the FM-1's flash. Graphics are 1-bit
like on the Playdate, redrawn for the 240 × 240 display, with a selectable palette (Playdate, Paper, Night, Amber,
Mint, Blueprint). Loop responsibly.

## What is different from upstream PlayLoop FM

Everything below is in this fork and not in upstream 2.1.1 (the full list, newest first, is in
[CHANGELOG.md](CHANGELOG.md)):

- **DELAY, REVERB and COMPRESSOR pages.** FX again: the master effects' own knobs (a track's sends are on MIX).
- **SPACE reverb** (ported from upstream): the reverb amount goes both ways from OFF, right is ROOM, left is SPACE, a big
  dark hall of 2 to 25 seconds. The reverb now comes after DRIVE and COMP, and the drive and compressor are retuned.
- **USB out at full level.** The MASTER pot sets the speaker and headphones only; the USB audio feed always carries the
  full-level mix. USB ONLY no longer mutes the speaker.
- **Seven lanes: B S M and four drums** (D-K, D-S, D-H, D-P), each with its own steps, length, speed and sound.
- **Voices:** ANALOG, TRX and EFM (Hortator's synthesized engines), all 24 PLAITS engines, LXR drums, and a four-machine
  SYNTH voice (DUAL, PULSE, TONE, BITS) that plays notes.
- **Two filters, two envelopes** on every sound (ENV: filter 1, ADSR, filter 2, ENV 2 with a destination), two LFOs
  on each track reaching every sound setting, a slide per lane, nudge a step an eighth at a time.
- **Per-step parameter locks** (64 per pattern), **sub-sequences** (which passes a step plays on), a kit per pattern.
- **Song mode is a list** of up to 99 rows: pattern, repeats and its own mutes.
- **Every pattern has its own mix**; sends per track and drum, and ALGORITHM as the level of whatever is picked.
- **The dice write real music** in the styles four, break, euclid, electro, hip hop, glitch, idm, trap, clicks, dub,
  garage, ambient, techno, and the synth styles MELODY, MINIMAL and DRONE. EVOLVE knows B, S and M and keeps them in key.
- **Keyboard** on the 27 keys (tap SCL), five octaves either way, playable into the steps with REC.
- **Launchpad / monome** grid mode over USB, with pattern, dice, undo and punch-in pads.
- **Second core** renders part of the voices; the GLO page shows the DSP load.
- **Mirror page extras:** WAV render in the browser, song and kit files (`.plsong`), backup.
- **Boot screen:** the Sleepy face draws itself and turns once while the firmware loads.

## Screens

The FM-1's 240 × 240 display, from the simulator (Playdate palette).

| Steps | Tracks | Filter 1 | Envelope |
|---|---|---|---|
| <img src="docs/screens/steps.png" width="200" alt="Steps"> | <img src="docs/screens/tracks.png" width="200" alt="Tracks"> | <img src="docs/screens/filter.png" width="200" alt="Filter 1"> | <img src="docs/screens/envelope.png" width="200" alt="Envelope"> |

| LFO | Edit | Dice | Punch-ins |
|---|---|---|---|
| <img src="docs/screens/lfo.png" width="200" alt="LFO"> | <img src="docs/screens/edit.png" width="200" alt="Edit"> | <img src="docs/screens/dice.png" width="200" alt="Dice"> | <img src="docs/screens/punch-in.png" width="200" alt="Punch-ins"> |

| Delay | Reverb (SPACE) | Mix | Patterns |
|---|---|---|---|
| <img src="docs/screens/delay.png" width="200" alt="Delay"> | <img src="docs/screens/reverb.png" width="200" alt="Reverb (SPACE)"> | <img src="docs/screens/mix.png" width="200" alt="Mix"> | <img src="docs/screens/patterns.png" width="200" alt="Patterns"> |

## Operation

The short manual and the mirror page (the FM-1's screen big on an iPad or computer, over USB) are in [`docs/`](docs/index.html)
(a PDF manual: [`docs/playloop-fm-manual.pdf`](docs/playloop-fm-manual.pdf)). They come from upstream and can lag behind
this README and the changelog.

The display is laid out so that every column sits exactly above its key: the 16 steps of a track are above the 16 white
keys, and the knob bar at the bottom shows what KNOB 1–4 do on the page you are on.

| Control | Function |
|---|---|
| White keys | the 16 steps: tap = note on/off; hold a step and turn a knob = edit it (length, ratchet, chance, sub-sequence, locks); hold a step and tap an empty one = copy it there (with its locks) |
| Black keys B S M D | pick a track: bass, synth, melody, drum machine (stopped you hear it; running: silent); with REC play live (lands on the next step, one recording = one undo) |
| Black keys K S H P | the drum machine's four drums (kick, snare, hat, perc) from any track, each with its own steps. D picks all four at once |
| X (dimly lit) | mute, press again to play (X + a track key: mute that track); on D a tap mutes the picked drum, X + D all of D |
| C | hold to clear the current page (track, pattern, effect track …); blinks while clearing. Tap on the song page: insert a row |
| U | undo; hold = redo |
| SELECT | on HOME and ARP the step being edited (past the edges, the next page of the track); on TRACKS, the sound pages, MIX, IMAGER and LFO the track or drum (the master or all tracks too, where they apply); elsewhere the tempo |
| ALGORITHM | the level of the picked track or drum; past 100, its drive. OCT- held: its delay send; OCT+ held: its reverb send |
| PRESETS | browse the sound bank (every preset has a role: kick, snare, hat, perc, bass, synth, melody). While its popup is up, KNOB 3 jumps to the next role and KNOB 4 to the next source (classic, an engine category, LXR, your saves) |
| OCT- / OCT+ | previous / next page; both together: help. Held with a step: nudge it earlier / later. Held with a channel's key (B, S, M, D or one of D's four): doubles / halves that track's length, as on TRACKS |
| HOME held | page overview (4 × 4): SELECT chooses, releasing HOME jumps there, or press a white key |
| PLAY / REC | start/stop, record |
| FX held | the white keys become the 16 punch-in effects, on any page; KNOB 4 sets the strength of the held effect |
| SCL | tap: keyboard mode on / off, on any page (below). The keyboard drawn at the bottom then names the white keys' notes. Held: a key moves the selected track's whole sequence so its root (the note of its first step, lit; the key's other notes glow dimly, and the keys move to its octave when it leaves them) lands on that key; OCT- / OCT+ shift it an octave |

**Parameter locks.** Hold a step and turn: ALGORITHM sets its level; on Filter, ADSR, Synth and Mix pages any value, for
that step only; PRESETS (or voice / model) gives the step another sound. A held step shows each value as it will play,
the locked ones inverted. Locks show as a cut corner on the step; hold it and press CLEAR to remove them. Notes and
chords stay in the pattern's key and show by name. 64 locks per pattern, saved with the song.

## Pages

OCT- / OCT+ walk them, or hold HOME for the overview.

| Page | What it has |
|---|---|
| **Steps (HOME)** | the 16 steps; hold a step: trigger length (KNOB 1), ratchet, chance, sub-sequence (◆ plays, _ rests, 2 to 4 passes), nudge with OCT- / OCT+. HOME again: **Tracks**, all seven lanes a row each: KNOB 1 length, 2 speed (×2, ×1, ½ …), 3 slide, 4 swing |
| **Sound / Synth** | KNOB 1 VOICE, KNOB 2 the engine or type of it, then the voice's knobs (see Voices) |
| **ENV** | Filter 1 (cutoff, resonance, type, envelope amount, with its curve), then the ADSR envelope, then Filter 2, then ENV 2 (attack, decay, depth, destination). Hold ENV: another preset for this sound |
| **LFO** | LFO 1; again LFO 2 (two on every track, and every pattern has its own). KNOB 1 target, then shape, rate, depth. D's drums each have their own: hold a drum key and turn. Targets reach every sound setting, the sends and the punch-ins. Unmuting a track or drum restarts its own LFOs on the nearest bar line (in a bar's second half: the next one), so a little early or late is the same |
| **EDIT** | the voice's own parameters, a scope above the knobs. Tap EDIT for the next page, or hold EDIT and turn a knob to go either way |
| **ARP / Random** | the pattern dice (below) |
| **FX** | punch-ins. FX again: **Delay** (time, feedback, tone, amount). FX again: **Reverb** (room, decay, tone, amount). FX again: **Distortion** (a master effect: type, amount, mix, level), **Chorus** and **Phaser** (send effects: a sound's CHORUS and PHASER knobs on its EDIT page's OUT column send it in; the page's RETURN is how much comes back; saved with the song). Delay and reverb are the master's too: a track's own sends are on MIX |
| **GLO (Mix)** | the sum: level, compressor, drive, reverb (amount: right ROOM, left SPACE), with the B S M D rail. Tap a track or drum for its pan, drive, delay and reverb send; tap again for the sum. GLO again: the **Compressor** page (comp, attack, release, gain). Again: the final mix as a **spectrum**. Again: the **Imager** page, the master's stereo image; tap B S M or a drum key to see that track or drum alone (D itself is its kick: no pan, width or Stereoize on D as a whole); tap it again: the master. Knob 1 pans it (on the master, which has no pan, it is **Bass mono**: OFF on the left, then a smooth sweep of crossovers from 40 to 300 Hz, below which everything becomes mono, by a 24 dB/octave high-pass on the side signal only, so the mid and the sum to mono do not change; 120 to 150 Hz is the usual choice), knob 2 is its **Mid/Side** balance (the stereo width: 0 is mono, 100 as it is, 200 double), knob 3 **Stereoize** (a decorrelated copy of the mid in the side, so a mono sum stays as it was); with the master showing they work on the whole mix. Knob 4 swaps the readout between **Polar Sample** (the first view: a dot per sample on a half disc, inside the 45 degree lines in phase, outside out of phase) and a Lissajous trace. Again: **Setup**, always the last GLO page. ALGORITHM is level, as ever |
| **Clips** | 16 rows of clips, one for each part (see below) |
| **Song** | a list of rows (see below) |
| **Setup** | clock sync, USB out, palette, MIDI notes channel and more |

**Effects (FX + white key):** REP, ROLL, HALF, SKIP · REV, TAPE, ECHO, SPEW · FILTER, SWEEP, CRUSH, FUZZ · RING, FM, PITCH,
MORPH. The knobs bend the effects live; with REC they are recorded into the effect track. TAPE and REV reach back 0.47 s
(TAPE's brake up to 1.1 s) and take the reverb tail with them.

**Delay and reverb pages.** One delay line serves both the Delay page and the ECHO punch-in, so time, feedback and tone
shape ECHO too. TIME from the middle right is a note value (1/16, 1/8T,
1/16., 1/8, 1/4T, 1/8., 1/4, 1/4.), from the middle left free time, 10 to 900 ms. Feedback runs 0–95 %, Tone is a DJ filter in the repeats: left of the middle darker
(LP), right brighter and thinner (HP). Reverb DECAY is AUTO (follows the amount) or
set by hand (ROOM 0.3 to 6 s, SPACE 2 to 25 s); TONE is the same filter in the tail. Sends stay per pattern; time, feedback, decay,
the amounts and the tones are the song's. A song saved before these pages sounds the same.

**Compressor page.** One stereo compressor for the whole mix, modelled on the WMD MSCL (a dbx "Over Easy" style soft
knee). **COMP** is the same knob as on MIX and does it all at once: it lowers the threshold, raises the ratio from 1.25:1
to infinite and adds make-up gain. **ATTACK** (0.15 ms to 0.1 s a dB) and **RELEASE** (0.6 ms to 4 s a dB) set how fast
it moves, and **GAIN** is ±35 dB after it. A stereo-linked true-peak limiter follows (4x look between samples, 0.7 ms ahead, -1 dB), so high settings limit the
peaks. It all sits last in the chain, after the punch-ins, delay and reverb; only the master volume comes after it. The
detector is RMS and does not hear below about 90 Hz. The picture is its curve with the sound on it, and the gain taken
off over the last moments. The settings are the song's.

**Clips.** The second SEQ page is a grid: a column for each part (B S M, then the drums K S H P) and 16 rows. A clip is
named by its part and row (B1, S2 ...) and keeps its own steps and locks, sound, mix and sends, and LFOs. KNOB 4 moves the
row cursor, KNOB 3 the column (the track), KNOB 1 the launch quantize (when a launched clip comes in: INSTANT, on the BEAT, 1/2 BAR, 1 BAR, 2 BARS, 4 BARS, or CLIP END, the default: where the clip has played out; a device setting), SELECT the tempo, KNOB 2 copies the picked clip one row down, over what is there (two clicks, the second confirms), and moves the cursor to the copy; it does not start it; the picked track's column is framed (D has no clips of its own and can't be picked here). MUTE stops the picked track's clip at once, and again brings it back from its start on the next bar (within a bar's first 4 steps: at once, in time, as if cued before the bar; a part's key tap the same). A launched clip's own LFOs start over with it (those for all tracks run on). A short tap of a part's key launches its clip in that row (held: it only picks the track) (D does nothing); hold a part's key and turn KNOB 3 (the part) and KNOB 4 (the row) to carry its clip of the cursor row, and let go to drop it: it and the clip where it lands change places, sound, mix, LFOs and locks too (UNDO: one press for each row it touched); hold one part's key and tap another's to copy the first track's clip in the cursor row onto the second's (its notes, not its sound; undo takes it back); where that clip is already playing, the
key stops the part when the clip has played out (the key again launches it back). A stopped part is a muted one, and
launching a clip or a row unmutes. The white keys launch whole rows, left to right
being rows 1 to 16. While it plays, a launched row comes in all together, on the bar line where the longest clip playing
has played out; a single clip launched comes in when its own part's clip has played out; stopped, both at once. An empty
clip silences its part. Hold a white key and tap another to copy a row; hold a part's key and tap a white key to copy
that one clip from the cursor's row. CLEAR held clears the picked track's clip in the cursor row, or with a part's key held that part's; with a row's white key held, that whole row. The editing
pages always edit the clip the picked part is playing, named at the top of the screen. D's own mix and LFO, swing, the
recorded punch-ins and the LFOs for all tracks belong to rows.

**Song mode is a list.** Each row says which clip every part plays, how many times it plays (1 to 16) and its own mutes,
up to 99 rows. KNOB 3 picks a part, KNOB 2 its clip, SELECT the tempo; a white key sets all seven; OCT- or OCT+ (like SEQ): Clips, with the song off and the playing row's clips looping on (on Clips, OCT- or OCT+ does the way back: the clips playing now, with their mutes, become a new song row below the one last played, and the song carries on from it); KNOB 1: repeats; a clip is as long as its track, or as it takes its longest sub-sequence to run; KNOB 4: pick a row (past the last, two clicks
add a copy). B S M D and K S H P mute for that row (a tap; on release). Hold a part's key to pick up that part's clip in the selected row: KNOB 3 (the part) and KNOB 4 (the row) carry it, and letting go drops it; the clip where it lands and this one change places. Across parts the sound, notes, mix, LFOs and locks go with it, into a free clip of the other part (D's drums take no WAVE sound; UNDO puts the rows back). Tap C inserts a copy below; hold C deletes the row. The song's length
shows beside the title. A row lasts as long as the longest of its clips. Launching a clip ends song mode. Outside song mode, SEQ held and a white key launches that row from any page. Hold SEQ on the song page for fill
song and more.

**Keyboard.** Tap SCL on any page to switch between step mode (the white keys are the steps) and keyboard mode (a message says
which; the screen stays). In keyboard mode the 27 keys play the selected track chromatically, OCT- / OCT+ shift an octave
(±3). On HOME and ARP a key sets the note of the selected step instead (SELECT moves it). With REC on and playing, notes
land on the nearest step with their pitch. FX held still fires punch-ins. CLIPS, SONG and the library keep their keys.

**The dice (ARP).** Tap ARP to roll the notes of the picked track or drum; hold it for a new sound on it
(D: all four drums; M also gets perc sounds). Styles: four, break, euclid, electro,
hip hop, glitch, idm, trap, clicks, dnb, dub, garage, footwork, ambient, techno, and the synth styles MELODY (a pop loop: four chords, pushing
bass, a lead hook with question and answer), MINIMAL (a Reich-style phase piece) and DRONE. Rolls write by role (bass on
B, chords or stabs on S, a melody on M, kick, snare, hat and perc on D), in one key, with sub-sequences in the style.
In the drum styles B, S and M share one chord for each beat (the style's own progressions), and each part plays as that
style's producers would: the bass reads the kick (locked on it for hip hop, trap and breaks; the off-beats for house;
rolling sixteenths between the kicks for techno; two-step syncopations for garage and dnb), stabs voice-lead through
the chords, the lead draws a contour (arch, rise, fall, valley, hook) and develops it (repeat, sequence, inversion,
answer) ending on a root or a fifth, and the acid line repeats a cell and answers it. Ghost notes, pickups, ratchets
and notes that only play now and then give the sequence its small movements. On a long track the pages go in phrases:
the first, an answer (a few pitches swapped, lifted or reversed), the first again, a new one that starts on the second
chord; each phrase ends pushing into the next.
Hold ENV for this sound, hold a track key + ARP to humanize it. EVOLVE changes what is there and keeps it in key.
Every pattern has its own kit: rolling on a new pattern leaves the others alone.

**Saving** is automatic: 4 seconds after the last change the current song lands in the autosave and is loaded again at
the next power-on. While the song is playing, the autosave, SAVE and the settings are all written in small pieces
between two audio blocks and nothing is erased, so the sound carries on; a SAVE then takes a few seconds (`saving 02...`,
then `saved to 02`). The FM-1 prepares the space while everything is stopped and nothing has been pressed for 4 seconds.
If that is used up, a SAVE plays to the end of the bar, goes quiet for about a second while it writes and prepares new
space, then carries on from the next bar (the autosave just waits for a stop). Following another clock, or while a
computer records over USB audio, it cannot break in and saves at the next stop: stop before switching off. **Before flashing a
new firmware, stop playback and wait a few seconds**, or the last edit can be lost.

## Voices

Knob 1 of the Synth page (VOICE) picks the kind of sound, knob 2 what it offers:

| VOICE | Knob 2 |
|---|---|
| sine, tri, saw | the drum voice |
| synth | DUAL (two saws and a sync voice), PULSE (two pulses with PWM), TONE (phase-modulated sines: e.piano, brass, bells), BITS (a chip from a 4-bit triangle to crumbled pulses); each with COLOR, sub, noise, glide, drive, EQ |
| analog | K808 K909 S808 S909 C808 C909 HATC HATO CYMB COWB TOM CONGA RIM CLAVE ACID SKIN |
| trx | BDTRX B2TRX SDTRX TMTRX CGTRX CPTRX RSTRX CBTRX CLTRX CHTRX OHTRX CYTRX SHTRX |
| efm | BDEFM SDEFM TMEFM CPEFM RSEFM CBEFM HHEFM CYEFM FM |
| wave | a wavetable: 62 designed waves, sine, saw, square, with MORPH, PW, a second oscillator, FM, sync, unison and SUB (B S M only) |
| plaits | VA WSHAPE FM GRAIN ADDTV WTABLE CHORD SPEECH · SWARM NOISE PARTCL STRING MODAL BD SD HH · VAVCF PDIST 6OP-A 6OP-B 6OP-C TERRN STRMCH CHIP |
| lxr | drum, snare, cymbal, hihat, openhat (its settings on their own pages, each an LFO target) |

Any sound slot can be a synth that plays notes: the steps' Note and Octave play the melody, and Bend and Rate become the
filter accent per step. There are 12 synth presets after the percussion, and every preset shows its role and where it
comes from when you browse with PRESETS. The filters take low, band, high, bell, comb, five vowels, low pass gate, low and
high shelf, notch, or off; ENV 2 can aim at either cutoff or resonance, pitch, level, pan, drive, noise, EQ and the engine's own
knobs.

The LXR kits and its sampled attack clicks are **not part of this repository**. `python3 -I tools/gen_lxr.py <Elixir
checkout>` writes them to `app/lxr_private/` (ignored by git); without them there are no LXR drum presets and the sampled
clicks are silent. With them, PRESETS holds every drum of the 117 kits one by one after the factory sounds. The browser
build never includes them. Keep `app/lxr_private/` out of commits and pushes.

## The mixer

GLO keeps four rows for the sum (level, compressor, drive, reverb) and has the track rail on the right, with the hits
flashing in each tab. **Tap a track key** (B, S, M or D), or K S H P for one drum: its tab lights and the four rows become
that track's: KNOB 1 pan, 2 its own drive, 3 its delay send, 4 its reverb send (its level is ALGORITHM). Tap it again for
the sum. Holding the key plays the track once so you hear what you set.

- Every pattern has its own mix (level, pan, drive, delay and reverb sends, slide, swing). A pattern with nothing of its
  own takes the one in use; copying a pattern copies it. The sum is the song's.
- **Signal path:** voices, punch-ins (echo, spew), drive, reverb, tape / reverse, compressor, master. The compressor
  takes the whole mix, reverb tail and punch-ins included. It listens to the drums' share of the mix, so a held bass or
  pad does not pin it down.
- Defaults: level 100, centre, drive off, delay send off, reverb send 100 %.
- STEMS carry each track's level and drive; pan, delay and reverb happen on the sum.

## USB and syncing

The FM-1 shows up as a USB audio and MIDI device, on the Mac and on iPhone / iPad (camera adapter or USB-C).

**Setup > USB out:**

| Setting | What happens |
|---|---|
| BOTH, ONLY | the speaker plays and the computer records the mix. The MASTER pot sets the speaker only; USB always carries full level. (ONLY used to mute the speaker and now behaves as BOTH) |
| STEMS | six USB channels: K S H P mono (−6 dB, before the bus) and the master L R |
| GRID | the port hosts a Launchpad or monome 128 (below) |
| DRUM | like GRID, but the four middle pads play K S over H P, finger drumming with velocity |

**Sync** (Setup, KNOB 4):

| SYNC | what happens |
| --- | --- |
| OFF | normal stereo; MIDI clock (24 ppqn) with start/stop goes out over USB |
| MIDI IN | follows a clock over USB or the 3.5 mm MIDI IN jack (TRS type A): start, stop and tempo come from outside |
| PULSE | a Pocket Operator or Volca clock on the left channel, only while headphones are in (the drums are mono on the right then) |
| BT OUT / BT IN | the Bluetooth build only: not built or tested in this fork |

With MIDI IN the steps follow the clock and the sound is never stretched; tempo is measured over about one beat. If no clock
arrives for 1 s it keeps running at the last tempo. A keyboard or computer sends notes over USB or the MIDI IN jack and plays tracks at the pitch it sends (note 60 is the track's own note, a semitone per note): MIDI channel 1 plays the selected track, channels 2-8 play B, S, M, then the drums K, S, H, P whatever is selected. The velocity counts, a sustaining sound holds until the note off, and with REC on while playing the notes are recorded with their pitch. SETUP: hold a track key and turn KNOB 4 to switch notes in on or off.

**Launchpad / monome.** With USB out on GRID, a Launchpad shows the 16 patterns bottom right (orange, playing bright, next
one blinking), the yellow punch-ins, the track and drum pads, two dice buttons for the picked
track's sound, and undo / redo arrows. A monome 128 has the same on its right half.

## Browser emulator

`web/` contains the same app code as WebAssembly with a rebuilt FM-1 panel (mouse, touch, keyboard, LEDs, Web Audio,
storage in the browser).

```sh
cd web && python3 -m http.server 8000
# then open http://localhost:8000 and click "Power on"
```

Keyboard: `1`–`8` and `Q`–`I` steps, `A S D F` tracks, `G H J K` sounds, `L` mute, `;` clear, `'` undo, space PLAY, Enter
REC, Shift = FX, `Z X C V B N M , .` pages, `9`/`0` OCT−/OCT+, arrows KNOB 1 / SELECT. (On a German keyboard `Y` replaces
`Z`, and `Ö` / `Ä` replace `;` / `'`.) The build is made with `web/build.sh` (clang and wasm-ld) and rebuilds
`web/playloop.wasm` and `docs/playloop.wasm`; it never contains the private LXR kits.

## Building and installing the firmware

See [BUILDING.md](BUILDING.md). Short version:

```sh
tools/get_toolchain.sh                  # JieLi toolchain to ~/.jieli
export JIELI_TOOLCHAIN=~/.jieli/toolchain
export AC79_SDK=/path/to/AC79NN_SDK_V1.2.1
python3 tools/build.py                  # → build/playloop.fwsc
python3 tools/fm1_install.py build/playloop.fwsc
```

- The app slot is nearly full (581,564 B). `tools/build.py` compiles the audio units (`OS_UNITS`: engine, Hortator,
  Plaits, LXR) with `-Os` and every other app unit with `-Oz`. All `-Oz` fits more but raises the DSP load by about 60 %
  and causes dropouts on dense songs, so do not do that.
- `python3 tools/fm1_remote.py status` shows the DSP load (`DSP` typical, `MAX` the worst block; MAX over 100 means a
  dropout). The same tool presses buttons and takes screenshots over USB-MIDI for tests.
- The simulator in `host/` (`host/build.sh`, then `sim <script> <outdir>`) runs the `host/t_*.txt` scripts: pass an
  output folder so the tracked pictures are not overwritten.

Back to the original firmware: flash the official `FM-1.fwsc` (V15/V16) from M-VAVE with the same installer or through the
Felucca web installer. Emergency: holding OCT− and OCT+ for 5 seconds while powering on starts update mode (UBOOT); after
two failed starts the device goes there by itself.

## Layout

| Folder | Contents |
|---|---|
| `app/` | platform-independent C code: audio engine, sequencer, UI, graphics, storage, intro |
| `firmware/playloop/` | FM-1 platform: audio/timer interrupts, display driver, LEDs, keys, flash, OTA |
| `firmware/bsp/`, `firmware/loader/` | taken over from Felucca / felucca-bsp |
| `firmware/ble/` | the Bluetooth MIDI build (upstream's; not part of this fork's builds) |
| `host/` | simulator for the computer (scripts, screenshots, WAV output), engine comparison with the original |
| `web/` | browser emulator (WebAssembly) |
| `docs/` | mirror page and manual (GitHub Pages), PDF manual; decoder tests in `tools/mirror/` |
| `tools/` | build, packaging, USB installer and remote, font generator |

## License and credits

GPL-3.0-only (see `LICENSE`).

- DreamLoop FM: Sleepy Circuits
- PlayLoop FM and PlayLoop for Playdate: Perplex On – original sounds, sequencer concept and design
- Felucca and felucca-bsp: Leo Kuroshita (@kurogedelic), Hügelton Instruments – boot, drivers, build and installation
  tools, the MIDI IN jack (`firmware/playloop/fm1_trs.c`, from Felucca's `midi_uart.c`); licence notes in
  `firmware/bsp/LICENSING.md` and `NOTICE`
- Drum engines and their presets (`app/pl_hort.c`, `app/hort/`): [Hortator](https://github.com/DeadActive/hortator)
  drum-v1.0.1 by DEADACTIVE, built on Felucca by Hügelton Instruments, GPL-3.0-only. They include ports of drum
  algorithms from Mutable Instruments' Plaits and stmlib (Emilie Gillet) and of DaisySP physical models (Electrosmith and
  Emilie Gillet), both MIT (`LICENSES/`). Its samples are not included. The TRX and EFM voices were tuned by their author
  against measurements of an emulator; no Machinedrum code or data is in them, and neither Hortator nor PlayLoop is
  affiliated with Elektron.
- WAVE voice, DIST / CHORUS / PHASER pages and the mod matrix (`app/hort/dm_wtab.c`, `app/pl_mfx.c`): ported from
  [InfeKt-FM1](https://github.com/j0kerpack/InfeKt-FM1) by J0KERPACK, GPL-3.0-only. InfeKt's factory patches are the work of
  Manuel Schleis (Vengeance Sound), Alan Marcero and Sete, shared with InfeKt by permission, not under the GPL: they are not
  in this repository. `tools/infekt_presets.py` converts them for a personal build into `app/hort_private/` (ignored by
  git, left out of the browser build); do not commit or publish that folder.
- Plaits and stmlib (`app/plaits/`, made by `tools/vendor_plaits.py`): Emilie Gillet, MIT (`LICENSES/`)
- LXR voices (`app/pl_lxr.c`, `app/lxr/`): ported from [Elixir](https://github.com/dmajka/elixir) (GPL-3.0), itself a port
  of the LXR-02 firmware, Copyright (C) 2012-2026 Erica Synths, which builds on Julian Schmidt's Sonic Potions LXR
- Bluetooth MIDI (`firmware/ble/`): Hortator's BLE MIDI by DEADACTIVE, as ported by [ORBIT](https://github.com/dspaudio/orbit)
  0.10.B (dspaudio)
- Second core (`firmware/bsp/chip/fm1_cpu1.*`): Kerem Kilic (Melodee), Charles Vestal, Leo Kuroshita, MPL-2.0
- Roobert font (Playdate version): Panic Inc., CC BY 4.0
