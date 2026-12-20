"""The recordings a piano is measured from, whichever set they are: which keys, which velocity
layers, and each recording as the analysis tools read it (48 kHz, stereo, from 2 ms before its
attack). Every tool that reads recordings takes the set's directory and opens it here:

    S = piano_source.open_source(path)      # the Salamander's or the Iowa piano's directory
    x, sr = S.load(key, layer)              # MIDI key, 1-based layer

The engine stores 16 layers per key (src/PianoCommon.h). A set recorded at fewer dynamics
(the Iowa piano: pp, mf, ff) is measured at its own layers, and tools/make_header.py spreads
them over the 16: each measured layer sits at its virtual layer (S.virtual), between them its
levels are interpolated, beyond them held (docs/MODEL.md, Other pianos).
"""
import csv
from fractions import Fraction
from pathlib import Path

import numpy as np
import soundfile as sf

# the pianos in the engine's order (the Piano choice, tone.piano; src/Instruments.h)
PIANOS = ["salamander", "iowa"]
NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
RATE = 48000
# the Salamander's 16 velocity ranges: the engine's layers' velocities for every piano
VEL_RANGES = [(1, 26), (27, 34), (35, 36), (37, 43), (44, 46), (47, 50), (51, 56), (57, 64),
              (65, 72), (73, 80), (81, 88), (89, 96), (97, 104), (105, 112), (113, 120), (121, 127)]
LAYER_VEL = [(lo + hi) / 2 for lo, hi in VEL_RANGES]
GROUP_CENTERS = [3.0, 9.0, 14.0]     # where the soft, medium and loud decay shapes sit (virtual layers)


def note_name(k):
    return f"{NAMES[k % 12]}{k // 12 - 1}"


def trim(x, sr):
    """From 2 ms before the attack crosses 5 % of the peak (as analyze.py has always read them)."""
    m = x.mean(1)
    pk = np.abs(m).max()
    on = int(np.argmax(np.abs(m) > pk * 0.05))
    on = max(0, on - int(0.002 * sr))
    return x[on:]


class Salamander:
    name = "salamander"
    source = "Salamander Grand Piano V3 by Alexander Holm (CC BY 3.0)"
    layers = 16
    virtual = list(range(16))                         # 0-based engine layer of each measured layer
    decay_groups = [(2, 4, 6), (8, 10, 12), (14, 15, 16)]   # 1-based measured layers, soft/medium/loud
    loud_layers = [13, 14, 15, 16]                    # pooled for f0 and B
    phase_from = 9                                    # layers (1-based, from here up) for the mics' phase
    strike_layer = 13                                 # the recorded strike's own layer (velocity 100)
    hum = 50                                          # the mains hum's frequency (Hz)

    def __init__(self, root):
        self.root = Path(root)

    def keys(self):
        return list(range(21, 109, 3))   # A0, C1, D#1 ... C8

    def path(self, key, layer):
        return self.root / "Samples" / f"{note_name(key)}v{layer}.flac"

    def load(self, key, layer):
        x, sr = sf.read(self.path(key, layer), dtype="float64", always_2d=True)
        assert sr == RATE
        return trim(x, sr), sr

    def velocity(self, layer):
        """The MIDI velocity that plays a measured layer (1-based) on the engine's As Recorded map."""
        return LAYER_VEL[self.virtual[layer - 1]]


class Iowa:
    """The University of Iowa Musical Instrument Samples' piano: a Steinway model B, recorded in
    2001 at pp, mf and ff, every key, 44.1 kHz stereo. The recordings are read through
    instrument-research's audit of their names (data/struck_string_measurements/piano_iowa_notes.csv:
    ten files sound another key than their name says), and resampled to 48 kHz. A key missing at a
    dynamic is its nearest recorded neighbour's recording, transposed by resampling (A0 at every
    dynamic, C1 at pp, C8 at mf): SUBSTITUTES."""
    name = "iowa"
    source = ("University of Iowa Musical Instrument Samples, piano (Steinway model B, 2001; "
              "freely available without restrictions)")
    layers = 3
    virtual = [3, 9, 14]
    decay_groups = [(1,), (2,), (3,)]
    loud_layers = [2, 3]
    phase_from = 2
    strike_layer = 3
    hum = 60
    DYN = ["pp", "mf", "ff"]
    # (key, layer) → (recorded key, semitones to transpose)
    SUBSTITUTES = {(21, 1): (22, -1), (21, 2): (23, -2), (21, 3): (22, -1), (24, 1): (25, -1), (108, 2): (107, 1)}

    def __init__(self, root):
        self.root = Path(root)
        audit = self.root.parent.parent.parent / "data" / "struck_string_measurements" / "piano_iowa_notes.csv"
        self.files = {}
        with open(audit) as f:
            for row in csv.DictReader(f):
                k = (int(row["midi"]), self.DYN.index(row["dyn"]) + 1)
                # two files can sound one key (the same take under two names): keep the one named for it
                if k not in self.files or row["note"] == row["note_file"]:
                    self.files[k] = row["file"]

    def keys(self):
        return list(range(21, 109, 3))

    def path(self, key, layer):
        key, _ = self.SUBSTITUTES.get((key, layer), (key, 0))
        return self.root / self.DYN[layer - 1] / self.files[(key, layer)]

    def load(self, key, layer):
        from scipy.signal import resample_poly
        _, semis = self.SUBSTITUTES.get((key, layer), (key, 0))
        x, sr = sf.read(self.path(key, layer), dtype="float64", always_2d=True)
        # to 48 kHz, and a substitute up or down by `semis` (read slower or faster)
        r = Fraction(RATE, sr) * Fraction(2 ** (-semis / 12)).limit_denominator(1000)
        r = r.limit_denominator(2000)
        y = resample_poly(x, r.numerator, r.denominator, axis=0)
        return self.trim(y, RATE), RATE

    @staticmethod
    def trim(x, sr):
        """As trim(), but the soft takes stand only ~20 dB over the room's noise, which crosses 5 % of
        their peak long before the note does. So: from where a 1 ms RMS first passes 30 % of its peak,
        back to where it last was under 5 % of its peak or 3× the noise's RMS in the 0.1 s before,
        less 2 ms."""
        m = x.mean(1)
        n = int(0.001 * sr)
        e = np.sqrt(np.convolve(m * m, np.ones(n) / n, mode="same"))
        i30 = int(np.argmax(e > 0.3 * e.max()))
        pre = m[max(0, i30 - int(0.12 * sr)):max(1, i30 - int(0.02 * sr))]
        thr = max(0.05 * e.max(), 3 * np.sqrt(np.mean(pre ** 2)))
        below = np.nonzero(e[:i30] <= thr)[0]
        on = int(below[-1]) + 1 if len(below) else 0
        return x[max(0, on - int(0.002 * sr)):]

    def velocity(self, layer):
        return LAYER_VEL[self.virtual[layer - 1]]


def open_source(path):
    """The recording set in a directory: the Salamander's (Samples/*.flac) or the Iowa piano's
    (pp/, mf/, ff/, as instrument-research keeps it in audio/iowa_mis/piano)."""
    p = Path(path)
    if (p / "Samples").is_dir():
        return Salamander(p)
    if (p / "ff").is_dir() and (p / "pp").is_dir():
        return Iowa(p)
    raise SystemExit(f"{path}: not a recording set this knows (the Salamander's, or audio/iowa_mis/piano)")
