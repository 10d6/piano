#!/usr/bin/env python3
"""Level the top keys whose partials have no modes, by rendering them.

A partial without modes (most of the top octaves) plays a decay line, a beat or its cluster, which
start together: with a deep beat they add up above the level measured for the partial (the Steinway
D's C7 came out 4 dB loud at every velocity). This renders each measured key from A6 up at layers 4,
8, 13 and 16, compares its level over 0.02-0.5 s with the recording's, and where the median is off by
more than 1.5 dB takes it off the key's partials without modes (plain_db in the JSON, which
make_header.py applies). Run after choose_modes.py; then make_header.py and build. Only the Steinway D
has been through it: the pianos before it are kept as they are.

    python3 -I tools/calibrate_plain.py <recordings dir> build/piano_render tools/steinwayd.json
"""
import json
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent / "measure"))
import common as M  # noqa: E402


def level(x):
    return 10 * np.log10((x[int(0.02 * M.piano_source.RATE):int(0.5 * M.piano_source.RATE)] ** 2).sum(1).mean() + 1e-20)


def main():
    sal, tool, path = Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3])
    M.use(sal)
    d = json.load(open(path))
    for k in d["keys"]:
        if k["key"] < 93:
            continue
        off = [level(M.note(tool, k["key"], M.layer_vel(v), 1.0)) - level(M.recording(sal, k["key"], v)) for v in (4, 8, 13, 16)]
        mid = float(np.median(off))
        if abs(mid) > 1.5:
            k["plain_db"] = round(k.get("plain_db", 0.0) - mid, 2)
        print(f"{k['name']:4s} render - recording", " ".join("%+.1f" % o for o in off), "dB; correction", k.get("plain_db", 0.0))
    path.write_text(json.dumps(d))


if __name__ == "__main__":
    main()
