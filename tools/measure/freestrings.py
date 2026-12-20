#!/usr/bin/env python3
"""The undamped strings (above E6) ringing along in single-note recordings, against the synth.

Every Salamander note was recorded with its own key held and the pedal up, so the only other
strings free to ring are those above E6, which have no dampers. In the recordings they ring
clearly: on C3-C6 their partials stand 10 dB and more clear of their surroundings, also where no
partial of the played note lies near. That is the strike reaching them through the bridge.

For each measured key (C3-C6) at one layer, over 0.5-2.5 s (both mics' power, one long spectrum):
the strongest bin within ±20 cents of each undamped string's partials 1-3 below 4 kHz (the synth's
free strings stop there; keys F6-C8, frequencies
from the measured stretch and inharmonicity, interpolated between the measured keys), kept where it
lies more than 40 cents from every partial of the played note, in dB against the note's own
power over the same window. A string counts only where the recording's peak stands 10 dB above
the median of its surroundings (±1 semitone, the strings' bins left out). The synth's free strings
are taken alone (the render less the same render with Resonance at −40 dB), since in the full
render they lie under its noise.

Healthy (once the strike reaches the free strings): the median difference within a few dB. Before:
the synth's free strings 34-45 dB weaker (docs/MODEL.md, Sympathetic resonance).

    python3 -I tools/measure/freestrings.py [--render …] [--sal …] [--layer 12] [--param K=V]
"""
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import common as M  # noqa: E402

KEYS = [48, 51, 54, 57, 60, 63, 66, 69, 72, 75, 78, 81, 84]
FREE = range(89, 109)
T0, T1 = 0.5, 2.5


def curve(model):
    ks = sorted(model)
    cents = np.array([model[k]["cents"] for k in ks])
    logB = np.log(np.array([model[k]["B"] for k in ks]))
    return lambda key: (float(np.interp(key, ks, cents)), float(np.exp(np.interp(key, ks, logB))))


def freq(key, n, cv):
    c, B = cv(key)
    return 440 * 2 ** ((key + c / 100 - 69) / 12) * n * np.sqrt((1 + B * n * n) / (1 + B))


def spectrum(x, sr):
    seg = x[int(T0 * sr):int(T1 * sr)]
    win = np.hanning(len(seg))
    S = sum(np.abs(np.fft.rfft(seg[:, c] * win)) ** 2 for c in range(seg.shape[1]))
    return np.fft.rfftfreq(len(seg), 1 / sr), S


def strings(fr, S, key, cv, note_parts, gate):
    out = {}
    for u in FREE:
        for n in (1, 2, 3):
            f = freq(u, n, cv)
            if f > 4000:   # the synth's free strings stop at 4 kHz (kBankMaxHz)
                continue
            if min(abs(1200 * np.log2(f / p)) for p in note_parts) < 40:
                continue
            band = (fr > f * 2 ** (-20 / 1200)) & (fr < f * 2 ** (20 / 1200))
            around = (fr > f * 2 ** (-1 / 12)) & (fr < f * 2 ** (1 / 12)) & ~band
            if not band.any() or not around.any():
                continue
            pk = S[band].max()
            if gate and 10 * np.log10(pk / np.median(S[around])) < 10:
                continue
            out[(u, n)] = 10 * np.log10(pk)
    return out


def main():
    def extra(p):
        p.add_argument("--layer", type=int, default=12)
        p.add_argument("--param", action="append", default=[])
    a = M.args(__doc__.splitlines()[0], extra)
    params = {"play.velmap": 1}
    for kv in a.param:
        k, v = kv.split("=", 1)
        params[k] = float(v)
    model = M.model()
    cv = curve(model)
    vel = M.layer_vel(a.layer)
    diffs = []
    print(f"layer {a.layer}: free strings above E6, dB against the note (0.5-2.5 s): recording / synth (count)")
    for key in M.near_keys(KEYS):
        if key not in model:
            continue
        k = model[key]
        parts = [p["f"] for p in k["partials"]] or [freq(key, n, cv) for n in range(1, 40)]
        rec = M.recording(a.sal, key, a.layer)
        fr, S = spectrum(rec, 48000)
        r = strings(fr, S, key, cv, parts, True)
        # the synth's free strings alone: the render less the same render with them off (Resonance
        # −40 dB is ~ −40 dB of them; the rest of the sound is the same sample for sample)
        ev = [{"t": 0, "on": key, "vel": vel}]
        y, sr = M.render(a.render, ev, T1 + 0.2, params)
        y0, _ = M.render(a.render, ev, T1 + 0.2, {**params, "string.resonance": -40})
        on = max(0, int(np.argmax(np.abs(y.mean(1)) > np.abs(y.mean(1)).max() * 0.05)) - int(0.002 * sr))
        fr2, S2 = spectrum((y - y0)[on:], sr)
        _, Sn = spectrum(y[on:], sr)
        s = strings(fr2, S2, key, cv, parts, False)
        nr, ns = 10 * np.log10(S.sum()), 10 * np.log10(Sn.sum())
        both = [kk for kk in r if kk in s]
        if not both:
            continue
        rv = np.median([r[kk] - nr for kk in both])
        sv = np.median([s[kk] - ns for kk in both])
        diffs += [(s[kk] - ns) - (r[kk] - nr) for kk in both]
        print(f"  {k['name']:4s} {rv:7.1f} / {sv:7.1f}   ({len(both)})")
    print(f"synth − recording, median over {len(diffs)} strings: {np.median(diffs):+.1f} dB "
          f"(quartiles {np.percentile(diffs, 25):+.1f} / {np.percentile(diffs, 75):+.1f})")


if __name__ == "__main__":
    main()
