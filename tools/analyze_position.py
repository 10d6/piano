#!/usr/bin/env python3
"""Another microphone position of a piano already measured: the same strikes through another mic pair.

    python3 -I tools/analyze_position.py <the measured pair's dir> <the new pair's dir> tools/steinwayd.json tools/steinwaydharp.json

The strings are the same, so their partials, modes (frequency and decay) and decay shapes stay the measured
pair's; what changes is how strongly, and in what phase, each reaches each microphone. Two steps:

1. Align (tools/<name>_align.json). Every file was trimmed to its own attack and balanced by hand (a dB or two).
   A position is linear: from strike to strike the ratio of the two pairs' partials is one fixed complex number
   each, so per file the shift that best lines the partials' phases up with the other layers', and the gain that
   does the same for their levels, are the file's own error. Taken out (shifts re their median, so a key keeps
   the place of its attack), a blend of two positions sounds alike at every velocity.
2. Measure. Per partial, layer and mic: the level and phase at the strike (as analyze.py), and the modes'
   amplitudes with their poles held (as analyze_modes.py's last step). Where modes held at the other pair's
   poles come out nearly cancelling, the solution is damped until they don't.

Then the usual steps for noise, body, strike and level: README, Measurement data.
"""
import json
import sys
from multiprocessing import Pool
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import analyze as A  # noqa: E402
import analyze_modes as AM  # noqa: E402
import piano_source  # noqa: E402

SR = piano_source.RATE
WINDOWS = ((.04, .3), (.3, .8), (.8, 1.6))
FEW = 81                          # from A5 up: too few partials for their median to give a file's gain
TAU = np.arange(-6e-3, 6e-3, 1 / SR)


def amplitudes(x, fr):
    """Partial, window, mic: complex amplitudes, time counted from the file's start."""
    out = []
    for a, b in WINDOWS:
        i, j = int(a * SR), int(b * SR)
        t, w = np.arange(i, j) / SR, np.hanning(j - i)
        seg = np.zeros((j - i, 2))
        part = x[i:j]
        seg[:len(part)] = part
        out.append((np.exp(-2j * np.pi * fr[:, None] * t) * w) @ seg / w.sum())
    return np.stack(out, 1)


def attack(x):
    """When the sound first stands at a tenth of its attack's peak (0.5 ms steps of rms), in seconds."""
    n = int(0.0005 * SR)
    e = np.sqrt((x[:120 * n] ** 2).sum(1).reshape(-1, n).mean(1))
    e = np.concatenate([[0], e])
    i = int(np.argmax(e > 0.1 * e.max()))
    return (i - 1 + (0.1 * e.max() - e[i - 1]) / (e[i] - e[i - 1])) * 0.0005


def align_key(job):
    ref_dir, new_dir, k = job
    R, N = piano_source.open_source(ref_dir), piano_source.open_source(new_dir)
    N.align = {}
    ps = sorted((p for p in k["partials"] if p["f"] < 5000), key=lambda p: -max(p["levels"][12]))[:30]
    fr = np.array([p["f"] for p in ps])
    ratio, level, first, whole = [], [], [], []
    for v in range(1, 17):
        xa, xb = R.load(k["key"], v)[0], N.load(k["key"], v)[0]
        first.append(attack(xb) - attack(xa))
        n0, n1 = int(0.005 * SR), int(0.12 * SR)
        whole.append(10 * np.log10((xb[n0:n1] ** 2).mean() / (xa[n0:n1] ** 2).mean()))
        a, b = amplitudes(xa, fr), amplitudes(xb, fr)
        c = np.einsum("pwi,pwj->pij", b, a.conj())
        pa, pb = (np.abs(a) ** 2).sum((1, 2)), (np.abs(b) ** 2).sum((1, 2))
        ratio.append((c / np.sqrt(pa * pb)[:, None, None]).reshape(len(fr), 4))
        level.append(10 * np.log10(pb / pa))
    ratio, level = np.array(ratio), np.array(level)
    E = np.exp(2j * np.pi * fr[:, None] * TAU)            # moving the new file earlier by tau
    tau = np.zeros(16)
    # a note's partials line up again a whole period later: the attack's own time says which
    first = np.array(first) - first[12]
    near = np.exp(-0.5 * ((TAU[None] - first[:, None]) / 0.0015) ** 2)
    H = ratio[12]
    for _ in range(8):
        s = np.abs(np.einsum("vpc,pc,pt->vt", ratio, H.conj(), E))
        i = (s * near).argmax(1)
        tau = TAU[i]
        turned = ratio * np.exp(2j * np.pi * fr[None, :] * tau[:, None])[:, :, None]
        ph = np.exp(-1j * np.angle(np.einsum("vpc,pc->v", turned, H.conj())))   # (a sign or a turn common to all is not a delay)
        H = (turned * ph[:, None, None])[4:].mean(0)
    score = s[np.arange(16), i] / (np.abs(H) ** 2).sum()
    shift = np.round((tau - np.median(tau)) * SR).astype(int)
    d = level - np.median(level, 0)
    gain = np.median(d, 1)
    if k["key"] >= FEW:     # 1-5 partials, one of them in a beat's trough: the whole file's level instead
        whole = np.array(whole)
        gain = whole - np.median(whole)
    left = np.median(np.abs(d - gain[:, None]))
    return k["key"], [[int(a), round(float(b), 3)] for a, b in zip(shift, gain)], score, float(left)


