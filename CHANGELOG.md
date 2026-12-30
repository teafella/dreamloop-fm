# Changelog

Newest first.

## Next

- **CLIPS: KNOB 1 is the launch quantize** (it was the tempo; SELECT still sets it): INSTANT, BEAT, 1/2 BAR, 1 BAR, 2 BARS, 4 BARS or CLIP END (the old behaviour, default). Kept with the device settings.
- **The tempo holds when the engine runs late.** A render that ran past its half lost that half's time: the sequencer's clock fell behind real time and the music slowed by a half buffer (2.9 ms) each time. The clock now follows the 24 MHz hardware timer (the audio clock is that timer / 544): however many halves the hardware played without a render, any number, the engine's clock moves on by them. The load log shows `LOST`, the halves it made up. A stall of up to 10 s no longer moves the beat grid either: the missed steps are caught up on the clock and the notes that went stale in it (over 0.11 s late) are dropped instead of played in a burst.
- **CLIPS: KNOB 2 copies the picked clip one row down** (over what is there; two clicks), not into the first empty clip. The last row has no row below.
- **CLIPS: OCT- / OCT+ copy the clips playing into a new song row.** The row goes below the one last played (one repeat, the current mutes) and the song page opens on it, so the song carries on with the same clips.
- **MIDI notes in play tracks at their pitch.** Channel 1 plays the selected track; channels 2-8 play B, S, M, D-K, D-S, D-H, D-P whatever is selected. Note 60 is the track's own note, a semitone per note; velocity counts, sustain holds until the note off, REC records the pitch. The channel setting in SETUP is now notes in ON / OFF; the old GM drum map and `note % 16` are gone.
- **CLIPS: copying a clip (KNOB 2, twice) no longer starts the copy.** The cursor goes to it and it waits for you to launch it.
- **CLIPS: press a waiting row's key again to cancel its launch** ("row N cancelled"; every part keeps playing what it was).
- **CLIPS: a carried clip looks lifted.** It lifts after a part's key has been held a third of a second, before any knob turn. Its socket is left empty (dithered) and the clip floats at where it would land, raised, with a shadow. A clip waiting to come in breathes (an inner frame in and out, as the keys' lights do) instead of blinking.
- **Saving to the library no longer freezes the unit while stopped.** It is written in the background a few bytes a frame, as it was while playing (a sector is erased a frame if there is no erased room), and the message says when it is done. A save that stalls for 4 s is written the old way.
- **A save says how far it is and when it is done.** The bottom message reads "saving 03... 40%" and moves, then "saved to 03" stays up for 2.5 s. While playing, a flash write here takes 2.3 ms (a 32 byte one too), which does not fit the 2.9 ms gaps between renders, so a library save that has made no progress for 3 s is done in a short break at the next bar line ("saving at the bar line..."); when the clock is external it waits for the stop. Flash writes go a page (256 bytes) at a time, about eight times faster than 32.
- **CLIPS: clearing.** MUTE is only a mute now (holding it no longer clears). CLEAR held clears the picked track's clip in the cursor row, or the held part key's clip; **hold a row's white key and CLEAR to clear the whole row** (undo takes either back).
- **Fewer dropouts on a busy step.** Starting a note is the dearest thing an audio buffer does, so when more than three are due in one buffer (2.9 ms) the rest start in the next one, drums first (a part can start up to 5.8 ms late; with three or fewer nothing moves). The fading tail of a retriggered LXR drum is 1.5 ms long, not 3, and renders only as long as it fades. On a pattern with every part on every step the late buffers fell from 264 to 64 in 30 s. WAVE's output multiply and the 2 op FM's unused sub oscillator cost less (same sound).
- **The load log** (`fm1_remote.py status`): blocks by how much of their time they took, how many held a note-on or a WAVE table build, the slowest block and what it held, late buffers since power on, and each part's cost.
- **WAVE engine (VOICE "wave"):** a wavetable voice with InfeKt-FM1's 62 designed waves plus sine, saw and square, and twelve
  knobs: TUNE, DECAY, WAVE, MORPH (to the saw, the square or the next wave, live), PW (the width of the pulse the saw's MORPH goes
  to), O2 (a second oscillator: sine, triangle, saw or pulse, band-limited), O2 SHP, SUB, XMOD (FM from osc 2 into osc 1 above 0, hard
  sync of osc 2 to osc 1 below), O2 TUN, DETUNE and UNISON (two more copies of osc 1). It is on the first three tracks only (B S M),
  never on a drum track. (Called "wave" because "synth" is already a VOICE.) Locks, LFOs and the matrix reach WAVE, MORPH, PW, O2,
  O2 SHP and SUB; envelope 2 reaches all twelve. There is no third oscillator: the sub is the only voice below osc 1.
