#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""app/hort/presets.json (Hortator's factory banks, drum-v1.0.1) -> app/pl_hort_presets.h, entries of LAB_F.

The SAMPLE model's presets are left out; those of Hortator's ports of Plaits' drums play on Plaits' own
engines (pl_hort.c hort_upgrade does the same for saved sounds). PLAITS below adds presets for the 24 engines. An engine sound's 18 values: voice 4, Hortator's model number, its
eight knobs, four unused, drive, eq hz, eq db, level. Sorted by family and engine; run after editing the json."""
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# Hortator's dmodels.c enum order
MODELS = ("K808 K909 S808 S909 C808 C909 HATC HATO CYMB COWB TOM CONGA RIM CLAVE SMPL KBOOM KPUNC SSNAP SCRAK HMETL "
          "HNOIS MEMB FM ACID KTRX SDTRX XTTRX XCTRX CPTRX RSTRX CBTRX CHTRX OHTRX CYTRX MATRX CLTRX B2TRX BDEFM "
          "SDEFM XTEFM CPEFM RSEFM CBEFM HHEFM CYEFM").split()
FAMILY = {
    "K": "K808 K909 KBOOM KPUNC KTRX B2TRX BDEFM",
    "S": "S808 S909 C808 C909 SSNAP SCRAK SDTRX CPTRX SDEFM CPEFM RSTRX RSEFM RIM",
    "H": "HATC HATO CYMB HMETL HNOIS CHTRX OHTRX CYTRX MATRX HHEFM CYEFM",
    "P": "COWB TOM CONGA CLAVE MEMB FM XTTRX XCTRX CBTRX CLTRX XTEFM CBEFM",
    "T": "ACID",
}
# Plaits' engines are models 45.. (app/pl_plaits.cpp)
PLTS = ("VA WSHAPE FM GRAIN ADDTV WTABLE CHORD SPEECH SWARM NOISE PARTCL STRING MODAL BD SD HH VAVCF PDIST "
        "6OP-A 6OP-B 6OP-C TERRN STRMCH CHIP").split()
OLD_DRUMS = {"KBOOM": ("BD", 0), "KPUNC": ("BD", 127), "SSNAP": ("SD", 0), "SCRAK": ("SD", 127),
             "HMETL": ("HH", 0), "HNOIS": ("HH", 127)}
# family, name, engine, TUNE DECAY HARM TIMBR MORPH AUX LPG ENV
PLAITS = """
K pl808 BD 0 70 30 40 0 0 0 0
K pl909 BD 2 55 70 60 0 127 0 0
S plsnare SD 0 60 50 50 0 0 0 0
S plrimsn SD 7 35 90 70 0 127 0 0
H plhat HH 0 40 50 70 0 0 0 0
H plohat HH 0 90 50 60 0 0 0 0
H plnoise NOISE 12 35 50 90 30 0 110 0
H dust PARTCL 12 55 80 70 30 0 90 0
P marimba MODAL 0 55 40 40 0 0 0 0
P steelpan MODAL 7 70 70 70 0 0 0 0
P pluck STRING 0 60 40 60 0 0 0 0
P koto STRING 12 75 20 80 0 0 0 0
P fmblock FM 12 30 60 50 10 0 90 20
P woodpop WSHAPE 5 30 40 60 40 0 80 30
P grains GRAIN 0 50 60 70 50 0 64 20
P swarmhit SWARM 0 55 50 80 60 0 80 20
P chiparp CHIP 12 40 30 50 64 0 90 0
T sawpair VA -12 60 15 90 64 0 64 20
T squelchy VAVCF -12 55 50 50 40 0 40 40
T organ ADDTV 0 70 20 50 10 0 100 0
T wavepad WTABLE -12 90 40 40 60 0 64 0
T chords CHORD 0 80 40 60 40 0 80 0
T vowels SPEECH 0 70 20 60 50 0 100 0
T phasebass PDIST -12 55 30 70 40 0 50 30
T dxpiano 6OP-A 0 70 10 64 64 0 0 0
T dxbell 6OP-B 12 90 60 64 64 0 0 0
T dxbass 6OP-C -12 55 20 70 64 0 0 0
T terrain TERRN -12 65 40 60 40 0 60 20
T strings STRMCH 0 100 30 60 40 0 100 0
"""

# WAVE (app/hort/dm_wtab.c, model 69, after Plaits' 24): the tonal tracks' wavetable voice. Waves: 0 sine, 1 saw, 2..63 the
# designed ones, 64 square. family, name, TUNE DECAY WAVE MORPH PW O2 O2SHAPE SUB (XMOD, O2 TUNE, DETUNE, UNISON: their defaults)
WAVE = """
T wavesaw 0 127 1 0 64 0 85 0
T wavesquare 0 127 64 0 64 0 85 0
T wavesub -12 127 1 0 64 0 85 70
T wavemorph 0 127 1 64 64 0 85 0
T wavepulse 0 127 1 127 24 0 85 0
T wavepluck 0 60 1 30 64 0 85 20
T wavepadsl 0 127 20 40 64 0 85 0
"""
WAVE_MODEL = 45 + len(PLTS)

# the level of a family's presets: Hortator's own balance, brought up to the drums' here
LEVEL = {"K": 1, "S": 1.25, "H": 1.5, "P": 0.9, "T": 0.7}
TAKEN = {"tick", "crash", "ride", "conga", "clave", "cowbell", "bongo", "blip"}   # LAB_F's own names


def main():
    banks = json.loads((ROOT / "app/hort/presets.json").read_text())
    fam_of = {m: f for f, ms in FAMILY.items() for m in ms.split()}
    out, seen = [], set(TAKEN)
    for bank in banks:
        for p in bank["presets"]:
            if p["model"] == "SMPL":
                continue
            name, k, fam = p["name"].lower(), p["k"], "KSHPT".index(fam_of[p["model"]])
            if name in seen:
                name += " 2"
            assert name not in seen and len(name) <= 11, name
            seen.add(name)
            if p["model"] in OLD_DRUMS:
                engine, aux = OLD_DRUMS[p["model"]]
                mi, k = 45 + PLTS.index(engine), [k[0], k[1], k[2], k[3], 0, aux, 0, 0]
            else:
                mi = MODELS.index(p["model"])
            out.append((fam, mi, len(out), name, k))
    for line in PLAITS.split("\n"):
        if line:
            f, name, engine, *k = line.split()
            assert name not in seen and len(name) <= 11, name
            seen.add(name)
            out.append(("KSHPT".index(f), 45 + PLTS.index(engine), len(out), name, [int(x) for x in k]))
    for line in WAVE.split("\n"):
        if line:
            f, name, *k = line.split()
            assert name not in seen and len(name) <= 11, name
            seen.add(name)
            out.append(("KSHPT".index(f), WAVE_MODEL, len(out), name, [int(x) for x in k]))
    out.sort()
    lines = ["/* SPDX-License-Identifier: GPL-3.0-only */",
             "/* GENERATED by tools/gen_hort_presets.py from app/hort/presets.json (Hortator, DEADACTIVE): do not edit. */"]
    for fam, mi, _, name, k in out:
        values = [4, mi, *k, 0, 0, 0, 0, 0, 0, 0, 1 if mi >= 45 else LEVEL["KSHPT"[fam]]]
        label = "WAVE" if mi == WAVE_MODEL else "Plaits " + PLTS[mi - 45] if mi >= 45 else MODELS[mi]
        assert not any(values[10:17])
        lines.append("    {\"%s\", '%s', %d, {%s}, %d},   /* %s */" % (name, "KSHPT"[fam], mi, ", ".join(map(str, values[2:10])), round(values[17] * 100), label))
    (ROOT / "app/pl_hort_presets.h").write_text("\n".join(lines) + "\n")
    print(f"{len(out)} presets")


if __name__ == "__main__":
    main()
