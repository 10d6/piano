#!/usr/bin/env python3
"""The soft pedal's unison part (one string of each unison missed) against 10d6/piano-model.

No recording here has the soft pedal down, so the sizes of the una corda's unison part were a
judgment. 10d6/piano-model simulates it: its hammer misses one string of each two- and three-string
unison, and that string rings only through the bridge (Weinreich). Its absolute sound isn't this
piano's, but how a note changes when one string is missed is the physics, so the ratio, soft pedal
down against up, is the target here.

Per key, a note at velocity 80 with CC67 at 127 and at 0, partials 1-6 power-summed (heterodyned at
each partial's peak, both mics), the ratio down/up in dB over windows from the strike to 7.5 s;
medians over the three-string keys (F2-E6) and the two-string keys (F#1-E2), the string layout being
piano-model's (a Steinway B's; the Salamander's Yamaha C5's isn't recorded). Single-string keys
(A0-F1) have nothing to miss.

The engine's felt (the other half of the soft pedal: Hardness down over the whole travel) isn't in
piano-model, so compare a build without it: `-DUNA_FELT=0.f` (cmake -DCMAKE_CXX_FLAGS=...).

    python3 -I tools/measure/unacorda.py --render <a -DUNA_FELT=0.f build> --model <piano_model_render>
"""
import json
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
import soundfile as sf

sys.path.insert(0, str(Path(__file__).resolve().parent))
import common as M  # noqa: E402
sys.path.insert(0, str(M.TOOLS))
from analyze_dampers import hetero, HOP  # noqa: E402

WINDOWS = [(0.02, 0.08), (0.1, 0.3), (0.3, 0.7), (0.7, 1.5), (1.5, 3.0), (3.0, 5.0), (5.0, 7.5)]
TRI = [41, 43, 45, 48, 50, 53, 57, 60, 64, 67, 72, 76]
BI = [31, 34, 36, 38, 40]


def render(tool, key, soft, piano):
    ev = [{"t": 0, "cc": 67, "value": 127 if soft else 0}, {"t": 0.05, "on": key, "vel": 80}]
    js = Path(tempfile.mkdtemp()) / "s.json"
    js.write_text(json.dumps({"patch": "init", "params": {"space.room": 0} if piano else {},
                              "length": 8.0, "events": ev}))
    wav = js.with_suffix(".wav")
    subprocess.run([tool, str(js), "--out", str(wav)], check=True, capture_output=True)
    x, sr = sf.read(wav, always_2d=True)
    return x[int(0.05 * sr):], sr


def peaks(x, sr, key):
    """Partials 1-6: each the strongest peak within ±3 % of the stiff-string guess, 0.1-1.1 s."""
    seg = x[int(0.1 * sr):int(1.1 * sr)].sum(1)
    N = 1 << 18
    S = np.abs(np.fft.rfft(seg * np.hanning(len(seg)), N))
    fr = np.fft.rfftfreq(N, 1 / sr)
    f0 = 440 * 2 ** ((key - 69) / 12)
    B = 1.2e-4 if key <= 48 else 4e-4 * 2 ** ((key - 60) / 12 * 1.5)
    out = []
    for n in range(1, 7):
        g = n * f0 * np.sqrt(1 + B * n * n)
        m = (fr > g * 0.97) & (fr < g * 1.03)
        out.append(float(fr[m][np.argmax(S[m])]))
    return out


def ratio(tool, key, piano):
    a, sr = render(tool, key, False, piano)
    b, _ = render(tool, key, True, piano)
    fs = peaks(a, sr, key)
    T = float(np.clip(4 / fs[0], 0.008, 0.06))
    pw = lambda x: sum(10 ** (hetero(x, sr, f, T) / 10) for f in fs)
    pa, pb = pw(a), pw(b)
    return [float(10 * np.log10(pb[int(t0 / HOP):int(t1 / HOP)].mean() / pa[int(t0 / HOP):int(t1 / HOP)].mean()))
            for t0, t1 in WINDOWS]


def main():
    a = M.args(__doc__.splitlines()[0], lambda p: p.add_argument("--model", required=True))
    head = "".join(f"{f'{t0:g}-{t1:g} s':>10s}" for t0, t1 in WINDOWS)
    print("soft pedal down against up, partials 1-6, dB: piano-model / piano")
    print(f"{'':16s}{head}")
    for name, keys in (("three strings", TRI), ("two strings", BI)):
        m = np.array([ratio(a.model, k, False) for k in keys])
        p = np.array([ratio(a.render, k, True) for k in keys])
        print(f"{name + ', model':16s}" + "".join(f"{v:+10.1f}" for v in np.median(m, 0)))
        print(f"{name + ', piano':16s}" + "".join(f"{v:+10.1f}" for v in np.median(p, 0)))
        print(f"{'  difference':16s}" + "".join(f"{v:+10.1f}" for v in np.median(p - m, 0)))


if __name__ == "__main__":
    main()
