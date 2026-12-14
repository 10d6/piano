#!/usr/bin/env python3
"""Build the preset *Measured Preparation* from Kurt James Werner's recordings of the CCRMA grand
prepared for Cage's Sonatas and Interludes (CC BY 3.0), as instrument-research measured them
(data/prepared_piano_measurements). Every one of the 43 recorded notes gets, in the key maps:

- the object the research fitted, where it did (27 notes: a bolt, Bolt = √(M / 3), or a wedge,
  Wedge = √(k / 1000), at Point a);
- elsewhere, where the recording's lowest strong component is under the key's pitch, a bolt at a
  quarter of the string whose mass puts the fundamental there (cot(ka) + cot(k(1 − a)) = M·k at
  k = π·ratio); a note that keeps its pitch gets no object, only the damping below;
- Free: the strings the object leaves alone (Cage's objects go between two strings of three, or
  one of two), where the recording keeps the key's own fundamental (within 20 dB of the strongest
  component) and the object moves it away: 1/3 on three-string keys, 1/2 on two, times the
  fundamental's level against the strongest component (a judgment: 0 dB keeps the whole share);
- the decay: the note's t20 against the same key unprepared made the recording's (against the
  Iowa Steinway's), by Mute at the same Point (shorter) or Sustain (longer), solved by rendering.

    python3 -I tools/make_werner_preset.py [--render build/piano_render] [--research ../instrument-research]

Rebuild after anything that changes how a preparation sounds; then rebuild the synth (presets are
embedded) and run tools/measure/prepared.py.
"""
import argparse
import json
import os
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
import soundfile as sf

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools" / "measure"))
import prepared as PR   # noqa: E402

BICHORD, TRICHORD = 30, 41   # piano-model's layout, as the soft pedal (two strings from F#1, three from F2)


def bolt_for(ratio, a=0.25):
    """the mass ratio whose fundamental is `ratio` × the bare string's, with the bolt at a"""
    k = np.pi * ratio
    return float((1 / np.tan(k * a) + 1 / np.tan(k * (1 - a))) / k)


def t20(tool, pp, keys, m, tag):
    out = PR.WORK / "build" / f"{tag}.wav"
    out.parent.mkdir(parents=True, exist_ok=True)
    PR.render_note(tool, keys, {}, m, False, out)
    y, sr = sf.read(out, always_2d=True)
    e = pp.env_db(y.sum(1), sr)
    t = pp.times(e)[1][0]
    return float(t) if t != "" else 8.0


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--render", default=str(ROOT / "build" / "piano_render"))
    p.add_argument("--research", default=str(ROOT.parent / "instrument-research"))
    a = p.parse_args()
    research = Path(a.research)
    pp = PR.load_research(research)
    notes, _, fits = PR.werner(research)
    fm = PR.fit_maps(fits)

    objs = {}
    for m, w in notes.iterrows():
        if m in fm:
            o = dict(fm[m])
            moved = abs(1200 * np.log2(first_ratio(o))) > 30
        elif w.lowest_ratio < 0.97:
            o = {"point": 0.25, "bolt": float(min(np.sqrt(max(bolt_for(w.lowest_ratio), 0) / 3), 2.0))}
            moved = True
        else:
            o, moved = {}, False
        if moved and np.isfinite(w.fund_db) and w.fund_db >= -20 and m >= BICHORD:
            # one string of three (two), less where the recording's fundamental is weaker than
            # its strongest component: the free string's share of the strike by its level
            share = 0.5 if m < TRICHORD else 1 / 3
            o["free"] = round(share * 10 ** (min(float(w.fund_db), 0.0) / 20), 4)
        objs[m] = o

    def solve(m):
        o, target = objs[m], float(notes.loc[m].t20_re_ref)
        base = t20(a.render, pp, {}, m, f"plain-{m}")

        def ratio(u):
            q = dict(o)
            if u > 0:
                q["mute"] = u
                q.setdefault("point", 0.13)
            elif u < 0:
                q["sustain"] = 4 ** (-u)
            return t20(a.render, pp, PR.maps_for(m, q), m, f"n{m}") / base, q

        lo, hi = -1.0, 1.0
        r_lo, q_lo = ratio(lo)
        r_hi, q_hi = ratio(hi)
        if target >= r_lo:
            return m, q_lo, r_lo, target
        if target <= r_hi:
            return m, q_hi, r_hi, target
        # t20 isn't quite monotonic in the amount (a broadband time: the strike's knock and the
        # partials take turns setting it), so keep the closest of every trial
        tried = [(r_lo, q_lo), (r_hi, q_hi)]
        for _ in range(9):
            mid = 0.5 * (lo + hi)
            r, q = ratio(mid)
            tried.append((r, q))
            if r > target:
                lo = mid
            else:
                hi = mid
        r, q = min(tried, key=lambda t: abs(np.log(t[0] / target)))
        return m, q, r, target

    # one key at a time per thread (each thread its own file names)
    with ThreadPoolExecutor(os.cpu_count() or 2) as ex:
        res = list(ex.map(solve, list(notes.index)))
    maps = {"point": [0.13] * 88}
    neutral = {"mute": 0.0, "bolt": 0.0, "wedge": 0.0, "free": 0.0, "sustain": 1.0}
    for m, q, r, target in res:
        for k, v in q.items():
            maps.setdefault(k, [neutral.get(k, 0.13)] * 88)
            maps[k][m - 21] = round(float(v), 4)
        print(f"{PR.name_of(m):5s} {json.dumps(q):80s} t20 ratio {r:5.2f} (recorded {target:5.2f})")
    preset = {"synthkit": 1, "synth": "piano", "patchVersion": 2, "name": "Measured Preparation",
              "params": {"space.room": 14}, "custom": {"keys": maps}}
    out = ROOT / "presets" / "measured-preparation.json"
    out.write_text(json.dumps(preset) + "\n")
    print(f"wrote {out}")


def first_ratio(o):
    """the fundamental's share of its frequency under the object (the lowest root)"""
    x = o.get("point", 0.13)
    mu = 3 * o.get("bolt", 0) ** 2
    kap = 1000 * o.get("wedge", 0) ** 2
    F = lambda k: 1 / np.tan(k * x) + 1 / np.tan(k * (1 - x)) - mu * k + kap / k
    lo, hi = 1e-9, np.pi / max(x, 1 - x)
    for _ in range(60):
        mid = 0.5 * (lo + hi)
        lo, hi = (mid, hi) if F(mid) > 0 else (lo, mid)
    return 0.5 * (lo + hi) / np.pi


if __name__ == "__main__":
    main()
