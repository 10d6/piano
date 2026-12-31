#!/usr/bin/env python3
"""Does the piano follow the kit's scales (synthkit API.md 4c), its free strings too?

    python3 -I tools/measure/scales.py build/piano_render

Two results are known in advance:
- Bayati on D puts every E half a semitone low. Key Maps' Tuning can do the same by hand, to the voices and
  the free strings, so the two renders must agree (-200: the same samples). In the second line no E is played:
  only the free E strings move.
- In 19 equal steps key 79 is an octave over middle C, so it must sound like key 72 without a scale: its tone,
  decay and damper, not only its pitch. The free strings around it are tuned differently, so not exactly.
"""
import json
import os
import subprocess
import sys
import tempfile

import numpy as np

EXE = sys.argv[1] if len(sys.argv) > 1 else "build/piano_render"


def render(events, custom=None, **params):
    patch = {"synthkit": 1, "synth": "piano", "patchVersion": 2, "name": "scales", "params": {"space.room": 0, **params}, "custom": custom or {}}
    with tempfile.TemporaryDirectory() as d:
        sc, wav = os.path.join(d, "s.json"), os.path.join(d, "s.wav")
        with open(sc, "w", encoding="utf-8") as f:
            json.dump({"patch": patch, "length": 5, "events": sorted(events, key=lambda e: e["t"])}, f)
        subprocess.run([EXE, sc, "--out", wav], check=True, capture_output=True)
        with open(wav, "rb") as f:
            b = f.read()
    fmt = b[b.index(b"fmt ") + 8:]
    if int.from_bytes(fmt[14:16], "little") != 24:
        sys.exit("expected a 24-bit WAV")
    d = b[b.index(b"data") + 8:]
    x = np.frombuffer(d[:len(d) // 3 * 3], np.uint8).reshape(-1, 3).astype(np.int32)
    return ((x[:, 0] << 8 | x[:, 1] << 16 | x[:, 2] << 24) >> 8) / 2.0 ** 23


def apart(a, b):
    """dB of the difference against the sound; -200 for the same samples"""
    if np.array_equal(a, b):
        return -200.0
    return 20 * np.log10(max(np.sqrt(np.mean((a - b) ** 2)), 1e-12) / np.sqrt(np.mean(a ** 2)))


def scale(name, root):
    return {"sk.scale": {"slots": [{"root": root, "scale": name}]}}


def notes(keys, t=0.1, length=2):
    return [e for k in keys for e in ({"t": t, "on": k, "vel": 100}, {"t": t + length, "off": k})]


PEDAL = [{"t": 0, "cc": 64, "value": 127}]
LOW_E = {"keys": {"tune": [-50.0 if k % 12 == 4 else 0.0 for k in range(21, 109)]}}
ok = True


def line(what, got, limit, plain):
    global ok
    ok &= bool(got < limit)
    print(f"{'PASS' if got < limit else 'FAIL'}  {what}: {got:.0f} dB apart (limit {limit}; without the scale {plain:.0f})")


for what, ev in (("Bayati against Key Maps, E played", PEDAL + notes([50, 57, 62]) + notes([64, 76], 0.8)),
                 ("Bayati against Key Maps, only free E strings", PEDAL + notes([50, 57, 62]))):
    a = render(ev, scale("Bayati", 2))
    line(what, apart(a, render(ev, LOW_E)), -100, apart(a, render(ev)))
for key, plain in ((79, 72), (41, 48), (98, 84)):
    a = render(notes([key]), scale("19 equal steps", 0))
    line(f"19 equal steps, key {key} against key {plain}", apart(a, render(notes([plain]))), -30, apart(a, render(notes([key]))))
sys.exit(0 if ok else 1)
