#!/usr/bin/env python3
"""Measure what rings on after the dampers land, from the Salamander's `harm*` samples.

The `harm*` files (harmL loud, harmS soft, harmV3, every minor third from A0 to D#6) are the
sfz's "release string resonances": each key's residual ring after its damper has landed, faded
in over its first ~100 ms, which the sampler plays under the note's own 1 s fade at key-up. They
are not the damper's fall itself: set against the notes at the sfz's own mix (harmL's −4 dB and
velocity tracking 94 %, the notes' 47 %, its `rt_decay` taking off what the string lost while
the key was held), each stands 22-36 dB below the note at key-up, whenever the key comes up
(0.5, 1 or 2 s), as KB §10.13's residual does on the measured grands (20-33 dB). So this gives,
per key:

  depth     where the residual starts, dB below the note at key-up (the sfz's mix; velocity 100,
            layer 13, partials 1-6 power-summed, the median over keys-up at 0.5, 1 and 2 s)
  ring      the residual's fall, dB/s: partials 1-6 power-summed (heterodyned at each partial,
            triangular window clamp(4/f0, 8 ms, 60 ms), 5 ms steps, both mics' power summed, as
            instrument-research's `tools/analysis/piano_release.py`, MIT), from its peak to 6 dB
            above the floor, fitted by two lines that meet: the first line's slope, from harmL
            (the loudest layer: 30-39 dB of it stand clear before the knee). Where the second
            line starts is set by each layer's noise floor (harmL's knee 25-39 dB, harmS's 12-30,
            harmV3's 5-29, its slope 7-20 dB/s), so it isn't kept: the residual has one rate.

The damper's own landing and fall aren't in these recordings. The landing (`delay_ms`) is the
grands' measured delay (KB §10.13, Steinway B and Kawai, VCSL release samples); the fall stays
`damperRate` in the engine, the same for every partial (KB §10.14: one rate per key, flat across
partials within ±20 % on all five pianos measured).

Per-key values are smoothed along the keyboard (a running median of three measured keys, then
straight lines between) and written for all 88 keys; above D#6, D#6's.

    python3 -I tools/analyze_dampers.py <Salamander dir> tools/salamander_dampers.json [--report]
"""
import json
import re
import sys
from pathlib import Path

import numpy as np
import soundfile as sf

HOP = 0.005
TOOLS = Path(__file__).resolve().parent
NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
FILE = re.compile(r"harm(L|S|V3)([A-G]#?)(\d)\.flac$")


def hetero(x, sr, f, T):
    """Power envelope at f, every HOP s: a triangular window of length T, both mics summed."""
    t = np.arange(len(x)) / sr
    ph = np.exp(-2j * np.pi * f * t)
    h, w = int(HOP * sr), max(2, int(T / 2 * sr))
    p = 0
    for ch in range(x.shape[1]):
        c = np.concatenate([[0], np.cumsum(x[:, ch] * ph)])
        m1 = (c[w:] - c[:-w]) / w
        c2 = np.concatenate([[0], np.cumsum(m1)])
        m2 = (c2[w:] - c2[:-w]) / w
        p = p + np.abs(m2[::h]) ** 2
    return 10 * np.log10(np.maximum(p, 1e-24))


