#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Measure the audio load of a PlayLoop FM over USB.

  fm1_load.py 'tap PLAY' 'wait 3000' 'sample 45' 'tap PLAY'

Takes fm1_remote.py's commands and one more: sample SECONDS, which reads the load while it plays and prints the
average, the highest reading and the peak block (percent of the time there is; past 100 may crackle).
Needs mido with python-rtmidi."""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mido
import fm1_remote as R


def sample(fm, secs):
    avg, peak = [], 0
    end = time.time() + secs
    while time.time() < end:
        m = re.search(r"DSP (\d+) MAX (\d+)", fm.status())   # (both since the last asking)
        avg.append(int(m[1]))
        peak = max(peak, int(m[2]))
        fm.wait(400)
    return "DSP average %.1f, highest reading %d, MAX %d (%d readings)" % (sum(avg) / len(avg), max(avg), peak, len(avg))


def main():
    name = next(n for n in mido.get_input_names() if "DREAMLOOP" in n.upper() or "PLAYLOOP" in n.upper() or "FM-1" in n.upper())
    fm = R.FM1(name)
    for line in sys.argv[1:]:
        if line.startswith("sample "):
            print(sample(fm, float(line.split()[1])), flush=True)
        else:
            fm.run(line)
    R.done()


if __name__ == "__main__":
    main()
