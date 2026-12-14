#!/usr/bin/env python3
"""The preparations against a measured prepared piano: Kurt James Werner's recordings of the
CCRMA grand prepared for Cage's Sonatas and Interludes (CC BY 3.0), as instrument-research
measured them (data/prepared_piano_measurements: 43 prepared notes, D1-F7; 25 also with the
sustain pedal). The synth's renders go through the same analysis (prepared_piano.py's `analyse`),
so each number is measured the same way on both.

    python3 -I tools/measure/prepared.py [--render build/piano_render] [--research ../instrument-research]
           [--preset presets/measured-preparation.json] [--fits]

--fits: each of the 27 notes the research fitted (a bolt, mass M at a; or a wedge, stiffness k at a)
  rendered with that object alone (Bolt √(M/3), Wedge √(k/1000), Point a): how far each strong
  measured component is from the nearest rendered peak (level-weighted RMS cents, capped at 100,
  as the fit's cost), and the same for the fitted model's own (the research's RMS). Checks the
  solver and that the components it predicts sound.
--preset: every recorded note with the preset's key maps (the default: Measured Preparation):
  class, strongest and lowest strong component (f/f0), the key's own fundamental, t20 against the
  same key unprepared (the recording's against the Iowa Steinway's), and the pedal's late level
  (1-2 s, with the sustain pedal against without). Velocity 80 throughout.
"""
import argparse
import csv
import importlib.util
import json
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
import pandas as pd

sys.path.insert(0, str(Path(__file__).resolve().parent))
import common as M      # noqa: E402

ROOT = M.TOOLS.parent
VEL = 80
WORK = M.TMP / "prepared"


def load_research(research):
    spec = importlib.util.spec_from_file_location("prepared_piano", research / "tools" / "analysis" / "prepared_piano.py")
    pp = importlib.util.module_from_spec(spec)
    argv, sys.argv = sys.argv, ["prepared_piano.py"]
    spec.loader.exec_module(pp)
    sys.argv = argv
    return pp


def name_of(m):
    return f"{['C', 'C#', 'D', 'Eb', 'E', 'F', 'F#', 'G', 'Ab', 'A', 'Bb', 'B'][m % 12]}{m // 12 - 1}"


def render_note(tool, keys, params, midi, pedal, out, length=8.0):
    """One note, held for 6 s (as long as Werner's takes need for their decay), let go."""
    ev = ([{"t": 0, "cc": 64, "value": 127}] if pedal else []) + \
         [{"t": 0.1, "on": midi, "vel": VEL}, {"t": 6.1, "off": midi}]
    patch = {"synthkit": 1, "synth": "piano", "patchVersion": 2, "name": "measure",
             "params": {**params, "space.room": 0}, "custom": {"keys": keys}}
    js = out.with_suffix(".json")
    js.write_text(json.dumps({"patch": patch, "length": length, "events": ev}))
    subprocess.run([tool, str(js), "--out", str(out)], check=True, capture_output=True)
    # a floor, as the recordings have (the analysis compares peaks with the file's quiet end)
    import soundfile as sf
    y, sr = sf.read(out, always_2d=True)
    rng = np.random.default_rng(midi)
    sf.write(out, y + rng.standard_normal(y.shape) * 10 ** (-90 / 20), sr, subtype="FLOAT")


def analyse_set(pp, ref, tool, keys, params, notes, tag, pedal=False):
    d = WORK / tag
    d.mkdir(parents=True, exist_ok=True)
    jobs = []
    for m in notes:
        f = d / f"{name_of(m)}{'_sus' if pedal else ''}.wav"
        jobs.append((m, f))
    with ThreadPoolExecutor(os.cpu_count() or 2) as ex:
        list(ex.map(lambda j: render_note(tool, keys, params, j[0], pedal, j[1]), jobs))
    out = {}
    import soundfile as sf
    for m, f in jobs:
        if pedal:   # only its envelope (prepared_piano.py's main does the same with a _sus take)
            y, sr = sf.read(f, always_2d=True)
            e = pp.env_db(y.sum(1), sr)
            out[m] = (None, None, e, int(np.nonzero(e > e.max() - 30)[0][0]))
            continue
        try:
            row, peaks, (y, sr, e, on) = pp.analyse(str(f), ref)
        except IndexError:   # no peak at all: the note is gone within 20 ms (a knock)
            render_note(tool, keys, params, m, pedal, f)
            row, peaks, (y, sr, e, on) = pp.analyse(str(f), ref)
        out[m] = (row, peaks, e, on)
    return out


