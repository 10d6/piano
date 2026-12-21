#!/usr/bin/env python3
"""Measure the body's ring: what the recordings hold between the partials
from 0.1 s on.

After a strike the soundboard, case and room keep ringing: diffuse energy
between the strings' partials, a couple of dozen dB below the note, fading
over seconds. On high notes, whose partials are far apart, it is a large
part of the sound (the echo-like tail). For each sampled key, layer and mic,
this measures that energy in octave bands over time windows, removes the
recordings' own noise floor (hum, hiss), and fits each band with a level at
the strike and a decay.

    python3 -I tools/analyze_body.py <recordings dir> tools/salamander.json tools/salamander_body.json   # or iowa
"""
import json
import os
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).parent))
import analyze as A  # noqa: E402
import piano_source  # noqa: E402

BANDS = 31.25 * 2.0 ** np.arange(10)        # the same octave bands as the strike noise
WINDOWS = [(0.10, 0.20), (0.20, 0.35), (0.35, 0.6), (0.6, 1.0), (1.0, 1.5), (1.5, 2.2), (2.2, 3.0)]
N = 1 << 17


def partial_freqs(key):
    """Every component the partial model plays for a key: each partial at its measured frequency,
    and the components of the treble's clusters (analyze.py)."""
    fs = []
    for p in key["partials"]:
        fs.append(p["f"])
        for c in (p.get("cluster") or {}).get("cents", []):
            fs.append(p["f"] * 2 ** (c / 1200))
    return fs


def between(seg, sr, f0, B, freqs=None):
    """Variance per octave band of what lies between the partials (and away from mains hum),
    scaled up for the bins left out. freqs: the partials' own frequencies, where measured (else
    the stiff-string series from f0 and B)."""
    L = len(seg)
    # leave out each partial's main lobe and skirt; if that covers most of the gap between
    # partials (low notes, short windows), this window can't tell the body from the strings
    width = max(4.0 * sr / L, 0.04 * f0, 6.0)
    if 2 * width > 0.7 * f0:
        return np.full(len(BANDS), np.nan)
    sp = np.abs(np.fft.rfft(seg * np.hanning(L), N)) ** 2 / (0.1875 * L * L)
    f = np.fft.rfftfreq(N, 1 / sr)
    near = np.zeros_like(f, bool)
    k = 1
    while True:
        fk = k * f0 * np.sqrt(1 + B * k * k)
        if fk > sr / 2:
            break
        near |= np.abs(f - fk) < width
        k += 1
    for fk in freqs or []:
        near |= np.abs(f - fk) < width
    near |= (np.abs(f - A.HUM * np.round(f / A.HUM)) < 2.5) & (f < 1000)
    out = []
    for lo in BANDS:
        band = (f >= lo) & (f < 2 * lo)
        keep = band & ~near
        if keep.sum() < 3:
            out.append(np.nan)
            continue
        # the exclusions remove bins of a diffuse spectrum: scale back to the whole band
        out.append(sp[keep].sum() * band.sum() / keep.sum() * (N / L) ** -1)
    return np.array(out)


def loudness(key, layer, mic, lo=None):
    """A layer's partials' power, one mic (dB): all of them, or those in the octave band from lo."""
    ps = [p for p in key["partials"] if lo is None or lo <= p["f"] < 2 * lo]
    if not ps:
        return None
    return 10 * np.log10(sum(10 ** (p["levels"][layer][mic] / 10) for p in ps) + 1e-30)


