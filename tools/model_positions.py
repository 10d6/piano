#!/usr/bin/env python3
"""Microphone positions for the grands that were recorded from one place: modelled, not recorded.

    python3 -I tools/model_positions.py             # writes src/ModelledMics.h from the pianos' headers
    python3 -I tools/model_positions.py --levels build/piano_render   # as loud as recorded; then write and build again
    python3 -I tools/model_positions.py --check     # the method on the Steinway D, against its real positions

The Yamaha, the Iowa and 1890s Steinways and the Kawai were each recorded with a pair close over the strings,
as the Steinway D's Harp pair was. The D's other pairs heard the same strikes, so they say what moving from
there does. Only what belongs to the place is taken from the D; the rest stays the piano's own:

- **Tone and distance**: how a pair hears each region of the spectrum and the keyboard against Harp, smooth in
  frequency and key.
- **Each partial's own gain.** Partials stand unevenly around that curve, and most of the unevenness belongs to
  the strings and the soundboard: it is there at every position (`share`, measured on the D, about 0.8). The
  rest belongs to the place. So a partial keeps `share` of its own unevenness, and takes the D's for the rest:
  the D's partial of the same number and key, less `share` of what it is at Harp. The result is as uneven
  as a recording from there, no more; which partial stands out is the D's, not this piano's.
- **Left and right**: the level and phase between the two microphones, taken from the D's pair there (the
  source cancels out of that ratio).
- **Body, strike noise, recorded strike**: moved by the D's own change, band by band, smoothed over the keys.
  The recorded strike only in level, per mic, for its first 40 ms and after: its spectrum changes by 3 dB at most.
- **Even keys**: what the partials' gains do to a whole key's loudness is taken out, so the keyboard stays as even
  as it was recorded: a real position's unevenness is a fact, an invented one a fault.

One gain and one turn per partial and mic, the same at every velocity (as on the D). A partial's modes move
together, so its beating and decay stay the piano's own.
"""
import json
import re
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))   # (python3 -I leaves the script's folder out)
import strike_code

SRC = Path(__file__).resolve().parent.parent / "src"
GRANDS = {"salamander": "Piano", "iowa": "Iowa", "kawai": "Kawai", "steinway": "Steinway"}
REF, PLACES = "Steinwaydharp", {"lip": "Steinwayd", "stage": "Steinwaydstage", "house": "Steinwaydhouse"}
SHAPES = {"levels": (16, 2), "phases": (16, 2), "modeLevels": (16, 2), "modePhases": (16, 2), "modes": (2,),
          "bodyLevels": (16, 2, 10), "noiseLevels": (16, 2, 10), "bodyDecay": (10,), "strikeLevels": (16, 2, 2), "strikeGain": (16, 2, 2),
          "strikeIndex": (), "strikeScale": (), "strikeStart": ()}
T = np.arange(0, 0.3, 0.01)          # a partial's level: over its first 0.3 s
LOUD = slice(7, 16)                  # the layers read (the soft ones' faint partials are noise)
OCT, SEMI = 0.35, 5.0                # the smooth curve's widths: octaves and semitones
CLIP = 15.0                          # dB: a partial further off the curve than this is a node, not a colour


def body_of(text, name):
    i = text.index(f" {name}[")
    a = text.index("= {", i) + 2
    b = text.index("};", a)
    return text[a:b]


def numbers(s):
    return np.array(re.findall(r"-?\d+\.?\d*(?:e-?\d+)?", s.replace("f", "")), float)


