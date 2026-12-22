#!/usr/bin/env python3
"""Does a note ever get quieter as it is struck harder? (No recordings needed.)

The other measurements render a piano's layers at their own velocities; this plays every key from
velocity 20 to 125 in steps of 3, most of them between two layers, and reports how far a note's level
(its first 0.3 s) falls under a softer one's. Healthy: nothing over 1.5 dB. The Steinway D's C6 fell
8.6 dB while it was right at every layer (docs/MODEL.md, The Steinway D).

    python3 -I tools/measure/sweep.py [--render build/piano_render] [--piano 5] [--keys 21-108] [--params mic.position=1]
"""
import argparse
import json
import subprocess
import tempfile
from multiprocessing import Pool

import numpy as np
import soundfile as sf

VELOCITIES = list(range(20, 128, 3))


def key_levels(job):
    render, params, key = job
    events, starts, t = [], [], 0.05
    for v in VELOCITIES:
        events += [{"t": t, "on": key, "vel": v}, {"t": t + 0.35, "off": key}]
        starts.append(t)
        t += 4.0 if key > 88 else 1.6        # no dampers above E6: longer to die away
    with tempfile.TemporaryDirectory() as d:
        json.dump({"params": {"space.room": 0, **params}, "length": t + 0.2, "events": events}, open(f"{d}/s.json", "w"))
        subprocess.run([render, f"{d}/s.json", "--out", f"{d}/s.wav"], check=True, capture_output=True)
        x, sr = sf.read(f"{d}/s.wav", always_2d=True)
    return key, np.array([10 * np.log10((x[int(a * sr):int((a + 0.3) * sr)] ** 2).sum(1).mean() + 1e-20) for a in starts])


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--render", default="build/piano_render")
    p.add_argument("--piano", type=int, default=0)
    p.add_argument("--keys", default="21-108")
    p.add_argument("--params", default="", help="other parameters, e.g. mic.position=1,mic.blend=50")
    a = p.parse_args()
    params = {"tone.piano": a.piano, **{k: float(v) for k, v in (x.split("=") for x in a.params.split(",") if x)}}
    lo, hi = (int(k) for k in a.keys.split("-"))
    with Pool(2) as pool:
        rows = pool.map(key_levels, [(a.render, params, k) for k in range(lo, hi + 1)], chunksize=1)
    bad = 0
    for key, lv in rows:
        fall = np.maximum.accumulate(lv) - lv
        if fall.max() > 1.5:
            bad += 1
            print(f"key {key}: {fall.max():.1f} dB under a softer strike at velocity {VELOCITIES[int(fall.argmax())]}")
    print(f"{bad} of {len(rows)} keys fall by over 1.5 dB")


if __name__ == "__main__":
    main()
