#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""InfeKt-FM1's factory patches -> WAVE presets for a personal build (app/hort_private/pl_infekt_presets.h).

InfeKt-FM1 (github.com/j0kerpack/InfeKt-FM1, GPL-3.0-only, J0KERPACK) ships two factory banks of 128 patches in its
installer (banks/*.syx). They are the work of Manuel Schleis (Vengeance Sound), Alan Marcero and Sete, distributed with
InfeKt-FM1 with their permission, NOT under the GPL: this script holds none of them, and what it writes goes to
app/hort_private/, which git ignores and the browser build leaves out (HORT_NO_PRIVATE). A personal build only.

What it does, per patch:
 1. keeps only the patches whose sound WAVE can make at all: one oscillator (wave, or the saw to square morph with a plain
    square), its sub, one filter in LP, BP or HP, no unison, osc 2, osc 3, noise, ring, FM or sync that carry the sound;
 2. renders the patch with InfeKt's own engine (its host build, firmware/cleaner `make build/engine`);
 3. maps what maps one to one (wave, morph, tune, sub, filter type) and lets host/infekt_fit.c find the envelope, filter and
    level values by rendering WAVE through DreamLoop's engine until the two spectrograms agree best;
 4. keeps those whose spectrogram is within --threshold dB (RMS over 1/3 octave bands and 2 s) of the original.
It prints each patch's fate. Usage:
    tools/infekt_presets.py --banks DIR_WITH_SYX --infekt PATH_TO_INFEKT_CLONE [--threshold 8] [--ids 7,170]
"""
import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# InfeKt's filter modes (LP HP BP BS MUTE ANALOG-2 BYPASS ANALOG-4) -> DreamLoop's X_FTYPE (0 off, 1 low, 2 band, 3 high, 15 notch).
# The two analog modes are low passes with another circuit.
E_FILT = {0: 1, 1: 3, 2: 2, 3: 15, 4: 0, 5: 1, 6: 0, 7: 1}
E_FILT2 = {0: 1, 1: 3, 2: 2, 3: 7}           # filter 2 (X_F2TYPE: low, band, high, bell, shelves, notch 7)


def load_banks(d):
    pats = []
    for f in sorted(Path(d).glob("*.syx")):
        data = f.read_bytes()
        for m in re.finditer(b"\xf0\x00\x20\x33", data):
            pats.append(data[m.start() + 9:m.start() + 9 + 256])
    return pats


def verdict(b):
    """None when WAVE can make the sound, else why not; and the mapped values"""
    P = lambda n: b[n]
    PB = lambda n: b[128 + n]
    shape, wave, pw = P(17), P(19), P(18)
    if shape == 0:
        if not (wave == 0 or 2 <= wave <= 63):
            return "osc 1 wave %d (the triangle, or past the tables)" % wave, None
        w, morph = wave, 0
    elif shape < 64:
        if wave != 0:
            return "osc 1 morph of wave %d to the saw" % wave, None
        w, morph = 0, shape * 127 // 64           # the sine to the saw: WAVE's next wave
    else:
        w, morph = 1, (shape - 64) * 127 // 63    # the saw to the square (a pulse of PW)
    for cond, why in ((P(37) > 8, "noise"), (P(38) > 8, "ring"), (PB(41), "osc 3"), (P(51) not in E_FILT, "filter 1 mode")):
        if cond:
            return why, None
    fm, sync = P(27) > 8, bool(P(28))
    if fm and sync:
        return "FM and sync together (one XMOD knob)", None
    semi1 = P(20) - 64
    tune = max(-24, min(24, semi1 + (P(93) - 64)))
    o2, o2shape, o2tune = 0, 85, 0
    if P(33) > 8 or fm or sync:                    # osc 2 heard, or what FM / sync need it for
        s2, w2 = P(22), P(24)
        if s2 == 0 and w2 == 0:
            o2shape = 0
        elif s2 == 0 and w2 == 1:
            o2shape = 42
        elif 0 < s2 < 64 and w2 == 0:
            o2shape = 85 * s2 // 64
        elif s2 >= 64:
            o2shape = 85 + (s2 - 64) * 42 // 63
        else:
            return "osc 2 wave %d" % w2, None
        o2tune = (P(25) - 64) - semi1
        if abs(o2tune) > 24:
            return "osc 2 %d semitones from osc 1" % o2tune, None
        o2 = P(33)
    name = re.sub(r"[^a-z0-9 ]", "", bytes(b[240:250]).decode("latin1").lower()).strip()
    # filter 2 follows filter 1 only in the serial routings (SER 4, SER 6); in the parallel and split ones it is left out and
    # the fit says what that costs. It is tried on and off: a low pass left open does nothing, so off may fit as well.
    f2 = E_FILT2.get(P(52), 0) if P(53) <= 1 else 0
    return None, dict(name=name, tune=tune, sub=P(34), wave=w, morph=morph, ftype=E_FILT[P(51)], f2=f2, o2=o2, o2shape=o2shape,
                      o2tune=o2tune, xmode=1 if fm else 2 if sync else 0, uni=1 if P(97) else 0, pwon=1 if (shape > 64 and pw) else 0)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--banks", required=True, help="a folder with InfeKt's factory .syx banks")
    ap.add_argument("--infekt", required=True, help="a clone of InfeKt-FM1 (for its engine)")
    ap.add_argument("--threshold", type=float, default=8.0, help="most dB apart that still counts as mapping well")
    ap.add_argument("--ids", help="only these patches (numbers from 0, bank A then B)")
    ap.add_argument("--out", default=str(ROOT / "app/hort_private/pl_infekt_presets.h"))
    a = ap.parse_args()
    pats = load_banks(a.banks)
    if len(pats) < 2:
        sys.exit("no patches in " + a.banks)
    cleaner = Path(a.infekt) / "firmware/cleaner"
    engine = cleaner / "build/engine"
    if not engine.exists():
        subprocess.run(["make", "-C", str(cleaner), "build/engine"], check=True, capture_output=True)
    if not (ROOT / "host/pl_plaits.o").exists():
        subprocess.run(["sh", str(ROOT / "host/build.sh")], check=True, capture_output=True)
    work = Path(tempfile.mkdtemp(prefix="infekt_presets_"))
    fit = work / "fit"
    srcs = [ROOT / "app" / s for s in ("pl_engine.c", "pl_hort.c", "pl_lxr.c", "pl_data.c")]
    subprocess.run(["cc", "-O2", "-std=gnu99", "-DHORT_NO_PRIVATE", "-I" + str(ROOT / "app"), str(ROOT / "host/infekt_fit.c"),
                    *map(str, srcs), str(ROOT / "host/pl_plaits.o"), "-lm", "-o", str(fit)], check=True)
    ids = [int(i) for i in a.ids.split(",")] if a.ids else range(len(pats))
    tasks, info, dropped = [], {}, {}
    for i in ids:
        why, m = verdict(pats[i])
        if why:
            dropped[i] = why
            continue
        (work / ("%d.bin" % i)).write_bytes(pats[i])
        subprocess.run([str(engine), str(work / ("%d.wav" % i)), "preset", str(work / ("%d.bin" % i)), "run", "4", "on", "60", "100",
                        "run", "375", "off", "60", "run", "375"], check=True, capture_output=True)
        info[i] = m
        for f2 in sorted({0, m["f2"]}):
            tasks.append("p%d_%d %s tune=%d sub=%d morph=%d wave=%d ftype=%d f2=%d o2=%d o2shape=%d o2tune=%d xmode=%d uni=%d pwon=%d" % (
                i, f2, work / ("%d.wav" % i), m["tune"], m["sub"], m["morph"], m["wave"], m["ftype"], f2, m["o2"], m["o2shape"],
                m["o2tune"], m["xmode"], m["uni"], m["pwon"]))
    out = subprocess.run([str(fit)], input="\n".join(tasks) + "\n", capture_output=True, text=True, check=True).stdout
    rows, used, best = [], set(), {}
    for ln in out.splitlines():
        t = ln.split()
        i, f2 = (int(a) for a in t[0][1:].split("_"))
        if i not in best or float(t[1]) < best[i][0]:
            best[i] = (float(t[1]), f2, [int(x) for x in t[2:]])
    for i in sorted(best):
        d, f2, v = best[i]
        m = info[i]
        k1, sub, atk, sus, rel, cut, res, env, e2dec, e2dep, f2cut, f2res, f2env, pw, o2, xmod, det, lev = v
        if d > a.threshold:
            dropped[i] = "%.1f dB from the original (limit %.1f)" % (d, a.threshold)
            continue
        if not 10 <= lev <= 390:             # the search ran into its level limits: the sound is not this voice's
            dropped[i] = "level %d%% (the fit ran out of room)" % lev
            continue
        name = (m["name"] or "infekt")[:11]
        while name in used:
            name = name[:9] + str(len(used) % 10)
        used.add(name)
        x = [atk, sus, rel, m["ftype"], cut, res, env & 255, 0, f2, f2cut if f2 else 0, f2res if f2 else 0, f2env & 255 if f2 else 0,
             e2dec * 0, e2dec, e2dep & 255, 2 if e2dep else 0]
        # WAVE's twelve knobs: TUNE DECAY WAVE MORPH PW O2 O2SHP SUB XMOD O2TUN DETUNE UNISON
        k = [m["tune"], k1, m["wave"], m["morph"], pw, o2, m["o2shape"], sub, -1 if m["xmode"] == 2 else xmod if m["xmode"] else 0,
             m["o2tune"], det, 127 if m["uni"] else 0]
        rows.append('    {"%s", {%s}, %d, {%s}},   /* patch %d, %.1f dB */' % (name, ", ".join(map(str, k)), lev, ", ".join(map(str, x)), i, d))
    for i in sorted(dropped):
        print("dropped %3d %-10s %s" % (i, bytes(pats[i][240:250]).decode("latin1"), dropped[i]))
    print("kept %d of %d" % (len(rows), len(pats)))
    outp = Path(a.out)
    outp.parent.mkdir(parents=True, exist_ok=True)
    outp.write_text("/* GENERATED by tools/infekt_presets.py from InfeKt-FM1's factory banks: a personal build only, never in git, the web\n"
                    " * build or a release. {name, WAVE's twelve knobs (TUNE DECAY WAVE MORPH PW O2 O2SHP SUB XMOD O2TUN DETUNE UNISON), level,\n"
                    " * the 16 filter and envelope bytes} */\n"
                    + "\n".join(rows) + "\n")
    print("wrote", outp)


if __name__ == "__main__":
    main()