def analyse(path, key):
    x, sr = sf.read(path, always_2d=True)
    f0 = key["f0"]
    T = float(np.clip(4.0 / f0, 0.008, 0.06))
    rows = []
    for p in key["partials"]:
        n, fn = p["n"], p["f"]
        if n > 12 or fn > 8000:
            break
        e = hetero(x, sr, fn, T)
        t = np.arange(len(e)) * HOP
        j0 = int(np.argmax(e[:int(0.15 / HOP)]))
        L0 = float(e[j0])
        ee, tt = e[j0:], t[j0:] - t[j0]
        floor = float(min(np.median(ee[-int(0.15 / HOP):]), np.percentile(ee, 5) + 3))
        if L0 - floor < 15:
            continue

        def first_below(lvl):
            k = np.nonzero(ee < lvl)[0]
            return int(k[0]) if len(k) else None
        i3 = first_below(L0 - 3)
        i23 = first_below(max(L0 - 23, floor + 6))
        if i3 is None or i23 is None or i23 - i3 < 2:
            continue
        fast = float(np.polyfit(tt[i3:i23 + 1], ee[i3:i23 + 1], 1)[0])
        k300 = i3 + int(0.3 / HOP)
        reached = bool(np.any(ee[:min(k300, len(ee))] < floor + 6))
        d300 = float(L0 - np.median(ee[k300 - 2:k300 + 3])) if k300 + 3 <= len(ee) and not reached else None
        kr = i3 + int(0.2 / HOP)
        okr = np.nonzero(ee[kr:] < floor + 6)[0]
        er = kr + (int(okr[0]) if len(okr) else len(ee) - kr)
        resid = float(np.polyfit(tt[kr:er], ee[kr:er], 1)[0]) if er - kr >= 10 else None
        rows.append(dict(n=n, L0=L0, snr=L0 - floor, delay_ms=tt[i3] * 1e3, fast=fast, depth300=d300,
                         reached=reached, resid=resid, free=p["s2"]))
    return rows


def hinge(x, sr, key):
    """Partials 1-6 power-summed, from their peak in the first 150 ms down to 6 dB above the floor,
    fitted by two lines that meet (a grid over the knee): (first slope, dB at the knee below the
    peak, second slope); slopes in dB/s, negative."""
    f0 = key["f0"]
    T = float(np.clip(4.0 / f0, 0.008, 0.06))
    p = sum(10 ** (hetero(x, sr, q["f"], T) / 10) for q in key["partials"][:6])
    e = 10 * np.log10(np.maximum(p, 1e-24))
    j = int(np.argmax(e[:int(0.15 / HOP)]))
    e = e[j:] - e[j]
    floor = float(min(np.median(e[-int(0.15 / HOP):]), np.percentile(e, 5) + 3))
    end = np.nonzero(e < floor + 6)[0]
    e = e[:int(end[0]) if len(end) else len(e)]
    t = np.arange(len(e)) * HOP
    best = None
    for k in range(int(0.08 / HOP), len(e) - int(0.15 / HOP), 2):
        A = np.stack([np.ones(len(t)), np.minimum(t, t[k]), np.maximum(t - t[k], 0)], 1)
        c, *_ = np.linalg.lstsq(A, e, rcond=None)
        err = float(np.sum((A @ c - e) ** 2))
        if best is None or err < best[0]:
            best = (err, c, t[k])
    if best is None:
        return None
    _, c, tk = best
    return float(c[1]), float(-(c[0] + c[1] * tk)), float(c[2])


def med(rows, k, nmax=6):
    v = [r[k] for r in rows if r["n"] <= nmax and r[k] is not None]
    return float(np.median(v)) if v else None


# The damper's landing after key-up on the measured grands (KB §10.13, the Steinway B's and the
# Kawai's medians per register, averaged): key (MIDI) at each register's middle, ms.
KB_DELAY = [(28, 33.0), (46, 26.5), (58, 21.5), (70, 17.5), (81, 10.5), (87, 9.0)]


def sfz_amp_db(vel, track):
    """sfz amplitude velocity tracking (curve (v/127)², `track` of it), dB."""
    return 20 * np.log10(1 - track * (1 - (vel / 127) ** 2))


def sfz_rt_decay(sal):
    """harmL's rt_decay per sample name, from the sfz (dB per second the key was held)."""
    rt, cur = {}, 0
    for line in open(sal / "Data" / "str_res.txt"):
        g = re.search(r"group_label=harmL.*rt_decay=(\d+)", line)
        if g:
            cur = int(g.group(1))
        r = re.search(r"sample=harmL(\S+)\.\$EXT", line)
        if r:
            rt[r.group(1)] = cur
    return rt


