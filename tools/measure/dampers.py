#!/usr/bin/env python3
"""After key-up: the strings' level against the Salamander's residual ring (`harm*`), or against a
piano's own release recordings (VCSL's `Releases/`: the Kawai's; see the end).

For each key with a `harm*` sample (every minor third, A0-D#6), a note at velocity 100 held for
1 s and let go (no pedal). The level is partials 1-6 power-summed (both mics; heterodyned at each
partial as tools/analyze_dampers.py does), in dB against the level at key-up. The recording's
side is harmL's own envelope from its peak on, placed `depth` dB under key-up (the sfz's mix,
tools/salamander_dampers.json). The damper's own fall isn't recorded (harm* starts after it
lands, faded in), so the two are lined up where the residual starts: the recording at its peak,
the synth where it first reaches `depth` below key-up (`fall`: how long the damper took, from
key-up). Then the level 0.1, 0.3, 0.6 and 1.0 s on.

Healthy: within ~3 dB, by register (single keys scatter more: the residual is a few partials
beating). "end" is a voice that has finished (below −96 dBFS), where the recording is near its own
floor too. `--old PATH` reports another build's fall (the build before measured dampers has no
residual: its strings fall on at the damper's rate).

A piano with release recordings (the Kawai) is measured against each of them: the note at that
take's velocity, held 1.5 s and let go, against the take, which starts at key-up. The level of
partials 1-6 against key-up, 0.05-0.3 s on, shows the landing, the fall and the residual (healthy:
within ~3 dB by register; single takes scatter); the key and damper's noise is what lies between
the partials over the first 0.4 s, per octave band, model − recording in dB (healthy: within ~3 dB
in the bands that carry it, 125 Hz-2 kHz).

    python3 -I tools/measure/dampers.py [--render …] [--sal …] [--old …]
"""
import json
import sys
from pathlib import Path

import numpy as np
import soundfile as sf

sys.path.insert(0, str(Path(__file__).resolve().parent))
import common as M  # noqa: E402
sys.path.insert(0, str(M.TOOLS))
from analyze_dampers import hetero, HOP  # noqa: E402

TIMES = [0.1, 0.3, 0.6, 1.0]
HELD = 1.0


def level(x, sr, key):
    T = float(np.clip(4.0 / key["f0"], 0.008, 0.06))
    p = sum(10 ** (hetero(x, sr, q["f"], T) / 10) for q in key["partials"][:6])
    return 10 * np.log10(np.maximum(p, 1e-24))


def synth(tool, key, depth):
    """(fall: s from key-up to `depth` below it, or None; levels TIMES after that, dB re key-up)"""
    y, sr = M.render(tool, [{"t": 0, "on": key["key"], "vel": 100}, {"t": HELD, "off": key["key"]}],
                     HELD + 2.5, {"play.velmap": 1})
    e = level(y, sr, key)
    up = int(HELD / HOP)
    e = e[up:] - float(np.mean(e[up - 4:up]))
    hit = np.nonzero(e[:int(1.0 / HOP)] <= -depth)[0]
    if not len(hit):
        return None, [None] * len(TIMES)
    j = int(hit[0])
    out = []
    for t in TIMES:
        i = j + int(t / HOP)
        v = float(np.mean(e[i - 2:i + 3]))
        out.append(v if v > -150 else None)
    return j * HOP, out


def target(sal, key, depth):
    x, sr = sf.read(sal / "Samples" / f"harmL{key['name']}.flac", always_2d=True)
    e = level(x, sr, key)
    j = int(np.argmax(e[:int(0.15 / HOP)]))
    return [float(np.mean(e[j + int(t / HOP) - 2:j + int(t / HOP) + 3]) - e[j] - depth)
            if j + int(t / HOP) + 3 <= len(e) else None for t in TIMES]


def main():
    a = M.args(__doc__.splitlines()[0], lambda p: p.add_argument("--old"))
    if (a.sal / getattr(M.SRC, "RELEASES", "Releases")).is_dir():
        return releases(a)
    if M.SRC.name != "salamander":
        print("the Salamander's harm* recordings, or a piano's own Releases/ (other pianos borrow the Salamander's)")
        return
    keys = {k["name"]: k for k in json.load(open(M.TOOLS / "salamander.json"))["keys"]}
    dm = json.load(open(M.TOOLS / "salamander_dampers.json"))["keys"]
    f = lambda v: f"{v:6.1f}" if v is not None else "   end"
    print("dB against key-up, partials 1-6, from where the residual starts: recording (harmL at the sfz's mix) / synth")
    print("key   depth  fall (s)" + (" old" if a.old else "") + "".join(f"{'+%.1f s' % t:>17s}" for t in TIMES))
    regs = {}
    for d in dm:
        k = keys[d["name"]]
        r = target(a.sal, k, d["depth"])
        fall, s = synth(a.render, k, d["depth"])
        old = synth(a.old, k, d["depth"])[0] if a.old else None
        fs = f"{fall:5.2f}" if fall is not None else "  —  "
        os_ = (f" {old:5.2f}" if old is not None else "   —  ") if a.old else ""
        print(f"{d['name']:4s} {d['depth']:6.1f}  {fs}{os_}   " + "".join(f"  {f(r[i])} / {f(s[i])}" for i in range(len(TIMES))))
        reg = "A0-B2" if k["key"] < 48 else "C3-B4" if k["key"] < 72 else "C5-D#6"
        for i in range(len(TIMES)):
            if r[i] is not None and s[i] is not None:
                regs.setdefault(reg, {}).setdefault(i, []).append(s[i] - r[i])
    print("\nsynth − recording, median by register (keys with both)")
    for reg, by in regs.items():
        print(f"{reg:7s} " + "  ".join(f"+{TIMES[i]:.1f} s: {np.median(by[i]):+5.1f} ({len(by[i])})" if i in by else f"+{TIMES[i]:.1f} s: —"
                                      for i in range(len(TIMES))))