def klass(r):
    """the research report's classes"""
    sp = r["strongest_partial"]
    sp = "" if sp == "" or (isinstance(sp, float) and not np.isfinite(sp)) else int(sp)
    if sp == 1 and r["harmonic_frac"] >= 0.8:
        return "pitch kept"
    if sp not in ("", 1) and r["harmonic_frac"] >= 0.6:
        return "partial series"
    return "detuned or inharmonic"


def late_db(e, on, hop):
    a, b = on + int(1.0 / hop), on + int(2.0 / hop)
    return float(10 * np.log10(np.mean(10 ** (e[a:b] / 10))) - e.max())


def cents_rms(meas_f, meas_db, model_f):
    if len(model_f) == 0:
        return 100.0
    d = np.minimum(np.min(np.abs(1200 * np.log2(np.asarray(meas_f)[:, None] / np.asarray(model_f)[None, :])), axis=1), 100)
    w = 10 ** (np.asarray(meas_db) / 10)
    return float(np.sqrt(np.sum(w * d ** 2) / w.sum()))


def werner(research):
    d = research / "data" / "prepared_piano_measurements"
    notes = pd.read_csv(d / "werner_cage_notes.csv").set_index("midi")
    peaks = pd.read_csv(d / "werner_cage_peaks.csv")
    fits = pd.read_csv(d / "werner_cage_fits.csv").set_index("midi")
    return notes, peaks, fits


def fit_maps(fits):
    """each fitted note's better fit as key maps (one object per key)"""
    out = {}
    for m, r in fits.iterrows():
        point = float(np.clip(r.bolt_a if r.better == "bolt" else r.wedge_a, 0.02, 0.5))
        if r.better == "bolt":
            out[m] = {"point": point, "bolt": float(min(np.sqrt(r.bolt_M / 3), 2.0))}
        else:
            out[m] = {"point": point, "wedge": float(min(np.sqrt(r.wedge_k / 1000), 1.0))}
    return out


MAP_NEUTRAL = {"point": 0.13, "sustain": 1.0, "unison": 1.0, "damper": 1.0, "stiff": 1.0}


