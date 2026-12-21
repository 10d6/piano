#!/usr/bin/env python3
"""Measure a piano's key release from its release recordings (VCSL's `Releases/`: the Kawai's): the
key-and-damper noise, and what the dampers do to the strings. The Salamander has no such files (its
noises come from rel1…rel88, `analyze_mech.py`, and its dampers from harm*, `analyze_dampers.py`).

A VCSL release file starts as the key comes up, the string still ringing at the level it had when
held (L0), on the same recording chain as the notes: so the noise's level against the notes and the
dampers' depth below the note at key-up are both measured directly, not set from a sampler's mix.
instrument-research's audit (`piano_vcsl_<set>_release_notes.csv`) gives each file's key (VCSL's
names have slips) and pitch. Per file:

  noise     the key and damper: every partial notched out (±max(3 %, 8 Hz), from the audit's f0
            and the nearest measured key's B, each partial moved to its peak), per octave band and
            mic, the recording's floor (0.4-0.65 s, where it has one) taken off. Its envelope is the
            notched power every 10 ms (43 ms frames, notches at least 3 bins wide) in the bands that
            stand clear of the partials; its band levels, as analyze_mech.py's, the power a noise
            with that envelope needs to carry each band's energy over the first 0.4 s. A band the
            notches leave under a quarter of (the bass's upper bands) takes the nearest measured
            key's, as do keys without a file. Levels are normalised to a velocity-1.0 strike with the
            engine's release tracking (kReleaseVelTrack · 40 log10 v, v the layer's middle velocity)
            and moved by the piano's levelDb and back by kReleaseDb (−37), so the engine, which adds
            those, plays the recording's own level against its notes (where the source normalised
            its notes but not its releases, the VCSL Steinway's, by RELEASE_DB too).
  dampers   the engine's damper fitted to partials 1-6 power-summed (heterodyned as
            analyze_dampers.py), from key-up (their peak in the first 150 ms) to 6 dB over the floor:
            the level held until the landing (`delay_ms`), a fall (`fall`, dB/s) to `depth` dB under
            key-up, then the residual ring (`ring`, dB/s). The landing and fall for the softest and the
            loudest layer with releases (in the bass they depend on the strike), the depth and ring a
            median over the layers; smoothed along the keyboard (a running median of five keys) for
            all 88.

The pedal isn't recorded: its tables are copied from the Salamander's (`tools/salamander_mech.json`).

    python3 -I tools/analyze_releases.py <recordings dir> tools/kawai.json tools/kawai_mech.json tools/kawai_dampers.json [--report]
"""
import csv
import json
import sys
from fractions import Fraction
from pathlib import Path

import numpy as np
import soundfile as sf
from scipy.signal import resample_poly

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
import analyze_dampers as AD  # noqa: E402
import analyze_mech as AM  # noqa: E402
import piano_source  # noqa: E402

SR = 48000
BANDS = AM.BANDS
HOP = 480                     # 10 ms, as analyze_mech.py
N = 2048                      # 43 ms frames for the envelope
RELEASE_DB = -37.0            # the engine's kReleaseDb
VEL_TRACK = 0.82              # the engine's kReleaseVelTrack


def load(path):
    x, sr = sf.read(path, dtype="float64", always_2d=True)
    r = Fraction(SR, sr)
    return resample_poly(x, r.numerator, r.denominator, axis=0) if sr != SR else x


def partials(x, f0, B):
    """The partials' frequencies up to 20 kHz, each moved to its peak (±1.5 %) in the first 0.15 s."""
    seg = x[:int(0.15 * SR)].mean(1)
    S = np.abs(np.fft.rfft(seg * np.hanning(len(seg)), 8 * len(seg)))
    fr = np.fft.rfftfreq(8 * len(seg), 1 / SR)
    out = []
    for n in range(1, 400):
        f = f0 * n * np.sqrt((1 + B * n * n) / (1 + B))
        if f > 20000:
            break
        sel = np.abs(fr - f) < 0.015 * f
        out.append(float(fr[sel][np.argmax(S[sel])]) if sel.any() else f)
    return out


def keep_mask(fr, freqs, min_hz):
    keep = np.ones(len(fr), bool)
    for f in freqs:
        keep &= np.abs(fr - f) > max(0.03 * f, min_hz)
    return keep


def notched_var(seg, freqs):
    """Band variance per mic between the partials ([mics, bands]; NaN where under a quarter of the
    band's bins are left), from one spectrum of the segment."""
    fr = np.fft.rfftfreq(len(seg), 1 / SR)
    keep = keep_mask(fr, freqs, 8.0)
    out = np.full((seg.shape[1], len(BANDS)), np.nan)
    for m in range(seg.shape[1]):
        spec = 2 * np.abs(np.fft.rfft(seg[:, m] * np.hanning(len(seg)))) ** 2 / len(seg) ** 2 / 0.375
        for b, lo in enumerate(BANDS):
            band = (fr >= lo) & (fr < 2 * lo)
            k = band & keep
            if k.sum() >= max(4, 0.25 * band.sum()):
                out[m, b] = spec[k].sum() * band.sum() / k.sum()
    return out


