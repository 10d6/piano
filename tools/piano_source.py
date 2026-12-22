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
import json
from fractions import Fraction
from pathlib import Path

import numpy as np
import soundfile as sf

# further microphone positions of one of them (Mic Position, mic.position; tools/analyze_position.py)
POSITIONS = {"steinwaydharp": ("steinwayd", 1), "steinwaydstage": ("steinwayd", 2), "steinwaydhouse": ("steinwayd", 3)}
# the pianos in the engine's order (the Piano choice, tone.piano; src/Instruments.h)
PIANOS = ["salamander", "iowa", "kawai", "knight", "steinway", "steinwayd"]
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
    own_mech = True                                   # key release, pedal and damper recordings it can be measured from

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


class SteinwayD(Salamander):
    """The bitKlavier Grand (Princeton University, 2021; CC BY 4.0): a new Steinway D, lid open, in a
    hall, at the Salamander's 30 keys and 16 layers, 44.1 kHz stereo, through nine mic pairs at once.
    This is the pair at the piano's lip (LipCardioid: DPA 4011 cardioids facing the open lid). Every
    file was balanced by hand (a gain of a dB or two; instrument-research, piano_mic_positions.md),
    trimmed to its attack (a 5 ms fade in) and denoised. Its key releases (rel1-88) were raised until
    they stand above the softest notes, so their level is lost: it borrows the Salamander's mechanical
    noises and dampers."""
    top_b = (90, 5.8e-3, 0.0935)   # its stiffness above F#6: the line through C4-F#6 (analyze.top_key_fit)
    guard_bursts = range(21, 109)   # drop a burst found only at medium strikes (analyze.analyze_key)
    whole_layers = True     # its strikes share a partial out among its modes differently from layer to layer
    name = "steinwayd"
    source = ("The bitKlavier Grand by D. Trueman, A. Villalta, M. Wang, J. Gordon, K. Chou and C. Ayers, "
              "Princeton University (CC BY 4.0), lip cardioid pair")
    hum = 60
    own_mech = False

    def __init__(self, root):
        # the package unpacked (instrument-research's tools/fetch_bitklavier.sh: <Pair>/<package>/*.wav)
        p = Path(root)
        super().__init__(p if (p / "A0v1.wav").exists() else next(p.glob("*/A0v1.wav")).parent)

    def path(self, key, layer):
        return self.root / f"{note_name(key)}v{layer}.wav"

    def load(self, key, layer):
        from scipy.signal import resample_poly
        x, sr = sf.read(self.path(key, layer), dtype="float64", always_2d=True)
        assert sr == 44100
        return trim(resample_poly(x, 160, 147, axis=0), RATE), RATE


class SteinwayDPosition(SteinwayD):
    """The same strikes through another of the bitKlavier Grand's mic pairs (tools/analyze_position.py),
    brought onto the lip pair's time and level: each file was trimmed to its own attack and balanced by
    hand, so tools/<name>_align.json (written by analyze_position.py) holds a shift and a gain for each."""
    PAIRS = {"HarpOmni": ("steinwaydharp", "harp omni pair"), "StageLidORTF": ("steinwaydstage", "stage lid ORTF pair"),
             "HouseORTF": ("steinwaydhouse", "house ORTF pair")}
    base = "steinwayd"

    def __init__(self, root, pair):
        super().__init__(root)
        self.name, what = self.PAIRS[pair]
        self.source = SteinwayD.source.replace("lip cardioid pair", what)
        f = Path(__file__).resolve().parent / f"{self.name}_align.json"
        self.align = json.loads(f.read_text()) if f.exists() else {}

    def load(self, key, layer):
        x, sr = super().load(key, layer)
        shift, gain = self.align.get(str(key), [[0, 0.0]] * 16)[layer - 1]
        if shift > 0:                     # samples to move the recording earlier (or later: silence before it)
            x = x[shift:]
        elif shift < 0:
            x = np.concatenate([np.zeros((-shift, x.shape[1])), x])
        return x * 10 ** (-gain / 20), sr