MOMENTS = (np.arange(0, .3, .02), np.arange(.5, 1.2, .05), np.arange(1.5, 3, .1))


def steady(p):
    """A layer whose modes add up more than 6 dB off both its neighbours, at any of three moments, is a slip
    of the fit (House's D#5, layer 4: its 6th partial's slow mode 18 dB loud): it takes the nearer good
    layer's modes, moved to the level between its good neighbours over the first 0.3 s. (Not to the partial's
    own level, as make_header.py moves a layer without a fit: in the bass that is read a few Hz off the
    partial, up to 30 dB low.) Returns how many."""
    fit = p["fit_layers"]
    amp = {v: np.array([[10 ** (m["levels"][v][c] / 20) * np.exp(1j * m["phases"][v][c]) for c in (0, 1)] for m in p["modes"]]) for v in fit}
    e = [np.exp(np.outer(ts, [m["decay"] / AM.DB + 2j * np.pi * m["df"] for m in p["modes"]])) for ts in MOMENTS]
    lv = {v: [10 * np.log10((np.abs(x @ amp[v]) ** 2).sum(1).mean() + 1e-20) for x in e] for v in fit}

    def slips(v):
        if v - 1 not in lv or v + 1 not in lv:
            return False
        return any(abs(b - (a + c) / 2) > 6 and abs(a - c) < 6 for a, b, c in zip(lv[v - 1], lv[v], lv[v + 1]))
    bad = [v for v in fit if slips(v)]
    good = [v for v in fit if v not in bad]
    for v in bad:
        lo, hi = max(u for u in good if u < v), min(u for u in good if u > v)
        src = lo if v - lo <= hi - v else hi
        g = lv[lo][0] + (lv[hi][0] - lv[lo][0]) * (v - lo) / (hi - lo) - lv[src][0]
        for m in p["modes"]:
            m["levels"][v] = [x + g for x in m["levels"][src]]
            m["phases"][v] = list(m["phases"][src])
    return len(bad)


def opposed(p, amp):
    """How far a layer's largest mode stands over the modes' sum (rms over the first 0.3 s), in dB, the worse mic."""
    e = np.exp(np.outer(MOMENTS[0], [m["decay"] / AM.DB + 2j * np.pi * m["df"] for m in p["modes"]]))
    return max(20 * np.log10(np.abs(a).max() / (np.sqrt((np.abs(e @ a) ** 2).mean()) + 1e-15)) for a in amp)


