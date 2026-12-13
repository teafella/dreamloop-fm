#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Drive a PlayLoop FM over USB for tests, with the simulator's script words (host/sim.c).

  fm1_remote.py 'tap SEQ' 'shot out.png'        each argument one command
  fm1_remote.py -f script.txt                   a file of commands

  tap C [MS]      press and let go              down C / up C   hold, let go
  turn KNOB N     N clicks (SELECT ALGO PRESETS K1..K4)
  hit NOTE [VEL]  a drum note on the notes channel (10)
  shot FILE.png   the screen                    status          version, DSP load, second core
  backup FILE     the song in work              wait MS
Controls C: FX SCL ENV LFO EDIT GLO HOME SAVE ARP SEQ PLAY REC OCT- OCT+, K S H P S1..S4 MUTE CLEAR UNDO, w1..w16.
Buttons here do what they do on the panel: SAVE, CLEAR and the like change the unit's data.
Needs mido with python-rtmidi."""
import os
import struct
import sys
import time
import zlib

import mido

BTN = "FX SCL ENV LFO EDIT GLO HOME SAVE ARP SEQ PLAY REC OCT- OCT+".split()
KNOB = "SELECT ALGO PRESETS K1 K2 K3 K4".split()
BLACK = dict(zip("K S H P S1 S2 S3 S4 MUTE CLEAR UNDO".split(), (1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25)))
WHITE = (0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26)


def png(path, rgb, w, h):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))
    rows = b"".join(b"\0" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def unpack7(m):
    out, i = bytearray(), 0
    while i < len(m):
        top = m[i]
        i += 1
        for k in range(7):
            if i >= len(m):
                break
            out.append(m[i] | ((top >> k) & 1) << 7)
            i += 1
    return bytes(out)


class FM1:
    def __init__(self, name):
        self.inp, self.out = mido.open_input(name), mido.open_output(name)
        self.buttons = self.keys = 0
        self.sent = 0.0

    def send(self, data):
        self.out.send(mido.Message("sysex", data=[0x7D, 0x46] + data))

    def frames(self, kind, secs):
        """the replies F0 7D 'F' kind .. that come within secs"""
        end = time.time() + secs
        while time.time() < end:
            for m in self.inp.iter_pending():
                if m.type == "sysex" and m.data[:3] == (0x7D, 0x46, ord(kind)):
                    yield bytes(m.data[3:])
            time.sleep(0.002)

    def ask(self, kind, data, want=lambda r: True, tries=3, must=True):
        for n in range(tries):
            for _ in self.inp.iter_pending():
                pass
            self.send([ord(kind)] + data)
            for r in self.frames(kind, 0.5):
                if want(r):
                    if n:
                        print(f"(answered on try {n + 1})", file=sys.stderr)
                    return r
        if must:
            sys.exit("no answer from the FM-1 (is its firmware new enough for this command?)")
        print("(a turn's reply was lost: not sent again)", file=sys.stderr)

    def panel(self, knob=127, clicks=0):
        b, k = self.buttons, self.keys
        self.ask("B", [b & 127, b >> 7 & 127, b >> 14 & 127,
                       k & 127, k >> 7 & 127, k >> 14 & 127, k >> 21 & 127, knob, clicks + 64],
                 tries=3 if knob == 127 else 1,           # (a turn said again would turn twice: and while the
                 must=knob == 127)                        #  screen streams, its reply can find no room)
        self.sent = time.time()

    def hold(self, name, down):
        if name in BTN:
            attr, bit = "buttons", BTN.index(name)
        elif name in BLACK:
            attr, bit = "keys", BLACK[name]
        elif name[:1] == "w" and name[1:].isdigit() and 1 <= int(name[1:]) <= 16:
            attr, bit = "keys", WHITE[int(name[1:]) - 1]
        else:
            sys.exit(f"unknown control {name}")
        v = getattr(self, attr)
        setattr(self, attr, v | 1 << bit if down else v & ~(1 << bit))
        self.panel()

    def wait(self, ms):
        end = time.time() + ms / 1000
        while time.time() < end:
            if (self.buttons or self.keys) and time.time() - self.sent > 0.3:
                self.panel()                      # (held: said again before the FM-1 lets go)
            time.sleep(0.01)

    def shot(self, path):
        rgb, rows = bytearray(240 * 240 * 3), set()
        for _ in self.inp.iter_pending():
            pass
        self.send([ord("S"), 1])
        for d in self.frames("S", 3.0):
            if d[0] != 1:
                continue
            y, x = d[1] | d[2] << 7, d[3] | d[4] << 7
            for i in range(5, len(d) - 3, 4):
                c = d[i + 1] | d[i + 2] << 7 | d[i + 3] << 14
                px = bytes(((c >> 11 & 31) * 255 // 31, (c >> 5 & 63) * 255 // 63, (c & 31) * 255 // 31))
                for _ in range(d[i]):
                    if x < 240 and y < 240:
                        rgb[(y * 240 + x) * 3:(y * 240 + x) * 3 + 3] = px
                    x += 1
            rows.add(y)
            if len(rows) == 240:
                break
        if len(rows) < 240:
            sys.exit(f"screen: only {len(rows)} of 240 rows came")
        png(path, rgb, 240, 240)

    def status(self):
        return self.ask("L", [1])[1:].split(b"\0")[0].decode(errors="replace")

    def backup(self, path):
        h = self.ask("K", [7], lambda r: r[0] == 8)[1:]
        n, total = h[0] | h[1] << 7 | h[2] << 14, h[3] | h[4] << 7 | h[5] << 14
        data = bytearray()
        while len(data) < n:
            o = len(data)
            data += unpack7(self.ask("K", [9, o & 127, o >> 7 & 127, o >> 14 & 127], lambda r: r[0] == 10)[4:])
        data = bytes(data[:n])
        if sum(data) & 0x1FFFFF != total:
            sys.exit("backup: spoilt on the way")
        with open(path, "wb") as f:
            f.write(data)

    def run(self, line):
        w = line.split()
        if not w or w[0].startswith("#"):
            return
        cmd, a = w[0], w[1:]
        if cmd == "wait":
            self.wait(int(a[0]))
        elif cmd in ("down", "up"):
            self.hold(a[0], cmd == "down")
            self.wait(40)
        elif cmd == "tap":
            self.hold(a[0], True)
            self.wait(int(a[1]) if len(a) > 1 else 80)
            self.hold(a[0], False)
            self.wait(60)
        elif cmd == "turn":
            left = int(a[1])
            while left:                           # (one message: -64..63 clicks)
                step = max(-64, min(63, left))
                self.panel(KNOB.index(a[0]), step)
                left -= step
                self.wait(40)
        elif cmd == "hit":
            self.out.send(mido.Message("note_on", channel=9, note=int(a[0]), velocity=int(a[1]) if len(a) > 1 else 100))
        elif cmd == "shot":
            self.shot(a[0])
        elif cmd == "status":
            print(self.status(), flush=True)
        elif cmd == "backup":
            self.backup(a[0])
        else:
            sys.exit(f"unknown command {cmd}")


def main():
    args = sys.argv[1:]
    if not args or args[0] in ("-h", "--help"):
        sys.exit(__doc__)
    if args[0] == "-f":
        with open(args[1]) as f:
            args = f.read().splitlines()
    name = next((n for n in mido.get_input_names() if "DREAMLOOP" in n.upper() or "PLAYLOOP" in n.upper() or "FM-1" in n.upper()), None)
    if not name:
        sys.exit("no FM-1 found")
    fm = FM1(name)
    try:
        for line in args:
            fm.run(line)
    finally:
        if fm.buttons or fm.keys:                 # leave nothing pressed
            fm.buttons = fm.keys = 0
            fm.panel()
    done()


def done():
    """leave without closing the ports: on macOS, closing one while the FM-1 still sends can hang for good"""
    sys.stdout.flush()
    sys.stderr.flush()
    os._exit(0)


if __name__ == "__main__":
    main()