class Audited:
    """A set read through instrument-research's audit of its file names
    (data/struck_string_measurements/piano_<set>_notes.csv: which key each file sounds, by its
    measured pitch), resampled to 48 kHz. A key missing at a layer is its nearest recorded
    neighbour's recording, transposed by resampling (SUBSTITUTES: (key, layer) → (recorded key,
    semitones)). Subclasses say where the files are and how the set is layered."""
    own_mech = False   # (tools/analyze_releases.py's files, where it has them, take over in make_header.py)
    DYN = []
    AUDIT = ""
    SUBSTITUTES = {}
    KEYS = list(range(21, 109, 3))
    RELEASE_DYN = {}   # a release take's layer name that no note layer has: the velocity it stands for
    RELEASES = "Releases"   # the release takes' folder (tools/analyze_releases.py)
    RELEASE_DB = 0.0   # added to the release takes' levels to put them on the notes' scale

    def release_take(self, dyn):
        """A release take's layer (1-based; 0 for one that no note layer has) and the velocity
        (1-127) of the strike before it, or None if this set doesn't use it."""
        if dyn in self.DYN:
            layer = self.DYN.index(dyn) + 1
            return layer, LAYER_VEL[self.virtual[layer - 1]]
        if dyn in self.RELEASE_DYN:
            return 0, self.RELEASE_DYN[dyn]
        return None

    def __init__(self, root, audit_dir):
        self.root = Path(root)
        self.files = {}
        with open(Path(audit_dir) / self.AUDIT) as f:
            for row in csv.DictReader(f):
                if row["dyn"] not in self.DYN:
                    continue
                k = (int(row["midi"]), self.DYN.index(row["dyn"]) + 1)
                # two files can sound one key (the same take under two names): keep the one named for it
                if k not in self.files or row["note"] == row["note_file"]:
                    self.files[k] = row["file"]

    def keys(self):
        return list(self.KEYS)

    def folder(self, layer):
        raise NotImplementedError

    def resolve(self, key, layer):
        """The recorded key that stands for (key, layer), and the semitones to transpose it: a
        substitute, or for a key the set doesn't have (a measurement script's fixed key list on the
        Kawai's whole tones), its nearest recorded one."""
        if (key, layer) in self.SUBSTITUTES:
            return self.SUBSTITUTES[(key, layer)]
        if (key, layer) in self.files:
            return key, 0
        near = min((k for k, v in self.files if v == layer), key=lambda k: abs(k - key))
        return near, key - near

    def path(self, key, layer):
        key, _ = self.resolve(key, layer)
        return self.folder(layer) / self.files[(key, layer)]

    def load(self, key, layer):
        from scipy.signal import resample_poly
        _, semis = self.resolve(key, layer)
        x, sr = sf.read(self.path(key, layer), dtype="float64", always_2d=True)
        # to 48 kHz, and a substitute up or down by `semis` (read slower or faster)
        r = Fraction(RATE, sr) * Fraction(2 ** (-semis / 12)).limit_denominator(1000)
        r = r.limit_denominator(2000)
        y = resample_poly(x, r.numerator, r.denominator, axis=0)
        return self.trim(y, RATE), RATE

    @staticmethod
    def trim(x, sr):
        """As trim(), but the soft takes can stand only ~20 dB over the room's noise (the Iowa
        piano's), which crosses 5 % of their peak long before the note does. So: from where a 1 ms
        RMS first passes 30 % of its peak, back to where it last was under 5 % of its peak or 3× the
        noise's RMS in the 0.1 s before, less 2 ms."""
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


class Iowa(Audited):
    """The University of Iowa Musical Instrument Samples' piano: a Steinway model B, recorded in
    2001 at pp, mf and ff, every key, 44.1 kHz stereo; ten files sound another key than their name
    says. Missing: A0 at every dynamic, C1 at pp, C8 at mf."""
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
    AUDIT = "piano_iowa_notes.csv"
    SUBSTITUTES = {(21, 1): (22, -1), (21, 2): (23, -2), (21, 3): (22, -1), (24, 1): (25, -1), (108, 2): (107, 1)}

    def __init__(self, root):
        super().__init__(root, Path(root).parent.parent.parent / "data" / "struck_string_measurements")

    def folder(self, layer):
        return self.root / self.DYN[layer - 1]


