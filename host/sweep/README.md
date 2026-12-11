# Sound sweeps

`sh host/sweep/build.sh`, then from `build/sweep/`:

| Command | Does |
|---|---|
| `./render presets A.bin` | one note of every preset (about 260 MB) |
| `python3 ../../host/sweep/cmp.py A.bin B.bin` | what differs between two such renders: render before a change and after |
| `./render song BACKUP.bin 0 p1.raw` | pattern 1 of a song backup; compare with `cmp` |
| `./render types` / `f2` / `e2` | every filter type / filter 2 / envelope 2 destination on every preset: unheard, silent, broken |
| `./render live` | which engine and LXR knobs move a sounding note (the table in `app/pl_e2live.h`) |
| `./render audit` | knobs no LFO can reach |
| `./render plts`, `./render who BACKUP.bin` | Plaits' AUX and LPG; the engines presets and a song use |

A new sweep must load presets with `lab_list_params` (`lab_factory` leaves out the LXR kits), use `step_default()`,
and render each note from the same state (`note_from_clean`): the engine keeps noise and filter state between notes.