def noise(x, freqs):
    """The key and damper's noise: band variance per mic over the first 0.4 s (NaN where the partials
    leave too little, or it stands under 3 dB over the recording's floor), and its envelope (dB per
    10 ms frame, peak 0), or None where the partials leave no band clear for one (the bass)."""
    t1 = min(len(x), int(0.4 * SR))
    var = notched_var(x[:t1], freqs)
    var[:, BANDS >= 16000] = np.nan  # 16-22 kHz holds only the recordings' hiss, in a few takes
    if len(x) >= int(0.65 * SR):     # the recording's floor
        fl = notched_var(x[int(0.4 * SR):int(0.65 * SR)], freqs)
        var = np.where(np.isfinite(fl) & (var < 2 * fl), np.nan, var - np.nan_to_num(fl))
    fr = np.fft.rfftfreq(N, 1 / SR)
    keep = keep_mask(fr, freqs, 3 * SR / N)
    sel = np.zeros(len(fr), bool)
    for b, lo in enumerate(BANDS):
        if np.isfinite(var[:, b]).all() and lo < 4000:
            sel |= (fr >= lo) & (fr < 2 * lo)
    sel &= keep
    if sel.sum() < 4:
        return var, None
    win = np.hanning(N)
    pad = np.concatenate([np.zeros((N // 2, x.shape[1])), x[:t1], np.zeros((N, x.shape[1]))])
    v = []
    for s in range(0, t1, HOP):
        v.append(sum((np.abs(np.fft.rfft(pad[s:s + N, m] * win)) ** 2)[sel].sum() for m in range(x.shape[1])))
    db = 10 * np.log10(np.maximum(np.array(v) / max(v), 1e-12))
    return var, db[:int(np.nonzero(db > AM.FLOOR_DB)[0].max()) + 1]


def levels_for(var, env, n):
    """analyze_mech.burst's band levels (dB): the power a noise shaped by env needs to carry var."""
    e = 10 ** (np.asarray(env) / 10)
    return 10 * np.log10(np.maximum(var * n / (e.sum() * HOP), 1e-16))


def dampers(x, freqs, f0):
    """The engine's damper, fitted to partials 1-6 power-summed (heterodyned as analyze_dampers.py)
    from their peak in the first 150 ms (key-up) to 6 dB over the floor: level held until the
    landing (`delay_ms`), then a fall (`fall`, dB/s) to `depth` dB under key-up, then the residual
    ring (`ring`, dB/s); least squares over a grid of landings and knees. None if unclear."""
    T = float(np.clip(4.0 / f0, 0.008, 0.06))
    p = sum(10 ** (AD.hetero(x, SR, f, T) / 10) for f in freqs[:6])
    e = 10 * np.log10(np.maximum(p, 1e-24))
    j = int(np.argmax(e[:int(0.15 / AD.HOP)]))
    e = e[j:] - e[j]
    floor = float(min(np.median(e[-int(0.15 / AD.HOP):]), np.percentile(e, 5) + 3))
    if floor > -25:
        return None
    end = np.nonzero(e < floor + 6)[0]
    e = e[:int(end[0]) if len(end) else len(e)]
    t = np.arange(len(e)) * AD.HOP
    best = None
    for d in range(0, min(int(0.4 / AD.HOP), len(e) - 12)):   # an upright's can take 300 ms
        for k in range(d + 4, len(e) - 6, 2):
            td, tk = t[d], t[k]
            A = np.stack([-np.clip(t - td, 0, tk - td), -np.maximum(t - tk, 0)], 1)
            c, *_ = np.linalg.lstsq(A, e, rcond=None)
            if c[0] <= 0 or c[1] < 0 or c[1] >= c[0]:
                continue
            err = float(np.sum((A @ c - e) ** 2))
            if best is None or err < best[0]:
                best = (err, td, tk, c)
    if best is None:
        return None
    _, td, tk, c = best
    return dict(delay_ms=td * 1e3, fall=float(c[0]), depth=float(c[0] * (tk - td)), ring=float(c[1]))


def smooth5(points):
    """A running median of five measured keys (single takes scatter: one fit's knee is noisy; at the
    ends, the five nearest), then
    straight lines to every key 21-108, held flat beyond the ends."""
    ks = [k for k, _ in points]
    vs = [v for _, v in points]
    lo = lambda i: min(max(0, i - 2), max(0, len(vs) - 5))   # five at the ends too
    sm = [float(np.median(vs[lo(i):lo(i) + 5])) for i in range(len(vs))]
    return [round(float(np.interp(k, ks, sm)), 2) for k in range(21, 109)]


def main():
    root, model_path, mech_out, damp_out = Path(sys.argv[1]), sys.argv[2], sys.argv[3], sys.argv[4]
    report = "--report" in sys.argv
    S = piano_source.open_source(root)
    model = json.load(open(model_path))
    keys = model["keys"]
    level_db = model.get("level_db", 0.0)
    audit = piano_source.research_dir() / "data" / "struck_string_measurements" / S.AUDIT.replace("_notes", "_release_notes")
    rows = list(csv.DictReader(open(audit)))
    folder = root / S.RELEASES

    per_key = {}
    for r in rows:
        take = S.release_take(r["dyn"])
        if take is None or not (folder / r["file"]).exists():
            continue
        midi, (layer, vel) = int(r["midi"]), take
        vel /= 127
        near = min(keys, key=lambda k: abs(k["key"] - midi))
        x = load(folder / r["file"])
        freqs = partials(x, float(r["f0"]), near["B"])
        var, env = noise(x, freqs)
        dp = dampers(x, freqs, float(r["f0"]))
        # to a velocity-1.0 strike, at the engine's level for this piano, less what the engine adds
        rec = dict(layer=layer, file=r["file"], var=var, env=env, n=min(len(x), int(0.4 * SR)),
                   shift=-VEL_TRACK * 40 * np.log10(vel) + level_db - RELEASE_DB + S.RELEASE_DB)
        if dp:
            rec.update(dp)
        per_key.setdefault(midi, []).append(rec)

    measured = sorted(per_key)
    # noise per key: the envelope of its loudest take (or the nearest key's, where the partials leave
    # no band clear for one), band levels averaged in dB over its takes
    envs = {k: max((r for r in per_key[k] if r["env"] is not None),
                   key=lambda r: np.nansum(r["var"]), default=None) for k in measured}
    envs = {k: r["env"] for k, r in envs.items() if r is not None}
    nz_key = {}
    for k in measured:
        env = envs[min(envs, key=lambda e: (abs(e - k), e))]
        lv = [levels_for(r["var"], env, r["n"]) + r["shift"] for r in per_key[k]]
        with np.errstate(all="ignore"):
            nz_key[k] = (env, np.nanmean(lv, axis=0))
    release = []
    for key in range(21, 109):
        order = sorted(nz_key, key=lambda k: (abs(k - key), k))
        lv = np.full((2, len(BANDS)), np.nan)
        for k in order:                       # each band from the nearest key that measured it
            lv = np.where(np.isfinite(lv), lv, nz_key[k][1])
        lv = np.where(np.isfinite(lv), lv, -150.0)
        release.append({"key": key, "env": np.round(nz_key[order[0]][0], 1).tolist(),
                        "levels": np.round(lv, 2).tolist(), "from": order[0]})
    sal = json.load(open(TOOLS / "salamander_mech.json"))
    mech = {"bands": BANDS.tolist(), "frame_s": HOP / SR, "release": release,
            "pedal_down": sal["pedal_down"], "pedal_up": sal["pedal_up"], "ring": sal["ring"],
            "source": f"{S.source}: Releases/ (key and damper); the pedal is the Salamander's (no recordings)"}
    Path(mech_out).write_text(json.dumps(mech))

    # The landing and the fall depend on the strike in the bass (a loud A0-B2 lands ~100 ms after
    # key-up and falls at ~140 dB/s, a soft one at ~15 ms and ~200 dB/s): kept for the softest and
    # loudest layers with releases, which the engine blends by the strike's layer. What rings on
    # after (depth, ring) is a median over the layers.
    lays = sorted({r["layer"] for k in measured for r in per_key[k]})
    soft, loud = lays[0], lays[-1]

    def keymed(k, name, layer=None):
        v = [r[name] for r in per_key[k] if name in r and (layer is None or r["layer"] == layer)]
        return float(np.median(v)) if v else None
    summary = []
    for k in measured:
        d = {n: keymed(k, n) for n in ("depth", "ring")}
        for n in ("delay_ms", "fall"):
            d[n], d[n + "_loud"] = keymed(k, n, soft), keymed(k, n, loud)
        summary.append(dict(key=k, **{n: (round(v, 2) if v is not None else None) for n, v in d.items()},
                            layers=len(per_key[k])))
    names = ("delay_ms", "delay_ms_loud", "fall", "fall_loud", "depth", "ring")
    tables = {n: smooth5([(s["key"], s[n]) for s in summary if s[n] is not None]) for n in names}
    # the engine layers they stand for (a set with one release take per key: the same table twice)
    tables["layers"] = [S.virtual[soft - 1], S.virtual[loud - 1]] if soft else [S.virtual[0], S.virtual[-1]]
    json.dump(dict(source=f"{S.source}: Releases/, measured here (method as instrument-research's "
                          "tools/analysis/piano_release.py, MIT)", tables=tables, keys=summary),
              open(damp_out, "w"), indent=1)
    if report:
        f = lambda v, w=6, p=0: f"{v:{w}.{p}f}" if v is not None else " " * (w - 1) + "—"
        print("key  takes  delay ms soft/loud  fall dB/s soft/loud  depth dB  ring dB/s   noise L by band (dB, engine units)")
        for s in summary:
            lv = nz_key.get(s["key"], (None, np.full((2, len(BANDS)), np.nan)))[1][0]
            print(f"{s['key']:3d} {s['layers']:6d} {f(s['delay_ms'])}/{f(s['delay_ms_loud'])}  {f(s['fall'])}/{f(s['fall_loud'])}"
                  f"  {f(s['depth'], 9, 1)} {f(s['ring'], 10)}   " + " ".join("%5.0f" % v for v in lv))


if __name__ == "__main__":
    main()