class Kawai(Audited):
    """VCSL's Kawai grand ("Grand Piano, K", from VSCO 2 Pro; CC0): 38 keys A0-C8, whole tones in
    the middle, at 4 layers v1-v4 at their natural levels (about 34 dB from v1 to v4), 44.1 kHz
    stereo, the files named an octave low (instrument-research's audit sets them right). The engine's
    30 keys are those nearest a minor third apart: in the middle each grid key's whole-tone
    neighbour a semitone up (E3 for D#3, ...). Missing: A0 at v1 (C1's, 3 semitones down), A#6 at
    v4 (B6's, a semitone down), F#7 at v1 and v2 (G7's, a semitone down). The treble's soft takes
    are cut short (1-4 s)."""
    name = "kawai"
    source = "VCSL (Versilian Community Sample Library), Kawai grand piano (CC0 1.0)"
    layers = 4
    virtual = [3, 7, 11, 14]
    decay_groups = [(1,), (2, 3), (4,)]
    loud_layers = [3, 4]
    phase_from = 3
    strike_layer = 4
    guard_bursts = (93,)    # A6: its fundamental fell 4 dB as it was struck harder (analyze.analyze_key)
    hum = 50
    DYN = ["v1", "v2", "v3", "v4"]
    AUDIT = "piano_vcsl_kawai_notes.csv"
    KEYS = [21, 24, 27, 30, 33, 36, 39, 42, 45, 48, 52, 54, 58, 60, 64, 66, 70, 72, 76, 78, 82, 84,
            87, 90, 93, 96, 99, 102, 105, 108]
    SUBSTITUTES = {(21, 1): (24, -3), (82, 4): (83, -1), (102, 1): (103, -1), (102, 2): (103, -1)}

    def __init__(self, root):
        super().__init__(root, research_dir() / "data" / "struck_string_measurements")

    def folder(self, layer):
        return self.root / "Sustains"


class Knight(Audited):
    """VCSL's Knight upright ("Upright Piano, Knight", from VSCO 2 Pro; CC0): 45 keys, whole tones
    from A0 to B7 and C8, at 2 layers v1 and v2 (about 6-8 dB apart at their natural levels), 44.1 kHz
    stereo, the files named an octave low (instrument-research's audit sets them right). The engine's
    30 keys are those nearest a minor third apart: where a grid key wasn't recorded, its whole-tone
    neighbour a semitone up (C#1 for C1, ...). Its own release and pedal recordings are beside the
    notes (Releases/, Pedal/)."""
    name = "knight"
    source = "VCSL (Versilian Community Sample Library), Knight upright piano (CC0 1.0)"
    layers = 2
    virtual = [3, 14]
    decay_groups = [(1,), (1, 2), (2,)]
    loud_layers = [1, 2]
    phase_from = 1
    strike_layer = 2
    hum = 50
    DYN = ["v1", "v2"]
    AUDIT = "piano_vcsl_upright_knight_notes.csv"
    # its releases are one take per key ("v0"), after a strike of unrecorded velocity: their level at
    # key-up matches v1's 1-2 s into the note as well as v2's 2-3 s, so they stand for the velocity
    # halfway (geometrically) between the two layers'
    RELEASE_DYN = {"v0": float(np.sqrt(LAYER_VEL[3] * LAYER_VEL[14]))}
    KEYS = [k if k % 2 or k == 108 else k + 1 for k in range(21, 109, 3)]

    def __init__(self, root):
        super().__init__(root, research_dir() / "data" / "struck_string_measurements")

    def folder(self, layer):
        return self.root / "Sustains"