- **A notch filter:** a new filter type after the shelves (filter 1, one more click right of "hi shelf") and a seventh place on filter 2.
- **SONG: drag a clip.** Hold a part's key (the mute is now on its release), carry that part's clip with KNOB 3 (part) and KNOB 4 (row) and let go: it swaps with the clip where it lands, across parts too (its sound goes with it).
- **CLIPS: pick up a clip and drop it.** Hold a track's key (B S M or a drum), turn KNOB 3 (the part) and KNOB 4 (the row) and let go: the clip you carried and the one where it lands change places, with their sounds, mix, LFOs and locks, across parts too. A clip that is playing keeps playing where it lands, from the step it was at (a part left with a clip that was not playing goes quiet). Undo takes it back, one press for each row it touched. A key held without a knob turn does what it did.
- **CLIPS: copy a clip between tracks.** Hold one track's key and tap another's: the cursor row's clip of the first goes onto the second (notes and length; undo takes it back).
- **The presets popup** (after turning PRESETS): KNOB 3 jumps to the next role (kick, snare, hat, perc, bass, synth, melody), KNOB 4 to the next source (classic, an engine category, LXR, your saves).
- **A held key or track button holds its note** as long as it is down (at least the step's length); REC records the length you held.
- **Chorus and phaser are send effects, one send each per sound** (EDIT, OUT: CHORUS and PHASER, where the per sound EQ was; locks and LFOs reach them). The page's first knob is the RETURN. **The per sound EQ is gone**: the factory sounds that used it have a bell filter instead (filter 1 for the drums, filter 2 for the synths), and the bell's resonance is now its gain, -18 to +18 dB, flat in the middle. An old song's EQ settings are dropped.
- **The Compressor page moved from FX to GLO, as its second page** (MIX, Compressor, Spectrum, Imager, Setup). FX again now goes Delay, Reverb, Distortion, Chorus, Phaser.
- **Three new FX pages after Reverb: DISTORTION** (9 types), **CHORUS** and **PHASER**, ported from InfeKt-FM1. They sit on the
  master, DIST and CHORUS before the reverb, PHASER after it, and cost nothing while off. Settings are the song's; older songs load with all off.
- **Mod matrix, the third LFO page** (LFO, again LFO 2, again MATRIX): six slots per clip, each a source (LFO 1, LFO 2, velocity,
  note, random per note), a target (as the LFOs') and a bipolar amount. A note carries at most 6 sound modulations, shared with the LFOs.
- **The comb filter only works on B S M now** (its buffers shrank to save RAM); a drum with comb in an old song plays unfiltered.
- The page LEDs of COMP and MIX showed the wrong button; fixed.
- A personal build can add converted InfeKt patches as presets (`tools/infekt_presets.py`, into the git-ignored `app/hort_private/`; never in git or the browser build).

- **Setup is the last GLO page**: GLO goes Mix, Spectrum, Imager, Setup, then Mix again.
- **A slightly late unmute still makes the bar:** bring a stopped clip back within a bar's first 4 steps and it joins at
  once, in time, as if you had cued it before the bar.
- Clips: the cursor's row is framed like the picked column, no longer inverted, so a clip always looks the same.
- Song page: OCT- and OCT+ both go to Clips, as SEQ does, with the playing row's clips going on.
- No more clicks when a note lands on a voice that keeps going (a sliding ACID, SKIN, the Plaits engines), or on
  a sound with slide on.
- **The Patterns page is now Clips:** every part (B S M and the drums K S H P) has its own clip in each of the 16 rows,
  named B1, S2 and so on, with its own steps, sound, mix, sends and LFOs. Part keys launch one clip in the cursor's row
  (KNOB 4; the picked track's column is framed) when that part's clip has played out, or stop the part (muted, at the clip's end) if it is already playing it; hold MUTE: clear the picked track's clip; a clip lasts until its longest sub-sequence has run; on Clips, KNOB 2 duplicates a clip; on Clips and Song, KNOB 3 picks the track and SELECT is the tempo (rows are no longer moved), and MUTE stops a clip at once and restarts it on the next bar; a launched clip's own LFOs start over with it; in keyboard mode the drawn keyboard names the white keys' notes; D does nothing on Clips and Song; the white keys launch whole rows, all parts together when the longest
  clip playing has played out. A song row picks a
  clip for every part (KNOB 3 the part, KNOB 2 its clip, KNOB 1 the repeats). Songs made before load and sound the same. An older version
  playing a new song uses the bass's row for all parts.
- **The firmware is nearly out of flash,** so the screens' and controls' code is now built for size first (no inlining, no
  loop hoisting). The sound code is built as before.
- **Hold a step, tap an empty one: it is copied there,** with its locks. Tap more empty steps to copy again. Tapping a step
  that is already on still selects both, as before.
- **The randomizer never sets a step's Chance:** what it used to leave to chance (ghost notes, repeats, extra hits) is now a
  sub-sequence that plays in one of every two loops, and ratchets as before, so a roll sounds the same every time round.
  Chance is still yours to set by hand.
- **The Imager opens on Polar Sample;** knob 4 swaps to the Lissajous trace.
- **Note names in the steps:** on the step pages of every track, drums too, the square in each step shows the note's name and octave (C4, D#3, A5 ...; pitch 0 is C4)
  as well as its height for the page's value.
- **The filter TYPE knobs start at off:** off is the leftmost place on both filters (and for locks and LFOs on the type),
  and one click right is low pass, then band, high, bell, comb, the vowels, lpg and the shelves. Songs keep their filters.
- **A channel's key + OCT- / OCT+ changes its length** in step mode, as OCT does on TRACKS: OCT+ doubles it (the steps and their
  locks copied into the new half), OCT- halves it and deletes nothing. A drum's key does that drum; the D key, all four.
- **Better lines from the dice, and a techno style.** In the drum styles B, S and M now share a chord for each beat
  (progressions of the style's own, new with every roll of everything, kept when you roll one track). The bass reads
  the drums: on the kick (hip hop, trap, breaks, with syncopations in the gaps and a turn into the next bar), the
  off-beats (house), rolling sixteenths between the kicks (techno), two-step syncopations that leave the snare clear
  (garage, and a new sub in dnb); it moves with the chords and leans into the next root. Rhythms are drawn from a
  weight for every sixteenth of the style, not from a few fixed bars. Stabs voice-lead through the chord tones and
  sometimes ping-pong; leads follow a contour (arch, rise, fall, valley, hook) with a chord tone on every beat and
  develop it (repeat, sequence, inversion, answer, half of it), ending on a root or fifth; acid lines repeat an
  eight-step cell and answer it. Ghost notes, pickups, ratchets, early nudges and notes that play only 80% of the time
  add movement. On long tracks the second page of a phrase swaps, lifts or reverses some pitches, the fourth starts
  on the second chord, and each phrase pushes into the next. **techno** (last in the style list): a kick on every
  beat, off-beat open hats, a clap on 2 and 4, rolling perc in odd lengths; a rolling bass, Detroit stabs, a 303, a
  hypnotic riff.
- **SCL held transposes the selected track's sequence:** its root (the note of its first step) is the key lit, the notes of the key around it glow dimly, and the keys follow the current step (else the root) into its octave when it leaves them; a
  key moves the whole sequence so that the root lands there, OCT- / OCT+ shift it an octave. A tap of SCL still toggles
  keyboard mode, now on release. Nothing moves if a note would go out of range.
- **A playhead bar along the top** while it plays: the pattern's loop (its longest track, a bar to a segment). The bar it
  is in is lit and a small dark mark moves along it. A one-bar pattern is one segment. The bar along the bottom shows the page of the selected track you are looking at as a thin ink strip with the page in paper (like the top bar), with that track's own playhead: an ink mark in the page, a paper dot outside it. A track of one page is a full bar. Theme-relative, so a dark theme shows both inverted.
- **Keyboard mode lights fewer keys:** the notes of the key (the chosen scale, else the one found in the notes) glow dimly, and on HOME and ARP the
  selected step's note breathes.
- **Bass mono on the Imager's master:** knob 1, where the master had no pan, sets a crossover (OFF, then a smooth sweep from 40 to 300 Hz) below
  which the mix is mono. Only the side signal is high-passed (Linkwitz-Riley, 24 dB/octave), so the mid and the mono sum
  are untouched. Saved with the song. The width control is now called **Mid/Side**.
- **The master's MIX page has BPM and Scale** in place of Comp (it has its own page) and the room/space knob (that is on
  Reverb). Scale starts on auto and shows what it finds in the notes of B, S and M ("auto: C minor"); knob 4 chooses
  one (a fast turn jumps a mode: major, minor, dorian, phrygian, lydian, mixolydian, harmonic minor, minor and major
  pentatonic). A chosen scale is saved with the song, and in keyboard mode its notes stay lit and the others dim.
- **SELECT picks what you are editing:** on HOME and ARP the step (going past an edge changes the page of a long
  track); on TRACKS, the sound pages, MIX, IMAGER and LFO the track or drum, with the master or all tracks among them
  where those apply. Pages with nothing to pick keep the tempo.
- **Keyboard mode on any page:** SCL toggles it (the screen stays; a message says "keyboard mode" or "step mode").
  The PITCH page is gone. On HOME and ARP the keys set the selected step's note; elsewhere they play the selected
  track. PATTERNS, SONG and the library keep their keys.
- **LFOs per pattern, two on each:** every pattern keeps its own LFO settings (copying a pattern takes them along).
  LFO 3 and 4 are gone, to make room; a song that used them plays without them. Older songs give every pattern the
  LFOs they had.
- **ACID's ENVMD goes below 0** too, so its envelope can pull every filter type down, the vowels included.
- **Compressor page** (FX again, after Reverb), modelled on the WMD MSCL: one COMP knob (also on MIX) for threshold,
  ratio and make-up, plus attack, release and gain, a stereo true-peak limiter, its curve and a gain reduction history. It
  replaces the old glue-and-punch compressor, so a song with COMP up sounds somewhat different; It now comes last,
  after the punch-ins, delay and reverb. With COMP off nothing changes.
- **DELAY and REVERB** show only the master effect's knobs; a track's sends are on MIX.
- **No more pops when a note restarts a ringing voice** (Plaits engines, SKIN, a sliding ACID): the voice goes on
  through the same filter and from the same level, instead of an emptied filter and an envelope from zero.
- Sync MIDI IN follows **Song Position**: a start or continue from another point plays from there (song row, each
  track's step, the LFOs), so a DAW or Weaver can drop in anywhere.
- **Sync with a computer**: the songs, library and user sounds can be read from and written to the FM-1 over USB
  (`docs/FM1_SYNC.md`). Writing asks on the screen first; the FM-1 restarts on the new data.
- The USB port is named **DREAMLOOP FM**, and the setup page says **Dreamloop FM by Sleepy Circuits**.
- **SEQ held + a white key** picks that pattern from any page, without leaving it (not in song mode);
  while SEQ is down the keys light the patterns that have notes, and letting go
  after holding it changes nothing (a tap still changes page). Outside song mode,
  SEQ on its own now changes page when let go.
- **ALGORITHM shows a small popup** at the bottom (gain and drive; with OCT- or OCT+ held, the send), not a full
  screen.
- **Less load**: drive runs on both cores, one side each. The reverb and compressor stop on silence, a short hit on a
  track at level zero is not rendered, and the delay at amount OFF takes nothing in.
- **Two more GLO pages** show the final mix: a spectrum, then the Imager on its own page (a Lissajous goniometer, or with knob 4 Polar Sample, dots per sample on a half disc): the
  master, or tap B S M or a drum key (D itself: its kick) to see that sound alone; tap
  again for the master. Knob 1 pans it, knob 2 is its stereo width (0 is exactly mono, 100 as it is, 200 double: a
  bass line can go mono), knob 3 is Stereoize (the mid, decorrelated, put into the side above about 400 Hz: the sum
  to mono does not change). With the master showing, they work on the whole mix, before the compressor. ALGORITHM is
  level as ever. A song saves them only if used; older firmware plays it without.
  The spectrum is a smoothed line with a studio meter's fast rise and slow fall, tilted 4.5 dB an octave.
- **DELAY and REVERB open on the master**, like MIX: knob 4 is the effect's amount (the delay has one now, over all
  the sends). B S M D or a drum key picks one, knob 4 is then its send; the same key again: the master.
- **The second core carries more**: the reverb now runs on it while the first does the other effects, and the tracks
  are shared between the two by what each really takes. With every reverb send at full, the reverb is 1.5 ms later.
- **Two core bars** under the DSP figure on MIX: how much of each audio buffer's time each core spends.
  `cpu full: lighter voices` shows once each time MIX is opened, no longer over and over.
- **No more pops with the MASTER pot down** when the CPU is maxed: the speaker's buffer is now written already
  turned down (the USB full-level feed is made apart from it).
- **Spectrum on the filter and Edit pages**: behind the FILTER 1 and FILTER 2 curves (now drawn from 20 Hz to 20 kHz)
  and the Edit page's waveform, the live spectrum of the picked track or drum's sound, after its filters. The other filter, when it is on, is drawn there too as a thin dashed curve.
- **Unmute restarts long LFOs**: a track's (or one drum's) own LFOs now count from the bar line nearest its last
  unmute (in a bar's second half: the next line), so a 2, 4 or 8 bar LFO comes in from its start whether you unmute a
  little early or late. The LFOs for all tracks run on.
- **Saving no longer breaks up the sound**: SAVE to the library, a saved user sound and the settings are now written in
  the background while the song plays, like the autosave (no erase, the sequencer keeps running). If there is no
  prepared room left, a SAVE takes a short break at the end of the bar and playback goes on.
- Rolled notes fit their length to the sound, Plaits and LXR sounds too (they had a fixed one); a drum or perc on
  B S M is never stretched. A new sound (hold ARP) leaves the lengths as they are.
- Hold ARP on RANDOM: a new sound for the picked track or drum (D: all four drums), the notes stay. No more whole-kit
  roll (nor on the Launchpad). M's sound dice include the perc sounds.
- ECHO / DELAY TIME is bipolar: right of the middle note values (now with 1/8T, 1/16. and 1/4T), left of it free time,
  10 to 900 ms. Older songs keep their time; older firmware reads a newer song's ECHO time wrong.
- DELAY and REVERB Tone is a DJ filter in the feedback: the middle sounds as before, left of it darkens (LP), right
  of it opens up and cuts the lows (HP), more with each repeat.
- **From upstream PlayLoop FM (merged):** MELODY is now an IDM piece (pedal bass, slow pad, odd-length arps, a sad
  line) and DRONE has long forms; picking a pattern on PATTERNS or the Launchpad ends song mode (playing: it follows
  at the bar; stopped: PLAY plays it); a save while playing waits for the gap after a render for each flash write (no
  click with heavy voices), an unchanged settings record is not written again, and the next settings sector is
  erased ahead. Not taken, as they rest on upstream's K S H P track model: four LFOs a tab, step input (REC while
  stopped), the voices running from RAM.
- **USB out at full level**: the MASTER pot now only sets the speaker and headphones; the USB audio feed (and the
  master in STEMS) always carries the full-level mix.
- **SPACE reverb** (from PlayLoop FM upstream): the reverb amount, on MIX and on the Reverb page, turns both ways
  from OFF: right is ROOM as before, left is SPACE, a big dark hall of 3 to 25 seconds with the dry sound stepping
  back as it comes up. On the Reverb page DECAY (2 to 25 s here) and TONE work on it too. Older firmware plays a
  SPACE song with ROOM at full.
- **Clearer mix with COMP, DRIVE and reverb** (upstream): the reverb comes after drive and compressor, so its tail
  is not crushed or pumped; TAPE and REVERSE still take it along. DRIVE takes the bass in 8 dB lower and puts it
  back after; COMP's make-up is smaller and its detector no longer hears below ~90 Hz. Songs with COMP or DRIVE up
  sound different, and reverb sends below full sit lower behind a heavily compressed mix.
- **Delay and reverb have their own pages:** FX again from the effects page. Delay: time (the ECHO punch-in's),
  feedback, tone. Reverb: amount, decay (AUTO follows the amount, as before), tone. KNOB 4 on both: the send of the
  track or drum picked with B S M D, K S H P. The new settings are the song's; songs saved before sound the same.
- **Song mode is a list.** Each row: a pattern, how often it plays (1 to 16) and its own mutes, up to 99 rows.
  KNOB 1 or a white key: the pattern. KNOB 2: repeats. KNOB 3: move the row. KNOB 4: pick a row; past
  the last, two clicks add a copy of it (the first says so). B S M D and K S H P mute for that row (the squares). Tap C: insert a copy of the row below it. Hold C: delete the row.
  Beside the title: how long the song runs (m:ss).
  Whichever of Song and Patterns you opened last is what plays: opening Song mid-pattern starts at the bar line, and
  Patterns loops the current row's pattern with its mutes. SEQ from elsewhere returns to that one. Older songs load
  with their empty positions left out; older firmware sees the first 16 rows.
- **Every pattern has its own mix:** each track's and drum's level, drive, pan, delay and reverb sends, slide, and
  swing. A new pattern takes the one in use, copying a pattern copies it, older songs give every pattern their one
  mix. The sum (GLO) stays the song's. Tape stop and reverse now reach back 0.47 s.
- **Two filters, two envelopes.** ENV goes Filter 1, ENV 1, Filter 2, ENV 2, with a small 1 or 2 on each icon.
  Filter 2: low, band, high, bell, low shelf, high shelf or off, with its own cutoff, resonance and envelope amount
  (on a classic drum it is the noise filter: low, band, high).
- **ENV 2** is a second attack-decay envelope: Attack, Decay, Depth and **To**. To: off, either filter's cutoff or
  resonance, pitch, level, pan, drive, noise, EQ frequency and gain, a synth's color and sub, a classic drum's mod
  amount and rate, Plaits' timbre, harmonics, morph, aux and LPG, an LXR drum's own settings, and SKIN's and ACID's
  knobs (the other drum engines fix theirs when a note starts: LFOs reach those). It starts where each voice already
  had one: a classic drum's noise, an LXR drum's pitch, Plaits' timbre sweep, a synth's filter. Locks and LFOs reach it.
  The synth presets have their own filter envelope again, as before the common one.
- **LFOs** also reach the filters' knobs while a filter is off, an engine's envelope attack and an LXR drum's FINE.
- **Edit page:** the scope fills the space above the knobs. No filter or envelope knobs here any more: gone are an
  LXR drum's filter drive and the engines' HPF and LPF knobs. A classic drum's noise filter is Filter 2 and its noise
  envelope ENV 2 (its shape is on Edit). LXR's pitch envelope is ENV 2; its two slopes have a SLOPE page, and repeat
  moved to the CLICK page. Plaits' ENV knob is ENV 2's depth, and its LPG knob is LPGTONE. Sounds keep their values.
- **Sends under your thumb.** Hold OCT- and turn ALGORITHM: the delay send of the picked track or drum. Hold OCT+:
  its reverb send.
- **Slide per lane.** Tracks page, KNOB 3: each note comes in from the last one's pitch (10 ms to 1 s), on any
  sound.
- **ENV is now filter and envelope pages, the same for every sound.** Filter: its curve, with Cutoff,
  Resonance, Type (low, band, high, bell, comb, five vowels FORM-U O A E I, low pass gate, low and high shelf, off) and Env amt
  (how far the envelope moves the cutoff). On a shelf the resonance knob is its Gain, -18 to +18 dB. ENV again: the envelope's
  shape, with Attack, Decay, Sustain and Release; a sustaining note is held for the step's trigger length.
  While the sound plays, a line and dot ride the envelope and the filter curve moves with it. Hold ENV:
  another preset for this sound. These controls left the Synth pages, which are shorter for it. The old Sound page
  (Tune, Decay, Tone, Target) is gone; values a song already has there still play.
  Classic drums, engines, ACID and LXR drums sound as before. Synth voices now have one envelope for loudness and
  filter, so they differ a little (pads the most). A song saved with this version needs this version.
- **Parameter locks.** Hold a step and turn: ALGORITHM its level; Filter, ADSR, Synth and Mix pages any value, for
  that step only. A held step shows each value as it will play, the locked ones inverted. PRESETS (or voice / model) gives the step another sound. Notes and chords stay in key and show by
  name. Hold the step + CLEAR removes them. 64 per pattern, saved with the song.
- **HOME knob 1 is the trigger length** (level is on ALGORITHM with a step held).
- **The Groove page is gone; a second LFO takes its place.** LFO opens LFO 1, again LFO 2. Delay and reverb send
  are new LFO targets. The Pitch page has Note and Octave only (older per-step bend values still play).
- **Mix page picks stay.** Tap B S M D for that track's settings, tap again for the sum; K S H P for one drum
  (again: the sum). Holding a key still works for as long as you hold it.
  On the LFO pages a tap on MUTE now mutes the picked track or drum.
- **LFOs reach every sound setting**, CUTOFF included, for synths, classic drums, engines and LXR drums. Each is
  listed once and only where the track's sound has it, with a picture. (The PITCH punch-in target is now PITCH,
  DELAY is called NUDGE.)
- **Swing moved** from the Groove page to the Tracks page, KNOB 4. Nudge left the Groove page too (hold a step,
  OCT- / OCT+), and a nudged note's square now sits left or right on the step view.
- **A STEP shape:** nothing for the first half of the cycle, then the depth.
- **Pitch LFOs stay in key**, and so do chord changes from an LFO on a chord engine's HARM.
- **A delay send for every track and drum.** Pick a track on the Mix page: Pan, Drive, Delay, Reverb. The
  delay is the ECHO punch-in's, at its time. The level row is gone from there (it is on ALGORITHM).
- **ALGORITHM is the level of the picked track or drum**, and past 100 its drive (never below the drive
  set on the mix page). Morph is now only the MORPH punch-in (and its
  LFOs): the song-wide amount and the grid's morph column are gone.
- **Every preset has a role** (kick, snare, hat, perc, bass, synth, melody), shown when you browse with PRESETS,
  with where the sound comes from.
- **Rolled sounds come from all presets**, by the track's role (B bass, S synth, M melody, each drum its own):
  hold ENV for this sound, ARP (roll everything) for the whole kit. Humanize leaves the notes of bass, synth and
  melody presets alone.
- **Nudge, both ways.** Hold a step and press OCT- or OCT+ to move its note earlier or later, an eighth of a step
  at a time (up to 7/8). The Delay knob on Groove is now **Nudge**. Older firmware plays an early note as a late one.
- **D picks all four drums, a drum key one.** With D, its key and all four drum keys are lit, and the Tracks knobs,
  white keys, clear, mute, ARP roll and humanize work on all four. With a drum key only that key is lit and
  everything works on that drum.
- Fixed: new songs gave D's four lanes four percussion sounds. They start as kick, snare, hat and perc, and sound
  reset on a drum brings back its own kind. Undo messages name the right track.
- **Tracks page shows all seven lanes** (B S M and the drums K S H P), each with its steps and length. A track or
  drum key picks a lane; KNOB 1 sets its length, KNOB 2 its speed.
- **Rolls stay in key.** A line rolled alone (B, S, M or the tuned perc) is moved into the key of the lines already
  there, allowing for each voice's own note 0 and for chord voices; a roll of everything takes its key from the bass.
- **Rolls write sub-sequences in the style.** Each style has its own set (dub and four are sparing; glitch, IDM and
  ambient use many). A line's first note, the kick on the beats and the snare's backbeat are left alone by this.
- **Evolve knows B, S and M.** It guesses the key their notes are in and only brings in notes of it. The bass keeps
  its downbeat, with octave jumps and pickups; the synth varies accents, pushes stabs and revoices; the melody
  swaps notes for neighbours and answers at the end of the bar. No ratchets on any of them. The key is read from
  what each voice really sounds, chord voices (Plaits CHORD, STRMCH, CHIP) with all their notes, and such a voice
  only moves to roots where its whole chord fits. Past 60 %, some phrases end on a tritone substitution (bII7);
  past 85 %, in a major key with notes enough, on Coltrane changes (bVI VII7 III V7) into the downbeat. A substitute
  chord only comes in where it shares a tone with what you play there; synth and melody take the shared tones
  (3rds and 7ths first), chords move only to chords with a note in common, and each line's first note stays put.
- Fixed: a long TAPE brake ran past the capture buffer and jumped back to full speed. The brake now goes up to 1.1 s.
- The drum keys (K S H P) light on every hit of their drum; the picked one stays lit and dips with its hits.
- **ARP rolls what is picked:** with D all four drums together in the chosen style, with a drum key just that drum.
  Holding `ARP` still rolls every track.
- Fixed: edits made while playing could be lost at power-off if the background save could not finish (for example
  while a computer recorded the audio over USB). Stopping now saves them.
- **No more solo:** the mute key only mutes, however long it is held.
- **The drums have their own LFOs:** on the LFO page, hold a drum key and turn the knobs (a tap picks it). D's tab
  shows the four as small squares, with a dot on those whose LFO is on.
- **Sub-sequences** replace the Loops knob: a step plays on chosen passes of its lane, shown as diamonds (plays)
  and underscores (rests). Every pattern of 2, 3 and 4 passes that is not a shorter one repeated (20, plus ALL). Songs
  with the old Loops settings load and save as before; the new patterns need this version.
- **Tracks are B, S, M and D** (bass, synth, melody, drum machine). B, S and M have one sound each. D has four
  drums, **D-K, D-S, D-H, D-P** (kick, snare, hat, perc), each with its own sequencer lane (steps, length, clock),
  voice, mute and level, pan, drive and reverb on the mixer. The four keys after D pick one of its drums from any track; the D tab
  shows the four as small squares. The mute key is shown as `X` (M is now a track).
- Popups and labels say Kick, Snare, Hat, Perc, Bass, Synth and Melody; the letters stay in the small places.
- The on-screen key map labels the drum keys K S H P (kick, snare, hat, perc).
- Old songs load as they sounded: on B, S and M the sound each pattern played becomes the track's sound, and P's
  notes move to the lane of their drum.
- The dice write by role: a bass on B, chords or stabs on S, a melody on M, in one key, and kick, snare, hat and
  perc patterns on D. MELODY, MINIMAL and DRONE now add a simple beat on D.
- General MIDI drum notes all play D.
- The capture buffer for tape stop and reverse is 0.58 s.
- Fix: the MODEL bar on the Synth page jumped about on ANALOG, TRX, EFM and PLAITS (it followed the engine's number,
  not its place in the list).
- **DreamLoop FM boot screen** (Sleepy Circuits' fork): the Sleepy face draws itself and turns once while loading,
  in place of the flying cubes.
- **More voices.** On the Synth page, knob 1 (VOICE) now goes sine, triangle, saw, synth, **ANALOG** (808, 909,
  ACID, SKIN), **TRX**, **EFM**, **PLAITS** and **LXR**; knob 2 picks the engine or type of that voice.
  - ANALOG, TRX, EFM: [Hortator](https://github.com/DeadActive/hortator) drum-v1.0.1's synthesized engines with its
    factory presets. No samples. Its six ports of Plaits' drums are left out; sounds saved with them play on
    Plaits' own BD, SD and HH.
  - PLAITS: all 24 engines of Mutable Instruments' Plaits, including the third bank (firmware 1.2). One voice a
    track. SPEECH has its vowels but not the spoken words; the wavetables are stored at half resolution.
  - LXR: DRUM, SNARE, CYMBAL, HIHAT and OPENHAT, ported from [Elixir](https://github.com/dmajka/elixir), with its
    sound settings on their own pages (not its per-voice LFO). A build made with the private kit data has the kits' 765 different
    drums as presets (PRESETS knob, L1..L765), grouped bass drum, snare, closed hat, open hat, cymbal, other drums.
- Fix: the preset knob could not get past the synth `bell` (it shares its name with the percussion bell).
- **Edit pages:** tap EDIT for the next page, or hold EDIT and turn a knob to go either way.
- LFOs can move an engine's knobs 3 to 8, or six of an LXR voice's settings, set for each note.
- **Second core:** part of the voices render on the FM-1's second core. A unit that cannot run it falls back to one
  (`tools/build.py --one-core` leaves it off). The mixer page (GLO) shows the DSP load; a message says when it is full.
- Saved songs with the new voices need this version.
- **Three synth styles in the dice:** MELODY, MINIMAL and DRONE (after AMBIENT) roll four synths in one key and
  mode, no drums. MELODY, a pop loop: four chords a bar each (I–V–vi–IV and kin, or i–VI–III–VII), bass with pushes into the
  next bar, chords held or pushed, a lead (e.piano, sync or brass) in eighths whose hook comes back each round
  with a question on chord 2 and an answer on chord 4 that leads back into the hook (loop conditions: a four-bar
  phrase from a two-bar track), a counterline above. MINIMAL, after Steve Reich's phase pieces: a cell of marimba-like notes on S, the same cell
  a step longer on H (they drift a step a loop and meet again), a pulse on K, a second cell in 5, 7, 9 or 11 on P.
  DRONE: a root, a fifth and colours held for many seconds, slow attacks, glide, tracks a quarter note a step in
  different lengths, so the chord turns slowly. A roll of one track keeps the key, so the new line fits.
- **LFOs on synth values:** with a synth on the track (or any track, for the LFO for all tracks) the targets go on
  past the punch-ins: MACHINE, COLOR, SUB, NOISE, GLIDE, RESO, F.ENV, DRIVE, each with its picture, set for each
  note. (Older firmware reads them as MORPH.)
- **Fix:** the synth dice picked the drum BELL instead of the synth BELL (bell lines in euclid, hip hop, glitch,
  idm, trap, ambient played as percussion).
- **Keyboard on the FM-1:** holding SCL on any page (or SCL again on Pitch) turns the 27 keys into a keyboard
  for the selected track. The screen shows a piano under a KEYBOARD banner, the title reads KEYS and the SCL
  light blinks slowly: chromatic, the C key its own note, OCT- / OCT+ an octave, KNOB 1 the track,
  KNOB 2 the octave (±3). A step now holds notes up to +39 semitones (older firmware plays them at +24). With REC on and playing, notes land on the nearest step with their pitch: synth lines played
  in. FX held still fires the punch-ins; SCL again or another page gives the steps back.
- **New Launchpad layout:** the 16 patterns sit bottom right as a 4 x 4 (orange, playing bright, the next one
  blinking white, used ones dim), always there beside the yellow punch-ins; the Session switch is gone. The four
  drum pads moved up beside the track pads (K S over H P). The amount slider in column 8 only takes over while a
  punch-in is held.
- **Pattern dice on the Launchpad:** Keys (orange, next to the red Drums) rolls the whole pattern with a new kit,
  as holding ARP on RANDOM (one undo step). On a monome 128: the third pad of the right half.
- **Undo and redo on the Launchpad:** the left and right arrows (blue, flashing white when pressed), the same
  steps as the FM-1's UNDO. On a monome 128: the fifth and sixth pads of the right half.
- **Kit dice on the Launchpad:** the red Drums button rolls the whole kit of the pattern wide, as holding ENV
  on SOUND (the notes stay; UNDO brings the old kit back). It flashes white when it rolls. On a monome 128: the
  fourth pad of the right half.
- **Bus COMP and DRIVE with synths:** the compressor now listens to the drums' share of the mix, so a held
  bass or pad no longer pins it down (it pumped about a third less) and its make-up no longer pushes the synths
  into the output clip (it was hard-clipping up to 13 % of the time with COMP and DRIVE up). Drums alone
  compress exactly as before. DRIVE folds far fewer overtones back (antiderivative anti-aliasing, the top end
  kept within half a dB to 12 kHz): less digital grit on bright synths, the same warmth on drums.
- **Morph on synths:** a synth whose morph target is a drum now morphs to its own open take (filter opened,
  more colour, drive and filter envelope) instead of jumping at half way. A sound turned into a synth (PRESETS
  or VOICE) points its morph at another synth of the track when there is one.
- **Synths in the dice:** a roll of everything (hold ARP on RANDOM) now and then puts a synth on P, written for
  the style: house off-beat basses, stabs and acid lines; kick-locked basses for hip hop, dub, garage and footwork;
  reese in dnb; e.piano and brass stabs, bell melodies, arps in odd lengths for idm and glitch, pads for ambient
  and trap. One key per pattern, real scales (minor, dorian, phrygian, harmonic minor, pentatonic), lines written
  against the kick just rolled, gates that fit the tempo, accents on the filter, basses mixed under the kick.
  Slot 2 is a brighter take of the synth (MORPH opens it); slots 3 and 4 stay percussion. Most rolls still give
  plain drums. A roll of P alone writes a new line in the same key.
- **Synth voices:** any sound slot can be a synth that plays notes. Four machines, each with its own COLOR:
  DUAL (two saws, detuned up to 30 cents, then a sync voice sweeping in), PULSE (two pulses breathing on their
  own PWM), TONE (phase-modulated sines: electric piano, brass, bells) and BITS (a chip from a 4-bit triangle to
  crumbled pulses). They drift a little like analogue oscillators and run warm into a low/band/high pass filter
  with resonance and its own envelope, which also moves the machine's timbre. A sub, noise, glide, drive, eq.
  12 presets after the percussion (T01 rubber, acid, sync, reese, brass, bell, fm bass, e.piano, pad, stab,
  chip, grit), or VOICE on the Synth page turned up to SYNTH. The steps' Note and Octave play the melody; on a
  synth, Bend and Rate become the filter accent per step. Tone, morph, LFOs, FM, PITCH and the dice work on it
  (the dice and humanize keep the notes). No new page, the same knobs.
  Songs with synth sounds need 2.2.

## 2.1.1

- **ROLL and REPEAT punch-ins fixed:** they roll what sounds where they start (the tracks with a note
  there; on an empty step, the last moment that sounded). Since 2.0 every track went back to its own last note,
  so the kick rolled under almost every roll. A track's own LFO on ROLL or REPEAT works as before.

## 2.1.0

- **A kit to every pattern** (as on the Perkons): on PATTERNS, hold a pattern and press ENV; ENV again gives its
  kit to all 16 patterns. The notes stay. Any other key keeps the kits (no undo for this one, hence the question).
- **WAV on the mirror page:** WAV in the bar renders the song in the browser with PlayLoop's own engine (no
  cable, faster than real time). PATTERNS: each pattern in use as its own seamless loop (tails of the loop
  before at its start; several as a zip). SONG: the chain once through, then 5 s to ring out. 24-bit, 44.1 kHz.
- **Songs on the mirror page:** LIBRARY > SAVE SONG saves the song in work as a .plsong file, LOAD SONG sends one back (the
  FM-1 asks first: ENV loads it). BACKUP > BACKUP ALL: all 16 library songs and the user sounds as one zip; RESTORE puts a
  backup back (asks once on the FM-1, then the whole library is the backup's).
- **Mirror bar:** FULLSCREEN, LIBRARY (kits and songs), WAV and BACKUP; the last three open their choices in the bar. PIXEL and RESET are gone (the picture is always
  sharp; the page finds the FM-1 again by itself when it is plugged back in).
- **Kits on the mirror page:** SAVE KIT saves the kit of the pattern on screen as a file, LOAD KIT puts one into
  it (notes kept; UNDO brings the old kit back). Kit files can be shared.
- **Kit dice:** on SOUND, hold ENV: the whole kit of the pattern is rolled, wide: each of the 16 sounds takes
  its own recipe (a preset pushed hard, two crossed, or all new, a little past the usual), perc, hats and snares
  now and then cross with another family, and tune, decay, tone and morph target roll over most of their range.
  Kicks stay kicks. The notes stay; UNDO brings the old kit back. A tap on ENV still rolls one sound
  (now on release).
- **LFO on MORPH:** where the wave is at its low end, the morph is now 0. It jumped to the MORPH knob's value
  there (the knob up: a square on MORPH seemed to stay on).
- **Intro:** the new logo: a small raised FM after PLAYLOOP, the two lines under it spaced to its width. The
  grid no longer flashes on the downbeat. The version number stands small at the bottom, so you see which one runs. The finished logo now stands for a second before the
  steps come (any key still skips).
- **Sound browser (PRESETS):** the name keeps one size while you turn (it jumped from size to size to fit one
  line); above it the place in the list (K10), under it the family's 12 sounds with this one filled.
- **LFO knobs:** the target is now on KNOB 1 (it decides the most), then shape, rate, depth.
- **Header:** the page pips no longer run into the LFO and evolve marks.

## 2.0.1

- **Notes in:** a drum pad (Roland SPD, a drum module) on the MIDI IN jack, or a computer over USB, plays K S H P
  with velocity, and with REC on records the hits. Channel in SETUP: hold K and turn KNOB 4 (OFF, 1-16; default 10).
  General MIDI drum notes go to their track and sound (36 kick, 38 snare, 42 hat, toms on P ...), any other note
  to note mod 16. A Launchpad or grid on the USB port works as before.
- **No more clicks when turning:** a track's pan and level on the MIX page now glide (about 6 ms) instead of
  jumping. The echo time changes without a pop: a new time fades in, and the small moves of a followed clock
  go a sample at a time. The filter no longer clicks when a sweep or an LFO passes the middle, and an LFO on
  FUZZ glides too.
- **Echo, long times:** above 3/16 (at 120 BPM; the line has no room for the right-hand repeat) the echo
  repeats on both sides. That was about 5 dB louder than the ping-pong below it; now about the same.
- **Clock follow:** an outside clock whose first ticks came with the same time stamp no longer leaves the tempo
  stuck (PR #3 by zentreq, for Bluetooth; now for MIDI IN too).

## 2.0.0

- **LFO page:** press LFO twice, or pick LFO in the page map (after Random; the pages after it move one on).
  Five LFOs: one for all tracks and one per track (tap K S H P to pick, tap again for all tracks). Shape
  (sine, triangle, ramp, square, S+H, drift, per hit), rate (1/16 to 8 bars, on the tempo, also on an outside
  clock), target and depth. Targets: level, pitch, pan, delay, decay, tone, chance, and the punch-in effects
  (shown with their pictures). A track's own LFO works on that track only: the notes, REPEAT, ROLL and SKIP on
  its steps, FM, PITCH and MORPH on its notes. The LFO for all tracks also reaches the effects on the whole mix.
  Each row shows its wave and where the music is; a small wave in the top bar shows that an LFO is at work.
  Saved with the song; older versions load the song without them.
- **REPEAT and ROLL never go silent:** started where a track has no note, they hold on to its last note.
- **Humanize dice:** hold a track key (K S H P) and press ARP, on any page. Every note of that track gets a little
  of its own volume, pitch, delay and pan; the notes stay where they are. Press again right away for more (nudge,
  mix, wild): each press starts from the track as it was, and one undo brings it all back.

## 1.4.4

- **MIDI IN:** the tempo no longer drifts. A clock tick lost on the way put every step after it one tick late, for
  good, so PlayLoop slid away from the leader (often heard around pattern switches). Lost ticks are now counted from
  the gap, and the jack reports what it got every 8 bytes instead of only with its ring full, so a busy cable (notes
  and CCs next to the clock) no longer overwrites ticks.
- **MIDI IN:** a song loaded from the library while the clock runs stays in sync: it starts on the leader's next
  bar line (before, it started at once and slid away from the leader for seconds).

## 1.4.3

- **MIDI IN jack:** the clock no longer runs too fast (twice or more). The jack read old bytes again between
  receive events; it now reads only on an event, as Felucca does since its fix (fm1_uart.h by Leo Kuroshita).
- **Bluetooth build:** the FM-1 can be a BLE central and a peripheral (one link each), so a BLE-MIDI controller such as
  the Donner Starrypad Mini can connect (#1, by zentreq).

## 1.4.2

- **Sync:** OFF is first again: OFF, MIDI IN, PULSE, BT OUT, BT IN. The line under SYNC reads "Midi In, PO, Volca".

## 1.4.1

- **Sync:** the order is now OFF, MIDI IN, PULSE, BT OUT, BT IN. PHONES is gone: PULSE does what PHONES did (the
  Pocket Operator / Volca clock on the left channel, only while headphones are in). Saved PHONES settings load as PULSE.
- **Mirror page:** the YELLOW button is gone; the page shows the picture exactly as the FM-1 shows it, in its own colours.

## 1.4.0

- **Clock per track:** hold K, S, H or P on the Tracks page and turn the knob: x2 (1/32), x1 (1/16), /2 (1/8), /4 (1/4).
  The clock shows under each track's length and in the band. Tracks at 1/16 sound exactly as before; older firmware
  loads a 1/32 track as 1/16.
- **Launchpad and monome grid:** hold a track pad and tap a step to set the track's length.
- **Black keys:** K S H P and 1 2 3 4 only play their preview sound while the sequencer is stopped.
- **MIDI IN jack:** Setup > SYNC > MIDI IN follows a clock on the 3.5 mm MIDI IN jack as well as over USB
  (tested on the FM-1).

## 1.3.1

- **M key:** tap mutes and unmutes, hold solos. The old mute, solo, play cycle is gone.

## 1.3.0

- **Track mixer** on the MIX page: level, pan, drive and reverb send for each of K S H P, saved with the song.
  Hold a track key and the four knobs become that track's controls.
- The track tabs on MIX pulse with their hits.
- Power-on opens the song saved or loaded last; saving or loading in the library makes it the autosave.
- Song mode (on or off) is saved with the song.

## 1.2.1

- The sequence no longer starts by itself after the intro; it waits for Play.

## 1.2.0

- MIDI clock out over USB, and a clock in (Setup > SYNC), plus a Bluetooth build that links to another FM-1.
