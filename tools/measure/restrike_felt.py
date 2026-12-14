#!/usr/bin/env python3
"""How much of a ringing string's vibration survives a new strike, measured on 10d6/piano-model.

Restrike keeps each old partial n's share 10^(−F sin²(nπx) / 20) (F = `kRestrikeFeltDb`, x the strike
point: docs/MODEL.md, Restrike). No recording here has a key struck while it rings; piano-model
strikes the moving string with its simulated hammer, so it measures F.

Per key: a loud strike (velocity 120), and a soft one (30) at N moments spread over a few periods
from 0.6 s on, so the two meet at every phase; the energy at partials 1-10 over 60-250 ms after the
second strike, both strikes against the soft one alone, over the loud one alone continuing: the
share kept, k² = E(both) − E(soft), mean over the moments (the cross terms average out) / E(loud).
Then F by least squares over partials 1-6 and the keys, x = 0.12.

    python3 -I tools/measure/restrike_felt.py --model <piano_model_render> [--keys 48,53,60,67,72] [--n 40]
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
from unacorda import peaks  # noqa: E402


def render(tool, events, length):
    js = Path(tempfile.mkdtemp()) / "s.json"
    js.write_text(json.dumps({"patch": "init", "length": length, "events": events}))
    wav = js.with_suffix(".wav")
    subprocess.run([tool, str(js), "--out", str(wav)], check=True, capture_output=True)
    return sf.read(wav, always_2d=True)


def energy(x, sr, fs, t0, t1):
    T = float(np.clip(4 / fs[0], 0.008, 0.06))
    return np.array([np.mean(10 ** (hetero(x, sr, f, T)[int(t0 / HOP):int(t1 / HOP)] / 10)) for f in fs])


def kept(tool, key, n):
    loud, sr = render(tool, [{"t": 0, "on": key, "vel": 120}], 1.3)
    fs = peaks(loud, sr, key)
    fs += [f * (k + 7) / 6 for k, f in enumerate([fs[-1]] * 4)]   # partials 7-10 by the 6th's spacing
    period = 1 / (440 * 2 ** ((key - 69) / 12))
    num, den = 0, 0
    for d in np.linspace(0.6, 0.6 + 3 * period + 0.05, n):
        both, _ = render(tool, [{"t": 0, "on": key, "vel": 120}, {"t": float(d), "on": key, "vel": 30}], d + 0.4)
        soft, _ = render(tool, [{"t": float(d), "on": key, "vel": 30}], d + 0.4)
        w = (d + 0.06, d + 0.25)
        num = num + energy(both, sr, fs, *w) - energy(soft, sr, fs, *w)
        den = den + energy(loud, sr, fs, *w)
    return 10 * np.log10(np.maximum(num / den, 1e-6))


def main():
    def extra(p):
        p.add_argument("--model", required=True)
        p.add_argument("--keys", default="48,53,60,67,72")
        p.add_argument("--n", type=int, default=40)
    a = M.args(__doc__.splitlines()[0], extra)
    keys = [int(k) for k in a.keys.split(",")]
    rows = []
    print("share of the old vibration kept by partial (dB), piano-model:")
    for key in keys:
        k = kept(a.model, key, a.n)
        rows.append(k[:6])
        print(f"  {key:3d}  " + " ".join(f"{n + 1}:{v:+5.1f}" for n, v in enumerate(k)))
    k = np.array(rows)
    s2 = np.sin(np.arange(1, 7) * np.pi * 0.12) ** 2
    med = np.median(k, 0)
    print("median, partials 1-6: " + " ".join(f"{v:+.1f}" for v in med))
    A = np.tile(s2, (len(rows), 1)).ravel()
    print(f"F (the felt's take at an antinode): {A @ -k.ravel() / (A @ A):.2f} dB by least squares, "
          f"{s2 @ -med / (s2 @ s2):.2f} from the medians")


if __name__ == "__main__":
    main()