class SteinwayVCSL(Audited):
    """VCSL's Steinway B grand ("Grand Piano, Steinway B", from the 1890s; CC0): 42 keys, every other
    semitone from B♭0 to A♭7, at 3 layers v2-v4 (no v1), 44.1 kHz stereo, close-miked, 60 Hz hum;
    the notes without pedal (NoSus/) are used. The source **normalised every note file**, so the
    layers' levels are lost; its release takes (Rel/) weren't, and each starts at key-up with the
    string ringing at its real level: matched to the note at the same layer (partials 1-8, the hold
    0.5-3 s that best fits their shape), they put v3 a median 8.4 dB and v2 18.8 dB under v4
    (28 keys; the Iowa Steinway B's mf and pp sit 11 and 22 dB under its ff), and the note files
    15.2 dB over the releases. load() takes the layers back down by those offsets (LAYER_DB),
    and RELEASE_DB puts the releases on the notes' scale. The engine's 30 keys are recorded ones
    spread evenly from B♭0 to A♭7; the keys beyond take the end ones'."""
    name = "steinway"
    source = "VCSL (Versilian Community Sample Library), Steinway B grand piano, 1890s (CC0 1.0)"
    layers = 3
    virtual = [3, 9, 14]
    decay_groups = [(1,), (2,), (3,)]
    loud_layers = [2, 3]
    phase_from = 2
    strike_layer = 3
    hum = 60
    DYN = ["v2", "v3", "v4"]
    AUDIT = "piano_vcsl_steinway_b_notes.csv"
    KEYS = [22, 24, 28, 30, 34, 36, 38, 42, 44, 48, 50, 54, 56, 58, 62, 64, 66, 70, 72, 76, 78, 82, 84,
            88, 90, 92, 96, 98, 102, 104]
    LAYER_DB = [-18.8, -8.4, 0.0]
    RELEASE_DB = 15.2
    RELEASES = "Rel"

    def __init__(self, root):
        super().__init__(root, research_dir() / "data" / "struck_string_measurements")

    def folder(self, layer):
        return self.root / "NoSus"

    def load(self, key, layer):
        x, sr = super().load(key, layer)
        return x * 10 ** (self.LAYER_DB[layer - 1] / 20), sr


def research_dir():
    """10d6/instrument-research's checkout: $PIANO_RESEARCH, else beside this repo."""
    import os
    return Path(os.environ.get("PIANO_RESEARCH", Path(__file__).resolve().parent.parent.parent / "instrument-research"))


def open_source(path):
    """The recording set in a directory: the Salamander's (Samples/*.flac), the Iowa piano's (pp/,
    mf/, ff/, as instrument-research keeps it in audio/iowa_mis/piano), VCSL's Kawai grand
    (Chordophones/Zithers/Grand Piano, Kawai, with Sustains/) or VCSL's Knight upright (Upright
    Piano, Knight) or VCSL's Steinway B (Grand Piano, Steinway B, with NoSus/), or the bitKlavier
    Grand's LipCardioid package (A0v1.wav ...)."""
    p = Path(path)
    if (p / "A0v1.wav").exists() or any(p.glob("*/A0v1.wav")):
        for pair in SteinwayDPosition.PAIRS:
            if pair in str(p.resolve()):
                return SteinwayDPosition(p, pair)
        if "LipCardioid" not in str(p.resolve()):
            raise SystemExit(f"{path}: not one of the engine's mic positions (LipCardioid, {', '.join(SteinwayDPosition.PAIRS)})")
        return SteinwayD(p)
    if (p / "Samples").is_dir():
        return Salamander(p)
    if (p / "ff").is_dir() and (p / "pp").is_dir():
        return Iowa(p)
    if (p / "NoSus").is_dir() and "Steinway" in p.resolve().name:
        return SteinwayVCSL(p)
    if (p / "Sustains").is_dir() and "Knight" in p.resolve().name:
        return Knight(p)
    if (p / "Sustains").is_dir() and "Kawai" in p.resolve().name and "Legacy" not in p.resolve().name:
        return Kawai(p)
    raise SystemExit(f"{path}: not a recording set this knows (the Salamander's, audio/iowa_mis/piano, "
                     "VCSL's Grand Piano, Kawai, Upright Piano, Knight or Grand Piano, Steinway B, or the bitKlavier Grand's LipCardioid)")