REL_TIMES = [0.05, 0.1, 0.2, 0.3]   # later, the takes are near their floor and the voices done
REL_BANDS = [1, 2, 3, 4, 5, 6, 7]      # 62.5 Hz … 4 kHz, of the noise's octave bands


def releases(a):
    import csv
    import analyze_releases as AR
    import piano_source
    src = M.SRC
    model = M.model()
    audit = piano_source.research_dir() / "data" / "struck_string_measurements" / src.AUDIT.replace("_notes", "_release_notes")
    rows = [r for r in csv.DictReader(open(audit)) if src.release_take(r["dyn"]) and (a.sal / src.RELEASES / r["file"]).exists()]
    tools = [("model", a.render)] + ([("old", a.old)] if a.old else [])

    def curve(x, freqs, f0):
        T = float(np.clip(4.0 / f0, 0.008, 0.06))
        p = sum(10 ** (hetero(x, M.A.RATE if hasattr(M.A, "RATE") else 48000, f, T) / 10) for f in freqs[:6])
        e = 10 * np.log10(np.maximum(p, 1e-24))
        j = int(np.argmax(e[:int(0.15 / HOP)]))
        return [float(np.mean(e[j + int(t / HOP) - 2:j + int(t / HOP) + 3]) - e[j]) if j + int(t / HOP) + 3 <= len(e) else np.nan
                for t in REL_TIMES]

    def noise(x, freqs):
        v = AR.notched_var(x[:int(0.4 * 48000)], freqs)
        with np.errstate(all="ignore"):
            return 10 * np.log10(np.nanmean(v, axis=0))
    held = 1.5
    res = {n: {"curve": {}, "noise": {}} for n, _ in tools}
    print("partials 1-6 against key-up (dB) at " + " / ".join(f"{t:g}" for t in REL_TIMES) +
          " s: recording | " + " | ".join(n for n, _ in tools) + ";  noise model − recording, 62 Hz … 4 kHz")
    for r in sorted(rows, key=lambda r: (int(r["midi"]), r["dyn"])):
        midi = int(r["midi"])
        f0 = float(r["f0"])
        near = min(model.values(), key=lambda k: abs(k["key"] - midi))
        x = AR.load(a.sal / src.RELEASES / r["file"]) * 10 ** (src.RELEASE_DB / 20)
        freqs = AR.partials(x, f0, near["B"])
        rc, rn = curve(x, freqs, f0), noise(x, freqs)
        vel = int(round(src.release_take(r["dyn"])[1]))
        line = [f"{midi:3d} {r['dyn']}  " + " ".join(f"{v:4.0f}" for v in rc)]
        reg = "A0-B2" if midi < 48 else "C3-B4" if midi < 72 else "C5-D#6"
        for n, tool in tools:
            y, _ = M.render(tool, [{"t": 0, "on": midi, "vel": vel}, {"t": held, "off": midi}], held + 1.2, {"play.velmap": 1})
            y = y[int(held * 48000):]
            mf = AR.partials(y, f0, near["B"])
            mc, mn = curve(y, mf, f0), noise(y, mf)
            line.append(" ".join(f"{v:4.0f}" for v in mc))
            d = np.array(mc) - np.array(rc)
            res[n]["curve"].setdefault(reg, []).append(d)
            res[n].setdefault("by", {}).setdefault((reg, r["dyn"]), []).append(d)
            dn = (mn - rn)[REL_BANDS]
            res[n]["noise"].setdefault(reg, []).append(dn)
            if n == "model":
                line.append("noise " + " ".join("%+4.0f" % v for v in dn))
        print(" | ".join(line), flush=True)
    for n, _ in tools:
        print(f"\n{n} − recording, median by register and layer (level at " + " / ".join(f"{t:g}" for t in REL_TIMES) + " s)")
        for reg in ("A0-B2", "C3-B4", "C5-D#6"):
            print(f"{reg:7s} " + "   ".join(f"{v}: " + " ".join("%+5.1f" % x for x in np.nanmedian(res[n]["by"][(reg, v)], axis=0))
                                          for v in list(src.DYN) + list(src.RELEASE_DYN) if (reg, v) in res[n]["by"]))
        print(f"{n} − recording, median by register")
        for reg in ("A0-B2", "C3-B4", "C5-D#6"):
            c = np.nanmedian(res[n]["curve"][reg], axis=0)
            z = np.nanmedian(res[n]["noise"][reg], axis=0)
            print(f"{reg:7s} level " + " ".join("%+5.1f" % v for v in c) + "   noise " + " ".join("%+4.0f" % v for v in z))


if __name__ == "__main__":
    main()
