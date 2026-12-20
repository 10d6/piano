#!/usr/bin/env python3
"""After key-up: the strings' level against the Salamander's residual ring (`harm*`).

For each key with a `harm*` sample (every minor third, A0-D#6), a note at velocity 100 held for
1 s and let go (no pedal). The level is partials 1-6 power-summed (both mics; heterodyned at each
partial as tools/analyze_dampers.py does), in dB against the level at key-up. The recording's
side is harmL's own envelope from its peak on, placed `depth` dB under key-up (the sfz's mix,
tools/salamander_dampers.json). The damper's own fall isn't recorded (harm* starts after it
lands, faded in), so the two are lined up where the residual starts: the recording at its peak,
the synth where it first reaches `depth` below key-up (`fall`: how long the damper took, from
key-up). Then the level 0.1, 0.3, 0.6 and 1.0 s on.

Healthy: within ~3 dB, by register (single keys scatter more: the residual is a few partials
beating). "end" is a voice that has finished (below −96 dBFS), where the recording is near its own
floor too. `--old PATH` reports another build's fall (the build before measured dampers has no
residual: its strings fall on at the damper's rate).

    python3 -I tools/measure/dampers.py [--render …] [--sal …] [--old …]
"""
import json
import sys
from pathlib import Path

import numpy as np
import soundfile as sf

sys.path.insert(0, str(Path(__file__).resolve().parent))
import common as M  # noqa: E402
sys.path.insert(0, str(M.TOOLS))
from analyze_dampers import hetero, HOP  # noqa: E402

TIMES = [0.1, 0.3, 0.6, 1.0]
HELD = 1.0


def level(x, sr, key):
    T = float(np.clip(4.0 / key["f0"], 0.008, 0.06))
    p = sum(10 ** (hetero(x, sr, q["f"], T) / 10) for q in key["partials"][:6])
    return 10 * np.log10(np.maximum(p, 1e-24))


def synth(tool, key, depth):
    """(fall: s from key-up to `depth` below it, or None; levels TIMES after that, dB re key-up)"""
    y, sr = M.render(tool, [{"t": 0, "on": key["key"], "vel": 100}, {"t": HELD, "off": key["key"]}],
                     HELD + 2.5, {"play.velmap": 1})
    e = level(y, sr, key)
    up = int(HELD / HOP)
    e = e[up:] - float(np.mean(e[up - 4:up]))
    hit = np.nonzero(e[:int(1.0 / HOP)] <= -depth)[0]
    if not len(hit):
        return None, [None] * len(TIMES)
    j = int(hit[0])
    out = []
    for t in TIMES:
        i = j + int(t / HOP)
        v = float(np.mean(e[i - 2:i + 3]))
        out.append(v if v > -150 else None)
    return j * HOP, out


def target(sal, key, depth):
    x, sr = sf.read(sal / "Samples" / f"harmL{key['name']}.flac", always_2d=True)
    e = level(x, sr, key)
    j = int(np.argmax(e[:int(0.15 / HOP)]))
    return [float(np.mean(e[j + int(t / HOP) - 2:j + int(t / HOP) + 3]) - e[j] - depth)
            if j + int(t / HOP) + 3 <= len(e) else None for t in TIMES]


def main():
    a = M.args(__doc__.splitlines()[0], lambda p: p.add_argument("--old"))
    if M.SRC.name != "salamander":
        print("the Salamander's harm* recordings only (other pianos borrow its mechanical noises and dampers)")
        return
    keys = {k["name"]: k for k in json.load(open(M.TOOLS / "salamander.json"))["keys"]}
    dm = json.load(open(M.TOOLS / "salamander_dampers.json"))["keys"]
    f = lambda v: f"{v:6.1f}" if v is not None else "   end"
    print("dB against key-up, partials 1-6, from where the residual starts: recording (harmL at the sfz's mix) / synth")
    print("key   depth  fall (s)" + (" old" if a.old else "") + "".join(f"{'+%.1f s' % t:>17s}" for t in TIMES))
    regs = {}
    for d in dm:
        k = keys[d["name"]]
        r = target(a.sal, k, d["depth"])
        fall, s = synth(a.render, k, d["depth"])
        old = synth(a.old, k, d["depth"])[0] if a.old else None
        fs = f"{fall:5.2f}" if fall is not None else "  —  "
        os_ = (f" {old:5.2f}" if old is not None else "   —  ") if a.old else ""
        print(f"{d['name']:4s} {d['depth']:6.1f}  {fs}{os_}   " + "".join(f"  {f(r[i])} / {f(s[i])}" for i in range(len(TIMES))))
        reg = "A0-B2" if k["key"] < 48 else "C3-B4" if k["key"] < 72 else "C5-D#6"
        for i in range(len(TIMES)):
            if r[i] is not None and s[i] is not None:
                regs.setdefault(reg, {}).setdefault(i, []).append(s[i] - r[i])
    print("\nsynth − recording, median by register (keys with both)")
    for reg, by in regs.items():
        print(f"{reg:7s} " + "  ".join(f"+{TIMES[i]:.1f} s: {np.median(by[i]):+5.1f} ({len(by[i])})" if i in by else f"+{TIMES[i]:.1f} s: —"
                                      for i in range(len(TIMES))))


if __name__ == "__main__":
    main()
