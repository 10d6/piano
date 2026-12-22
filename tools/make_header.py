#!/usr/bin/env python3
"""Turn one piano's measurements into its headers: tools/<piano>.json (analyze.py) and, next to
it, <piano>_noise.json (with calibrate_noise.py's corrections), <piano>_onset.json,
<piano>_body.json, <piano>_mech.json, <piano>_surface.json and <piano>_dampers.json. Also solves the noise bands' gains against the
engine's own band filters (band_matrix, solve_gains), which must match Synth.cpp's.

    python3 -I tools/make_header.py tools/salamander.json src/PianoData.h     # and src/PianoStrike.h
    python3 -I tools/make_header.py tools/iowa.json src/IowaData.h            # and src/IowaStrike.h

The tables go into namespace piano_data::<piano> (the JSON's file name), in the shapes that
src/PianoCommon.h declares, and the strike header ends with the piano's Instrument, which
src/Instruments.h lists. A piano whose JSON has "mech_from": "<other>" has no mechanical noises
or damper measurements of its own and borrows the other piano's, unless <piano>_mech.json and
<piano>_dampers.json are there (tools/analyze_releases.py: the Kawai's, from its release recordings).
"""
import json
import math
import sys


def repair(keys):
    """The top keys have only 1-6 partials below 20 kHz, and their stiffness or pitch fit can fail.

    - Stiffness: log B against the key, a robust line (Theil-Sen) through the keys with at least 8
      partials from G#3 up; a key with fewer whose B is off it by more than 2.5× takes the line's.
      (Each key was once compared with a line through the two below it, repaired or not: on the
      Iowa piano that compounded to B = 1.19 at C8, and with B the pitch, 755 cents sharp.)
    - Pitch: where such a key's fundamental was measured (analyze.py's refine_partials) and the fit
      lands more than 10 cents from it, the fundamental decides (the Kawai's A7 fit came out 29 cents
      flat); a fit that fell back to nominal pitch without one takes the robust line of the reliable
      keys' cents from A4 up."""
    def cents_of(k):
        return 1200 * math.log2(k["f0"] / (440 * 2 ** ((k["key"] - 69) / 12)))

    def theil_sen(pts):
        sl = sorted((y2 - y1) / (x2 - x1) for i, (x1, y1) in enumerate(pts) for x2, y2 in pts[i + 1:] if x2 != x1)
        b = sl[len(sl) // 2] if sl else 0.0
        a = sorted(y - b * x for x, y in pts)[len(pts) // 2]
        return lambda x: a + b * x

    reliable = [k for k in keys if k["key"] >= 56 and len(k["partials"]) >= 8]
    if len(reliable) < 3:
        return
    lineB = theil_sen([(k["key"], math.log(k["B"])) for k in reliable])
    lineC = theil_sen([(k["key"], cents_of(k)) for k in reliable if k["key"] >= 69] or
                      [(k["key"], cents_of(k)) for k in reliable])
    for k in keys:
        if len(k["partials"]) >= 8 or k["key"] < 56:
            continue
        lb = lineB(k["key"])
        if abs(math.log(k["B"]) - lb) > math.log(2.5):
            print(f"repair {k['name']}: B {k['B']:.2e} -> {math.exp(lb):.2e}")
            k["B"] = math.exp(lb)
        p1st = next((p for p in k["partials"] if p["n"] == 1 and p.get("f_measured")), None)
        if p1st:
            f0 = p1st["f"] / math.sqrt(1 + k["B"])
            if abs(1200 * math.log2(f0 / k["f0"])) > 10:
                print(f"repair {k['name']}: {cents_of(k):+.1f} c -> {cents_of({**k, 'f0': f0}):+.1f} c (its fundamental)")
                k["f0"] = f0
        elif abs(cents_of(k)) < 0.01 and k["key"] != 69:   # the fit fell back to nominal pitch
            c = lineC(k["key"])
            print(f"repair {k['name']}: {cents_of(k):+.1f} c -> {c:+.1f} c")
            k["f0"] = 440 * 2 ** ((k["key"] - 69) / 12) * 2 ** (c / 1200)


NOISE_Q = 1.2       # per stage
NOISE_STAGES = 2    # identical band-pass stages per band
NOISE_LP = 1.7      # then a 4th-order Butterworth low-pass at this × the band's lower edge
NO_MODES = __import__("os").environ.get("NO_MODES") == "1"   # the older description only (choose_modes.py)
BEAT_SCALE = float(__import__("os").environ.get("BEAT_SCALE", "1.8"))   # calibrated: README


def band_matrix(bands, sr):
    """M[i][j]: share of band filter j's output power (unit total) that falls in octave band i,
    for the engine's filters: NOISE_STAGES identical RBJ band-pass stages at sqrt(2)·low edge,
    then a 4th-order Butterworth low-pass at NOISE_LP·low edge."""
    import numpy as np
    f = np.linspace(1, sr / 2, 200000)
    w = 2 * np.pi * f / sr
    z = np.exp(-1j * w)
    M = np.zeros((len(bands), len(bands)))
    for j, lo in enumerate(bands):
        fc = lo * math.sqrt(2)
        if fc * math.sqrt(2) > 0.49 * sr:
            continue
        w0 = 2 * math.pi * fc / sr
        alpha = math.sin(w0) / (2 * NOISE_Q)
        a0 = 1 + alpha
        b0, a1, a2 = alpha / a0, -2 * math.cos(w0) / a0, (1 - alpha) / a0
        H = (b0 - b0 * z * z) / (1 + a1 * z + a2 * z * z)
        P = np.abs(H) ** (2 * NOISE_STAGES)
        fl = lo * NOISE_LP
        if fl < 0.45 * sr:
            for q in (0.5411961, 1.3065630):
                wl = 2 * math.pi * fl / sr
                al, c = math.sin(wl) / (2 * q), math.cos(wl)
                n0 = 1 + al
                L = ((1 - c) / 2 + (1 - c) * z + (1 - c) / 2 * z * z) / n0 / (1 + (-2 * c / n0) * z + ((1 - al) / n0) * z * z)
                P = P * np.abs(L) ** 2
        tot = P.sum()
        for i, lo2 in enumerate(bands):
            sel = (f >= lo2) & (f < 2 * lo2)
            M[i, j] = P[sel].sum() / tot
    return M


def solve_gains(M, target_db):
    """Band gains (dB) whose filtered noise, overlap included, matches the target band levels,
    as closely as possible in dB. (Matching in power, relative or not, lets a quiet band next to
    a loud one rule: rather than spill a little into it, the loud band was switched off, which
    left holes 20-30 dB deep in the noise spectra.) Untargeted bands get no noise; bands more
    than 60 dB under the loudest count less."""
    import numpy as np
    from scipy.optimize import least_squares
    t = np.array(target_db, float)
    active = (M.sum(0) > 0) & (t > -120)
    rows = t > -120
    out = np.full(len(t), -150.0)
    if not active.any():
        return out
    Ma = M[:, active][rows]
    tr = t[rows]
    w = np.where(tr > tr.max() - 60, 1.0, 0.3)

    def resid(u):
        return w * (10 * np.log10(Ma @ (10 ** (u / 10)) + 1e-16) - tr)

    u0 = t[active].copy()
    sol = least_squares(resid, u0, bounds=(u0 - 40, u0 + 20), method="trf")
    out[np.nonzero(active)[0]] = sol.x
    return np.maximum(out, -150.0)


def clean_onsets(by_key, key_list):
    """The swell fit (tools/analyze_onset.py) is only trusted where the partials explain the
    recording's first 40 ms well (residual < 25 %). Per key: the median swell of its good layers
    (the recordings show no consistent trend with velocity); keys with no good layer take the
    log-interpolation of their neighbours. Start offsets: the fit's where good, else 2 ms.
    Swells are kept within 1-15 ms."""
    if not by_key:
        return
    med = {}
    for k in key_list:
        o = by_key[k]
        good = [t for t, e in zip(o["tau"], o["err"]) if e < 0.25]
        if good:
            med[k] = float(sorted(good)[len(good) // 2])
    have = sorted(med)
    for k in key_list:
        o = by_key[k]
        if k not in med:
            lo = max([x for x in have if x < k], default=None)
            hi = min([x for x in have if x > k], default=None)
            if lo is None or hi is None:
                med[k] = med[lo if hi is None else hi]
            else:
                u = (k - lo) / (hi - lo)
                med[k] = math.exp(math.log(med[lo]) + u * (math.log(med[hi]) - math.log(med[lo])))
        tau = min(max(med[k], 0.001), 0.015)
        o["tau"] = [tau] * len(o["tau"])
        o["delay"] = [d if e < 0.25 else 0.002 for d, e in zip(o["delay"], o["err"])]
        print(f"onset {k}: {tau * 1000:.1f} ms")


def write_mech(out, path):
    """Key release and pedal noises (tools/analyze_mech.py): envelopes of 10 ms frames (dB under
    the peak; -128 ends one) and band gains solved like the strike noise's; and the ring of the
    strings the pedal's lift sets going, as band levels per mic (dB of variance) for the engine's
    string bank to match."""
    mech = json.load(open(path))
    M = band_matrix(mech["bands"], 48000.0)

    def gains(levels):
        return "{" + ", ".join("{" + ", ".join(str(round(max(v, -150) * 100)) for v in solve_gains(M, mic)) + "}"
                               for mic in levels) + "}"

    def envs(items, n):
        rows = []
        for it in items:
            e = [max(int(round(v)), -127) for v in it["env"]][:n]
            rows.append("  {" + ", ".join(str(v) for v in e + [-128] * (n - len(e))) + "}")
        return ",\n".join(rows)

    rel, dn, up = mech["release"], mech["pedal_down"], mech["pedal_up"]
    nr = max(len(r["env"]) for r in rel)
    nd = max(len(r["env"]) for r in dn)
    nu = max(len(r["env"]) for r in up)
    out.write("// Mechanical noises, from the release and pedal recordings: envelopes in 10 ms frames (dB under\n"
              "// the loudest; -128 ends one), band gains per mic (hundredths of a dB, as noiseLevels)\n")
    out.write(f"constexpr float kMechFrameS = {mech['frame_s']:g}f;\n")
    out.write(f"constexpr int kReleaseFrames = {nr}, kPedalDownFrames = {nd}, kPedalUpFrames = {nu};\n")
    out.write("constexpr signed char releaseEnv[88][kReleaseFrames] = {\n" + envs(rel, nr) + "\n};\n")
    out.write("constexpr short releaseLevels[88][2][kNoiseBands] = {\n" +
              ",\n".join("  " + gains(r["levels"]) for r in rel) + "\n};\n")
    out.write("// the pedal: two takes each, down (the thump, above the strings' ring) and up\n")
    out.write("constexpr signed char pedalDownEnv[2][kPedalDownFrames] = {\n" + envs(dn, nd) + "\n};\n")
    out.write("constexpr short pedalDownLevels[2][2][kNoiseBands] = {\n" +
              ",\n".join("  " + gains(r["levels"]) for r in dn) + "\n};\n")
    out.write("constexpr signed char pedalUpEnv[2][kPedalUpFrames] = {\n" + envs(up, nu) + "\n};\n")
    out.write("constexpr short pedalUpLevels[2][2][kNoiseBands] = {\n" +
              ",\n".join("  " + gains(r["levels"]) for r in up) + "\n};\n")
    out.write("// the free strings' ring after the pedal's lift, 0.3-1.0 s (hundredths of a dB of variance, per mic)\n")
    out.write("constexpr short pedalRing[2][kNoiseBands] = {" +
              ", ".join("{" + ", ".join(str(round(v * 100)) for v in mic) + "}" for mic in mech["ring"]) + "};\n\n")


def write_dampers(out, path):
    """After the damper lands (tools/analyze_dampers.py): per key A0-C8, when it lands, how far
    below the note at key-up the residual ring starts, and how fast it fades."""
    t = json.load(open(path))["tables"]
    row = lambda v: "{" + ", ".join("%.2ff" % x for x in v) + "}"
    out.write("// After key-up (tools/analyze_dampers.py; docs/MODEL.md, Dampers), per key A0-C8: the damper lands\n"
              "// (ms; KB §10.13's grands), the strings fall at damperRate until damperDepth dB below their level at\n"
              "// key-up, then the residual ring fades at damperRing dB/s (a total; the harm* samples at the sfz's mix)\n")
    out.write("constexpr float damperDelayMs[88] = " + row(t["delay_ms"]) + ";\n")
    out.write("constexpr float damperDepth[88] = " + row(t["depth"]) + ";\n")
    out.write("constexpr float damperRing[88] = " + row(t["ring"]) + ";\n")
    if "fall" in t:   # measured (tools/analyze_releases.py): the strings' fall, dB/s, in place of damperRate's
        out.write("// measured: the strings' fall (dB/s), for the softest layer with releases; the loudest's landing and\n"
                  "// fall, blended by the strike's layer between damperLayers (the softest's landing is damperDelayMs)\n")
        out.write("constexpr float damperFall[88] = " + row(t["fall"]) + ";\n")
        out.write("constexpr float damperDelayLoud[88] = " + row(t["delay_ms_loud"]) + ";\n")
        out.write("constexpr float damperFallLoud[88] = " + row(t["fall_loud"]) + ";\n")
        out.write("constexpr float kDamperLayers[2] = {%d, %d};\n" % tuple(t["layers"]))
    out.write("\n")


ATTACK_BANDS = [62.5 * 2 ** i for i in range(9)]   # lower edges, as calibrate_attack.py measures
FAST_DB = -30.0                                      # modes decaying faster than this make the strike


def attack_gain(k, p, v):
    """calibrate_attack.py's correction (dB) for this partial's fast modes at layer v."""
    adj = k.get("attack_adjust")
    if not adj:
        return 0.0
    b = max(0, min(len(ATTACK_BANDS) - 1, int(math.floor(math.log2(max(p["f"], 62.5) / 62.5)))))
    return adj[v][b]


def emit_modes(p, lv, dl, f_eng, rows_m, rows_ml, rows_mp, k=None, measured=None, base=None):
    """A partial's modes (tools/analyze_modes.py) as the engine plays them. Returns the first mode's
    index, the count, the characteristic decay and the partial's dev (cents).

    - The partial's frequency moves to the modes' energy-weighted mean, so the modes' offsets are
      only the unison's spread (Unison scales them; 0 % puts them on one frequency).
    - The engine's t = 0 is the swell's start, `delay` into the recording: each mode is advanced
      to it (its phase turns, its level falls).
    - Layers where the partial was too weak to fit take their nearest fitted layer's modes, moved
      by the difference in the partial's measured level (analyze.py's levels).

    base: for a microphone position of a piano (analyze_position.py), that piano's key and partial, which
    decide what the two share: the modes' centre, and which partials have the extra mode below."""
    ms = p["modes"]
    fitted = p.get("fit_layers") or [v for v in range(len(lv)) if ms[0]["levels"][v][0] > -190]
    # energy of each mode at a medium strike (power over its decay)
    vref = min(fitted, key=lambda v: abs(v - 9))
    en = [sum(10 ** (m["levels"][vref][c] / 10) for c in (0, 1)) / max(-m["decay"], 0.05) for m in ms]
    if base:
        bms = base[1]["modes"]
        bfit = base[1].get("fit_layers") or list(range(len(lv)))
        bref = min(bfit, key=lambda v: abs(v - 9))
        en = [sum(10 ** (m["levels"][bref][c] / 10) for c in (0, 1)) / max(-m["decay"], 0.05) for m in bms]
    tot = sum(en) or 1.0
    mean_df = sum(e * m["df"] for e, m in zip(en, ms)) / tot
    dch = -math.exp(sum(e * math.log(max(-m["decay"], 0.05)) for e, m in zip(en, ms)) / tot)
    dev = max(-300.0, min(300.0, 1200 * math.log2((p["f"] + mean_df) / f_eng)))
    q = lambda x: max(-127, min(127, round(math.remainder(x, 2 * math.pi) / math.pi * 127)))
    first = len(rows_m)
    eff = [[0.0, 0.0] for _ in lv]          # the modes' power at the strike, per layer and mic
    for m in ms:
        f = p["f"] + m["df"]
        lev, ph = [], []
        for v in range(len(lv)):
            src = v if v in fitted else min(fitted, key=lambda u: abs(u - v))
            shift = [lv[v][c] - lv[src][c] for c in (0, 1)] if src != v else [0.0, 0.0]
            lev.append([m["levels"][src][c] + shift[c] + m["decay"] * dl[v] for c in (0, 1)])
            ph.append([m["phases"][src][c] + 2 * math.pi * f * dl[v] for c in (0, 1)])
        for v in range(len(lv)):
            for c in (0, 1):
                eff[v][c] += 10 ** (lev[v][c] / 10)
        # no mode rings on slower than 0.8 dB/s: the few the fit left slower (28 of ~4100, at its
        # bound) are tails near the recordings' floor, and kept pedalled notes alive past 45 s
        rows_m.append("  {%.4ff, %.3ff}" % (m["df"] - mean_df, min(m["decay"], -0.8)))
        rows_ml.append("  {" + ", ".join("{%d, %d}" % (round(max(a[0], -150) * 100), round(max(a[1], -150) * 100)) for a in lev) + "}")
        rows_mp.append("  {" + ", ".join("{%d, %d}" % (q(a[0]), q(a[1])) for a in ph) + "}")
    # the strike's correction (calibrate_attack.py): one more mode, on the strongest one's
    # frequency and in its phase (or against it, to take away), fading at 100 dB/s, sized so
    # the partial's power at 25 ms changes by the correction
    if k is not None and (k.get("attack_adjust") or base):
        gains = [attack_gain(k, p, v) for v in range(len(lv))]
        if any(abs(g) > 0.05 for g in ([attack_gain(base[0], base[1], v) for v in range(len(lv))] if base else gains)):
            strong = max(range(len(ms)), key=lambda i: en[i])
            m = ms[strong]
            lev, ph = [], []
            for v in range(len(lv)):
                src = v if v in fitted else min(fitted, key=lambda u: abs(u - v))
                shift = [lv[v][c] - lv[src][c] for c in (0, 1)] if src != v else [0.0, 0.0]
                g = math.sqrt(10 ** (gains[v] / 10)) - 1
                row_l, row_p = [], []
                for c in (0, 1):
                    a25 = m["levels"][src][c] + shift[c] + m["decay"] * (dl[v] + 0.025)   # strongest mode at 25 ms
                    row_l.append(a25 + 20 * math.log10(abs(g) + 1e-9) + 100 * 0.025 if abs(g) > 1e-3 else -150.0)
                    row_p.append(m["phases"][src][c] + 2 * math.pi * (p["f"] + m["df"]) * dl[v] + (math.pi if g < 0 else 0.0))
                lev.append(row_l)
                ph.append(row_p)
            rows_m.append("  {%.4ff, %.3ff}" % (m["df"] - mean_df, -100.0))
            rows_ml.append("  {" + ", ".join("{%d, %d}" % (round(max(a[0], -150) * 100), round(max(a[1], -150) * 100)) for a in lev) + "}")
            rows_mp.append("  {" + ", ".join("{%d, %d}" % (q(a[0]), q(a[1])) for a in ph) + "}")
    if measured:
        eff = morph(measured, rows_m, rows_ml, rows_mp, first)
    p["_early"] = early_levels(rows_m[first:], rows_ml[first:], rows_mp[first:])
    # the partial's level becomes the modes' (summed as powers): what blending between keys, the
    # range cut and the key's loudness work from. analyze.py's was read at its own frequency, which
    # in the bass was often a few Hz off the partial, and up to 30 dB low there
    for v in range(len(lv)):
        lv[v] = [10 * math.log10(eff[v][c] + 1e-30) for c in (0, 1)]
    return first, len(rows_m) - first, dch, dev


def morph(measured, rows_m, rows_ml, rows_mp, first):
    """A partial's modes at the engine's 16 layers on a piano measured at fewer (measured: their engine
    layers), changed in place. Blended one by one, in dB and with the nearer layer's phases, modes that
    nearly cancel, and not in the same way at each measured layer, drop out between them (the Kawai's A1
    by 14 dB, its recordings rising all the way); taken whole from the nearer one, the tone jumps
    halfway. So the sets are blended as complex amplitudes:

    - each at one loudness (its power over the first 0.3 s, both mics);
    - the louder layer's turned by the one angle that brings it nearest the softer's, so what they share
      adds up; the turn is undone evenly on the way, so each measured layer keeps its own phases;
    - then moved per mic onto the line, in dB, between the two layers' levels over the first 0.3 s.

    The measured layers stay as they are. Returns the modes' power per layer and mic."""
    import re
    import numpy as np
    num = lambda rows: np.array([[float(x) for x in re.findall(r"-?\d+\.?\d*", r)] for r in rows])
    n = len(rows_m) - first
    m = num(rows_m[first:])
    lv = num(rows_ml[first:]).reshape(n, 16, 2) / 100
    ph = num(rows_mp[first:]).reshape(n, 16, 2) * math.pi / 127
    t = np.arange(0, 0.3, 0.001)
    e = np.exp(np.outer(t, m[:, 1] * math.log(10) / 20 + 2j * math.pi * m[:, 0]))
    z = 10 ** (lv / 20) * np.exp(1j * ph)                       # mode, layer, mic
    env = np.einsum("tm,mvc->tvc", e, z)
    power = (np.abs(env) ** 2).mean(0) + 1e-15                  # layer, mic
    for a, b in zip(measured, measured[1:]):
        na, nb = math.sqrt(power[a].sum()), math.sqrt(power[b].sum())
        turn = float(np.angle((env[:, a] * env[:, b].conj()).sum()))
        for v in range(a + 1, b):
            w = (v - a) / (b - a)
            mix = ((1 - w) * z[:, a] / na + w * np.exp(1j * turn) * z[:, b] / nb) * np.exp(-1j * turn * w)
            got = (np.abs(e @ mix) ** 2).mean(0) + 1e-15
            z[:, v] = mix * np.sqrt(power[a] ** (1 - w) * power[b] ** w / got)
    for v in range(measured[0]):
        z[:, v] = z[:, measured[0]]
    for v in range(measured[-1] + 1, 16):
        z[:, v] = z[:, measured[-1]]
    lv = np.maximum(20 * np.log10(np.abs(z) + 1e-12), -150)
    q = np.round(np.angle(z) / math.pi * 127).astype(int)
    for i in range(n):
        rows_ml[first + i] = "  {" + ", ".join("{%d, %d}" % (round(x * 100), round(y * 100)) for x, y in lv[i]) + "}"
        rows_mp[first + i] = "  {" + ", ".join("{%d, %d}" % (x, y) for x, y in q[i]) + "}"
    return (10 ** (lv / 10)).sum(0).tolist()


def early_levels(modes, levels, phases):
    """A partial's level over its first 0.3 s, [layer][mic] in hundredths of a dB, as the engine adds up its
    modes (their rows as written in the header): partialEarly."""
    import re
    import numpy as np
    num = lambda row: [float(x) for x in re.findall(r"-?\d+\.?\d*", row)]
    m = np.array([num(r) for r in modes])
    lv = np.array([num(r) for r in levels]).reshape(len(modes), 16, 2) / 100
    ph = np.array([num(r) for r in phases]).reshape(len(modes), 16, 2) * math.pi / 127
    t = np.arange(0, 0.3, 0.001)
    e = np.exp(np.outer(t, m[:, 1] * math.log(10) / 20 + 2j * math.pi * m[:, 0]))
    z = np.einsum("tm,mvc->tvc", e, 10 ** (lv / 20) * np.exp(1j * ph))
    return np.round(1000 * np.log10((np.abs(z) ** 2).mean(0) + 1e-15)).astype(int).tolist()


def spread(vals, virtual, mode="interp", fill=None):
    """A list over a piano's measured layers spread over the engine's 16 (src/PianoCommon.h). Each
    measured layer sits at its engine layer (virtual); between two, "interp" interpolates linearly
    (levels in dB, times), "nearest" takes the nearer one (phases, errors); outside them the end
    one holds. "place" puts each at its engine layer and `fill` elsewhere (the modes: the engine's
    layers between take the nearest fitted layer's modes, moved by the partial's level, as for any
    layer a fit left out: emit_modes)."""
    import numpy as np
    vals = list(vals)
    out = []
    for j in range(16):
        if mode == "place":
            out.append(vals[virtual.index(j)] if j in virtual else fill)
            continue
        if j <= virtual[0]:
            out.append(vals[0])
            continue
        if j >= virtual[-1]:
            out.append(vals[-1])
            continue
        i = max(i for i in range(len(virtual)) if virtual[i] <= j)
        if virtual[i] == j or mode == "nearest":
            out.append(vals[i] if j - virtual[i] <= virtual[i + 1] - j else vals[i + 1])
            continue
        w = (j - virtual[i]) / (virtual[i + 1] - virtual[i])
        a, b = np.asarray(vals[i], float), np.asarray(vals[i + 1], float)
        out.append(((1 - w) * a + w * b).tolist())
    return out


def spread_piano(d, virtual):
    """Every per-layer measurement of a piano measured at fewer layers, spread over the 16."""
    for k in d["keys"]:
        if k.get("attack_adjust"):
            k["attack_adjust"] = spread(k["attack_adjust"], virtual)
        for p in k["partials"]:
            lvm = p["levels"]                     # per measured layer
            p["levels"] = spread(p["levels"], virtual)
            if p.get("phases"):
                p["phases"] = spread(p["phases"], virtual, "nearest")
            if p.get("modes"):
                # A measured layer the fit left out takes its nearest fitted one's modes, moved by the
                # partial's level (as emit_modes does); then every mode's level is interpolated between
                # the measured layers like the partial's. (Taking the nearest measured layer's modes
                # instead, the mix of modes jumped halfway between two: C3's loudness fell 1 dB from
                # velocity 80 to 90.)
                fitted = p.get("fit_layers") or list(range(len(virtual)))
                for m in p["modes"]:
                    lv = []
                    for i in range(len(virtual)):
                        src = i if i in fitted else min(fitted, key=lambda u: abs(u - i))
                        lv.append([m["levels"][src][c] + lvm[i][c] - lvm[src][c] for c in (0, 1)])
                    m["levels"] = spread(lv, virtual)
                    m["phases"] = spread([m["phases"][i if i in fitted else min(fitted, key=lambda u: abs(u - i))]
                                          for i in range(len(virtual))], virtual, "nearest")
                p["fit_layers"] = list(range(16))
    d["layers"] = 16


NAMES = {"salamander": "Yamaha C5 (Salamander)", "iowa": "Steinway B (Iowa)", "kawai": "Kawai grand (VCSL)",
         "knight": "Knight upright (VCSL)", "steinway": "Steinway B 1890s (VCSL)",
         "steinwayd": "Steinway D (bitKlavier)", "steinwaydharp": "Steinway D (bitKlavier), harp",
         "steinwaydstage": "Steinway D (bitKlavier), stage lid", "steinwaydhouse": "Steinway D (bitKlavier), house"}   # display names of pianos whose JSON has no "name"
PIANO = None    # the piano's name in file and namespace names: its JSON's, without .json


BASE = None     # a microphone position's piano (the JSON's "base"): what it doesn't have is that piano's


def sibling(name):
    """<dir>/<piano>_<name>: a measurement next to the piano's main JSON."""
    import os
    if BASE and name in ("onset.json", "hammer.json", "point.json"):   # the strings' and the hammer's, not the microphones'
        return os.path.join(os.path.dirname(sys.argv[1]), f"{BASE}_{name}")
    return os.path.join(os.path.dirname(sys.argv[1]), f"{PIANO}_{name}")


def data_header(piano):
    """The data header's file name for a piano (the Salamander's keeps its first name)."""
    return "PianoData.h" if piano == "salamander" else piano.capitalize() + "Data.h"


SHARED = ("kLayerVel keys kPartials partials kModes modes onsetMs hammerFc strikeX strikeEps strikeLift surfF12 surfGamma "
          "surfKeySlope surfGammaSlope surfRigidHz surfMassHz surfMassSlope").split()


class Shared:
    """The data header's file, for a microphone position: leaves out the tables its piano has (SHARED)."""

    def __init__(self, f):
        self.f = f

    def write(self, text):
        import re
        if not re.match(r"constexpr (?:unsigned char|float|int|Key|Partial|Mode) (?:%s)\b" % "|".join(SHARED), text):
            self.f.write(text)

    def close(self):
        self.f.close()


def main():
    global PIANO, BASE
    import os
    PIANO = os.path.splitext(os.path.basename(sys.argv[1]))[0]
    d = json.load(open(sys.argv[1]))
    BASE = d.get("base")
    base_d = json.load(open(os.path.join(os.path.dirname(sys.argv[1]), f"{BASE}.json"))) if BASE else None
    base_keys = {k["key"]: k for k in base_d["keys"]} if BASE else {}
    virtual = d.get("virtual")       # measured at fewer layers than the engine's 16: their places
    if virtual:
        spread_piano(d, virtual)
    n_layers = d["layers"]
    mech_from = d.get("mech_from")
    import os
    if mech_from and os.path.exists(sibling("mech.json")) and os.path.exists(sibling("dampers.json")):
        mech_from = None   # measured from its own release recordings (tools/analyze_releases.py)
    surface_from = d.get("surface_from")
    display = d.get("name") or NAMES.get(PIANO, PIANO)
    source = d["source"]
    level_db = d.get("level_db", 0.0)   # the piano's level against the Salamander's (tools/level_piano.py)
    assert n_layers == 16, "PianoCommon.h stores 16 layers"
    out = open(sys.argv[2], "w")
    if BASE:
        out = Shared(out)
    keys = d["keys"]
    repair(keys)

    # tuning: cents of each key's actual fundamental, f0·sqrt(1+B), against equal temperament,
    # shifted so that A4 sits exactly on the reference pitch
    def fund_cents(k):
        f = k["f0"] * math.sqrt(1 + k["B"])
        return 1200 * math.log2(f / (440 * 2 ** ((k["key"] - 69) / 12)))
    cents = {k["key"]: fund_cents(k) for k in keys}
    ks = sorted(cents)
    if 69 in cents:
        ref = cents[69]
    else:
        lo = max(x for x in ks if x < 69); hi = min(x for x in ks if x > 69)
        ref = cents[lo] + (cents[hi] - cents[lo]) * (69 - lo) / (hi - lo)

    centers = [(lo + hi) / 2 for lo, hi in d["velRanges"]]

    import os
    opath = sibling("onset.json")
    onset_by_key = {o["key"]: o for o in json.load(open(opath))["keys"]} if os.path.exists(opath) else {}
    if virtual:
        for o in onset_by_key.values():
            o["tau"], o["delay"], o["err"] = spread(o["tau"], virtual), spread(o["delay"], virtual), spread(o["err"], virtual, "nearest")
    clean_onsets(onset_by_key, [k["key"] for k in keys])
    rows_k, rows_p, rows_l, rows_ph = [], [], [], []
    rows_m, rows_ml, rows_mp = [], [], []
    rows_e = []     # partialEarly: a piano whose modes play whole between layers ("whole_layers" in its JSON)
    for k in keys:
        first = len(rows_p)
        for p in sorted(k["partials"], key=lambda p: p["n"]):
            lv = [list(a) for a in p["levels"]]
            bk = base_keys.get(k["key"])
            bp = next(x for x in bk["partials"] if x["n"] == p["n"]) if bk else None
            if k.get("plain_db") and not p.get("modes"):   # tools/calibrate_plain.py
                lv = [[x + k["plain_db"] for x in a] for a in lv]
            if bp:   # the piano's own tables decide which partials there are
                p["phase"] = bp["phase"]
            if max(max(a) for a in (bp["levels"] if bp else lv)) < -96 - (bk.get("plain_db", 0.0) if bp and not bp.get("modes") else 0.0):
                continue                       # never above the noise
            drop = min(0.0, max(-60.0, p["drop"]))
            # The beat's depth is measured as one sinusoid at the strongest beat rate; a real unison's
            # three strings fluctuate more than that one component shows. BEAT_SCALE is calibrated
            # so the model's envelopes fluctuate as much as the recordings' (see the README).
            beat_db = min(p["beat_db"] * BEAT_SCALE, 14.0)
            shapes = p.get("shapes") or [p, p, p]
            arr = lambda key, f, clamp=lambda x: x: "{" + ", ".join(f % clamp(sh.get(key, -100.0)) for sh in shapes) + "}"
            # where the partial was found off the stiff-string line (analyze.py's refine_partials), the
            # engine moves it there: cents from what the engine computes from this key's pitch and B
            n = p["n"]
            f_eng = (440 * 2 ** ((k["key"] - 69) / 12) * 2 ** (cents[k["key"]] / 1200) *
                     n * math.sqrt((1 + k["B"] * n * n) / (1 + k["B"])))
            dev = max(-100.0, min(100.0, 1200 * math.log2(p["f"] / f_eng))) if p.get("f_measured") else 0.0
            dl = onset_by_key.get(k["key"], {}).get("delay", [0.0] * len(lv))
            fm, nm, dch = len(rows_m), 0, 0.0
            if p.get("modes") and not k.get("modes_off") and not NO_MODES:
                fm, nm, dch, dev = emit_modes(p, lv, dl, f_eng, rows_m, rows_ml, rows_mp, k, virtual, (bk, bp) if bp else None)
            # a wide cluster (the treble's unisons: at least 15 % of the power off the main component,
            # spread over 6 Hz or more) is played as its components; narrower ones keep the beat model
            cl = p.get("cluster")
            cc, cw = [0.0] * 4, [0.0] * 4
            nc = 0
            if cl:
                hz = [p["f"] * (2 ** (c / 1200) - 1) for c in cl["cents"]]
                if 1 - max(cl["share"]) >= 0.15 and max(hz) - min(hz) >= 6.0:
                    nc = len(cl["cents"])
                    cc[:nc], cw[:nc] = cl["cents"], cl["share"]
            rows_p.append("  {%d, %s, %s, %s, %.3ff, %.2ff, %.4ff, %s, %s, %.2ff, %d, {%s}, {%s}, %d, %d, %.3ff}" % (
                p["n"], arr("s1", "%.3ff"), arr("s2", "%.3ff"), arr("drop", "%.2ff", lambda x: min(0.0, max(-60.0, x))),
                p["beat"], beat_db, p["phase"], arr("x0", "%.2ff"), arr("s0", "%.1ff"), dev, nc,
                ", ".join("%.2ff" % c for c in cc), ", ".join("%.3ff" % w for w in cw), fm, nm, dch))
            p["_levels"] = lv
            if d.get("whole_layers") or virtual:
                rows_e.append("  {" + ", ".join("{%d, %d}" % tuple(a) for a in p.get("_early") or [[0, 0]] * 16) + "}")
            rows_l.append("  {" + ", ".join("{%d, %d}" % (round(max(a[0], -150) * 100), round(max(a[1], -150) * 100))
                                             for a in lv) + "}")
            phs = p.get("phases") or [[-math.pi / 2, -math.pi / 2 + p["phase"]]] * len(lv)
            # the engine starts the swell at its t = 0; the recordings' swell starts `delay` in,
            # so advance each phase to that moment
            phs = [[a[0] + 2 * math.pi * p["f"] * dl[i], a[1] + 2 * math.pi * p["f"] * dl[i]] for i, a in enumerate(phs)]
            q = lambda x: max(-127, min(127, round(math.remainder(x, 2 * math.pi) / math.pi * 127)))
            rows_ph.append("  {" + ", ".join("{%d, %d}" % (q(a[0]), q(a[1])) for a in phs) + "}")
        # loudness of each layer: the power sum of every partial, both mics averaged
        loud = []
        for v in range(d["layers"]):
            pw = sum((10 ** (p.get("_levels", p["levels"])[v][0] / 10) + 10 ** (p.get("_levels", p["levels"])[v][1] / 10)) / 2
                     for p in k["partials"])
            loud.append(10 * math.log10(pw + 1e-15))
        rows_k.append("  {%d, %.3ff, %.4ef, %d, %d, {%s}}" % (k["key"], cents[k["key"]] - ref, k["B"], first,
                                                           len(rows_p) - first, ", ".join("%.2ff" % x for x in loud)))

    out.write("// Generated by tools/make_header.py from measurements of the\n")
    out.write(f"// {d['source']}.\n// Do not edit by hand.\n#pragma once\n\n#include \"PianoCommon.h\"\n\n")
    if BASE:
        # the strings and the hammer are the piano's: its tables, checked to be the same row by row
        have = open(os.path.join(os.path.dirname(sys.argv[2]), data_header(BASE))).read()
        for what, rows in (("partials", rows_p), ("modes", rows_m)):
            assert "{\n" + ",\n".join(rows) + "\n}" in have, f"{what} differ from {BASE}'s: make its header first"
        out.write(f"#include \"{data_header(BASE)}\"\n\n")
    out.write(f"namespace piano_data {{\nnamespace {PIANO} {{\n\n")
    if BASE:
        out.write("// a microphone position: the strings, the hammer and the keys are the piano's own\n")
        out.write("".join(f"using {BASE}::{t};\n" for t in SHARED) + "\n")
    out.write(f"static_assert(kKeys == {len(keys)} && kLayers == {d['layers']}, \"PianoCommon.h's shapes\");\n")
    out.write("// MIDI velocity at the middle of each recorded layer\n")
    out.write("constexpr float kLayerVel[kLayers] = {" + ", ".join("%.1ff" % c for c in centers) + "};\n\n")
    out.write("constexpr Key keys[kKeys] = {\n" + ",\n".join(rows_k) + "\n};\n\n")
    out.write(f"constexpr int kPartials = {len(rows_p)};\n")
    out.write("constexpr Partial partials[kPartials] = {\n" + ",\n".join(rows_p) + "\n};\n\n")
    out.write("// starting level of each partial per layer and mic (left, right), in hundredths of a dB\n")
    out.write("constexpr short levels[kPartials][kLayers][2] = {\n" + ",\n".join(rows_l) + "\n};\n\n")
    out.write("// phase of each partial at the strike per layer and mic (cosine reference), in steps of pi/127\n")
    out.write("constexpr signed char phases[kPartials][kLayers][2] = {\n" + ",\n".join(rows_ph) + "\n};\n\n")
    out.write(f"constexpr int kModes = {max(1, len(rows_m))};\n")
    out.write("constexpr Mode modes[kModes] = {\n" + (",\n".join(rows_m) or "  {0, 0}") + "\n};\n")
    out.write("// each mode's level per layer and mic at the engine's t = 0 (the swell's start), hundredths of a dB\n")
    out.write("constexpr short modeLevels[kModes][kLayers][2] = {\n" + (",\n".join(rows_ml) or "  {}") + "\n};\n")
    out.write("// and its phase there (cosine reference), in steps of pi/127\n")
    out.write("constexpr signed char modePhases[kModes][kLayers][2] = {\n" + (",\n".join(rows_mp) or "  {}") + "\n};\n\n")
    # the strike's noise (tools/analyze_noise.py), if measured
    import os
    npath = sibling("noise.json")
    if os.path.exists(npath):
        nz = json.load(open(npath))
        if virtual:
            for n in nz["keys"]:
                n["levels"] = spread(n["levels"], virtual)
        bands = nz["bands"]
        byk = {k["key"]: k for k in nz["keys"]}
        M = band_matrix(bands, 48000.0)
        rows_nl, rows_nd, rows_nd2, rows_ndr = [], [], [], []
        for k in keys:
            n = byk[k["key"]]
            dec, cut = [], []
            f0 = k["f0"]
            for b, d in enumerate(n["decay"]):
                if bands[b] * 2 <= f0 * 0.9:
                    # below the fundamental: no partials here, so this is the knock itself
                    dec.append(min(max(d, -1500.0), -40.0))
                    cut.append(0.0 if n.get("between") else 18.0 * min(max((d + 40.0) / 35.0, 0.0), 1.0))
                else:
                    dec.append(min(max(d, -1500.0), -60.0))
                    # Where the analysis could measure between the partials (all but the lowest keys),
                    # the residual is already only what lies between them. Elsewhere, a residual that
                    # fades like a string is partial energy the analysis didn't account for, not
                    # knock: what decays slower than 60 dB/s is cut 25 dB.
                    cut.append(0.0 if n.get("between") else 25.0 * min(max((d + 150.0) / 90.0, 0.0), 1.0))
            # the knock's slower part fades at least 40 dB/s: anything slower is the body's or the strings',
            # and the strike noise, unlike them, isn't stopped by the damper
            dec2 = [min(max(d, -300.0), -40.0) for d in n.get("decay2", n["decay"])]
            drop = [min(max(d, -60.0), 0.0) for d in n.get("drop", [0.0] * len(bands))]
            # corrections from tools/calibrate_noise.py: the knock (a1) and its slower part (a2), dB
            a1s, a2s = n.get("adjust1", [0.0] * len(bands)), n.get("adjust2", [0.0] * len(bands))
            shift = []
            for b in range(len(bands)):
                d = 10 ** (drop[b] / 20)
                g1, g2 = (1 - d) * 10 ** (a1s[b] / 20), d * 10 ** (a2s[b] / 20)
                shift.append(20 * math.log10(max(g1 + g2, 1e-9)))
                drop[b] = min(0.0, max(-60.0, 20 * math.log10(max(g2 / max(g1 + g2, 1e-9), 1e-3))))
            lv = []
            for layer in n["levels"]:
                mics = []
                for mic in layer:
                    target = [max(min(x - cut[b] + shift[b], 0), -150) for b, x in enumerate(mic)]
                    g = solve_gains(M, target)
                    mics.append("{" + ", ".join(str(round(v * 100)) for v in g) + "}")
                lv.append("{" + ", ".join(mics) + "}")
            rows_nl.append("  {" + ", ".join(lv) + "}")
            rows_nd.append("  {" + ", ".join("%.1ff" % d for d in dec) + "}")
            rows_nd2.append("  {" + ", ".join("%.1ff" % d for d in dec2) + "}")
            rows_ndr.append("  {" + ", ".join("%.1ff" % d for d in drop) + "}")
        assert len(bands) == 10 and abs(bands[0] - 31.25) < 1e-9, "PianoCommon.h's noise bands"
        out.write(f"// The strike's noise (hammer, action, soundboard knock): octave bands from {bands[0]:g} Hz\n")
        out.write("// gain of each band's noise at the strike per key, layer and mic (hundredths of a dB), solved so\n"
                  "// that the bands together, with their filters' overlap, give the measured spectrum\n")
        out.write("constexpr short noiseLevels[kKeys][kLayers][2][kNoiseBands] = {\n" + ",\n".join(rows_nl) + "\n};\n")
        out.write("// decay per key and band (dB/s): the knock, then (noiseDrop dB down at the strike) a slower part\n")
        out.write("constexpr float noiseDecay[kKeys][kNoiseBands] = {\n" + ",\n".join(rows_nd) + "\n};\n")
        out.write("constexpr float noiseDecay2[kKeys][kNoiseBands] = {\n" + ",\n".join(rows_nd2) + "\n};\n")
        out.write("constexpr float noiseDrop[kKeys][kNoiseBands] = {\n" + ",\n".join(rows_ndr) + "\n};\n\n")
    # the body's ring (tools/analyze_body.py)
    bpath = sibling("body.json")
    bd = {b["key"]: b for b in json.load(open(bpath))["keys"]}
    c3 = min(k for k in bd if k >= 48)   # C3, or the key that stands for it (the Knight's C#3)
    bands_hz = json.load(open(bpath))["bands"]
    if virtual:
        # Below C3 the ring is C3's (below), but a piano with fewer layers took its soft layers' ring
        # from its loudest, moved by the partials (analyze_body.py): a bass key takes C3's loudest
        # layer's ring moved by its own partials, band by band. With C3's soft layers instead, the
        # Kawai's bass at 90-110 rang 10-17 dB over its recordings at 2-8 kHz (C3's middle layers
        # are nearly as loud as its loudest; the bass's top bands fall 20 dB), heard as a rattle.
        by_key = {k["key"]: k for k in keys}
        top = len(bd[c3]["levels"]) - 1

        def band_db(k, layer, mic, lo=None):
            """the partials' power in the octave band from lo (all of them without), at a measured
            layer: the keys' levels are already spread over the engine's layers"""
            ps = [p for p in k["partials"] if lo is None or lo <= p["f"] < 2 * lo]
            v = virtual[layer]
            return 10 * math.log10(sum(10 ** (p["levels"][v][mic] / 10) for p in ps) + 1e-30) if ps else None

        for key, b in bd.items():
            if key >= c3:
                continue
            k, c3_top = by_key[key], bd[c3]["levels"][top]
            lv = []
            for layer in range(top + 1):
                mics = []
                for mic in range(2):
                    total = band_db(k, layer, mic) - band_db(k, top, mic)
                    row, last = [], total
                    for bi, lo in enumerate(bands_hz):
                        a, t = band_db(k, layer, mic, lo), band_db(k, top, mic, lo)
                        if a is not None and t is not None:
                            last = a - t
                        row.append(c3_top[mic][bi] + last if c3_top[mic][bi] > -140 else -150.0)
                    mics.append(row)
                lv.append(mics)
            b["own_levels"] = lv
        for b in bd.values():
            b["levels"] = spread(b["levels"], virtual)
            if "own_levels" in b:
                b["own_levels"] = spread(b["own_levels"], virtual)
    nb = len(json.load(open(bpath))["bands"])
    Mb = band_matrix(json.load(open(bpath))["bands"], 48000.0)
    rows_bl, rows_bd = [], []
    nz_adj = {}
    if os.path.exists(npath):
        nzk = json.load(open(npath))["keys"]
        nz_adj = {n["key"]: n.get("adjust_body", [0.0] * nb) for n in nzk}
        nz_dec = {n["key"]: n.get("adjust_body_decay", [0.0] * nb) for n in nzk}
    for k in keys:
        # below C3 the partials are too dense to tell the ring from the strings: use C3's
        src = bd[k["key"]] if k["key"] >= c3 else bd[c3]
        own = bd[k["key"]].get("own_levels")
        badj = nz_adj.get(k["key"], [0.0] * nb)      # tools/calibrate_noise.py's correction
        # a band that doesn't fade (> -5 dB/s) is the recordings' floor, not ring
        dead = [d > -5.0 for d in src["decay"]]
        lv = []
        for layer in own or src["levels"]:
            mics = []
            for mic in layer:
                target = [(-150.0 if dead[b] or x < -95 else x + badj[b]) for b, x in enumerate(mic)]
                g = solve_gains(Mb, target) if max(target) > -140 else [-150.0] * nb
                mics.append("{" + ", ".join(str(round(max(v, -150) * 100)) for v in g) + "}")
            lv.append("{" + ", ".join(mics) + "}")
        rows_bl.append("  {" + ", ".join(lv) + "}")
        ddec = nz_dec.get(k["key"], [0.0] * nb) if nz_adj else [0.0] * nb
        rows_bd.append("  {" + ", ".join("%.1ff" % min(max(d + ddec[b], -120.0), -5.0) for b, d in enumerate(src["decay"])) + "}")
    out.write("// the body's ring after the strike (soundboard, case, room): band gains per key, layer, mic\n")
    out.write("// (hundredths of a dB, solved like the strike noise's), and decay per key and band (dB/s)\n")
    out.write("constexpr short bodyLevels[kKeys][kLayers][2][kNoiseBands] = {\n" + ",\n".join(rows_bl) + "\n};\n")
    out.write("constexpr float bodyDecay[kKeys][kNoiseBands] = {\n" + ",\n".join(rows_bd) + "\n};\n\n")
    out.write("// how long each key takes to swell in at the strike, per layer (ms, τ of 1 − e^{−t/τ})\n")
    rows_o = []
    for k in keys:
        taus = onset_by_key.get(k["key"], {}).get("tau", [0.003] * n_layers)
        rows_o.append("  {" + ", ".join("%.2ff" % (t * 1000) for t in taus) + "}")
    out.write("constexpr float onsetMs[kKeys][kLayers] = {\n" + ",\n".join(rows_o) + "\n};\n\n")
    # the hammer's spectral corner per key and layer (tools/analyze_hammer.py); keys it couldn't
    # fit (too few partials) take the nearest fitted key's
    hpath = sibling("hammer.json")
    hk = {h["key"]: h["fc"] for h in json.load(open(hpath))["keys"]} if os.path.exists(hpath) else {}
    if virtual:   # the corner interpolated in log frequency
        hk = {key: [math.exp(v) for v in spread([math.log(f) for f in fc], virtual)] for key, fc in hk.items()}
    rows_h = []
    for k in keys:
        fc = hk.get(k["key"]) or (hk[min(hk, key=lambda x: abs(x - k["key"]))] if hk else [24000.0] * n_layers)
        rows_h.append("  {" + ", ".join("%.1ff" % v for v in fc) + "}")
    out.write("// the hammer's spectrum, 1 / (1 + (f / fc)^2): its corner per key and layer (Hz), from how the\n"
              "// partials brighten from soft to loud (a faster hammer is a shorter contact); Hardness moves it\n")
    out.write("constexpr float hammerFc[kKeys][kLayers] = {\n" + ",\n".join(rows_h) + "\n};\n\n")
    # where the hammer strikes each key's string and how deep its comb's notches are
    # (tools/analyze_point.py); without the file, the old single reference
    ppath = sibling("point.json")
    pk = {h["key"]: h for h in json.load(open(ppath))["keys"]} if os.path.exists(ppath) else {}
    out.write("// the strike point per key (fraction of the string's length) and the floor of its comb, sin²(nπx) + ε²\n"
              "// past the first antinode: measured from the partials in the low bass, a design value above\n"
              "// (tools/analyze_point.py). Strike Point moves x from here; at its default nothing changes\n")
    out.write("constexpr float strikeX[kKeys] = {" + ", ".join("%.5ff" % pk.get(k["key"], {}).get("x", 0.12) for k in keys) + "};\n")
    out.write("constexpr float strikeEps[kKeys] = {" + ", ".join("%.3ff" % pk.get(k["key"], {}).get("eps", 0.55) for k in keys) + "};\n\n")
    rows_lift = []
    for k in keys:
        lift = pk.get(k["key"], {}).get("lift", {})
        for p in sorted(k["partials"], key=lambda p: p["n"]):
            if "_levels" in p:                 # the partials the table holds, in its order
                rows_lift.append(round(lift.get(str(p["n"]), 0.0)))
    assert len(rows_lift) == len(rows_p)
    out.write("// how far each partial sits below its neighbours on the recordings (dB; measured keys only): the\n"
              "// most Strike Point gives it back when the hammer moves off its node\n")
    out.write("constexpr unsigned char strikeLift[kPartials] = {\n" +
              "\n".join("  " + ", ".join(str(v) for v in rows_lift[i:i + 40]) + "," for i in range(0, len(rows_lift), 40)) + "\n};\n\n")
    # the hammer's surface (tools/analyze_surface.py, from the simulated hammer): the felt's force
    # spectrum per layer, a rigid surface's corner and the corner of the hammer's mass
    spath = sibling("surface.json")
    if not os.path.exists(spath) and surface_from:   # not simulated for this piano: another's
        spath = os.path.join(os.path.dirname(sys.argv[1]), f"{surface_from}_surface.json")
    assert os.path.exists(spath), spath + " (tools/analyze_surface.py): every Instrument has a surface"
    if os.path.exists(spath):
        sf = json.load(open(spath))
        out.write("// The hammer's surface (tools/analyze_surface.py; docs/MODEL.md). The force's spectrum, in dB against its\n"
                  "// level at low frequencies: felt −12 (f / f12)^γ, per layer at C4, with f12 × e^(surfKeySlope (key − 60))\n"
                  "// and γ + surfGammaSlope (key − 60) along the keyboard; a rigid surface −10 log10(1 + (f / surfRigidHz)²);\n"
                  "// the hammer's mass, a shelf from surfMassHz at C4, × e^(surfMassSlope (key − 60)) along the keyboard\n")
        out.write("constexpr float surfF12[kLayers] = {" + ", ".join("%.1ff" % v for v in sf["f12"]) + "};\n")
        out.write("constexpr float surfGamma[kLayers] = {" + ", ".join("%.3ff" % v for v in sf["gamma"]) + "};\n")
        out.write("constexpr float surfKeySlope = %.6ff, surfGammaSlope = %.6ff, surfRigidHz = %.1ff, surfMassHz = %.1ff, surfMassSlope = %.6ff;\n\n"
                  % (sf["f12_per_key"], sf["gamma_per_key"], sf["rigid_hz"], sf["mass_hz_c4"], sf["mass_per_key"]))
    if rows_e:
        out.write("// each partial's level over its first 0.3 s as its modes add up, per layer and mic (hundredths of a dB)\n")
        out.write("constexpr short partialEarly[kPartials][kLayers][2] = {\n" + ",\n".join(rows_e) + "\n};\n\n")
    if not mech_from:
        write_mech(out, sibling("mech.json"))
        write_dampers(out, sibling("dampers.json"))
    out.write(f"}}  // namespace {PIANO}\n}}  // namespace piano_data\n")
    out.close()
    name = os.path.basename(sys.argv[2])
    assert name.endswith("Data.h"), "the data header's name ends in Data.h"
    write_strike(sibling("strike.npz"), [k["key"] for k in keys],
                 os.path.join(os.path.dirname(sys.argv[2]), name[:-len("Data.h")] + "Strike.h"), name,
                 display, mech_from, source, virtual, level_db,
                 fall="fall" in json.load(open(sibling("dampers.json")))["tables"] if not mech_from else False,
                 whole=bool(rows_e))
    print(f"{len(keys)} keys, {len(rows_p)} partials")


def write_strike(path, key_list, out_path, data_name, name, mech_from, source, virtual=None, level_db=0.0, fall=False, whole=False):
    """The strike as recorded (tools/analyze_strike.py), into its own header next to the data's:
    one response per measured key from A2 up, per mic, 16-bit, with its level per layer, mic and
    window (the knock, then its slower part). Keys without one keep the band noise. The header ends
    with the piano's Instrument: every table of its own, and mech_from's mechanical noises."""
    import os
    import numpy as np
    have = os.path.exists(path)
    z = dict(np.load(path)) if have else None
    if have and virtual and z["shelf"].shape[1] != 16:   # measured at fewer layers: spread over the 16
        for f in ("shelf", "gain", "levels"):
            z[f] = np.array([spread(list(r), virtual) for r in z[f]])
    idx = {int(k): i for i, k in enumerate(z["keys"])} if have else {}
    n = len(idx)
    L = int(z["data"].shape[2]) if have else 1
    with open(out_path, "w") as o:
        o.write(f"// Generated by tools/make_header.py from tools/{os.path.basename(path)} (tools/analyze_strike.py):\n"
                f"// excerpts of the {source}, each key's strike\n"
                "// with its partials notched out. Do not edit by hand.\n#pragma once\n\n")
        o.write(f"#include \"{data_name}\"\n")
        if mech_from:
            o.write(f"#include \"{data_header(mech_from)}\"   // its mechanical noises and dampers\n")
        o.write(f"\nnamespace piano_data {{\nnamespace {PIANO} {{\n\n")
        o.write(f"constexpr int kStrikeRate = {int(z['rate']) if have else 48000};\n")
        o.write(f"constexpr int kStrikes = {max(n, 1)};\nconstexpr int kStrikeLen = {L};\n")
        o.write("// per header key: its response, or -1 (band noise)\n")
        o.write("constexpr signed char strikeIndex[" + str(len(key_list)) + "] = {" +
                ", ".join(str(idx.get(k, -1)) for k in key_list) + "};\n")
        o.write("// per response: sample scale, and where it starts in the engine's time (samples at kStrikeRate;\n"
                "// negative: its first samples are skipped)\n")
        o.write("constexpr float strikeScale[kStrikes] = {" + (", ".join("%.4ef" % s for s in z["scale"]) if have else "0.f") + "};\n")
        o.write("constexpr short strikeStart[kStrikes] = {" + (", ".join(str(int(s)) for s in z["start"]) if have else "0") + "};\n")
        o.write("// the strike's brightness, as the felt's: a first-order high shelf, its corner per response (Hz)\n"
                "// and its gain per layer (hundredths of a dB; 0 at layer 13, the response's own)\n")
        o.write("constexpr float strikeFc[kStrikes] = {" + (", ".join("%.1ff" % f for f in z["fc"]) if have else "1000.f") + "};\n")
        o.write("constexpr short strikeShelf[kStrikes][16] = {" + (", ".join("{" + ", ".join(str(round(v * 100)) for v in g) + "}" for g in z["shelf"]) if have else "{}") + "};\n")
        o.write("// per response, layer, mic and window (the knock, 0-40 ms; its slower part, 40-150 ms), hundredths\n"
                "// of a dB: the gain that takes the shelved response to the recording's level (strikeGain), and\n"
                "// that level (strikeLevels), for blending between two keys\n")
        rows = []
        for w in (z["gain"] if have else [np.full((16, 2, 2), -150.0)]):
            rows.append("  {" + ", ".join("{" + ", ".join("{%d, %d}" % tuple(round(v * 100) for v in m) for m in lay) + "}" for lay in w) + "}")
        o.write("constexpr short strikeGain[kStrikes][16][2][2] = {\n" + ",\n".join(rows) + "\n};\n")
        rows = []
        for w in (z["levels"] if have else [np.full((16, 2, 2), -150.0)]):
            rows.append("  {" + ", ".join("{" + ", ".join("{%d, %d}" % tuple(round(v * 100) for v in m) for m in lay) + "}" for lay in w) + "}")
        o.write("constexpr short strikeLevels[kStrikes][16][2][2] = {\n" + ",\n".join(rows) + "\n};\n")
        if BASE:   # a microphone position: at 8 bits, each block of 32 samples on its own scale (Instrument::strikePacked)
            assert L % 32 == 0
            blocks = z["data"].astype(float).reshape(n, 2, L // 32, 32)
            peak = np.minimum(np.maximum(np.abs(blocks).max(3), 1), 32767)
            packed = np.clip(np.round(blocks / peak[..., None] * 127), -127, 127).astype(int).reshape(n, 2, L)
            o.write("constexpr short strikePeak[kStrikes][2][kStrikeLen / kStrikeBlock] = {\n")
            for d in peak.astype(int):
                o.write("  {" + ", ".join("{" + ",".join(map(str, ch)) + "}" for ch in d) + "},\n")
            o.write("};\nconstexpr signed char strikePacked[kStrikes][2][kStrikeLen] = {\n")
            for d in packed:
                o.write("  {" + ", ".join("{" + ",".join(map(str, ch)) + "}" for ch in d) + "},\n")
        else:
            o.write("constexpr short strikeData[kStrikes][2][kStrikeLen] = {\n")
            for d in (z["data"] if have else [np.zeros((2, 1), np.int16)]):
                o.write("  {" + ", ".join("{" + ",".join(str(int(v)) for v in ch) + "}" for ch in d) + "},\n")
        o.write("};\n\n")
        m = f"{mech_from}::" if mech_from else ""
        o.write(f"// the {name}, as the engine reads it (src/Instruments.h)\n")
        o.write("constexpr Instrument instrument{\n"
                f"  \"{name}\", {level_db:.2f}f, kLayerVel, keys, kPartials, partials, levels, phases,\n"
                "  kModes, modes, modeLevels, modePhases,\n"
                "  noiseLevels, noiseDecay, noiseDecay2, noiseDrop, bodyLevels, bodyDecay, onsetMs, hammerFc,\n"
                "  strikeX, strikeEps, strikeLift, surfF12, surfGamma, surfKeySlope, surfGammaSlope, surfRigidHz, surfMassHz, surfMassSlope,\n"
                f"  {m}kMechFrameS, {m}kReleaseFrames, {m}kPedalDownFrames, {m}kPedalUpFrames,\n"
                f"  &{m}releaseEnv[0][0], {m}releaseLevels, &{m}pedalDownEnv[0][0], {m}pedalDownLevels, &{m}pedalUpEnv[0][0], {m}pedalUpLevels,\n"
                f"  {m}pedalRing, {m}damperDelayMs, {m}damperDepth, {m}damperRing,\n"
                "  kStrikeRate, kStrikes, kStrikeLen, strikeIndex, strikeScale, strikeStart, strikeFc, strikeShelf, strikeGain,\n"
                f"  strikeLevels, {'nullptr' if BASE else '&strikeData[0][0][0]'},\n"
                + (f"  damperFall, damperDelayLoud, damperFallLoud, {{kDamperLayers[0], kDamperLayers[1]}},\n" if fall else
                   "  nullptr, nullptr, nullptr, {0, 15},\n" if whole else "") +
                ("  partialEarly,\n" if whole else "") + ("  &strikePacked[0][0][0], &strikePeak[0][0][0],\n" if BASE else "") +
                "};\n\n")
        o.write(f"}}  // namespace {PIANO}\n}}  // namespace piano_data\n")


if __name__ == "__main__":
    main()