def held(p, layers, T, tau, d, f0):
    """The partial's modes with their poles held, solved for this pair's amplitudes. Held at another pair's
    poles, a layer's solution can be near singular (D#1's 10th partial, layer 16: four modes 140 dB up, all but
    cancelling): each layer takes the least damping that keeps its modes no more opposed than the measured
    pair's own, or 12 dB. Returns whether there is a solution, and how many layers were damped."""
    s = np.array([m["decay"] / AM.DB + 2j * np.pi * m["df"] for m in p["modes"]])
    own = [[np.array([10 ** (m["levels"][v][c] / 20) * np.exp(1j * m["phases"][v][c]) for m in p["modes"]]) for c in (0, 1)] for v in range(16)]
    e = np.exp(np.outer(MOMENTS[0], s))

    def loud(v, a):
        """The layer's modes over its first 0.3 s, more than 6 dB over what was recorded there (a fit that
        starts late can be anything before)."""
        got = max(10 * np.log10((np.abs(e @ x) ** 2).mean() + 1e-20) for x in a)
        if got < max(p["levels"][v]) + 3:
            return False
        rec = max(10 * np.log10((np.abs(A.envelope(layers[v][0][:, c], SR, p["f"], T, tmax=0.35)[1]) ** 2).mean() + 1e-20) for c in (0, 1))
        return got > rec + 6
    limit = max(12.0, float(np.median([opposed(p, own[v]) for v in p.get("fit_layers") or range(16)])) + 3)
    amps, err, damped = [None] * 16, None, 0
    for ridge in (1e-12, 1e-4, 1e-3, 3e-3, 1e-2, 3e-2, 1e-1, 1.0):
        r = AM.fit_partial(layers, p["f"], T, tau, d, f0, fixed=s, ridge=ridge)
        if r is None:
            return False, 0
        err = r["err"] if err is None else err
        again = False
        for v in r["layers"]:
            if amps[v] is None:
                if (len(s) < 2 or ridge == 1.0 or opposed(p, r["amps"][v]) <= limit) and not loud(v, r["amps"][v]):
                    amps[v] = r["amps"][v]
                    damped += ridge > 1e-12
                else:
                    again = True
        if not again:
            break
    good = [v for v in r["layers"] if amps[v] is not None]
    if not good:
        return False, 0
    for i, m in enumerate(p["modes"]):
        m["levels"] = [[float(20 * np.log10(abs(a[c][i]) + 1e-15)) for c in (0, 1)] if a else [-200.0, -200.0] for a in amps]
        m["phases"] = [[float(np.angle(a[c][i])) for c in (0, 1)] if a else [0.0, 0.0] for a in amps]
    p["fit_layers"], p["fit_err"] = good, err
    return True, damped


def unheard(p):
    """A partial too near this pair's floor to solve: the measured pair's modes, as balanced at its loudest
    fitted layer, at the level read here."""
    v0 = max(p["fit_layers"])
    top = [max(m["levels"][v0][c] for m in p["modes"]) for c in (0, 1)]
    for m in p["modes"]:
        m["levels"] = [[m["levels"][v0][c] - top[c] + p["levels"][v][c] for c in (0, 1)] for v in range(16)]
        m["phases"] = [list(m["phases"][v0]) for _ in range(16)]
    p["fit_layers"] = list(range(16))


