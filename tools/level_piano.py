#!/usr/bin/env python3
"""Set another piano's level against the Salamander's, and what it borrows from it.

The engine plays each piano at its recordings' own level, so a piano recorded quieter (the
Iowa piano's ff peaks near −18 dBFS, the Salamander's loudest near 0) would come out that much
quieter. Its level_db (src/PianoCommon.h's levelDb, added to every level at the strike) makes it
**as loud to the ear**: each measured key's recording at this piano's loudest measured layer and
the Salamander's loudest (layer 16: the hardest strike each piano plays), through the perceptual distance's model of hearing
(tools/measure/perceptual.py: ERB bands, specific loudness, both mics, the first 1.5 s), and the
offset solved so that the median key is as loud on both. Each key keeps the piano's own balance.

(Matching the keys' summed partial power instead, as first done, left the Iowa piano a median
3 dB quieter by ear at velocity 100 and 4-8 dB quieter below C4: a few loud treble keys decided
the sum, and its bass and tenor carry less of their power in the fundamental.)

A piano without its own simulated hammer surface (tools/hammer_sim.py, analyze_surface.py)
plays the Salamander's (surface_from): Edge, Weight and Core are not measured on either.

    python3 -I tools/level_piano.py tools/iowa.json <its recordings> <the Salamander's recordings>
"""
import json
import math
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent / "measure"))
import common as M      # noqa: E402
import perceptual as P  # noqa: E402

LENGTH = 1.5


def powers(src, key, layer):
    M.HUM = src.hum                      # perceptual.dehum notches the set's own mains hum
    x, sr = src.load(key, layer)
    return P.band_powers(x, sr, LENGTH)


def loudness(Pw, gain_db):
    """Mean total specific loudness of band powers Pw played gain_db louder."""
    return P.specific_loudness(Pw * 10 ** (gain_db / 10)).sum(2).mean()


def main():
    path, own, ref = Path(sys.argv[1]), sys.argv[2], sys.argv[3]
    d = json.load(open(path))
    S, R = M.source(own), M.source(ref)
    top = S.layers
    ref_layer = R.layers                         # the Salamander's loudest: each piano's hardest strike
    # (against its layer 15, where the Iowa piano's ff sits, the renders came out 2 dB quieter: the
    # Salamander plays one layer more above it)
    # each key against the Salamander's nearest measured key (a semitone away at most: the Kawai's
    # middle keys are whole tones, the Salamander's minor thirds)
    near = lambda k: min(R.keys(), key=lambda r: abs(r - k))
    pairs = [(key, powers(S, key, top), loudness(powers(R, near(key), ref_layer), 0.0)) for key in S.keys()]

    def median_log_ratio(g):
        return float(np.median([math.log2(loudness(a, g) / lb) for _, a, lb in pairs]))

    lo, hi = -10.0, 30.0
    for _ in range(30):
        mid = 0.5 * (lo + hi)
        lo, hi = (mid, hi) if median_log_ratio(mid) < 0 else (lo, mid)
    g = round(0.5 * (lo + hi), 2)
    d["level_db"] = g
    if not (path.parent / f"{path.stem}_surface.json").exists():
        d["surface_from"] = "salamander"
    for key, a, lb in pairs:
        print(f"{M.A.note_name(key):4s} {10 * math.log2(loudness(a, g) / lb):+5.1f} dB-equivalent against the Salamander's")
    print(f"level_db {g:+.2f} (the median key as loud by ear)"
          + (f"; hammer surface from {d['surface_from']}" if d.get("surface_from") else ""))
    path.write_text(json.dumps(d))


if __name__ == "__main__":
    main()