class Piano:
    """One header's tables: what the engine plays."""

    def __init__(self, stem):
        text = (SRC / f"{stem}Data.h").read_text() + (SRC / f"{stem}Strike.h").read_text()
        own = text
        if f" partials[" not in text:                     # a position of the D: its strings are the D's
            text += (SRC / "SteinwaydData.h").read_text()
        for name, shape in SHAPES.items():
            v = numbers(body_of(own if f" {name}[" in own else text, name))
            setattr(self, name, v.reshape((-1,) + shape))
        self.keys = [(int(a[0]), a[1], a[2], int(a[3]), int(a[4])) for a in
                     (numbers(l) for l in body_of(text, "keys").split("\n") if l.strip().startswith("{") and len(l) > 20)]
        rows = [numbers(l) for l in body_of(text, "partials").split("\n") if len(l) > 40]
        self.n = np.array([int(r[0]) for r in rows])
        self.fm, self.nm = np.array([int(r[-3]) for r in rows]), np.array([int(r[-2]) for r in rows])
        self.key, self.f = np.zeros(len(rows), int), np.zeros(len(rows))
        for note, cents, B, first, count in self.keys:
            s = slice(first, first + count)
            n = self.n[s]
            self.key[s] = note
            self.f[s] = 440 * 2 ** ((note - 69 + cents / 100) / 12) * n * np.sqrt((1 + B * n * n) / (1 + B))
        self.index = {(k, n): i for i, (k, n) in enumerate(zip(self.key, self.n))}
        self.amp = self.partials()
        P = (np.abs(self.amp) ** 2).mean(3)                # partial, layer, mic
        L = 10 * np.log10(P + 1e-20)
        self.level = np.median(L[:, LOUD], 1)              # per mic
        self.mono = 10 * np.log10((10 ** (self.level / 10)).mean(1))
        self.side = self.level[:, 0] - self.level[:, 1]
        c = np.einsum("pvt,pvt->pv", self.amp[:, :, 1], self.amp[:, :, 0].conj()) / np.sqrt(P[:, :, 0] * P[:, :, 1] + 1e-40) / len(T)
        self.turn = np.angle(c[:, LOUD].sum(1))            # the right mic's phase against the left's
        d, peak = strike_code.read(own)
        if peak is not None:
            d = d.reshape(-1, 2, 450, 32) * peak.reshape(-1, 2, 450, 1) / 127
        self.strike = d.reshape(-1, 2, 14400) * self.strikeScale[:, None, None]

    def partials(self):
        out = np.zeros((len(self.n), 16, 2, len(T)), complex)
        ph = np.pi / 127
        for i in range(len(self.n)):
            if self.nm[i]:
                s = slice(self.fm[i], self.fm[i] + self.nm[i])
                a = 10 ** (self.modeLevels[s] / 2000) * np.exp(1j * self.modePhases[s] * ph)
                e = np.exp(np.outer(self.modes[s, 1] * np.log(10) / 20 + 2j * np.pi * self.modes[s, 0], T))
                out[i] = np.einsum("mvc,mt->vct", a, e)
            else:
                out[i] = (10 ** (self.levels[i] / 2000) * np.exp(1j * self.phases[i] * ph))[..., None]
        return out


def curve(f0, k0, y0, f, k, own=False):
    """y0 at partials (f0, k0), smoothed over frequency and key, read at (f, k). own: leave each point itself out."""
    x0, x = np.log2(f0), np.log2(f)
    out = np.empty(len(x))
    for i in range(len(x)):
        d = ((x0 - x[i]) / OCT) ** 2 + ((k0 - k[i]) / SEMI) ** 2
        w = np.exp(-0.5 * (d - d.min()))
        if own:
            w[i] = 0
        out[i] = (w * y0).sum() / w.sum()
    return out


def uneven(p):
    return np.clip(p.mono - curve(p.f, p.key, p.mono, p.f, p.key, own=True), -CLIP, CLIP)


def share_of(a, b, f, at):
    """How much of a partial's unevenness at one place (a) is there at another (b): a slope, smooth over frequency."""
    x, y = np.log2(f), np.log2(at)
    w = np.exp(-0.5 * ((x[None] - y[:, None]) / 0.7) ** 2)
    return (w * a * b).sum(1) / (w * a * a).sum(1)