def main():
    S = piano_source.open_source(sys.argv[1])
    A.use(S)
    model_path, out_path = sys.argv[2], sys.argv[3]
    model = json.load(open(model_path))
    sr = 48000
    # the recordings' own floor: the last 0.4 s of the quietest top notes (the two top keys)
    fl = []
    for k in sorted(model["keys"], key=lambda k: k["key"])[-2:]:   # C8 and A7 (the VCSL Steinway: A♭7, F♯7)
        for v in range(1, min(3, S.layers) + 1):
            x, _ = S.load(k["key"], v)
            for ch in range(2):
                fl.append(between(x[-int(0.4 * sr):, ch], sr, k["f0"], k["B"]))
    floor = np.nanmedian(np.array(fl), axis=0)
    print("floor (dB):", " ".join("%6.1f" % v for v in 10 * np.log10(floor)))

    tc = np.array([(a + b) / 2 for a, b in WINDOWS])
    result = {"bands": BANDS.tolist(), "floor": (10 * np.log10(floor)).tolist(), "keys": []}
    for key in model["keys"]:
        lv = np.full((S.layers, 2, len(BANDS), len(WINDOWS)), np.nan)
        for layer in range(S.layers):
            x, _ = S.load(key["key"], layer + 1)
            for ch in range(2):
                for w, (a, b) in enumerate(WINDOWS):
                    if int(b * sr) > len(x):
                        continue
                    p = between(x[int(a * sr):int(b * sr), ch], sr, key["f0"], key["B"], partial_freqs(key)) - floor
                    ok = np.isfinite(p) & (p > floor * 10 ** 0.6)   # at least 6 dB above the floor
                    lv[layer, ch, ok, w] = 10 * np.log10(p[ok])
        # decay per band from the louder layers, both mics: a common slope, an offset per series
        dec = []
        for b in range(len(BANDS)):
            series = [lv[l, c, b] for l in range(S.layers) if A.VIRTUAL[l] >= 7 for c in range(2)]
            xs, ys, gs = [], [], []
            for g, s in enumerate(series):
                ok = np.isfinite(s)
                if ok.sum() >= 3:
                    xs += list(tc[ok]); ys += list(s[ok]); gs += [g] * int(ok.sum())
            if len(set(gs)) < 2:
                dec.append(None)   # too few series for a decay: no ring kept in this band (below)
                continue
            G = sorted(set(gs))
            M = np.zeros((len(xs), len(G) + 1))
            for i, (t, g) in enumerate(zip(xs, gs)):
                M[i, 0] = t
                M[i, 1 + G.index(g)] = 1
            sol, *_ = np.linalg.lstsq(M, np.array(ys), rcond=None)
            dec.append(float(min(max(sol[0], -120.0), -3.0)))
        # level at the strike per layer, mic and band, along that decay
        lev = np.full((S.layers, 2, len(BANDS)), -150.0)
        for layer in range(S.layers):
            for c in range(2):
                for b in range(len(BANDS)):
                    s = lv[layer, c, b]
                    ok = np.isfinite(s)
                    # (without a decay of its own, a band's few late windows taken back to the strike
                    # along a default one came out up to +2 dB on the Iowa piano's D#7: left out)
                    if ok.sum() >= 2 and dec[b] is not None:
                        lev[layer, c, b] = float(np.mean(s[ok] - dec[b] * tc[ok]))
        dec = [-60.0 if v is None else v for v in dec]
        own = lev.copy()
        if S.layers < 16:
            # Few layers, the softest ~20 dB over a reverberant room's noise (the Iowa piano): what lies
            # between a soft note's partials is mostly the room, and its ring came out as loud as the
            # note itself on A4 and above it on C8. The soundboard answers in proportion to the strike,
            # so the softer layers take the loudest layer's ring, moved band by band by their partials'
            # level in that band: the felt brightens with the strike, so a soft note's top bands fall
            # far more than its total. Moved by the total, the Kawai's soft rings stood up to 30 dB
            # over their own at 1-4 kHz, where those can be measured (BODY_DEBUG=1 prints them),
            # heard as a rattle after the bass's notes; band by band they are within a few dB. A band
            # without partials takes the nearest band below that has them (below the fundamental, the
            # total).
            top = S.layers - 1
            for layer in range(top):
                for c in range(2):
                    total = loudness(key, layer, c) - loudness(key, top, c)
                    shift, last = np.full(len(BANDS), total), None
                    for b, lo in enumerate(BANDS):
                        a, t = loudness(key, layer, c, lo), loudness(key, top, c, lo)
                        if a is not None and t is not None:
                            last = a - t
                        if last is not None:
                            shift[b] = last
                    lev[layer, c] = np.where(lev[top, c] > -140, lev[top, c] + shift, -150.0)
        if os.environ.get("BODY_DEBUG"):   # each soft layer's ring against its own, where measurable
            for layer in range(S.layers - 1):
                d = np.where((own[layer] > -140) & (lev[layer] > -140), lev[layer] - own[layer], np.nan).mean(0)
                print(f"   layer {layer + 1} taken - own: " + " ".join("%5.0f" % v for v in d))
        result["keys"].append({"key": key["key"], "name": key["name"], "levels": lev.tolist(), "decay": dec})
        print(f"{key['name']:4s} loud L: " + " ".join("%6.0f" % v for v in lev[-1, 0]) +
              "  | decay " + " ".join("%5.0f" % v for v in dec), flush=True)
    Path(out_path).write_text(json.dumps(result))


if __name__ == "__main__":
    main()
