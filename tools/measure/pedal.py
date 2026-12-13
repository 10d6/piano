#!/usr/bin/env python3
"""The sustain pedal's effect on a note's decay, against the VCSL Steinway B's (instrument-research
KB §10.11: the same keys and layers recorded with the pedal up and down; CC0).

Each key (every --step semitones) is rendered twice: held with the pedal up, and let go into a held
pedal (0.2 s after the strike). Both are measured with instrument-research's
`tools/analysis/piano_partials.py` (MIT), unmodified, partials 1-16, and compared per register as
the KB compares the recordings:

  aftersound   the two-stage fit's second slope, pedal down over up (as a duration: up / down). The
               VCSL Steinway's lasts 1.05-1.2x longer with the pedal in the bass, 1.7-2.1x from A3 up
  s20          the first 20 dB's duration, down over up (VCSL: 0.84-0.89 in the bass, ~1 above)
  two-stage    the share of partials that decay in two stages, up -> down (VCSL: 50-76 % -> 80-95 %)

The method is 10d6/piano-model's `tools/check_pedal.py` (the same owner's; MIT). The recordings
aren't this piano (a Steinway B, not the Salamander's Yamaha C5), so the ratios are the target,
not the levels. `--param K=V` renders with a setting (e.g. `string.resonance=12`).

    python3 -I tools/measure/pedal.py [--render …] [--research ../instrument-research] [--step 4]
"""
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
import pandas as pd
import soundfile as sf

sys.path.insert(0, str(Path(__file__).resolve().parent))
import common as M  # noqa: E402

NAMES = ["C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B"]
REGS = [(21, 44, "A0-G#2"), (45, 56, "A2-G#3"), (57, 80, "A3-G#5"), (81, 108, "A5-C8")]


def summary(df):
    out = {}
    for lo, hi, name in REGS:
        r = df[(df.midi >= lo) & (df.midi <= hi) & (df.n <= 16)]
        if not len(r):
            continue
        two = r[r.two_stage == 1]
        out[name] = dict(n=len(r), two=float((r.two_stage == 1).mean()),
                         s2=float(np.nanmedian(pd.to_numeric(two.s2, errors="coerce"))) if len(two) else np.nan,
                         s20=float(np.nanmedian(pd.to_numeric(r.s20, errors="coerce"))))
    return out


def main():
    def extra(p):
        p.add_argument("--research", default=str(M.REPO.parent / "instrument-research"))
        p.add_argument("--step", type=int, default=4)
        p.add_argument("--vel", type=int, default=64)
        p.add_argument("--dur", type=float, default=8.0)
        p.add_argument("--param", action="append", default=[])
    a = M.args(__doc__.splitlines()[0], extra)
    params = {"space.room": 0}
    for kv in a.param:
        k, v = kv.split("=", 1)
        params[k] = float(v)
    work = Path(tempfile.mkdtemp(prefix="piano_pedal_"))
    rng = np.random.default_rng(1)
    files = {"up": [], "down": []}
    for m in range(22, 105, a.step):
        for mode in ("up", "down"):
            ev = [{"t": 0, "cc": 64, "value": 127 if mode == "down" else 0}, {"t": 0.05, "on": m, "vel": a.vel}]
            if mode == "down":
                ev.append({"t": 0.25, "off": m})
            js, raw = work / f"{mode}{m}.json", work / f"{mode}{m}.wav"
            js.write_text(json.dumps({"patch": "init", "params": params, "length": a.dur, "events": ev}))
            subprocess.run([a.render, str(js), "--out", str(raw)], check=True, capture_output=True)
            x, sr = sf.read(raw, always_2d=True)
            x = x[int(0.05 * sr):]
            x = x + rng.standard_normal(x.shape) * 10 ** (-100 / 20)   # a floor, as the recordings have
            name = work / mode / f"Piano.mf.{NAMES[m % 12]}{m // 12 - 1}.wav"
            name.parent.mkdir(exist_ok=True)
            sf.write(name, x, sr, subtype="FLOAT")
            files[mode].append(str(name))
    research = Path(a.research)
    pp = research / "tools" / "analysis" / "piano_partials.py"
    res = {}
    for mode in ("up", "down"):
        prefix = str(work / mode / "model")
        subprocess.run([sys.executable, "-I", str(pp), f"--procs={os.cpu_count() or 1}", prefix] + files[mode],
                       check=True, capture_output=True)
        res[mode] = summary(pd.read_csv(prefix + "_partials.csv"))
    d = research / "data" / "struck_string_measurements"
    vu = summary(pd.read_csv(d / "piano_vcsl_steinway_b_partials.csv"))
    vd = summary(pd.read_csv(d / "piano_vcsl_steinway_b_pedal_partials.csv"))
    print("keys     aftersound down/up: VCSL / synth   s20 down/up: VCSL / synth   two-stage up -> down: VCSL / synth")
    for _, _, name in REGS:
        if name not in vu or name not in res["up"]:
            continue
        u, dn, s, t = vu[name], vd[name], res["up"][name], res["down"][name]
        print(f"{name:7s}  {u['s2'] / dn['s2']:10.2f} / {s['s2'] / t['s2']:5.2f}        "
              f"{dn['s20'] / u['s20']:8.2f} / {t['s20'] / s['s20']:5.2f}       "
              f"{u['two']:.2f} -> {dn['two']:.2f} / {s['two']:.2f} -> {t['two']:.2f}")
    print(f"(renders and fits in {work})")


if __name__ == "__main__":
    main()