def donors(p, d):
    """For each partial, the D's: the same number at the nearest key, or where the D has none, one near it in
    frequency and key (by its numbers, so always the same one)."""
    dk = np.array(sorted({int(k) for k in d.key}))
    out = []
    for i in range(len(p.n)):
        k = int(dk[np.abs(dk - p.key[i]).argmin()])
        j = d.index.get((k, p.n[i]))
        if j is None:
            c = np.argsort(np.abs(np.log2(d.f / p.f[i])) / 0.2 + np.abs(d.key - p.key[i]) / 6)[:12]
            j = int(c[(p.n[i] * 7919 + p.key[i] * 104729) % 12])
        out.append(j)
    return np.array(out)


def a_weight(f):
    f2 = f * f
    return 20 * np.log10(12194 ** 2 * f2 * f2 / ((f2 + 20.6 ** 2) * np.sqrt((f2 + 107.7 ** 2) * (f2 + 737.9 ** 2)) * (f2 + 12194 ** 2))) + 2


def over_keys(keys0, v, keys, width=5.0):
    w = np.exp(-0.5 * ((np.array(keys)[:, None] - np.array(keys0)[None]) / width) ** 2)
    return np.tensordot(w / w.sum(1, keepdims=True), v, 1)


def strike_bands(p):
    """Per strike, mic, window (to 40 ms, after) and octave band from 125 Hz: power at the loud layers' level (dB)."""
    out = []
    f = np.fft.rfftfreq(4096, 1 / 48000)
    for i, s in enumerate(p.strike):
        s0 = int(p.strikeStart[i]) * -1
        g = np.median(p.strikeGain[i, 11:14], 0) / 100
        row = []
        for c in (0, 1):
            for w, (a, b) in enumerate(((0, 1920), (1920, 6000))):
                x = s[c, s0 + a:s0 + b]
                S = np.abs(np.fft.rfft(x, 4096 if b < 4096 else 8192)[:: 1 if b < 4096 else 2]) ** 2
                row.append([10 * np.log10(S[(f >= lo) & (f < 2 * lo)].sum() + 1e-30) + g[c, w] for lo in 125 * 2.0 ** np.arange(7)])
        out.append(np.array(row).reshape(2, 2, 7))
    return np.array(out)


def moved(p, ref, x, level_keys=True):
    """What the engine adds to piano p's tables to hear it from x's place (p recorded at ref's)."""
    dref, dx = uneven(ref), uneven(x)
    own = uneven(p)
    j = donors(p, ref)
    tone = curve(ref.f, ref.key, x.mono - ref.mono, p.f, p.key)
    s = share_of(dref, dx, ref.f, p.f)
    mono = tone + (dx[j] - s * dref[j]) - (1 - s) * own
    if level_keys:
        for note in sorted(set(p.key)):
            i = p.key == note
            w = p.mono[i] + a_weight(p.f[i])
            loud = lambda g: 10 * np.log10((10 ** ((w + g) / 10)).sum())
            mono[i] -= loud(mono[i]) - loud(tone[i])
    side = x.side[j] - p.side                               # (the powers' mean stays: mono is their mean)
    now, then = p.side, x.side[j]
    half = lambda sd: np.stack([sd - 10 * np.log10((10 ** (sd / 10) + 1) / 2), -10 * np.log10((10 ** (sd / 10) + 1) / 2)], 1)
    gain = mono[:, None] + half(then) - half(now)
    rel = np.einsum("pvt,pvt->p", x.amp[:, LOUD, 0], ref.amp[:, LOUD, 0].conj())
    left = np.angle(rel[j])
    turn = np.stack([left, left + x.turn[j] - p.turn], 1)

    pk, rk = [k[0] for k in p.keys], [k[0] for k in ref.keys]

    def bands(name):
        lv = lambda q: np.median(getattr(q, name)[:, LOUD] / 100, 1)      # key, mic, band
        a, b, o = lv(ref), lv(x), lv(p)
        m = lambda q: 10 * np.log10((10 ** (q / 10)).mean(1))
        d = np.where((m(a) > -105) & (m(b) > -105), m(b) - m(a), 0)
        sd = over_keys(rk, np.clip(b[:, 0] - b[:, 1], -12, 12), pk) - over_keys(pk, np.clip(o[:, 0] - o[:, 1], -12, 12), pk)
        d[:, 0] = d[:, 1]                                    # below 62 Hz the D's recordings are the hall's floor
        d = over_keys(rk, np.clip(d, -15, 15), pk)
        return np.stack([d + sd / 2, d - sd / 2], 1)
    # (the ring's decay: none where there is no ring to measure, and below 62 Hz: the far pairs' rumble there, taken
    # for a slow ring, left the Yamaha's top notes humming at 49 Hz)
    heard = np.minimum(*(np.median(q.bodyLevels[:, LOUD], (1, 2)) for q in (ref, x))) > -10500
    heard[:, 0] = False
    ratio = over_keys(rk, np.where(heard, np.log(np.clip(x.bodyDecay / ref.bodyDecay, 0.33, 3)), 0), pk)
    # the strike: levels per mic and window (spec: what is left, its spectrum's change, not played)
    skr, skp = [k for k, i in zip(rk, ref.strikeIndex) if i >= 0], [k for k, i in zip(pk, p.strikeIndex) if i >= 0]
    a, b, o = strike_bands(ref), strike_bands(x), strike_bands(p)
    w = 10 ** ((np.array([a_weight(125 * 2.0 ** (i + .5)) for i in range(7)])) / 10)
    tot = lambda q: 10 * np.log10((10 ** (q / 10) * w).sum(-1))
    m = lambda q: 10 * np.log10((10 ** (q / 10)).mean(1))
    d = over_keys(skr, m(tot(b)) - m(tot(a)), skp)
    sd = over_keys(skr, tot(b)[:, 0] - tot(b)[:, 1], skp) - over_keys(skp, tot(o)[:, 0] - tot(o)[:, 1], skp)
    strike = np.stack([d + sd / 2, d - sd / 2], 1)
    spec = (m(b) - m(a))[:, 0].mean(0)
    return {"gain": gain, "turn": turn, "body": bands("bodyLevels"), "noise": bands("noiseLevels"), "decay": np.exp(ratio),
            "strike": strike, "spec": spec - (m(tot(b)) - m(tot(a)))[:, 0].mean(), "share": s, "mono": mono, "tone": tone}


