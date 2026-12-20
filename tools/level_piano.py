#!/usr/bin/env python3
"""Set another piano's level against the Salamander's, and what it borrows from it.

The engine plays each piano at its recordings' own level, so a piano recorded quieter (the
Iowa piano's ff peaks near −18 dBFS, the Salamander's loudest near 0) would come out that much
quieter. Its level_db (src/PianoCommon.h's levelDb, added to every level at the strike) makes the
measured keys together as loud on both pianos at this piano's loudest measured layer (the
Salamander's at the same engine layer): their partials' power, both mics, summed over the keys.
(The median of the keys' differences, tried first, left the Iowa piano's loud chords peaking 4 dB
over the Salamander's: its loud keys stand further above its quiet ones.)

A piano without its own simulated hammer surface (tools/hammer_sim.py, analyze_surface.py)
plays the Salamander's (surface_from): Edge, Weight and Core are not measured on either.

    python3 -I tools/level_piano.py tools/iowa.json [tools/salamander.json]
"""
import json
import math
import sys
from pathlib import Path


def loudness(key, layer):
    pw = sum((10 ** (p["levels"][layer][0] / 10) + 10 ** (p["levels"][layer][1] / 10)) / 2 for p in key["partials"])
    return 10 * math.log10(pw + 1e-30)


def main():
    path = Path(sys.argv[1])
    ref = Path(sys.argv[2]) if len(sys.argv) > 2 else path.parent / "salamander.json"
    d = json.load(open(path))
    r = {k["key"]: k for k in json.load(open(ref))["keys"]}
    virtual = d.get("virtual", list(range(d["layers"])))
    top = len(virtual) - 1
    shared = [k for k in d["keys"] if k["key"] in r]
    diffs = sorted(loudness(r[k["key"]], virtual[top]) - loudness(k, top) for k in shared)
    ref_pw = sum(10 ** (loudness(r[k["key"]], virtual[top]) / 10) for k in shared)
    own_pw = sum(10 ** (loudness(k, top) / 10) for k in shared)
    d["level_db"] = round(10 * math.log10(ref_pw / own_pw), 2)
    if not (path.parent / f"{path.stem}_surface.json").exists():
        d["surface_from"] = ref.stem
    print(f"level_db {d['level_db']:+.2f} (keys from {diffs[0]:+.1f} to {diffs[-1]:+.1f} dB)"
          + (f"; hammer surface from {d['surface_from']}" if d.get("surface_from") else ""))
    path.write_text(json.dumps(d))


if __name__ == "__main__":
    main()