def in_step(p, ref):
    """Turn each layer's modes, all by one angle, so that the partial stands to the measured pair (ref: its
    partial) as it does at the other layers. The relation is the room's, the same at every strike; what is left
    of the files' shifts (a sample or two is a quarter turn at 6 kHz) would make a blend of the two reinforce at
    one velocity and cancel at the next. Alone, the position sounds the same."""
    e = np.exp(np.outer(MOMENTS[0], [m["decay"] / AM.DB + 2j * np.pi * m["df"] for m in ref["modes"]]))

    def env(q, v):
        v = min(q["fit_layers"], key=lambda u: abs(u - v))
        return np.array([e @ [10 ** (m["levels"][v][c] / 20) * np.exp(1j * m["phases"][v][c]) for m in q["modes"]] for c in (0, 1)])
    R = []
    for v in p["fit_layers"]:
        a, b = env(ref, v), env(p, v)
        R.append((b @ a.conj().T / (np.linalg.norm(a) * np.linalg.norm(b) + 1e-30)).ravel())
    R = np.array(R)
    H = R[len(R) * 3 // 4]
    for _ in range(6):
        turn = np.exp(-1j * np.angle(R @ H.conj()))
        H = (R * turn[:, None]).mean(0)
    for v, t in zip(p["fit_layers"], np.angle(turn)):
        for m in p["modes"]:
            m["phases"][v] = [x + float(t) for x in m["phases"][v]]


def measure_key(job):
    new_dir, k, onsets = job
    S = piano_source.open_source(new_dir)
    A.use(S)
    layers = [S.load(k["key"], v) for v in range(1, 17)]
    tau, d = AM.onset_for(onsets, k["key"])
    T, damped, slipped, errs = k["window"], 0, 0, []
    for p in k["partials"]:
        lv, ph = [], []
        for v, (x, sr) in enumerate(layers):
            sh = A.shape_at(p, v)
            a, b = [], []
            for ch in (0, 1):
                t, z = A.envelope(x[:, ch], sr, p["f"], T, tmax=0.5)
                t0 = max(0.75 * T, 0.015)
                sel = (t >= t0) & (t <= t0 + 0.04)
                if not sel.any():
                    sel = slice(0, 3)
                a.append(float(np.mean(20 * np.log10(np.abs(z[sel]) + 1e-12) - A.shape_db(sh, t[sel]))) + p.get("cluster", {}).get("gain_db", 0.0))
                b.append(float(np.angle(np.mean(z[sel]))))
            lv.append(a)
            ph.append(b)
        p["levels"], p["phases"] = lv, ph
        p["phase"] = float(np.angle(np.mean(np.exp(1j * (np.array(ph)[:, 1] - np.array(ph)[:, 0])))))
        if not p.get("modes"):
            continue
        ref = json.loads(json.dumps(p))
        ok, n = held(p, layers, T, tau, d, k["f0"])
        damped += n
        if ok:
            slipped += steady(p)
            errs.append(p["fit_err"])
        else:                                # under this pair's floor at every layer: the partial's own level carries it
            unheard(p)
        in_step(p, ref)
    A.steady_levels([p for p in k["partials"] if not p.get("modes")], layers, SR, k["f0"])
    k.pop("attack_adjust", None)
    k.pop("plain_db", None)
    print(f"{k['name']:4s} {len(errs)} partials with modes, error {np.median(errs) if errs else 0:.3f} of their energy (layers damped {damped}, put right {slipped})", flush=True)
    return k


def rounded(x):
    if isinstance(x, float):
        return round(x, 4) if abs(x) < 1000 else round(x, 2)
    if isinstance(x, list):
        return [rounded(v) for v in x]
    if isinstance(x, dict):
        return {k: rounded(v) if k in ("levels", "phases") else v if not isinstance(v, (dict, list)) else rounded(v) if k in ("partials", "modes", "keys") else v
                for k, v in x.items()}
    return x


def main():
    ref_dir, new_dir, base, out = sys.argv[1], sys.argv[2], Path(sys.argv[3]), Path(sys.argv[4])
    d = json.load(open(base))
    S = piano_source.open_source(new_dir)
    apath = out.parent / f"{out.stem}_align.json"
    with Pool(2) as pool:
        res = pool.map(align_key, [(ref_dir, new_dir, k) for k in d["keys"]], chunksize=1)
        apath.write_text(json.dumps({str(k): a for k, a, _, _ in res}))
        for k, a, sc, left in res:
            print(f"{A.note_name(k):4s} shifts (samples) {min(x[0] for x in a):+4d}..{max(x[0] for x in a):+4d}, gains {min(x[1] for x in a):+.1f}..{max(x[1] for x in a):+.1f} dB;"
                  f" phase match {np.median(sc):.2f} (least {min(sc):.2f}), levels then repeat to {left:.2f} dB", flush=True)
    onsets = {o["key"]: o for o in json.load(open(base.parent / f"{base.stem}_onset.json"))["keys"]}
    with Pool(2) as pool:
        d["keys"] = pool.map(measure_key, [(new_dir, k, onsets) for k in d["keys"]], chunksize=1)
    d["source"], d["base"] = S.source, base.stem
    d.pop("level_db", None)
    out.write_text(json.dumps(rounded(d)))


if __name__ == "__main__":
    main()