def check():
    ref = Piano(REF)
    for place, stem in PLACES.items():
        x = Piano(stem)
        r = moved(ref, ref, x, level_keys=False)
        new = ref.level + r["gain"]
        e = new - x.level
        print(f"{place:6s} the D from Harp by the method, against the real position: levels within {np.median(np.abs(e)):.2f} dB (median), "
              f"left/right {np.median(np.abs((new[:, 0] - new[:, 1]) - x.side)):.2f}; tone moves {r['tone'].min():+.1f}..{r['tone'].max():+.1f} dB; "
              f"share {r['share'].min():.2f}-{r['share'].max():.2f}; unevenness real {uneven(x).std():.1f} dB")
        print("       strike by octave from 125 Hz:", np.round(r["spec"], 1), " windows, mics:", np.round(r["strike"].mean(0), 1).tolist())
        for name, stem2 in GRANDS.items():
            p = Piano(stem2)
            r = moved(p, ref, x)
            q = Piano.__new__(Piano)
            q.f, q.key, q.mono = p.f, p.key, p.mono + r["mono"]
            got = sum((k, n) in ref.index for k, n in zip(p.key, p.n))
            print(f"       {name:11s} unevenness {uneven(p).std():.1f} -> {uneven(q).std():.1f} dB, gains {np.percentile(r['mono'] - r['tone'], 5):+.1f}..{np.percentile(r['mono'] - r['tone'], 95):+.1f} dB about the curve; {got}/{len(p.n)} partials the D has")


LEVELS = Path(__file__).resolve().parent / "modelled_levels.json"


