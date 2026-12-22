"""Shared helpers for the measurement scripts in tools/measure.

Every script takes the same options:

    --render PATH   the render tool (default build/piano_render)
    --sal DIR       the recordings: the Salamander Grand Piano V3 checkout (default $PIANO_SAL or
                    ../salamander), or another piano's (tools/piano_source.py: the Iowa piano's is
                    instrument-research's audio/iowa_mis/piano), which then is the piano measured

and is run from the repo root: python3 -I tools/measure/<script>.py [options]
"""
import argparse
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
import soundfile as sf

TOOLS = Path(__file__).resolve().parent.parent
REPO = TOOLS.parent
sys.path.insert(0, str(TOOLS))

import analyze as A  # noqa: E402,F401  (re-exported for the scripts)
import compare as C  # noqa: E402,F401
import piano_source  # noqa: E402

# The piano measured: set from --sal (args). Its renders play it (the Piano choice) and take back
# its level offset (the header's levelDb), so they compare with its recordings.
SRC = None
PIANO_PARAMS = {}
LEVEL_DB = 0.0
HUM = 50
SOURCES = {}


def use(sal):
    """Measure the piano whose recordings are at `sal`."""
    global SRC, PIANO_PARAMS, LEVEL_DB, HUM
    SRC = source(sal)
    HUM = SRC.hum
    A.use(SRC)
    if SRC.name == "salamander":
        PIANO_PARAMS, LEVEL_DB = {}, 0.0
    else:
        piano, position = piano_source.POSITIONS.get(SRC.name, (SRC.name, 0))
        PIANO_PARAMS = {"tone.piano": piano_source.PIANOS.index(piano), **({"mic.position": position} if position else {})}
        LEVEL_DB = json.load(open(TOOLS / f"{SRC.name}.json")).get("level_db", 0.0)


def source(sal):
    key = str(sal)
    if key not in SOURCES:
        SOURCES[key] = piano_source.open_source(sal)
    return SOURCES[key]

TMP = Path(tempfile.gettempdir()) / "piano-measure"
TMP.mkdir(exist_ok=True)


def args(description, extra=None):
    """Parse the common options (and any the script adds through `extra(parser)`)."""
    p = argparse.ArgumentParser(description=description)
    p.add_argument("--render", default=str(REPO / "build" / "piano_render"))
    p.add_argument("--sal", default=os.environ.get("PIANO_SAL", str(REPO.parent / "salamander")))
    if extra:
        extra(p)
    a = p.parse_args()
    a.sal = Path(a.sal)
    use(a.sal)
    return a


def model():
    """The measurements, by key."""
    return {k["key"]: k for k in json.load(open(TOOLS / f"{SRC.name if SRC else 'salamander'}.json"))["keys"]}


def render(tool, events, length, params=None, onset=False, trim=True):
    """Render a scenario; returns stereo samples (and the sample rate). With onset, the start
    is aligned to the attack like the recordings (compare.load_rec); with trim, the engine's
    −10 dB headroom is undone so levels compare with the recordings'."""
    p = {"space.room": 0, **PIANO_PARAMS}
    p.update(params or {})
    sc = {"patch": "init", "params": p, "length": length, "events": events}
    js, wav = TMP / "s.json", TMP / "s.wav"
    js.write_text(json.dumps(sc))
    subprocess.run([tool, str(js), "--out", str(wav)], check=True, capture_output=True)
    y, sr = sf.read(wav, always_2d=True)
    if onset:
        m = y.mean(1)
        on = max(0, int(np.argmax(np.abs(m) > np.abs(m).max() * 0.05)) - int(0.002 * sr))
        y = y[on:]
    return (y * 10 ** ((10 - LEVEL_DB) / 20) if trim else y), sr


def note(tool, key, vel, length, params=None):
    """One note, layer by layer as recorded (As Recorded velocity map), aligned and untrimmed."""
    p = {"play.velmap": 1}
    p.update(params or {})
    return render(tool, [{"t": 0, "on": key, "vel": vel}], length, p, onset=True)[0]


# Layers are numbered as the Salamander's, 1-16: the engine's layers. A piano measured at fewer
# layers (the Iowa piano: pp, mf, ff at engine layers 4, 10, 15) answers for a layer with the
# measured one nearest it, recording and render alike, so every script runs on it unchanged.

def measured(layer):
    """The piano's own measured layer (1-based) that stands for engine layer `layer`."""
    if SRC is None or SRC.layers == 16:
        return layer
    return 1 + min(range(SRC.layers), key=lambda i: abs(SRC.virtual[i] - (layer - 1)))


def engine_layer(m):
    """The engine layer (1-based) where the piano's measured layer m (1-based) sits."""
    return m if SRC is None or SRC.layers == 16 else SRC.virtual[m - 1] + 1


def layer_vel(layer):
    """The MIDI velocity in the middle of a recorded layer (1-based): for a piano with fewer
    layers, of the measured layer standing for it."""
    lo, hi = C.VEL_RANGES[engine_layer(measured(layer)) - 1]
    return (lo + hi) // 2


def layers(salamander_layers):
    """The layers to measure: the Salamander's as given; a piano with fewer, each of its own once."""
    if SRC is None or SRC.layers == 16:
        return list(salamander_layers)
    return [engine_layer(m) for m in range(1, SRC.layers + 1)]


def near_keys(keys):
    """The piano's own measured keys nearest the given ones (the scripts' lists are the Salamander's
    minor thirds; the Kawai's middle keys are whole tones), each once, in order."""
    if SRC is None:
        return list(keys)
    mine = SRC.keys()
    out = []
    for k in keys:
        n = min(mine, key=lambda m: abs(m - k))
        if n not in out:
            out.append(n)
    return out


def near_cases(cases):
    """(key, layer) pairs with each key moved to the piano's nearest measured one."""
    out = []
    for k, l in cases:
        c = (near_keys([k])[0], l)
        if c not in out:
            out.append(c)
    return out


def recording(sal, key, layer):
    src = source(sal)
    return src.load(key, layer if src.layers == 16 else
                    1 + min(range(src.layers), key=lambda i: abs(src.virtual[i] - (layer - 1))))[0]


def env_power(x, sr, f, window, tmax):
    """A partial's power envelope per mic (heterodyne), mics averaged; times and power."""
    pw = []
    for ch in range(x.shape[1]):
        t, z = A.envelope(x[:, ch], sr, f, window, tmax=tmax)
        pw.append(np.abs(z) ** 2)
    n = min(len(p) for p in pw)
    return t[:n], np.mean([p[:n] for p in pw], 0)


def at(t, pw, centre, half=0.1):
    """Mean power in dB over centre ± half."""
    i0, i1 = int(max(0, centre - half) / (t[1] - t[0])), int((centre + half) / (t[1] - t[0]))
    return 10 * np.log10(np.mean(pw[i0:i1]) + 1e-20)