def depth_at_mix(sal, key, rt):
    """How far below the note (velocity 100: layer 13) harmL starts at the sfz's mix, partials
    1-6 power-summed, for keys let up after 0.5, 1 and 2 s: the median, dB."""
    f0 = key["f0"]
    T = float(np.clip(4.0 / f0, 0.008, 0.06))
    x, sr = sf.read(sal / "Samples" / f"harmL{key['name']}.flac", always_2d=True)
    y, _ = sf.read(sal / "Samples" / f"{key['name']}v13.flac", always_2d=True)
    off = -4 + sfz_amp_db(100, 0.94) - sfz_amp_db(100, 0.47)   # harmL's volume and tracking, the notes'
    h, n = [], {t: [] for t in (0.5, 1.0, 2.0)}
    for p in key["partials"][:6]:
        h.append(hetero(x, sr, p["f"], T)[:int(0.15 / HOP)].max())
        e = hetero(y, sr, p["f"], T)
        for t in n:
            j = int(t / HOP)
            n[t].append(e[j - 20:j + 20].mean())
    tot = lambda a: 10 * np.log10(np.sum(10 ** (np.array(a) / 10)))
    return float(np.median([tot(n[t]) - (tot(h) + off - rt[key["name"]] * t) for t in n]))


def smooth(points):
    """Running median of three along the measured keys, then straight lines to every key 21-108
    (held flat beyond the ends)."""
    ks = [k for k, _ in points]
    vs = [v for _, v in points]
    sm = [float(np.median(vs[max(0, i - 1):i + 2])) for i in range(len(vs))]
    return [round(float(np.interp(k, ks, sm)), 2) for k in range(21, 109)]


def main():
    sal, out = Path(sys.argv[1]), sys.argv[2]
    report = "--report" in sys.argv
    keys = {k["name"]: k for k in json.load(open(TOOLS / "salamander.json"))["keys"]}
    rt = sfz_rt_decay(sal)
    files = sorted((sal / "Samples").glob("harm*.flac"))
    per_key = {}
    for f in files:
        m = FILE.search(f.name)
        if not m:
            continue
        name = m.group(2) + m.group(3)
        if name not in keys:
            continue
        rows = analyse(f, keys[name])
        midi = keys[name]["key"]
        x, sr = sf.read(f, always_2d=True)
        hg = hinge(x, sr, keys[name])
        rec = dict(layer=m.group(1), partials=len(rows), fast=med(rows, "fast"), resid=med(rows, "resid"),
                   depth300=med(rows, "depth300"), free=med(rows, "free"),
                   ring1=hg[0] if hg else None, knee=hg[1] if hg else None, ring2=hg[2] if hg else None)
        per_key.setdefault(midi, []).append(rec)

    def keymed(recs, k):
        v = [r[k] for r in recs if r[k] is not None]
        return float(np.median(v)) if v else None
    summary = []
    for midi in sorted(per_key):
        recs = per_key[midi]
        name = NAMES[midi % 12] + str(midi // 12 - 1)
        summary.append(dict(key=midi, name=name, depth=round(depth_at_mix(sal, keys[name], rt), 2),
                            free=round(-keymed(recs, "free"), 2), layers=recs))
    for s in summary:
        s["ring"] = round(-next(r["ring1"] for r in s["layers"] if r["layer"] == "L"), 2)
    tables = dict(depth=smooth([(s["key"], s["depth"]) for s in summary]),
                  ring=smooth([(s["key"], s["ring"]) for s in summary]),
                  delay_ms=[round(float(np.interp(k, *zip(*KB_DELAY))), 2) for k in range(21, 109)])
    json.dump(dict(source="Salamander Grand Piano V3 harm* (CC BY 3.0, Alexander Holm) at the sfz's mix; "
                          "method: instrument-research tools/analysis/piano_release.py (MIT); "
                          "landing: instrument-research KB §10.13 (VCSL, CC0)",
                   tables=tables, keys=summary), open(out, "w"), indent=1)
    if report:
        print("key   depth dB  ring dB/s  free dB/s   (measured keys; partials 1-6; per layer: ring/knee/second slope)")
        for s in summary:
            lay = "  ".join(f"{r['layer']}:{-(r['ring1'] or 0):.0f}/{r['knee'] or 0:.0f}/{-(r['ring2'] or 0):.0f}" for r in s["layers"])
            print(f"{s['name']:4s} {s['depth']:9.1f} {s['ring']:10.1f} {s['free']:10.1f}   {lay}")


if __name__ == "__main__":
    main()