def write():
    """src/ModelledMics.h: one Move per grand and place (src/PianoCommon.h), applied by src/Modelled.h."""
    trims = json.loads(LEVELS.read_text()) if LEVELS.exists() else {}
    ref = Piano(REF)
    xs = {place: Piano(stem) for place, stem in PLACES.items()}
    o = ["// Microphone positions modelled for the grands recorded from one place: what each adds to the piano's own",
         "// tables (dB in hundredths, turns in pi/127). Generated by tools/model_positions.py from the Steinway D's",
         "// recorded positions (bitKlavier Grand, CC BY 4.0); do not edit. docs/MODEL.md, Modelled positions.",
         "#pragma once", "", '#include "PianoCommon.h"', "", "namespace piano_data {", "namespace modelled {", ""]
    nest = lambda v: "{" + ",".join(nest(a) if np.ndim(a) else str(a) for a in v) + "}"
    for name, stem in GRANDS.items():
        p = Piano(stem)
        for place, x in xs.items():
            r = moved(p, ref, x)
            c = lambda v: np.clip(np.round(v * 100), -6000, 6000).astype(int)
            t = np.round(np.angle(np.exp(1j * r["turn"])) * 127 / np.pi).astype(int)
            id_ = f"{name}_{place}"
            for what, typ, v, dims in (("gain", "short", c(r["gain"]), "[2]"), ("turn", "signed char", t, "[2]"),
                                       ("body", "short", c(r["body"]), "[2][kNoiseBands]"), ("noise", "short", c(r["noise"]), "[2][kNoiseBands]"),
                                       ("decay", "short", np.round(r["decay"] * 1000).astype(int), "[kNoiseBands]"), ("strike", "short", c(r["strike"]), "[2][2]")):
                o.append(f"constexpr {typ} {id_}_{what}[{len(v)}]{dims} = " + "{\n" + ",\n".join(nest(a) for a in v) + "};")
            o.append(f"constexpr Move {id_}{{{trims.get(id_, 0.0):.2f}f, {len(p.n)}, {len(r['strike'])}, {id_}_gain, {id_}_turn, {id_}_body, {id_}_noise, {id_}_decay, {id_}_strike}};\n")
            print(id_, f"{len(p.n)} partials, trim {trims.get(id_, 0.0):+.2f} dB")
    o += ["}  // namespace modelled", "}  // namespace piano_data", ""]
    (SRC / "ModelledMics.h").write_text("\n".join(o))


def levels(render):
    """Set each position as loud by ear as the piano as recorded: the median of 13 keys at velocity 90."""
    sys.path.insert(0, str(Path(__file__).resolve().parent / "measure"))
    import common as M
    import perceptual as P
    trims = json.loads(LEVELS.read_text()) if LEVELS.exists() else {}
    keys = (24, 31, 38, 45, 52, 57, 60, 64, 69, 74, 81, 88, 96)

    def loud(q, g=0.0):
        out = []
        for k in keys:
            y, sr = M.render(render, [{"t": 0, "on": k, "vel": 90}], 1.7, {**q, "space.room": 0}, onset=True)
            out.append((P.band_powers(y, sr, 1.5)))
        return out
    total = lambda W, g: np.array([np.log2(P.specific_loudness(w * 10 ** (g / 10)).sum(2).mean()) for w in W])
    for name, choice in (("salamander", 0), ("iowa", 1), ("kawai", 2), ("steinway", 4)):
        ref = total(loud({"tone.piano": choice}), 0)
        for place, pos in (("lip", 4), ("stage", 2), ("house", 3)):
            W = loud({"tone.piano": choice, "mic.position": pos})
            lo, hi = -15.0, 15.0
            for _ in range(20):
                g = (lo + hi) / 2
                lo, hi = (g, hi) if np.median(total(W, g) - ref) < 0 else (lo, g)
            d = 10 * (total(W, g) - ref)
            id_ = f"{name}_{place}"
            trims[id_] = round(trims.get(id_, 0.0) + g, 2)
            print(f"{id_}: {g:+.2f} dB more, now {trims[id_]:+.2f}; single keys {d.min():+.1f}..{d.max():+.1f} (loudness, as dB)", flush=True)
    LEVELS.write_text(json.dumps(trims, indent=1) + "\n")


if __name__ == "__main__":
    if "--check" in sys.argv:
        check()
    elif "--levels" in sys.argv:
        levels(sys.argv[sys.argv.index("--levels") + 1])
    else:
        write()