def maps_for(m, obj):
    keys = {"point": [0.13] * 88}
    for k, v in obj.items():
        keys.setdefault(k, [MAP_NEUTRAL.get(k, 0.0)] * 88)
        keys[k][m - 21] = v
    return keys


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--render", default=str(ROOT / "build" / "piano_render"))
    p.add_argument("--research", default=str(ROOT.parent / "instrument-research"))
    p.add_argument("--preset", default=str(ROOT / "presets" / "measured-preparation.json"))
    p.add_argument("--fits", action="store_true")
    a = p.parse_args()
    research = Path(a.research)
    pp = load_research(research)
    ref = pp.reference(str(research / "data" / "struck_string_measurements" / "piano_iowa"))
    notes, peaks, fits = werner(research)
    hop = pp.HOP

    if a.fits:
        print("The research's fits, rendered (velocity 80; one object per key; RMS cents of the strong measured\n"
              "components to the nearest rendered peak, and of the fitted model's own, as fitted):")
        print(f"{'note':5s} {'object':26s} {'render':>7s} {'model':>6s}   rendered strongest / lowest f/f0 (recorded)")
        rows = []
        fm = fit_maps(fits)
        for m, obj in fm.items():
            r = fits.loc[m]
            res = analyse_set(pp, ref, a.render, maps_for(m, obj), {}, [m], f"fit-{m}")[m]
            rp = pd.DataFrame(res[1])
            mp = peaks[(peaks.midi == m) & (peaks.level_db >= -30)]
            rf = rp.f_hz.values
            c = cents_rms(mp.f_hz.values, mp.level_db.values, rf)
            model = r.bolt_rms_cents if r.better == "bolt" else r.wedge_rms_cents
            desc = (f"bolt M {r.bolt_M:.2f} at {obj['point']:.2f}" if r.better == "bolt"
                    else f"wedge k {r.wedge_k:.0f} at {obj['point']:.2f}")
            w = notes.loc[m]
            rows.append((m, c, model))
            print(f"{name_of(m):5s} {desc:26s} {c:7.1f} {model:6.1f}   {res[0]['strongest_ratio']:.3f} / {res[0]['lowest_ratio']:.3f}"
                  f"   ({w.strongest_ratio:.3f} / {w.lowest_ratio:.3f})")
        c = np.array([r[1] for r in rows]), np.array([r[2] for r in rows])
        print(f"median: rendered {np.median(c[0]):.1f} cents, the model as fitted {np.median(c[1]):.1f}; "
              f"within 30 cents: {int((c[0] <= 30).sum())} rendered, {int((c[1] <= 30).sum())} fitted, of {len(rows)}\n")

    if not Path(a.preset).exists():
        return
    pre = json.load(open(a.preset))
    keys = pre.get("custom", {}).get("keys", {})
    params = pre.get("params", {})
    plain = analyse_set(pp, ref, a.render, {}, params, list(notes.index), "plain-preset")
    prep = analyse_set(pp, ref, a.render, keys, params, list(notes.index), "preset")
    sus_notes = [m for m in notes.index if np.isfinite(notes.loc[m].sus_late_db)]
    sus = analyse_set(pp, ref, a.render, keys, params, sus_notes, "preset", pedal=True)
    print(f"{pre['name']} against the recordings (synth / recording); t20 against the same key unprepared:")
    print(f"{'note':5s} {'class':22s} {'strongest':>15s} {'lowest':>15s} {'fund dB':>13s} {'t20 ratio':>13s} {'pedal late dB':>15s}")
    t20s, t20w, susS, susW, cls = [], [], [], [], 0
    for m in notes.index:
        w, r = notes.loc[m], prep[m][0]
        t0 = plain[m][0]["t20_s"]
        tr = r["t20_s"] / t0 if r["t20_s"] != "" and t0 not in ("", 0) else np.nan
        pclass, wclass = klass(r), klass(w)
        cls += pclass == wclass
        sd = ""
        if m in sus:
            ls = late_db(sus[m][2], sus[m][3], hop) - late_db(prep[m][2], prep[m][3], hop)
            susS.append(ls)
            susW.append(w.sus_late_db)
            sd = f"{ls:+6.1f} / {w.sus_late_db:+5.1f}"
        t20s.append(tr)
        t20w.append(w.t20_re_ref)
        fd = r["fund_db"]
        print(f"{name_of(m):5s} {pclass[:10]:>10s}/{wclass[:10]:10s} {r['strongest_ratio']:6.3f}/{w.strongest_ratio:6.3f}"
              f"  {r['lowest_ratio']:6.3f}/{w.lowest_ratio:6.3f}  {fd if fd != '' else '—':>5}/{w.fund_db if np.isfinite(w.fund_db) else '—':>5}"
              f"  {tr:5.2f}/{w.t20_re_ref:5.2f}  {sd:>15s}")
    t20s, t20w = np.array(t20s), np.array(t20w)
    lg = np.abs(np.log2(t20s / t20w))
    print(f"\nclass as recorded: {cls} of {len(notes)}; t20 ratio within a factor of 2 of the recording's: "
          f"{int((lg <= 1).sum())} of {len(notes)} (median factor {2 ** np.nanmedian(lg):.2f})")
    for lo, hi, nm in ((21, 60, "A0-B3"), (60, 72, "C4-B4"), (72, 84, "C5-B5"), (84, 109, "C6-C8")):
        k = [(lo <= m < hi) for m in notes.index]
        print(f"  {nm}: t20 ratio median {np.nanmedian(t20s[k]):.2f} (recorded {np.nanmedian(t20w[k]):.2f})")
    if susS:
        print(f"pedal, late level with/without: median {np.median(susS):+.1f} dB (recorded {np.median(susW):+.1f})")


if __name__ == "__main__":
    main()
