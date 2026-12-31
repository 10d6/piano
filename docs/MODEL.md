# How the piano is modelled

This explains what the engine does and where each number comes from. The
README has the short version; `docs/TESTING.md` explains how the result is
checked against the real piano.

## Contents

- [Overview: the signal path](#overview-the-signal-path)
- [The approach](#the-approach)
  - [The data pipeline](#the-data-pipeline)
- [The recordings](#the-recordings)
- [Other pianos](#other-pianos)
  - [The Steinway B (Iowa)](#the-steinway-b-iowa)
  - [The Kawai grand (VCSL)](#the-kawai-grand-vcsl)
  - [The Knight upright (VCSL)](#the-knight-upright-vcsl)
  - [The Steinway B 1890s (VCSL)](#the-steinway-b-1890s-vcsl)
  - [The Steinway D (bitKlavier)](#the-steinway-d-bitklavier)
  - [Microphone positions](#microphone-positions)
  - [Modelled positions](#modelled-positions)
  - [The top keys' pitch and stiffness](#the-top-keys-pitch-and-stiffness)
  - [How a piano with fewer layers is stored](#how-a-piano-with-fewer-layers-is-stored)
  - [Adding a piano](#adding-a-piano)
  - [When the owner hears something wrong](#when-the-owner-hears-something-wrong)
- [The measured piano](#the-measured-piano)
  - [The partials](#the-partials)
  - [The strike](#the-strike)
  - [The body's ring](#the-bodys-ring)
  - [Mechanical noises](#mechanical-noises)
  - [Sympathetic resonance: the free strings](#sympathetic-resonance-the-free-strings)
  - [Voices, dampers and the rest](#voices-dampers-and-the-rest)
  - [Dampers](#dampers)
- [Controls on the measured piano](#controls-on-the-measured-piano)
  - [Velocity](#velocity)
  - [Brightness, range and cut](#brightness-range-and-cut)
  - [The hammer's spectrum and Hardness](#the-hammers-spectrum-and-hardness)
    - [The hammer, simulated](#the-hammer-simulated)
  - [The hammer's surface](#the-hammers-surface)
    - [Wear and Uneven](#wear-and-uneven)
  - [Strike Point](#strike-point)
  - [Strike Depth](#strike-depth)
  - [The soft pedal](#the-soft-pedal)
  - [The strings: Stiffness and Overtone Decay](#the-strings-stiffness-and-overtone-decay)
  - [A key struck while it rings: Restrike](#a-key-struck-while-it-rings-restrike)
  - [Key maps](#key-maps)
  - [Preparations](#preparations)
- [Space](#space)
- [Creative additions](#creative-additions)
  - [Touch Point](#touch-point)
  - [Listening Point](#listening-point)
  - [The partial arpeggiator](#the-partial-arpeggiator)
  - [The kit's arpeggiator and sequencer](#the-kits-arpeggiator-and-sequencer)
  - [Modulation](#modulation)
- [Multis](#multis)
- [What isn't modelled (yet)](#what-isnt-modelled-yet)
- [Parameters](#parameters)
- [Appendix A: Glossary](#appendix-a-glossary)
- [Appendix B: Design history](#appendix-b-design-history)
  - [The body's ring: calibrating level and decay by resynthesis](#the-bodys-ring-calibrating-level-and-decay-by-resynthesis)
  - [Overtone Decay: a physical loss law](#overtone-decay-a-physical-loss-law)
  - [Space: the 1.6 s noise room it replaced](#space-the-16-s-noise-room-it-replaced)
  - [Strike Depth: the first Strike Point (PR #11)](#strike-depth-the-first-strike-point-pr-11)

## Overview: the signal path

A note travels through these stages. Each has a section below.

1. **Velocity** becomes a recorded *layer* (the tone) and a level (`Piano::velocityMap`; Velocity).
2. **The partials** of the two measured keys nearest the note are blended into a set of decaying
   sinusoids, with per-microphone levels and phases (The partials). The controls that reshape them at
   the strike are Brightness, Hardness, Strike Point, Strike Depth, the hammer's surface, Stiffness, Soft
   Pedal and Restrike.
3. **The strike** (the hammer, the action and the soundboard) is added: a recorded response from A2 up,
   band noise below (The strike).
4. **The body's ring** and the **mechanical noises** are band noise shared by all keys, in the synth
   rather than the voice (The body's ring; Mechanical noises).
5. **The free strings** are driven by the mix of everything above and ring in sympathy (Sympathetic
   resonance).
6. **Width and the reverb** come last (Space).

Controls that go beyond the measured piano (Touch Point, Listening Point, the arpeggiators and the
modulation matrix) are under Creative additions. Every control that departs from the measured piano
defaults to the measured sound, bit for bit; each section says so for its own control. Terms such as
*partial*, *mode*, *layer* and *perceptual distance* are in the Glossary at the end; the stages the
analysis tools feed are in The data pipeline.

## The approach

Each note is a **sum of decaying sine partials** (modal synthesis). What isn't a partial is
the strike (the hammer, the action and the soundboard's response in the first 0.3 s), played
from A2 up as each key's own recorded response with its partials removed, 0.3 s per measured
key (see The strike, below); band noise for the strike below A2, for the body's ring and for
the mechanism. Around the notes there is a bank of free strings for sympathetic resonance,
and around the piano a generated reverb (Space, below: the recordings are close-miked).
Apart from those strikes there is no audio from the recordings in the synth. The work is
split in two:

1. **Analysis** (`tools/*.py`, offline, Python). It measures the recordings of
   a real piano and writes small tables: `tools/salamander*.json`, turned into
   `src/PianoData.h` by `tools/make_header.py` (each other piano likewise: Other pianos). The tables come to a few
   hundred kB of source and compile to much less.
2. **Engine** (`src/Synth.cpp`, C++ on synthkit). It plays those tables back in
   real time, in the browser (WASM, AudioWorklet) and as a plugin.

The rule throughout is to **measure first, then model**. Each part of the
sound is measured from the recordings; the model gets only the structure
needed to reproduce it. Where a part couldn't be measured, this document says
so. Every part was then checked by rendering the model and comparing it with
the recordings (TESTING.md). Several measurements were later corrected by
comparing renders with the recordings: *calibration by resynthesis*.

### The data pipeline

```
recordings ─ analyze.py ── salamander.json ─ analyze_onset.py ─ salamander_onset.json
           │                     │                                     │
           │                     └──── analyze_modes.py (modes into salamander.json) ──┬─ analyze_noise.py ─ salamander_noise.json ─┐
           │                                                                           └─ analyze_body.py ── salamander_body.json ──┤
           └ analyze_mech.py ─────────────────────────────────────────────────────────────────────────────── salamander_mech.json ─┤
                                                                                                                                    │
                                                    make_header.py → src/PianoData.h → build ───────────────────────────────────────┘
                                                    calibrate_noise.py (renders; adjusts salamander_noise.json; repeat ×3; keys below A2 only)
                                                    analyze_strike.py (recordings + a build → salamander_strike.npz; then make_header, build)
          salamander.json ─ analyze_hammer.py ─ salamander_hammer.json (the hammer's corner; into make_header)
          salamander.json ─ analyze_point.py ── salamander_point.json (each key's strike point and comb; into make_header)
                                                    choose_modes.py (renders; per key, modes or not; then make_header, build)
```

The commands, their order and what to rerun after what are in the README (Measurement data).
Everything downstream of `analyze.py` uses its partials; the noise analysis uses the modes'
envelopes (`analyze.partial_env`), so it follows `analyze_modes.py`.

## The recordings

**Salamander Grand Piano V3** by Alexander Holm (a Yamaha C5 grand), CC BY
3.0, from the sfz conversion at `github.com/sfzinstruments/SalamanderGrandPiano`:

- 30 keys, every minor third from A0 to C8, each at **16 velocity layers**,
  48 kHz / 24-bit, through **two AKG C414s in an AB pair** about 12 cm above
  the strings. The model keeps the two microphones apart throughout: every
  level, phase and noise band is per mic.
- `rel1`–`rel88`: each key's mechanical noise as it comes back up. These are
  normalised, so their level comes from the sfz's own mix, −37 dB.
- `pedalD1/2`, `pedalU1/2`: the sustain pedal going down and up (sfz mix −20
  and −19 dB). `pedalD` lasts 6 s, mostly the free strings ringing after the
  dampers lift.
- `harm*` (harmL, harmS, harmV3; every minor third, A0-D#6): each key's residual ring after its
  damper lands, faded in over its first ~100 ms; the sampler plays it under the note's own 1 s fade
  at key-up. Measured for the dampers (`analyze_dampers.py`, Dampers below); not played.

Things to know about these recordings:

- The note files are aligned to their attack: the analysis starts 2 ms before
  the mono signal first crosses 5 % of its peak (`analyze.load`).
- They hold the recording room's **mains hum** (50 Hz and harmonics) and some
  rumble, which dominate the top notes' late tails. Analyses leave the hum's
  frequency bins out, and the model doesn't reproduce it.
- The **58 keys between** the sampled ones are interpolated (see below).
  `tools/measure/holdout.py` checks how well that works: a key left out lands 25 % from its
  recording, and `tools/measure/neighbour.py` shows a real neighbouring key's recording, played
  at its pitch, is as far (24.6 %). So the interpolation has nothing left to learn from the
  neighbours, and this is not listed as a gap (docs/TESTING.md).

## Other pianos

The engine plays any of six measured pianos (**Piano**, `tone.piano`, in Tone): each is a
real instrument measured from its own recordings by the same pipeline, and every control, the
creative additions included, works the same on each. The Salamander's Yamaha C5 is the default
and stays bit-identical to the single-piano engine. The rest of this document describes the
Salamander; this section says what differs for the others.

Each piano's tables are generated into their own headers (`src/PianoData.h` and
`src/PianoStrike.h` for the Salamander, `src/<Name>Data.h` and `src/<Name>Strike.h` for the
others), in a namespace of their own, with the shapes `src/PianoCommon.h` declares: 30 keys, 16
layers, the same noise bands. The strike header ends with the piano's `Instrument`, pointers to all
of its tables, and `src/Instruments.h` lists them in the order of the Piano choice. The engine reads
every measured table through the Instrument it is playing: the synth through `Piano::inst` (read
once per host block in `processEvents`; a change rebuilds the free strings' bank), a voice through
its own `vd`, taken at each strike. So notes already ringing keep their piano when the choice
changes, and a restrike on the other piano doesn't fold the old vibration into the new piano's
modes (Restrike: its components go on as they are).

What the tools read is the same per piano: `tools/<piano>.json` and its `<piano>_*.json`,
`<piano>_strike.npz`. The recordings are opened through `tools/piano_source.py`, which knows each
set's layout (keys, layers, file names, sample rate, mains hum), so every analysis and measurement
takes either set's directory where it took the Salamander's (`--sal` for `tools/measure/`).

### The Steinway B (Iowa)

The **University of Iowa Musical Instrument Samples** piano: a Steinway & Sons model B, recorded in
November 2001 in a teaching studio (not anechoic) through two Neumann KM 84s 8 inches above the bass
and treble strings, 16-bit / 44.1 kHz, one note per file at **pp, mf and ff**, every key. It has no
formal licence: the University describes the samples as freely available for any project without
restrictions (10d6/instrument-research's `LICENSES.md` advises written confirmation before a
commercial release). instrument-research keeps the files (`audio/iowa_mis/piano`) and an audit of
their names (`data/struck_string_measurements/piano_iowa_notes.csv`, KB §10.1): ten files sound
another key than their name says, and `piano_source.Iowa` reads each key from the file that sounds
it.

- **Keys.** The same 30 keys as the Salamander's. Where a dynamic has no recording of one, its
  nearest recorded neighbour is transposed by resampling (`Iowa.SUBSTITUTES`): A0 at every dynamic
  (from B♭0, or B0 at mf), C1 at pp (from C♯1), C8 at mf (from B7). Their decays are those of the
  neighbour's strings, 6 % faster or slower per semitone.
- **Alignment.** The soft takes stand only about 20 dB over the room's noise, which crossed 5 % of
  a pp note's peak up to 0.3 s before the note: the attack is found from where a 1 ms RMS first
  passes 30 % of its peak, back to where it was last under 5 % of its peak or 3× the noise before it
  (`Iowa.trim`). With the Salamander's rule, the pp layer was first measured on the room's noise.
- **Resampled** to 48 kHz on reading, so every tool sees what it saw before; the hum is 60 Hz.
- **No release, pedal or damper recordings**: it borrows the Salamander's mechanical noises and
  damper measurements (`mech_from` in `tools/iowa.json`), and the simulated hammer surface
  (`surface_from`: Edge, Weight and Core aren't measured on either piano).
- **The body's ring.** In a reverberant room, what lies between a soft note's partials is mostly the
  room: measured per layer, pp A4's ring came out as loud as the note and pp C8's 20 dB louder. The
  soundboard answers in proportion to the strike, so the softer layers take the loudest layer's
  ring, moved band by band by their partials' level in that band (`analyze_body.py`, for a piano
  with fewer layers): the felt brightens with the strike, so a soft note's top bands fall far more
  than its total. Moved by the total (until PR #56's review), the Kawai's soft rings stood up to 29
  dB over their own at 1-4 kHz where those can be measured (median +3, a quarter over +6 dB); band
  by band, median −2 and 3 % over +6 dB (the Steinway's: +1 / 23 % before, −3 / 5 % now;
  `BODY_DEBUG=1` prints them). Below C3, where every key takes C3's ring, such a piano's bass key
  takes C3's loudest layer's ring moved by its own partials (`make_header.py`): with C3's softer
  layers, nearly as loud as its loudest, the Kawai's bass at velocity 90-110 rang 10-17 dB over its
  recordings at 4-8 kHz and the Steinway's at mf 10-23 dB at 2-8 kHz: most likely the rattle the
  owner heard on the Kawai's bass (like a snare in the room) as each note's attack died. Bands
  that fade slower than 5 dB/s (the room's reverberation, the noise) are left out as on the
  Salamander, so the recordings' long reverberant tail isn't played: Space adds a room.
- **Level.** The recordings are quieter (ff peaks near −18 dBFS); `levelDb` (11.48 dB,
  `tools/level_piano.py`) makes it **as loud to the ear**: each key's ff recording against the
  Salamander's loudest layer (16: each piano's hardest strike), through the perceptual distance's
  model of hearing, solved so the median key is as loud on both. Rendered, the two pianos are
  then within 0.5 dB-equivalent of each other at every velocity from 40 to 127 (median over the 30
  keys; `perceptual.loudness`, the first 1.5 s). Each key keeps its own balance: the bass (A0-B2)
  is 2-3 dB quieter than the Salamander's, the treble 1-1.5 dB louder. In the bass that is the
  piano's own: its fundamental is 11 dB under its partials 1-8 at E2-D♯3 and 8 dB at E3-D♯4,
  against the Salamander's 3-4 (instrument-research's analysis of the recordings agrees with this
  one; the VCSL Steinway B, another of the same model, sits between at 8 and 4 dB, so part is the
  model of piano and part the Iowa recording). It was first matched on the keys' summed partial
  power at the Salamander's layer 15 (8.05 dB): a few loud treble keys decided that sum, and the
  Salamander plays one layer more above it, so the Steinway sounded a median 2-3 dB quieter (5 dB
  in the bass), which the owner heard. Its notes peak as the recordings do (crest factors within
  ~2 dB of them), but its louder middle and treble make loud chords peak 1.5-6 dB higher than the
  Salamander's at the same loudness: `tests/iowa.json`'s velocity-120 chord reaches the output
  limiter by 2.5 dB (the Salamander's pedalled glissando, 1 dB).

How close it is (`tools/measure/perceptual.py --sal <iowa>`, every measured key at pp, mf and ff):
median **11.5 %** (bass 11.2, middle 8.6, C6 up 20.7; pp 14.1, mf 11.0, ff 9.6), against 13.2 %
before calibrating the noise and attack and recording the strike. The Salamander, measured at four
of its sixteen layers, is 8.5 % (bass 8.7, middle 4.9, treble 22). The weakest: the top octave's pp
(D♯7-C8, 50-100 %), where a note stands little above the room's noise (there the distance's
percentages are of a sustain that is nearly silent in both); the docs/TESTING.md table has the rest.
Its top five keys played 92-755 cents sharp until the tuning repair below was fixed (PR #56).

### The Kawai grand (VCSL)

VCSL's (the Versilian Community Sample Library's) Kawai grand, "Grand Piano, K" from VSCO 2 Pro,
CC0: 38 keys from A0 to C8 (about a minor third apart at the ends, whole tones from C3 to C6) at four
layers, v1-v4, at their natural levels (about 34 dB from v1 to v4), 44.1 kHz stereo, close-miked,
50 Hz hum. The files are named an octave low; instrument-research's audit
(`piano_vcsl_kawai_notes.csv`) gives each its key, and `piano_source.Kawai` reads through it.

- **Keys.** The engine's 30 (`Kawai.KEYS`): A0-A2 and D♯5-C8 on the minor-third grid, between them
  the recorded whole tones nearest it (E3 for D♯3, F♯3, A♯3, C4, E4, F♯4, A♯4, C5). The engine
  doesn't need them a minor third apart: each key holds its note, and the keys between are
  interpolated as on the Salamander. Missing at a layer and transposed from a neighbour: A0 at v1
  (C1's, 3 semitones down), A♯6 at v4 and F♯7 at v1-v2 (a semitone down).
- **Layers.** v1-v4 sit at engine layers 3, 7, 11 and 14; the soft, medium and loud decay shapes are
  v1, v2-v3 and v4.
- **The layers are separate takes.** Each layer's partials fit their modes well alone (C4: 1.5-2.4 dB
  for one layer), but not all four together (4.2 dB): the strings drifted a little between the takes,
  and the engine's modes are shared by every layer (Restrike folds by them). So most of the middle
  keys' partials keep the per-layer decay description (`analyze_modes.py` keeps a partial's modes only
  where they fit better; C4 has them on 14 of 56 partials, A♯3 on 13 of 61, the bass on most).
  `choose_modes.py` still found the modes nearer on 29 of 30 keys.
- **Short treble takes.** From D♯5 up, the soft takes stop after 1-4 s (faded to digital silence),
  the loud ones after 2-5 s: decays there are measured over what there is.
- **Level.** As loud by ear as the Salamander's layer 16: `levelDb` 8.27 dB (`level_piano.py`, each
  key against the Salamander's nearest measured key). Its dynamics are the widest of the six:
  rendered, it is as loud as the Salamander from velocity 100 up (median within 0.6 dB-equivalent),
  1.2 dB quieter at 70 and 5.7 dB quieter at 40 (15 keys).
- **Its own key release** (`tools/analyze_releases.py` → `kawai_mech.json`, `kawai_dampers.json`):
  VCSL recorded 79 releases (v2-v4, A0-D♯6), each starting at key-up with the string still ringing,
  on the same chain as the notes, so the noise's level against the notes and the dampers' depth below
  key-up are measured directly (Dampers, below, has what it found). Borrowed, as for the Iowa piano:
  the Salamander's pedal (not recorded) and its hammer surface.

How close it is (`perceptual.py --sal <kawai>`, 30 keys × 4 layers, engine layers 4, 8, 12, 15):
median **18.0 %** (bass 13.1, middle 14.4, C6 up 32.2; v1 25.1, v2 20.6, v3 16.2, v4 14.9), against 21.1 % before
calibrating the noise and attack and recording the strike. The
weakest: the treble's soft takes (E5-C8 at v1-v2, 40-230 %), short and near-silent in the sustain
window, and the middle keys' sustain (C4, E4, A♯4: 20-60 %), where the per-layer description's beats
don't line up with the takes'. The docs/TESTING.md table has the rest.

### The Knight upright (VCSL)

VCSL's Knight upright ("Upright Piano, Knight", sampled by Simon Dalzell of Ivy Audio for VSCO 2 Pro),
CC0: 45 keys, whole tones from A0 to B7 and C8, at two layers, v1 and v2, at their natural levels (6-8
dB apart), 44.1 kHz stereo, 50 Hz hum; the files are named an octave low, and instrument-research's
audit (`piano_vcsl_upright_knight_notes.csv`) gives each its key (`piano_source.Knight`). Beside the
notes are one release take per key and pedal-down and pedal-up takes.

- **Keys.** The engine's 30 (`Knight.KEYS`): each grid key where recorded, else its whole-tone
  neighbour a semitone up (C♯1 for C1, …, C♯3 for C3); nothing is missing or transposed. Below C3 the
  body's ring is C♯3's (`make_header.py` takes the first measured key from C3).
- **Layers.** v1 and v2 sit at engine layers 3 and 14; the soft and loud decay shapes are v1's and
  v2's, the medium one both together. Unlike the Kawai's, its two layers fit shared modes well (1.0-2.3
  dB from A0 to G5, against 2.6-6.6 dB for the per-layer description), so modes carry it to the top.
- **Level.** As loud by ear as the Salamander's layer 16: `levelDb` 9.97 dB. Its two layers are close,
  so its dynamics are the narrowest of the six: rendered, it is as loud as the Yamaha at velocity
  100-127 (−0.8 / +0.1 dB-equivalent), 3.3 louder at 70 and 7.4 louder at 40 (Dynamics widens that).
- **Its own key release** (`tools/analyze_releases.py`, as the Kawai's): its 45 takes carry no velocity
  ("v0"); their level at key-up matches v1's 1-2 s into the note as well as v2's 2-3 s, so they stand
  for the velocity halfway (geometrically) between the layers' (`Knight.RELEASE_DYN`, a judgment: the
  key noise's level rides on it, by the engine's release tracking). Its dampers are an old upright's
  and weak: in the bass they land 60-150 ms after key-up and take 20-30 dB/s off, to only 7-8 dB under
  key-up, after which the string rings on at 8-10 dB/s; from C3 they fall at 50-230 dB/s, 22-28 dB
  deep, and ring on at 10-35 dB/s (instrument-research's own measure of these takes agrees: A0-E2 fall
  −20 dB/s, 10 dB deep at 300 ms). So a released bass note rings on for several seconds, and random
  fast passages need 12 s to fall silent (`stress.py --tail 12`), where the grands need 3. Against the
  takes (`dampers.py`): within 6 dB to 0.3 s by register, the key noise within ~4 dB per band (the 62 Hz
  band up to +6).
- **Borrowed:** the Salamander's pedal noises (its own `Pedal/` takes aren't measured yet) and hammer
  surface.
- **Not modelled:** with dampers this weak, the recordings' other strings ring along far more than the
  engine's free strings do (`freestrings.py`: 64 dB weak, against 38 on the Kawai).

How close it is (`perceptual.py --sal <knight>`, 30 keys × 2 layers, engine layers 4 and 15): median
**9.8 %** (bass 8.9, middle 8.0, C6 up 17.3; v1 11.6, v2 8.0), the closest of the other pianos.
The weakest: the top keys at v1 (G7, A7, C8: 34-40 %). The docs/TESTING.md table has the rest.

### The Steinway B 1890s (VCSL)

VCSL's Steinway B grand ("Grand Piano, Steinway B", from the 1890s; CC0): 42 keys, every other
semitone from B♭0 to A♭7, at three layers, v2-v4 (no v1), 44.1 kHz stereo, close-miked, 60 Hz hum;
the takes without the pedal (`NoSus/`) are used (`piano_source.SteinwayVCSL`; audit
`piano_vcsl_steinway_b_notes.csv`).

- **Keys.** The engine's 30 are recorded keys spread evenly from B♭0 to A♭7 (`SteinwayVCSL.KEYS`);
  A0 and the keys above A♭7 take the end ones' (`spanFor` holds the ends), so nothing is transposed.
  F♯4 rather than G♯4: from G♯4 up this piano's unisons beat hard enough that partials 2-8 dip after
  the strike and swell back 4-7 dB at 0.1-0.3 s (median over them; F♯4 and below under 1 dB), heard
  as a "wow". With G♯4 measured, F♯4 and G4 played its modes (`spanFor`: the nearer key's) and
  swelled as much (the owner heard F♯4-A4); with F♯4 measured they follow its own recording (its
  distance 19-25 %, was 35-41 %), and only G♯4-B4 swell, as the recordings do (G♯4 now plays A♯4's
  modes: 34-37 % from its own recording, a key between the measured ones).
- **Layers.** v2-v4 sit at engine layers 3, 9 and 14, as the Iowa piano's pp/mf/ff.
- **Its notes were normalised.** The source evened out every note file's level ("use a velocity curve
  to re-generate dynamic range"), so its layers' loudness is lost. Its release takes (`Rel/`)
  weren't: each starts at key-up with the string still ringing at its real level. Matching each to
  the note at the same key and layer (partials 1-8, at the hold of 0.5-3 s that best fits their
  shape) puts v3 a median 8.4 dB and v2 18.8 dB under v4 (28 keys; interquartile ranges 6 and 10 dB
  wide), and the note files 15.2 dB over the releases. The Iowa piano, also a Steinway B and recorded
  at its natural levels, has its mf and pp 11 and 22 dB under its ff. `SteinwayVCSL.load` takes the
  layers back down by those offsets (`LAYER_DB`, the same for every key: per key they scatter too
  widely), and `RELEASE_DB` puts the releases on the notes' scale. Rendered against the Yamaha, it
  then follows its loudness within ~1 dB-equivalent from velocity 40 to 127.
- **Level.** As loud by ear as the Salamander's layer 16: `levelDb` 4.09 dB.
- **Its own key release** (`tools/analyze_releases.py`, from its 99 release takes, v2-v4): landing
  within 0-45 ms (later after a loud strike); fall 82-134 dB/s in the bass, 88-283 above; 12-28 dB deep;
  residual ring 14-35 dB/s. instrument-research's own measure agrees (A0-E2: fall −49 dB/s, 20 dB deep
  at 300 ms, residual −23 dB/s). So the bass rings on after key-up for a few seconds: random fast
  passages fall silent within 8 s (`stress.py --tail 8`). Against the takes (`dampers.py`): within ~5
  dB to 0.3 s by register and layer, the key noise within ~2 dB per band but the treble's top two
  (+6 to +8).
- **Borrowed:** the Salamander's pedal noises and hammer surface.

How close it is (`perceptual.py --sal <steinway>`, 30 keys × 3 layers, engine layers 4, 10, 15):
median **11.4 %** (bass 9.6, middle 9.1, C6 up 23.1; v2 13.5, v3 10.9, v4 10.9). The weakest: the top
keys at v2 (A♭7 71 %, D7 43 %, F♯7 37 %). The docs/TESTING.md table has the rest.

### The Steinway D (bitKlavier)

The bitKlavier Grand (Princeton University, 2021; D. Trueman, A. Villalta, M. Wang, J. Gordon, K. Chou
and C. Ayers; CC BY 4.0): a new Steinway D, lid open, in a hall, at the Salamander's own 30 keys and 16
layers, 44.1 kHz / 16-bit, recorded through nine microphone pairs at once. This is the pair at the piano's
lip (`LipCardioid`: two cardioids facing the open lid), the owner's choice of default; three other positions of
the same strikes are under Microphone positions, below (10d6/instrument-research,
`docs/piano/piano_mic_positions.md`: the audit of the recordings and the plan). `piano_source.SteinwayD`; `tools/fetch_bitklavier.sh` there fetches them.

- **The recordings.** Every file was balanced by hand (a gain of a dB or two), trimmed to its attack with a
  5 ms fade in, and denoised. The layers step up evenly on every key (24-29 dB from v1 to v16).
- **Borrowed.** Its key releases (`rel1`-`88`) were raised until some stand above the softest notes, so their
  level is lost: the mechanical noises and dampers are the Salamander's, as the Iowa piano's are. The hammer's
  simulated surface too.
- **The top keys' pitch** (`analyze.top_key_fit`, for a set with `top_b`). From A6 up the free fit failed: the
  second partial it found was an exact double of the fundamental (2 f1, 20-45 cents under the string's own), so
  B came out zero, or it fell back to nominal pitch on keys tuned 34-62 cents sharp. There the fundamental is
  measured, and B is the piano's own line through C4-F♯6 (5.8 × 10⁻³ at F♯6, × 1.098 a semitone), set by the
  third partial where one stands clear: it lands within 12 cents of the line's place on every key that
  has one.
- **Between two layers, the nearer one's modes whole** (`whole_layers` → `partialEarly`). Its strikes share a
  partial out among its modes differently from layer to layer: halfway between two layers, the modes' levels
  blended one by one with the nearer one's phases, 377 of its 1066 modal partials moved more than 1.5 dB (81 of
  the Salamander's 1123). Where the modes nearly cancel, the note dropped out: C6 by 8.6 dB between velocities
  92 and 119, its recordings rising all the way. So the engine plays the nearer layer's modes as they are, all
  moved by one gain per mic to the partial's level between the layers: its power over the first 0.3 s, as the
  modes add up (`make_header.early_levels`). At a layer itself nothing changes. Pulling each layer's modes
  towards shared proportions instead was tried and dropped: the strikes really differ, and what steadied the
  steps moved the layers. The pianos measured at fewer layers have the table too (How a piano with fewer layers
  is stored); the Salamander, whose layers agree, doesn't and plays as before.
- **Two measurements guarded** on the same set: a level read in a beat's trough (one layer more than 3 dB under
  its neighbours, against the partial's band over 0.3 s) takes theirs (`steady_levels`), and a burst found only
  at medium strikes is dropped (D♯7's, 17 dB: it played 7 dB loud there).
- **C7 and D♯7 levelled by rendering** (`tools/calibrate_plain.py`, −3.9 and +2.7 dB): partials without modes
  start their beat or cluster together, which can add up above the level measured.
- **Level** +2.65 dB (`level_piano.py`). Tuning: the bass 5-26 cents flat, the top three keys 34-62 sharp. Its strings
  from D♯1 to D♯2 are 9-33 % less stiff than the C5's (B 6.5-7.4 × 10⁻⁵).

### Microphone positions

The Steinway D can be heard from four places (**Mic Position**, `mic.position`): the lip (the default, as
above), the **Harp** (`HarpOmni`, two omnis over the strings), the **Stage Lid** (`StageLidORTF`, an ORTF pair on
the stage facing the lid) and the **House** (`HouseORTF`, an ORTF pair in the hall). They are four recordings of
the same strikes, not a simulation. **Second Mic** and **Mic Blend** mix two of them. The other grands'
positions are modelled (Modelled positions, below); the Knight upright has only its own, and the controls are greyed
out there. On the D, As Recorded and Lip are the same.

- **What a position is.** An `Instrument` of its own (`steinwaydharp`, `-stage`, `-house`; `kSteinwayDPositions` in
  `src/Instruments.h`) that shares the lip's keys, partials, modes (frequency and decay), swell and hammer tables
  (`using` declarations; `make_header.py` checks them row by row) and has its own levels and phases per layer and
  mic, strike noise, recorded strikes, body ring and level. The JSON names its piano (`"base"`).
- **Measuring one** (`tools/analyze_position.py <lip> <pair> tools/steinwayd.json tools/<name>.json`). The strings
  are the same, so only how each mode reaches each microphone is solved, with the poles held.
  - *Alignment* (`tools/<name>_align.json`, applied by `piano_source.SteinwayDPosition`). Each file was trimmed to
    its own attack and balanced by hand. A position is linear, so the ratio of two pairs' partials is one complex
    number at every strike: per file, the shift (up to ±4 ms) and gain that make it so are taken out. The
    attack's own time says which period to line up on. From A5 up a file's gain is its whole level's over
    5-120 ms: 1-5 partials gave gains up to 17 dB wrong. So the velocity layers step as the lip's do, and the
    positions start together: House isn't late by its distance, as engineers line up spaced microphones.
  - *Near-singular layers.* Held at another pair's poles, a layer's solution can blow up: each layer takes the
    least damping that keeps its modes no more opposed than the lip's own and no louder than was recorded. A
    layer that still stands 6 dB off both neighbours takes the nearer one's modes at the level between them.
  - *In step* (`in_step`). Each partial's phase against the lip's is made the same at every layer (one turn per
    layer; the position alone sounds the same). Before it, a blend reinforced a partial at one velocity and
    cancelled it at the next: Harp with House fell 9.9 dB at D6.
  - Then noise, body, level, the calibrations and the strike as for any piano. Onset, hammer, strike point and
    `modes_off` are the lip's.
- **Levels** are set by ear like the pianos' (`level_db` 0.27, 1.66 and 1.46 dB), so changing the microphone doesn't
  change the loudness: within 0.6 dB at the median note for any position or blend, single notes ±4 dB.
- **Mic Blend** is an equal-power crossfade, worked out at the strike: a mode heard from two places is one mode
  with the sum of its two complex gains, so partials cost nothing more; band noise, body ring and partials without
  modes add as powers, and both positions' recorded strikes play. Partials reinforce and cancel, as with
  real microphones. At 100 % the second position plays alone.
- **From the next note.** The microphones are part of the strike, like Piano: what rings keeps its own. Restrike
  still folds the old vibration in, since the modes are the same.
- **The free strings** stay the lip's. They are driven by what the piano plays, so they already carry the
  position's tone once; giving them its gains too would count it twice. A mic move doesn't restart them.
- **Key, pedal and damper** noises are the Salamander's at every position, as close as they were recorded.
- **How far apart they sound** (perceptual distance from the lip, five keys at velocity 90): Harp 23 %, Stage Lid
  22 %, House 27 %; Mic Blend towards House 10 % at 25, 16 % at 50. (The Yamaha is 33 %.)
- **Storage.** The strikes are kept at 8 bits, each 32 samples on their own scale (`strikePacked`), 67-70 dB under
  the sound; packed without loss like the others (Memory and size), 0.3 MB a position.

### Modelled positions

The Yamaha, the Iowa and 1890s Steinways and the Kawai were each recorded with one pair close over the strings, as
the D's Harp pair was. **As Recorded** (the default) and **Harp** play them as they are; **Lip**, **Stage Lid** and
**House** are modelled (`tools/model_positions.py` → `src/ModelledMics.h`, applied by `src/Modelled.h`). They say
what such a position does to a grand, not how that very piano sounded from there: no recording could check it.

What moves is what belongs to the place, read from the D's own move from Harp to there; the rest stays the piano's:

- **Tone**: the change of level with frequency and key, smoothed (0.35 octave, 5 semitones).
- **Each partial's gain.** Partials stand unevenly around a smooth curve (7.5 dB), and most of that is the strings'
  and the soundboard's. On the D, `share` of a partial's unevenness at Harp is there at the other positions too:
  0.6 in the bass, 0.8 above 300 Hz. A second piano agrees (the Headroom Yamaha C3, close pair and tree: 0.56-0.75).
  So a partial keeps `share` of its own unevenness and takes the rest from the D's partial of the same key and
  number: gain = tone + (D there − share × D at Harp) − (1 − share) × own. The result is as uneven as a recording
  (7.8-8.6 dB; the pianos' own 7.5-8.4), where adding the D's change outright would make it more so. Which partial stands
  out is the D's, not this piano's: that part can't be known.
- **Left and right**: the level and phase between the microphones are the D's at that place, since the source cancels
  out of the ratio. So the image narrows with distance as on the D: median L/R correlation 0.15-0.39 at the lip, 0.53-0.68 at the
  stage lid, 0.82-0.84 in the house (the D's 0.40, 0.64, 0.84).
- **Strike noise, body ring, recorded strike**: the D's change by band, smoothed over the keys (the recorded strike's
  level only: its spectrum changes by about 3 dB at most). Below 62 Hz the D's recordings are the hall's floor, so the ring
  there keeps the piano's decay and takes the next band's level: read as a ring, the rumble left the Yamaha's top
  notes humming at 49 Hz.
- **Even keys**: what the partials' gains do to a whole key's loudness is taken out. A real position's uneven keys are
  a fact; invented ones would be a fault. Single keys end within −4.0 and +3.1 dB of as recorded.

One gain and one turn per partial and mic, at every velocity, and a partial's modes move together: tuning, decay,
beating and dynamics stay the piano's own. Applied to the D itself from Harp, the method gives its real positions back
(0.06-0.07 dB): a check of the arithmetic, not of the other pianos. By ear a move is about as large as the D's own
(from Harp, five keys at velocity 90): Lip 15-21 % (the D's 31), Stage Lid 18-21 % (19), House 24-25 % (25).

The hall isn't in it beyond the body's ring: use Reverb. The tables take 0.2 MB of the page; the positions are built
once per process, in `prepare` (each an `Instrument`, so Mic Blend and Restrike work as on the D).

### The top keys' pitch and stiffness

The top keys have 1-6 partials below 20 kHz, and their stiffness (B) and pitch fits can fail.
`make_header.py`'s `repair`: log B against the key is a robust (Theil-Sen) line through the keys
with at least 8 partials from G♯3 up, and a key with fewer whose B is off it by more than 2.5× takes
the line's; where such a key's fundamental was measured and the fit lands more than 10 cents from
it, the fundamental sets its pitch; a fit that fell back to nominal pitch without a measured
fundamental takes the robust line of the reliable keys' cents from A4 up. It used to compare each
key with a line through the two below it, repaired or not: on the Iowa piano that compounded to
B = 1.19 at C8, and since a key's pitch is f0·√(1 + B), D♯7-C8 played 92, 213, 422 and 755 cents
sharp. Since then the other pianos' top keys come within a few cents of instrument-research's own pitch
measurements (Iowa A7 +45 / C8 +43 cents against +44 / +47; Kawai −5 to +11 against −6 to +4). The
Salamander's header was made before, by the old rule, and is kept as it is (bit-identical); made
again, its F♯7 and C8 would take the new rule's B and C8 the new pitch (+30 cents, from +53).

### How a piano with fewer layers is stored

The engine keeps 16 layers per key for every piano, so the velocity map, the decay shapes'
soft/medium/loud groups (layers 3, 9, 14), the hammer's corner, the strike's shelf and every control
that reads a layer work unchanged. A piano measured at fewer is measured at its own layers
(`analyze.py` and the rest read `S.layers` recordings, `analyze.use(S)` sets the groups: for the Iowa
piano pp, mf and ff are the soft, medium and loud shapes), and `make_header.py` spreads them over the
16 (`spread`, `spread_piano`): each measured layer sits at its engine layer (`virtual` in the JSON:
pp 3, mf 9, ff 14, the shape groups' own layers), levels, modes' levels, the swell's times, the
noise's and the body's band levels and the strike's shelf and gains are interpolated between them
(the hammer's corner in log frequency), phases come from the nearer one, and below pp and above ff
the end layer holds. So between the dynamics the tone changes smoothly, and the softest and loudest
notes are as recorded: no softer or louder strike than pp and ff is made up (below pp the velocity
map's own 6 dB takes the level down, as on the Salamander below its softest layer). The modes are the
exception (`make_header.morph`). Taken whole from the nearer measured layer, their mix jumps halfway
between two; blended one by one, in dB with the nearer one's phases, modes that nearly cancel lose their
balance and the note drops out, though every recording rises steadily: the Kawai's A1 by 14 dB near
velocity 40, and 60 keys over the four pianos by more than 1.5 dB. So a partial's modes are blended as
complex amplitudes: both layers' sets at one loudness, the louder one's turned by the one angle that brings
its first 0.3 s nearest the softer's (the turn undone evenly on the way, so each measured layer keeps its
own phases), and the mix moved per mic onto the line, in dB, between the two layers' levels over the first
0.3 s. The measured layers play as before; between the 16, the engine takes the nearer one's modes whole at
the level between (`partialEarly`: The Steinway D, above). `tools/measure/sweep.py` checks it: no key falls
now. The Kawai's A6 fell for another reason, a burst fitted at its middle layers only: dropped, as the
Steinway D's D♯7's was (`guard_bursts`).

The measurement tools number layers as the engine does (1-16). A piano with fewer answers for each
with the measured layer nearest it, recording and render alike (`common.measured`), so every script
runs on it unchanged; `common.layers` gives its own once each (the Iowa piano's: 4, 10, 15; the
Kawai's 4, 8, 12, 15). Keys likewise: the scripts' fixed lists are the Salamander's minor thirds, and
`common.near_keys` / `near_cases` move each to the piano's nearest measured key; a recording asked for
a key the set doesn't have is its nearest recorded one, transposed (`Audited.resolve`).

### Adding a piano

**Before you start: audit the recordings.** Every set so far held a surprise that the pipeline
would have measured as the piano's own sound. Look for these first:

- **Which key each file is.** VCSL's names slip (often an octave): take keys from
  instrument-research's audit (`piano_<set>_notes.csv`), never from the names.
- **Whether levels are natural.** The 1890s Steinway's note files were normalised, so its layers'
  loudness was lost; its release takes weren't, and matched to the notes they restored it
  (`SteinwayVCSL.LAYER_DB`). Compare peaks across layers: layers at nearly the same level are
  suspect. Check release takes separately (they may be normalised when the notes aren't, or the
  other way round).
- **Whether the layers are one take.** The Kawai's are separate takes (the strings drifted between
  them), so shared modes fit only part of its middle; the Knight's two are one take and fit well.
  `analyze_modes.py`'s log shows it: a mode error well under the decay shapes' (the Knight's 1-2 dB
  against 3-7) means one take.
- **How long the takes run.** Soft treble takes cut at 1-4 s (the Kawai's) limit the sustain.
- **What the release takes carry.** A velocity per take (the Kawai's v2-v4), or none (the Knight's
  "v0": `RELEASE_DYN`, a judgment that sets its key noise's level).
- **The hum:** 50 or 60 Hz (the 1890s Steinway's is 60).
- **The licence:** it mustn't restrict the piano's further than CC BY.

**Choosing the 30 keys.** A key between measured ones plays the nearer one's modes (`spanFor`),
so one unusual recording spreads to its neighbours. Space them near every minor third, but check
for outliers: measure the swell after the strike (partials 2-8, how far they rise again after
their first dip) across every recorded key, and score a recorded key the engine doesn't take
against its own recording (`perceptual.case`). On the 1890s Steinway, G♯4's beating unisons
(a 4-7 dB swell at 0.1-0.3 s, heard as a "wow") reached F♯4 and G4 until F♯4 was measured
instead (F♯4 35-41 % from its own recording, then 19-25 %). Keys beyond the recorded range
needn't be transposed: `spanFor` holds the ends.

**The steps.**

1. Teach `tools/piano_source.py` the set (an `Audited` one if instrument-research has audited its file
   names): its keys, its layers and their engine layers (`virtual`), the soft/medium/loud groups
   (`decay_groups`; with two layers, the medium one both together), its hum, how to find each file,
   any key to substitute, and, if it has release takes, their folder, layer names and level
   (`RELEASES`, `RELEASE_DYN`, `RELEASE_DB`). Add it to `PIANOS`.
2. Run the pipeline (README, Measurement data) with its directory and `tools/<name>.json`, then
   `tools/level_piano.py tools/<name>.json <its recordings> <the Salamander's>`, then (with
   release takes) `tools/analyze_releases.py`: after `level_piano.py`, since the key noise is stored
   at the piano's level (run before it, the Knight's came out 10 dB quiet). Then `make_header.py
   tools/<name>.json src/<Name>Data.h`, the calibrations, the strike, `make_header.py` again.
3. Include `<Name>Strike.h` in `src/Instruments.h`, append its Instrument to `kInstruments` (and
   `kMaxModes`), and append its name to the Piano choice in `Synth.cpp` and `NAMES` in
   `make_header.py` (append only: patches store the index).
4. A preset, a render test (`tests/<name>.json`; its `silentAfter` must allow for the piano's
   dampers), the numbers in docs/TESTING.md, the attribution and licence in README.

**Checks that differ by piano.**

- The other pianos must stay bit-identical: `cmp` every `--check` render against a build of main
  (a `git worktree`), not against renders saved from an older main.
- `stress.py`'s `--tail` follows the dampers: 3 s for the grands, 8 s for the 1890s Steinway, 12 s
  for the Knight, whose released bass rings for seconds, as recorded.
- Loudness against the Yamaha at velocities 127 / 100 / 70 / 40 (`perceptual.loudness` on renders):
  `level_piano.py` matches the loudest layer only, so a piano with close layers (the Knight's, 6-8
  dB apart) plays soft notes louder than the Yamaha.
- `dampers.py` against its release takes, where it has them.
- Look for tools that name keys: "C3 is 48" and "the top keys are A7 and C8" broke on pianos not
  recorded there (`make_header.py` now takes the first measured key from C3, `analyze_body.py` the
  two top keys).

### When the owner hears something wrong

Measure the recording and the model on the same quantity before changing anything: it tells the
sample's character from an engine fault. On the three reports about the newer pianos, it settled
each a different way:

- **Phasing on the Kawai's G♯3-E4:** the recordings fluctuate as much as the model, irregularly;
  it was the sample (the owner agreed).
- **A rattle after the Kawai's bass attack:** an engine fault. Bass keys borrowed C3's body ring at
  the same layer, but C3's middle layers are nearly as loud as its loudest while the bass's top
  bands fall 20 dB, so the ring stood 10-17 dB over the recordings at 2-8 kHz (How a piano with fewer layers is
  stored, above). Found by turning each noise source off in turn (`tone.body`, `tone.hammer`,
  `tone.mech` at −40) and comparing band levels with the recording.
- **A "wow" on the 1890s Steinway's F♯4-A4:** real in G♯4's recording, spread to F♯4 and G4 by the
  key choice (above).

Compare energy over time and per mic, not single snapshots: snapshots made the Kawai C4's partials
3-5 look 3-6 dB too loud where their energy over the first second was within ~1 dB.

## The measured piano

What the recordings hold and how the engine plays it back: the partials, the strike, the body's
ring, the mechanical noises, the sympathetic strings and the voices.

### The partials

Each key is a set of **components**. A component is a complex one-pole
resonator `z ← z·r·e^{jω}`, with gains from its real and imaginary parts to
the left and right outputs. The voice keeps the components in
structure-of-arrays form in lanes of 8, run as two groups of four with explicit
SIMD (`src/Simd.h`: SSE2, WASM SIMD in the browser, NEON on 64-bit ARM, plain code
elsewhere); the compilers left it scalar or spent most of its time taking lanes apart.
Every operation is the plain one the scalar loop did, in the same order (no fused
multiply-adds, the lanes summed as ((o0 + o1) + (o2 + o3)) + …), so renders are bit for
bit what they were; four samples' sums are finished and added at once. The sympathetic
bank, the body's band noise and the reverb's feedback network are written the same way.
Its state starts at the measured amplitude and phase.
Everything about a component comes from measurement.

#### Frequencies

- **Stiffness and tuning.** `analyze.py` fits each sampled key's f0 and
  inharmonicity B to its partial peaks, `f_n = n·f0·√(1 + B n²)`. The fit
  uses one 3 s spectrum of the four loudest layers summed: peaks within ±6 %
  of f0 of the prediction, weighted least squares on (f_n/n)² = f0²(1 + B n²),
  iterated. The key's pitch is the recording's own **stretch tuning**: bass
  up to 22 cents flat, top up to 53 sharp (A7 +40, C8 +53: the header's `cents` are the
  fundamental's, f0·√(1 + B), against equal temperament). It's scaled by the Stretch
  parameter in `tune()`. Where the top keys' fits fail, `make_header.repair`
  replaces B or cents from a robust line through the reliable keys (Other pianos, The top
  keys' pitch and stiffness; the Salamander's header predates that rule).
- **Where partials really are** (`refine_partials`). In the treble the formula
  is 10–30 cents off for some partials. Early in A6's note, its third partial
  peaks 15 cents flat of it, and the predicted frequency sits in a valley 30 dB
  below the peak. So each partial is moved to its own peak within ±60 cents,
  in the first 0.3 s, where the string's partial is strongest. A peak counts
  if it stands 25 dB above the spectrum's median and 15 dB above its
  surroundings. The header stores the offset as `dev` (cents) and the engine
  applies it.
- **Clusters** (`clusters`). A top key's partial is the unison's two or three
  strings, tens of Hz apart, sometimes with a component well to the side: A6's
  third partial has 23 % of its power 59 cents up. From the first 0.5 s,
  `analyze.py` records up to four components within ±70 cents and 20 dB of the
  strongest, at least 3 Hz apart, each with its share of the power. A cluster
  counts as **wide** if at least 15 % of its power is off the main component
  and it spreads over 6 Hz or more. Wide clusters are played as their
  components: they start in phase, since the hammer strikes all the strings
  together, then drift apart. Each component reaches the mics at its own
  angle (±0.6 rad), so left and right fluctuate differently. Narrower ones
  use the beat model below.

  Clusters were recorded for A5 and up only. Below A5, `analyze_modes.py` moves each partial to
  its peak in a 3 s spectrum (`refine_long`), so `dev` is set there too: nearly every partial of
  every key has a nonzero offset.

#### Modes: the partial fitted as the engine plays it

Most partials (1073 of the 1251, 86 %, and most of the sound below C6) are now played as their
**modes**, fitted by `tools/analyze_modes.py`. The subsections after this one describe the
older description, which the remaining partials keep.

A struck unison's partial is a handful of modes: the two or three strings, each vibrating in
two polarisations, coupled through the bridge. Each is a decaying sinusoid with its own
frequency and decay rate, the same at every velocity (once the hammer has left, the strings are
a linear system); the strike only sets how much of each mode there is, in what phase, at each
mic. The prompt sound and the aftersound are such modes, a fast one and a slow one (Weinreich),
and two close in frequency beat. So a partial is fitted as

    z(layer, mic, t) = Σ_m c[layer, mic, m] · e^{s_m t} · (1 − e^{−(t−d)/τ})

- **s_m = −α_m + j2πΔf_m** per mode: decay and offset from the partial's frequency, shared by
  all 16 layers and both mics. 1-4 modes (6 from C5 up, where the unison's strings and their
  polarisations spread wider), each added only while it lowers the error by more than 15 %.
- **c** per layer, mic and mode: level and phase.
- **The swell** (τ, d per key and layer) from the onset fit, as the engine plays it.

**How it's fitted.** Against each layer's and mic's heterodyned envelope (`analyze.envelope`),
with the envelope's triangular window applied to the model exactly, so model and recording are
compared in the same terms. The modes start from a subspace estimate (ESPRIT) over the loudest
layers, the best few sets of its candidates, and analyze.py's decay shape and beat; then
**variable projection** refines them (for given modes, the amplitudes are a linear
least-squares problem, solved for all signals at once). The error is weighted by
level^−0.9 (each moment counts about as it's heard then, against the note at that time) and
evenly in log time, so the first 80 ms, the next 0.4 s and the seconds after weigh alike, as
the perceptual measure's three windows do.

Guards:
- **Where the partial really is.** Below A5 each partial is first moved to its peak in a 3 s
  spectrum (within ±60 cents and ±0.4 f0): heterodyned a few Hz off, a partial is seen only
  through the window's skirt. C1's 15th partial is 7 Hz (25 cents) above the stiff-string
  line, and its old level and decay were far off for that reason.
- **The fit window** runs from when the envelope's window has cleared the swell until the
  partial, smoothed over 0.2 s, last stands 10 dB over the recording's floor. (Ending at the
  first time it dips there, a beat's trough, cut some fits to a fraction of a second.)
- **No growing back.** A fast mode may not rise more than 30 dB over its level at the fit's
  start by t = 0, nor more than 12 dB 20 ms in. The bass's long window starts the fit ~0.1 s
  in, and modes free to grow towards the strike made A0's attack 30 % too loud.
- **Modes that swell** far above the fit's start before it (large modes nearly cancelling) are
  refused, and no mode rings longer than 0.3 dB/s.
- **The modes must beat the old description.** In dB against the recording's envelope at the
  fit's points, weighted the same way; a partial whose modes don't keeps the older fields.
  The median dB error is 0.5-1 dB in the bass and middle against 2-5 dB for the decay shapes.

**In the engine.** Each mode is one component and its swell twin. The partial's frequency is
the modes' energy-weighted mean (so `dev` is set for every modal partial), and the modes'
offsets from it are the unison's spread, which **Unison** scales (0 % puts them on one
frequency). It scales them about where the partial *rings*: the modes' mean weighted by the
energy each has left from 0.2 s on (`kUnisonCentreS`), not their mean at the strike. A loud mode
gone in a tenth of a second can sit far from the modes that ring on: D#4's fundamental has one
at −11 Hz, which puts its ringing modes at +4.8 Hz. Scaled about the strike's mean, Unison moved
the ringing modes together, so at 300 % the fundamental of D4-E4 rang about 60 cents sharp of its
2nd partial (bell-like). The same was true, less strongly, of C2-D#2, A3 and D#6. 100 % is
unchanged; 0 % now puts every mode on the pitch the note rings at. The engine's t = 0 is the swell's start, `delay` into the recording, so each mode's
phase is advanced to it and its level lowered along its decay. Layers where the partial was too
weak to fit take the nearest fitted layer's modes, moved by the difference in the partial's
measured level. Between measured keys, the modes come from the nearer key, their levels move to
the blended partial level and their decays scale to the blended characteristic decay (the
modes' energy-weighted mean). A modal partial is at most 4-6 modes, 8-12 components, against
up to 18 for the older description's prompt, burst and aftersound with their beating partners.

**The bass's strike, calibrated** (`calibrate_attack.py`). Below A3 the envelope's window is
long (45 ms at A2), so the fit starts 50-100 ms in and the strike before that is extrapolated:
it came out 2-3 dB weak on A1, D#2 and A2 and 1.5 dB weak on C3-F#3 (the owner heard less
punch than on main). Each key is rendered at four layers, its 10-40 ms level in octave bands
compared with the recording's, and corrected over three passes, interpolated across layers.
The engine plays a correction as one more mode per partial in the band, on its strongest
mode's frequency, in phase (or in opposition), fading at 100 dB/s. The strike is now within
about ±1 dB of the recordings on most keys (C1 +2-3, A1 −2).

#### Decay: prompt, aftersound and first burst

A piano partial decays in two stages:

- **The prompt sound** fades fast, while the unison's strings move together
  and drive the bridge hard.
- **The aftersound** follows, slower, as they drift out of phase.

`analyze.py` measures each partial's envelope by **heterodyning**: it shifts
the partial down to 0 Hz and averages with a triangular window, T =
clamp(5/f0, 12 ms, 200 ms), short enough to keep neighbouring partials apart.
It then fits the envelope in dB:

- **A hinge** (`hinge_fit`): two continuous lines (s1, s2 in dB/s) meeting at
  a knee. Points are weighted 1/(t + 0.3 s), so the loud start, which is heard
  most, isn't flattened by a long quiet tail. A refit of the tail keeps late
  slopes honest.
- **A first burst above that line** (`fit_curve`): level x0 and fast decay
  s0, the strike's transient before the strings settle, gone within 200 ms.

The fits are made per **velocity group**, because soft strikes sustain
relatively longer:

| Group | Layers | Centre layer (0-based, `kShapeLayer`) |
|---|---|---|
| soft | 2, 4, 6 | 3 |
| medium | 8, 10, 12 | 9 |
| loud | 14, 15, 16 | 14 |

Within a group, the layers' envelopes are shifted onto each other and
averaged before fitting. Each is first smoothed over a window growing with
time (`smooth_beats`), so beats don't drag the line into their troughs. The
engine interpolates between the groups by tone layer.

In the engine each part of a partial (prompt, burst, aftersound) is its own
component. All share **one frequency**, so they don't beat against each other
at the knee.

#### The swell at the strike

A partial doesn't start at full level: it swells in as **1 − e^{−t/τ}**, over
the hammer's contact and the soundboard's response.

- **Analysis** (`analyze_onset.py`): it fits τ and a start delay d to the first
  40 ms of each key and layer, using the measured partials (levels, phases,
  frequencies, decays) with a free gain. `make_header.clean_onsets` keeps good
  fits, takes each key's median and clamps it to 1–15 ms.
- **Engine:** each component gets a **negative twin**, the same component
  with an extra decay of 8.686/τ dB/s, so the pair sums to (1 − e^{−t/τ}) times
  the component. The measured phases are advanced by d, so the swell lines up
  with t = 0. **Attack** scales τ. **Soft Attack** lengthens it for gentler
  strikes: τ·2^(soft·2·(1 − v)), so at 100 % a half-velocity strike swells
  twice as slowly. That is the felt's doing and a few ms: 0-0.5 % by the perceptual distance,
  not to be heard. The control runs on to 600 % as an effect (τ no longer than 0.3 s): soft and
  medium notes swell in over tens to hundreds of ms (16-30 % at velocity 30-64, 2-10 % at 100).

#### Levels and phases per velocity and microphone

For each partial, layer and mic, `analyze.py` reads the complex amplitude over
a 40 ms window from 15 ms (later for low keys, whose analysis window is
longer). It brings it back to t = 0 along the partial's own two-stage decay,
which gives a **level** (centi-dB in the header) and a **phase** (int8). The
two mics' gains and the phase between them place each partial in the stereo
image, as the AB pair heard it. Phases matter: with all partials in sine phase
the sum was a buzzy pulse train.

Where a cluster's power is wider than the envelope window takes in, its levels
are raised by the difference (0–3 dB in practice).

#### Unison beating

`beat_of` measures each partial's beating from the residual of its envelope
after the decay line:

- The residual's slow curvature is removed first (a cubic).
- The strongest periodicity at 0.3–8 Hz is found, and its depth is measured
  as a sinusoid.

This one-sinusoid depth underestimates how much a real unison fluctuates, so
`make_header` scales it by `BEAT_SCALE` (1.8). That value is calibrated on
`tools/measure/fluctuation.py`: about 3.5 dB against the recordings' 3.6.

In the engine, each part of a partial gets two **beating partners** at q of
its level, from the measured depth:

- one heard only on the left mic, at +bt Hz;
- one heard only on the right, at a rate 0.8–1.25 × that.

So the two channels beat independently, as the spaced pair does. Each
partial's rate is randomised within ±25 % of the measured one, so beats don't
line up across partials. Partners start nearly in phase with their partial
(±0.3 rad), so a strike is never cancelled. The main component sits at −bt/2,
so the pair is centred on the measured frequency. **Unison** scales every
offset: 0 % is strings in perfect tune.

#### Between the sampled keys

A key between two sampled keys takes from both: weights by position, B and
onset τ interpolated in log, cents linearly. A modal partial takes its modes from the nearer
key (see Modes, above). Each partial's level is the modes' power at the strike where it has
modes, so the blend compares like with like (analyze.py's own was read at its own frequency,
which in the bass could be a few Hz off the partial and up to 30 dB low). A partial measured on only one
side fades out towards the other (−24 dB at the far end). Phases and clusters
come from the nearer key, since phases can't be averaged meaningfully.

### The strike

What the recordings hold **between the partials** in the first 0.3 s: the hammer's knock, the
key and action, the soundboard's response. It used to be played as octave bands of random
noise on every key. But it isn't noise: it is the same response every time the key is struck.

- Between neighbouring velocity layers its waveform correlates **0.9-0.99** from D#2 up (0.6-0.9
  between layers 8 and 16), with no time shift.
- Between the partials it is tone-like: spectral flatness ~0.3, where band noise is ~0.55.
- Played as noise, whatever a band's level got wrong was heard as **hiss**: the white noise
  heard in the attack of C5, D#5, D#6 and A7 (in the A/B of the recorded strike against the
  band noise, the noise was 8-17 dB too strong in some band on each of them).

#### From A2 up: the recorded strike (`tools/analyze_strike.py`)

- **One response per measured key and mic**: its velocity-100 recording (layer 13, what the
  computer keys play) with every partial notched out, 0.3 s, faded out from
  0.15 s (the body's ring carries on after that). The notches: every partial and cluster
  component the model plays, then the stiff-string series up to 22 kHz, ±max(16 Hz, 4 % of
  f0, 1.5 × the modes' spread + 8 Hz), raised-cosine edges; zero-phase over one long FFT, so nothing between
  them is touched. Not the mains hum: notches that narrow smear the strike's burst at those
  frequencies over hundreds of ms, as faint tones at 250, 300, 350 Hz… In PR #10's strikes they
  stood 1-6 dB under the strike's own 125 Hz-1 kHz from 40 ms on; without them, the treble came
  0.4-2.4 points nearer its recordings (mean 12.1 → 11.8 %). Stored as 16-bit samples at 48 kHz in
  `src/PianoStrike.h` (generated by `make_header.py`): 22 keys, 1.3 MB, packed without loss to 0.4 MB
  (Memory and size).
- **Velocity changes its brightness as the felt does.** A soft strike's knock has 15-30 dB less
  at 2-4 kHz than a velocity-100 one, a loud one 5-14 dB more. A first-order high shelf
  follows that within 1-3 dB per octave band (125 Hz-8 kHz, first 40 ms; with level alone,
  3-11 dB): one corner frequency per key (250 Hz-2.5 kHz, mostly 1-2 kHz) and a gain per layer
  (about −10…−24 dB at layer 1, +4…+15 at layer 16), smoothed across the layers and kept within
  −24…+18 dB, since the softest layers' top bands are the recordings' floor. A more flexible
  shelf (second order, a corner per layer) fitted no better.
- **And its level**, per layer and mic, in two windows: the knock (0-40 ms) and its slower part
  (40-150 ms), measured after the shelf and smoothed across the layers. The engine crosses from
  one gain to the other over 30-50 ms.
- **What it doesn't keep:** the finer changes of the strike's spectrum with velocity. Exact
  per-layer strikes would bring the attack another ~2 points nearer the recordings in the middle
  and ~4 in the treble (offline: 4.5 / 5.2 % against 6.6 / 9.2 % for one response), but cost 16
  times the data; a second response (layers 6 and 14, crossfaded) won only about a point.
- **Where it starts.** Recordings and renders are compared aligned to their attack (2 ms before
  the mono signal first crosses 5 % of its peak). The response starts where that point falls in
  the engine's own render of the key at layer 13, strike off: 0.7-2 ms before the render's
  start, so its first samples are skipped (`strikeStart`).
- **In the engine** (`PianoVoice::renderStrikes`): the nearer measured key's response, read at
  the host's sample rate (linear interpolation), through the shelf, at the window gains for
  the tone layer, with the level blended between the two measured keys where both have one.
  Up to four play at once per voice, so a fast repeat doesn't cut the last one off. After the
  key comes up, what is left of it fades at the damper's rate. **Hammer** scales it.
- **Below A2** the partials are too dense to leave much between them (30-47 % of the spectrum is
  notched at A0-F#2), and the strike is masked by them: offline, the recorded strike made no
  difference to the perceptual distance there (8.5 against 8.6 % in the bass) or was a little
  worse (C1 at layer 12, 9.5 → 11.2 %). Those keys keep the band noise below.

#### Below A2: band noise (`tools/analyze_noise.py`)

- **Bands.** Ten octave bands from 31.25 Hz to 16 kHz. Each is two RBJ
  band-pass stages (Q 1.2) followed by a 4th-order Butterworth low-pass at 1.7×
  the band's lower edge, scaled so white noise comes out at unit RMS. The
  steep upper side matters: a top key's knock falls 35–45 dB over an octave or
  two between its partials, and plain band-passes spilled it upward as hiss
  that no gain setting could undo. The band gains are **solved against the
  filters' overlap** (`band_matrix`, `solve_gains`), in **dB**, so each band's
  output, spill included, matches the measured spectrum as closely as it can.
  Solving in power let a quiet band silence its loud neighbour, which left
  holes 20–30 dB deep.
- **Two stages.** A band holds **the knock** (decay s1, often hundreds of
  dB/s) and then **a slower part** (s2, at least 40 dB/s), `noiseDrop` dB
  down at the strike. One line through both faded the knock too slowly, which
  was hiss, and lost the slower part. The slower part sits among the strings
  and **stops with the damper**; the knock itself isn't damped.
- **In the voice.** Each voice has its own noise per band and mic, swelling in
  with the partials' τ. The levels are per key, layer and mic, interpolated
  like the partials. **Hammer** scales it.

How it's measured (`analyze_noise.py`). It subtracts analyze.py's partial description (level,
decay shape and first burst), not the modes: the modes are fitted from where the envelope's
window clears the swell, so in the first milliseconds they hold less of a partial than its
burst does, and measured against them the difference became knock (heard as noise in the
attack of C5 and D#5):

1. **Frames.** 1024-point frames every 2 ms over 0–250 ms. In each band, the
   recording's power minus what the partial model accounts for.
2. **Between the partials only.** This residual is scaled to its share that
   lies *between* the partials. The share comes from one long spectrum with
   each partial (and cluster component) ±max(16 Hz, 4 % of f0) left out
   (`between_ratio`). In the treble the partials' skirts don't fit the narrow
   partial model, and before this they had become flat hiss: 15–25 dB too
   much at 8–16 kHz on the top keys. This only works where the gaps between
   partials are wide next to the partials' skirts, from about G#3 up. Lower
   down, "between" is mostly the partials' own spill: counting it as knock made
   A1 and A2's strikes noisy and uneven, and fast repeats lost their attack. So
   lower keys keep the earlier rule instead: in bands that hold partials, a
   residual that fades like a string is cut by up to 25 dB, and below the
   fundamental by up to 18 dB.
3. **Two-stage fit.** A hinge fit per band gives s1, s2 and the drop between
   them. These are pooled over the louder layers and both mics, weighted by
   level.
4. **Level at the strike.** The peak frame, taken back to the attack's start
   along the pooled s1 (at most 6 dB).
5. **Smoothed across velocity.** The level is smoothed across the 16 layers: a
   median of three, then a quadratic, kept within 6 dB of the data. Per-layer
   fits jumped 20 dB and more between neighbouring layers, which was heard as
   white noise on some keys at some velocities.

Then **calibration by resynthesis** (`calibrate_noise.py`). It skips keys with a recorded strike, and its windows
start at A2, so today it changes nothing; it is kept for the band noise should the recorded strike's
lowest key move:

- It renders every measured key at layers 4, 8, 12 and 16. Between the
  partials, it compares 0–40 ms (the knock) and 40–150 ms (the slower part)
  with the recording. Each window is used only on keys whose partials stand
  far enough apart for it to see between them: the knock from about D5 up,
  the slower part from about G#3 up.
- Below a key's fundamental there are no partials, so there the whole band is
  compared, on every key from A2 up.
- It corrects each key's two stages per band by 60 % of the median error, run
  for 3–4 passes with a rebuild between. The corrections (`adjust1`,
  `adjust2`) live in `salamander_noise.json`, and `make_header` applies them.

### The body's ring

After each strike the soundboard, case and room ring on. This is diffuse
sound between the partials, a couple of dozen dB under the note, fading over
seconds. It gives high notes their **echo-like tail**; without it they're a few
pure partials and sound like a bell.

- **Measured** (`analyze_body.py`): energy between the partials in octave
  bands, over windows from 0.1 to 3 s.
  - Each partial (and cluster component) is left out ±max(4 bins, 4 % of f0,
    6 Hz), and the result is scaled back up for the bins removed.
  - Mains hum is left out, and the recordings' own floor is subtracted (the
    last 0.4 s of the quietest C8 and A7 takes).
  - Values must be at least 6 dB above that floor.
  - Each band gets one decay (a common slope over the louder layers and both
    mics) and a level at the strike per layer and mic.
  - Below C3 the partials are too dense to separate the ring, so those keys
    use C3's (a piano with fewer layers: C3's loudest layer's, moved by the
    key's own partials, as under Other pianos).
- **Played** by one bank of band noise shared by all keys, in the synth rather
  than the voice. Each key adds its band powers, which add as independent
  noises do, with a 30 ms rise. The ring therefore outlives a short note's
  voice.
- **Damped** with the key: the synth follows keys and the pedal in
  `processEvents`. A key's ring ends under −95 dB. **Body** scales it.
- Calibrating the ring's level and decay over its first second by resynthesis was tried and
  dropped (Design history).

The noise generators draw a fresh sample every time, sounding or not, so the
output doesn't depend on the host's block size.

#### What the ring is (measured for a string-based model, not adopted)

Between the partials, 0.5-2.5 s after the strike, the recordings hold mostly **tones** (30-93 % of
the energy in narrow peaks, by band) fading at **5-20 dB/s**, far slower than a soundboard's or a
room's: strings ringing along. Part of it is the free strings above E6 (on C6 at velocity 100,
half the tonal power lies on their partials, against 1 % by chance); the rest is likely the damped
strings' imperfect stop and their back lengths. The model's own free strings (the sympathetic
bank) give 20-60 dB less than that ring, and the band noise is 5-9 dB strong at 0.3-1 s, 7-19 dB
weak at 2-3 s and almost all noise. But with the recording's own ring in its place
(`tools/listen/ab_ring.py`) the owner heard no difference from today's, so it was left as it is.
A string-based ring would make the coupling (`kCoupling`) measurable from the free strings' ring.

### Mechanical noises

From the release and pedal recordings (`analyze_mech.py`): each recording
becomes an **envelope** in 10 ms frames (its total power, under its peak),
plus **band gains per mic**. The band gains come from one long spectrum of the
whole recording, so the lowest band is resolved, with the hum left out.

| Noise | When | Level |
|---|---|---|
| Key release (rel1–88) | each key's note-off | sfz −37 dB, following the strike's velocity (82 % of 40·log10 v, with v from 0 to 1: full velocity is 0 dB, half about −10 dB), since the kit has no release velocity |
| Pedal down (pedalD) | CC64 rising past half, takes alternating | the thump only (the recording less its string ring), sfz −20 dB |
| Pedal up (pedalU) | CC64 falling past half | sfz −19 dB |

They play through the body's noise bank, so they cost almost nothing, and
start at their event's sample. **Key & Pedal** scales them.

### Sympathetic resonance: the free strings

Every string's lower partials (up to the 16th, below 4 kHz) form a bank of
about 850 resonators. Each is at the frequency the voices play (B, stretch,
`dev`, the scale, and concert pitch), with the string's measured
aftersound decay for a medium strike.

- **Scales** (the kit's, API.md §4c). Each free string is tuned to its key's pitch in the scale, at the next host
  block after it changes. A key also has a **string** (`strOf`), where its tone, decay, damper and stretch come
  from, for the voice and the bank. It's the key's own, moved by the scale's few cents, unless the scale puts the
  key over a semitone away: in 19 equal steps key 79 sounds C5, so it plays C5's string, not G5's slackened by
  seven semitones. Key maps, the key's own noises and which key is held stay with the key. `tools/measure/scales.py`.
- **Concert pitch** is A4 Tuning with the modulation all voices share (a Global LFO), in steps of half a cent while
  it moves. One voice's own vibrato doesn't reach the free strings, nor does a multi's Tune (the kit doesn't tell
  `processGlobal`).
- **Free and driven.** A string is free when its damper is up: the pedal is
  down, its key is held, or it's above the top damper. A free string that
  isn't sounding as a voice of its own is **driven by everything the piano
  plays**: the mono mix of the voices, body and mechanical noise, before the
  room. So it picks up the partials near its own. The octave below a note sets
  the upper string going, a fifth sets its twelfth, and so on. A voice driving
  its own string would double it, so voices report `sounding[note]` each
  block.
- **Coupling.** The drive is z += K·x/fs, with K = 0.06/s (`kCoupling`)
  scaled by **Resonance** (−40…+24 dB). It is a judgment: the recordings were made note by
  note, so no two notes sound together in them. K was 0.015/s, and Resonance (then to +12 dB)
  could not be heard: on a short arpeggio with the pedal held the sympathetic strings were
  43 dB under all the sound while it played and 22 dB under it in the tail. Now
  (`tools/measure/settings.py`):

  | Resonance | under all the sound, 0.5-1.5 s | in the tail, 4-5 s | the tail is louder by |
  |---|---|---|---|
  | −12 dB (what the old K gave at 0 dB) | 43 dB | 22 dB | 0.1 dB |
  | 0 dB | 31 dB | 10 dB | 0.6 dB |
  | +12 dB | 19 dB | 2 dB | 4.8 dB |
  | +24 dB | 9 dB | 0.3 dB | 14.9 dB |

  The default is a halo just to be heard after the notes; the top of the range is a wash as
  loud as the notes' own tails. Without the pedal nothing changes that can be heard (a chord
  differs from before 78 dB under its sound), and the distances from the recordings are the same.
  One measurement points the same way, further than this goes: the free strings above E6 that
  aren't at one of the note's partials ring 29 dB louder in the single-note recordings than the
  bank makes them (`tools/measure/freestrings.py`: layer 12, C3-C6, 97 strings below 4 kHz
  standing 10 dB clear of their surroundings, quartiles 24-35 dB; layer 4: 34 dB). That is the
  strike shaking them through the bridge, which this drive (the sound at the string's own
  frequency) doesn't model, so it isn't a value for K.
- **The pedal's effect on a note's decay**, against the VCSL Steinway B's pedal-up and pedal-down
  sets (instrument-research KB §10.11, CC0; `tools/measure/pedal.py`, which measures both with the
  research repo's `piano_partials.py`): the aftersound with the pedal down lasts, against up,

  | Keys | VCSL | this piano | Resonance +12 / +24 dB |
  |---|---|---|---|
  | A0-G#2 | 0.99 | 1.08 | 1.09 / 1.17 |
  | A2-G#3 | 0.98 | 0.99 | 1.01 / 1.30 |
  | A3-G#5 | **1.41** | 0.97 | 1.12 / 1.12 |
  | A5-C8 | **1.62** | 1.09 | 1.09 / 0.84 |

  and the first 20 dB, the two-stage share, likewise barely move here (VCSL: 0.77 in the bass;
  more partials in two stages, 47-87 % → 72-94 %). So the pedal does almost nothing to a note's
  own decay here, and **Resonance can't supply it**: it overshoots the bass and A2-G#3 well before
  the middle and treble move, and from +18 dB the first 20 dB fall faster too (beats). 10d6/piano-model,
  with its strings coupled both ways through the bridge, got 1.07 / 0.91 in the middle and treble:
  the same shortfall. The recordings are another piano (a Steinway B, a different take with
  normalised levels), so the ratios are the target, not the levels. Open.
- **Tried and dropped: the strike's kick.** Every strike giving each free string a random-phase
  kick per partial, its size the strike's body-ring amplitude in the partial's band, calibrated on
  the strings above E6 (`freestrings.py`: layer 12, 0.0 dB, quartiles −6 / +5; layer 4 −9, layer
  16 +3). It closes that gap, but moves none of the pedal's ratios (the kicked strings ring at
  their own frequencies, ~80 dB under the note), and on a pedalled chord its whole contribution is
  21-37 dB under the sound at 0.3-4.5 s: not worth its cost.
- **The sostenuto pedal** (CC66; the kit holds the voices it catches): a key down, or held by
  the sustain pedal, when it goes down keeps its damper up until it lifts, so its body ring and
  its free string ring on with it (`processEvents`: `sostHeld`). Test `sostenuto`.
- **The pedal's lift.** When the pedal goes down, the strings whose dampers
  lift get a random-phase kick per partial. Its size per band is set so the
  free strings together ring as `pedalD` does over 0.3–1.0 s. The model
  matches the recording within about 1 dB per band over its 6 s, decay
  included.
- **Damped** strings fade at their damper's rate. The bank runs at **half the
  sample rate** (input averaged over pairs, output interpolated back, two
  samples late), in lanes of 4. A string is skipped when it has nothing
  driving it and nothing left ringing above −100 dBFS.
- **Timing.** Key and pedal changes reach the bank at their own sample,
  through a queue. `processEvents` sees the whole host block at once, while
  `processGlobal` runs per 32-sample control block.

### Voices, dampers and the rest

- **One voice per key** (`allocateVoice`).
  - Striking a key that's still sounding **hands the old vibration over**: the
    old components fade three times as fast as the new strike swells, so fast
    repeats can't cancel. **Restrike** adds the new strike to the old vibration
    instead (Restrike, below).
  - A voice holds up to 2048 components.
  - It ends when its total level is under −84 dBFS.
- **Dampers** (below) land after key-up, take the strings down at 70 dB/s at A0 rising to
  300 dB/s at E6, and leave a residual ring measured from the recordings. **Dampers** scales
  their rates.
  - Above E6 a grand has no dampers: those notes ring on after release, fading
    as when held. **Top Dampers → All keys** damps every key instead, as many
    digital pianos do.
- **A note's level** (`MidiEvent::gain`: a multi's zone and its fades, an echo's decay; API.md
  §5b) scales the voice as the kit plays it, and here what the synth plays for the note itself:
  its body's ring (`addBody`, power × gain²) and its key's release noise. A voice struck again at
  another level keeps what already rings at the old one: the kit scales the whole voice by the
  newest note's level at once (measured: a −24 dB echo on a ringing C3 took the old vibration down
  14 dB within a millisecond), so `strike` scales what's there by old ÷ new first (`vGain`,
  `noteGain`). With Restrike the ringing note now goes on under a soft echo as it should (+1 dB
  from the echo's strike; test `echo-restrike`); with the handover (Restrike 0) a soft echo takes
  over from a loud note, as any soft restrike does. The pedal's noises and the lift's ring belong
  to the whole piano, not to a note, so they don't take a note's level. A −40 dB zone is 40 dB
  quieter in every window from the strike to 2.4 s after release (no pedal); with the pedal, the
  pedal's own sound stays.
- **A voice ends** when its total level is under −84 dBFS, or −96 dBFS once its damper has
  landed (the residual ring stands 20-35 dB under the note).
- **Load guard.** When more than 4000 components sound across all voices, the
  floor below which components are dropped rises (by up to 40 dB).
- **Space.** **Width** is mid/side width. **Reverb** (`space.room`) is how much of the space is
  heard; the measurements are close-miked, so 0 is the dry piano, and then bit-identical to the
  piano before the reverb existed. The space is in **Space, below**.
- **Headroom.** Output is the recordings' level −10 dB (`kTrimDb`); one loud
  recorded note peaks near 0 dBFS.

### Dampers

After key-up (`PianoVoice::render`, `updatePoles`; the tables are `damper*` in the header, from
`tools/analyze_dampers.py` → `tools/salamander_dampers.json`):

1. **The damper lands** after `damperDelayMs`: 33 ms at A0 to 9 ms from C#6, the grands' measured
   delay (instrument-research KB §10.13: the VCSL Steinway B's and Kawai's release samples,
   CC0). Until then the strings ring on. (The body's ring and the free strings are damped at
   key-up, as before.)
2. **It falls** at `damperRate` (70 dB/s at A0 to 300 dB/s at E6, a judgment within the grands'
   measured 50-215 dB/s), the same for every partial: on five measured pianos the damped fall is
   flat across partials 1-8 within ±20 % (KB §10.14). It was 3 % faster per partial number.
3. **Until `damperDepth` below key-up** (24-34 dB by key after smoothing, median 28), then the
   **residual ring** fades at `damperRing` (a total rate: each component gets what its own decay
   lacks of it): 70-99 dB/s in the lowest octave, 42-60 dB/s from F#1 to C4, 34-41 dB/s to D#5,
   21 dB/s at F#5-A5, 41-52 dB/s at C6-D#6.

What's measured, from the Salamander's `harm*` samples (the sfz's "release string resonances"):

- They are the ring left after the damper lands, not its fall: set against the notes at the sfz's
  own mix (harmL's −4 dB, velocity tracking 94 % against the notes' 47 %, and its `rt_decay`, the
  dB per second held, which follows the note's own decay), each stands 22-36 dB below the note at
  key-up whether the key comes up after 0.5, 1 or 2 s (rt_decay keeps the depth steady). The KB's
  measured grands leave 20-33 dB at 300 ms. `damperDepth` is that depth (velocity 100, layer 13,
  partials 1-6 power-summed, the median over the three times).
- **Their fall**: partials 1-6 power-summed from the peak (after the fade-in) to 6 dB above the
  floor, fitted by two lines that meet; `damperRing` is harmL's first line (the loudest layer:
  25-39 dB of it stand clear before the knee). The second line's start follows each layer's noise
  floor (harmS's knee 12-30 dB, harmV3's 5-29), so it isn't modelled: the residual has one rate.
  F#5 rings longest (12-14 dB/s in all three layers).
- **The damper's own fall isn't in them** (they start after it, faded in), so `damperRate` stays
  a judgment; the delay is the KB's.
- Smoothed along the keyboard (a running median of three measured keys, then straight lines),
  held at D#6's above it (for Top Dampers → All keys).

**A piano's own release recordings** (the Kawai's, the Knight's and the 1890s Steinway's;
`tools/analyze_releases.py`). The Kawai's are described here; the other two are fitted the same
way and their numbers are under Other pianos. The Kawai's 79 release recordings which start at key-up
with the string ringing, on the notes' recording chain). Per take, the engine's own damper is fitted
to partials 1-6 power-summed (least squares over a grid of landings and knees): level held until the
landing (searched to 400 ms), a fall to `damperDepth` below key-up, then the residual ring. The landing and fall depend on
the strike in the bass: a loud A0-B2 (v4) holds 60-120 ms and falls at 137-182 dB/s, a soft one (v2)
lands within 20 ms and falls at 192-274 dB/s; above C3 they hardly do (up to 50 ms at C3, ~0-10 ms
from C4; 182-311 dB/s). So the Kawai stores both (`damperDelayMs`/`damperFall` for v2,
`damperDelayLoud`/`damperFallLoud` for v4: engine layers 8 and 15) and a strike blends them by its
layer (`damperLoudShare`); the free strings and the body's ring, which have no strike to go by, take
the fall halfway between. Depth 22-43 dB and ring 48-126 dB/s are medians over the layers. Against
its recordings (`tools/measure/dampers.py --sal <kawai>`, each take rendered at its velocity, held
1.5 s and let go): within ~4 dB by register at v3-v4 to 0.3 s after key-up, but a loud A0-B2, which
the model leaves 6-11 dB under its takes at 0.2-0.3 s (the Salamander's dampers,
borrowed until now, left the mid and treble 11-16 dB too loud at 0.2-0.3 s and A0-B2 at v2 10-17 dB);
the soft takes (v2) fall further than the model from 0.2 s (10-14 dB, a residual that rings on more
strongly than theirs). The Salamander and the Iowa Steinway keep the judgment above (`damperFall`
null).

The key-and-damper noise is what lies between the partials (notched ±max(3 %, 8 Hz)) over the first
0.4 s, its envelope from 43 ms frames in the bands clear of the partials (the bass's, which notches
fill, takes the nearest key's), level normalised to a velocity-1.0 strike with the engine's release
tracking and stored so the engine's −37 dB (`kReleaseDb`, the Salamander's sfz mix) comes back out:
the recorded level against the notes. It lies mostly at 125 Hz-1 kHz, peaking 100-150 ms after key-up
as the Salamander's does; against the Salamander's tables it is within 4 dB at 62 Hz-1 kHz and louder
at 2-4 kHz (+6 / +18 dB). Rendered against the recordings, within 3 dB per band and register (the
borrowed noise was −12 to +6).

`tools/measure/dampers.py` lines the synth up with harmL where the residual starts (each placed
`damperDepth` under key-up): synth − recording, median by register, 0.1 / 0.3 / 0.6 s on:

| Keys | +0.1 s | +0.3 s | +0.6 s |
|---|---|---|---|
| A0-B2 | −0.1 dB | −2.1 dB | −3.1 dB |
| C3-B4 | −1.3 | +2.1 | +1.1 |
| C5-D#6 | +0.3 | +0.5 | −2.2 |

By 1 s most voices have finished (−96 dBFS), where the recordings are near their own floor too.
Before (no residual), the strings were 10-58 dB under the recording's residual by +0.3 s and gone
soon after.

**The half pedal** (CC64 between fully up and down; the kit's `sk.halfPedal`, on by default):
the dampers rest partly on the strings, so every rate they add (fall and residual) is multiplied
by (1 − depth)², with depth as the kit maps it (0 below 10 %, 1 above 85 %, in proportion
between). Voices read `ctx.pedal()`; the body's ring and the free strings follow the same depth
from CC64 in `processEvents` (`pedalDepthOf`, `pedalH`; the bank's `bankH`, change 4), and the free
strings are driven while their dampers aren't fully down. The stages move on only as fast as the
strings actually fall, so a key let go under a half pedal and then fully damped lands where it
should. The pedal's noises and the lift's ring still start when CC64 passes half way. An on/off
pedal (0/127) behaves exactly as before. Before, a half pedal was down for the body's ring and the
free strings but up for the voices (the kit releases them below 85 %), so a released chord's
strings were cut while its ring went on. Test `half-pedal`. Not modelled: a body ring damped at a
half pedal comes back only with a new strike (its rate can only rise).

**Heard where**: staccato and the ends of phrases (the strings no longer stop dead: a faint ring
for half a second or so, at 15-60 dB/s); fast repeats, where the damper now lands 22-33 ms after
key-up in the bass and middle (`notes.py`: at 14/s the old vibration is still there at the next
strike; every strike stays at its level, but the rise into it is smaller, −2.2…+4.9 dB at 14/s,
was −0.5…+7.9).

## Controls on the measured piano

Controls that change the sound around what was measured. At their defaults the output is the
measured piano's.

### Velocity

`Piano::velocityMap` is the one place velocity becomes **tone** (which
recorded layer) and **level**:

- Velocity first goes through **Touch**: v' = 1 + 126·u^(2^touch).
- With the **Smooth** map, it's placed on each key's measured loudness range,
  from 6 dB below its softest recording up to its loudest, along
  top − range·(1 − u)^1.5. Half velocity is about a third of the way down.
- The tone is the recorded layer with that loudness, so tone follows loudness
  whatever the library's uneven layer spacing.
- **Tone Range** moves the tone layer towards the loudest (below 100 %) or
  further down (above). **Dynamics** scales the loudness range alone.
- **As Recorded** uses the sample library's own velocity ranges instead. The
  comparisons with the recordings use it, so a layer's middle velocity plays
  that layer.

The page's graph (`ui/custom.js`, messages `vel.query`, `vel.point`,
`vel.note`) is drawn from the same function. **It can be played**: pressing it strikes the key
it shows at the velocity under the pointer, soft at the left and hard at the right, until
released. The on-screen keyboard plays louder the nearer a key's front edge it is clicked
(velocity 20-127, the kit's since 8061b44); the computer keys always play velocity 100. These
settings shape soft and medium notes: at 100 the ends of
Touch, Dynamics, Tone Range and the map are 0-15 % from the default by the perceptual distance,
at 30-64 they are 12-100 % (`tools/measure/settings.py`). Played only from the computer keys
the panel can hardly be heard, which is how the owner found it.

### Brightness, range and cut

- **Brightness** tilts the partials by dB per octave of partial number, and
  compensates the overall level so loudness stays put.
- Partials more than **70 dB** under the note's loudest at that velocity
  aren't started (`kRangeDb`). Components under **−105 dBFS** are dropped
  (`kFloorDb`).

### The hammer's spectrum and Hardness

Two controls change the hammer itself, around what was measured: **Hardness** (here) and **Strike Point**
(the next section). **Strike Depth**, after that, is Strike Point's unrealistic extreme. At their defaults
(0 % and 12 %) the output is exactly that of the measured piano (bit for bit).

**The hammer's spectrum** (`tools/analyze_hammer.py`). A felt hammer's force on the string is a
pulse lasting a millisecond or a few. Its spectrum is flat up to a corner near the inverse of the
contact time and falls above it. The felt stiffens as it is compressed, so a faster hammer stays
on the string for less time and the corner moves up: that is why a piano brightens as it is
played harder. Modelled as

    |F(f)| ∝ 1 / (1 + (f / fc)²)          (−12 dB per octave above fc)
    fc = fc13 · (v / v13)^α               (v: the hammer's speed, against layer 13's)

and fitted per measured key to the 16 layers' partial levels: each layer's change against layer
13, partial by partial, up to a level per layer. The hammer's speed per layer is read from the two
lowest partials, well below the corner. **One corner and one exponent per key explain 70-86 % of
how the partials change from soft to loud from A0 to C6** (rms 4.6-9.3 dB → 1.9-4.9 dB); above C6,
where the top keys have few, noisy partials, 20-94 %. α is near 2 up to C6 (1.4-2.8) and near 1
above; the corner at layer 13 is 3-12 kHz, at layer 1 a few hundred Hz. Both are smoothed across
the keys (running medians), and the corner per layer (`hammerFc`) kept rising with the layer and
within 300 Hz-24 kHz; C8 takes A7's.

**Hardness** (`tone.hardness`, −100…+100 %) moves the corner, ±3 octaves at ±100 %: a harder felt
is a shorter contact. Everything the hammer drives changes by the ratio of the moved spectrum to
the measured one, (1 + (f/fc)²) / (1 + (f/fc')²):

- each partial, at its frequency, at the strike;
- the recorded strike (the body's answer to the hammer's force), through that ratio as two
  first-order sections;
- the swell: contact time goes as 1 / fc, and the swell is partly the soundboard's, so τ is
  scaled by (fc / fc')^½ (2.8 times slower at −100 %, faster at +100 %).

Softer is strong: at velocity 80, −100 % takes 18-28 dB off the attack above 2 kHz from C2 to C5,
and the treble's fundamentals, above the moved corner, lose 14-18 dB (a felt-piano mute). Harder
saturates: +100 % adds 4-6 dB above 2 kHz, since the measured hammer is already flat up to its
corner at medium velocity, and a spectrum can't brighten past flat. A harder surface than felt
needs more than this model: The hammer, simulated (below) says what.
The strike below A2 (band noise) isn't changed by it.

#### The hammer, simulated

`tools/hammer_sim.py`: offline only. It was the first stage of modelling other hammer surfaces
than felt, and answered which properties of a surface change the sound enough to earn a control,
before any was built. The controls that came of it are The hammer's surface, below.

**The model.** A key's string as its modes (hinged ends; the measured f0 and B, the key's strike
point, a 5 mm contact), struck by a mass through its surface:

    F = K ξ^p · (1 + η ξ')        ξ: how far the surface is compressed

p is the surface's character: 1 is a plain spring (wood, metal), felt stiffens as it is pressed
(2-4); η is its loss. Each partial ends up with the force's spectrum at its frequency, so a
surface is heard through how |F̂(f)| changes: what Hardness moves today, as one corner. Time
stepping is a split step with the modes' exact free motion. `check` verifies it: energy kept
to about 1e-8, a rigid hammer's pulse on an ideal string within 2 % of the analytic
2Z v e^(−2Zt/m), a plain spring's pulse the same shape at every speed, felt's contact shortening
as v^(−(p−1)/(p+1)), and partial levels within 0.1 dB between 192 and 768 kHz.

**The felt of this piano** (`fit` → `tools/salamander_hammer_sim.json`). Per measured key, K, p,
η and the hammer's mass against the string's are fitted to the same data as the corner above:
how each partial changes from layer to layer. From A0 to D#5 the simulated felt explains them as
well as the fitted corner does (median 80 % against 77 %; rms 1.9-4.0 dB against 1.9-4.9; nearer
on 13 of 19 keys), with **p = 2.3-2.7 on 18 of those 19 keys** (D#2: 5.3), contacts of 0.8-4 ms
at layer 13 that mostly shorten from the softest layer to the loudest (C4: 1.6 to 1.0 ms), and a
hammer 0.03-0.2 of the string's mass up to C4 and 0.3-0.8 from D#4 to D#5: the range usually
quoted for a grand's hammers (exponents of 2-3, contacts of a few ms in the bass and about 1 ms
in the middle). From F#5 up it does worse than the corner (48 % against 65 %; C6, D#6 and D#7
at or near no model): few, noisy partials, and a 5 mm hammer on a string a few centimetres long is
more than this model holds. The surfaces below are judged from C2 to C5 for that reason. The
parameters aren't pinned one by one (the loss sits at a bound on 16 of 29 keys; mass and
stiffness trade): it is the force's spectrum that is fitted.

**The same partials, another description.** As a corner and a slope, the simulated felt's
spectrum is a corner near 1.5 kHz falling at 20-31 dB per octave (steeper for soft strikes),
where the engine has 3-12 kHz and 12 dB per octave. The recordings can't tell the two apart (in
a quick refit, a free slope moved the corner's rms by 0-0.7 dB, trading against α). They differ in what they
say a harder hammer does.

**How much harder a hammer can be.** A rigid surface is not infinitely bright: the hammer rides
the string, which takes its momentum in m/2Z (the hammer's mass against the string's wave
impedance), so its force falls at 6 dB per octave from a corner the mass sets. Measured 12 dB
down, this piano's felt at velocity 100 is already within 0.2 octaves of that corner from C2 to
C5. What a harder surface has left to change is the slope above it, from the felt's 20-31 dB
per octave towards 6. That is why Hardness saturates: one corner at 12 dB per octave has nowhere
to go.

**Each property, changed alone** (`surfaces`, `report`; `tools/measure/surfaces.py` for the
last four columns). The change in the force's spectrum is applied to a render's partials and
strike with a zero-phase filter, within ±36 dB, and compared with the plain note by the
perceptual distance with levels matched (C2, C3, C4, C5; layer 13 is velocity
100's). The change at 2 / 4 kHz is the mean over C1-C5 at layer 13.

| Change to the fitted felt | 2 / 4 kHz at layer 13 | layer 4 | layer 8 | layer 13 | layer 16 |
|---|---|---|---|---|---|
| felt 10 × stiffer | +7 / +20 dB | 20-33 % | 14-30 % | 11-25 % | 10-26 % |
| felt 10 × softer | −21 / −25 dB | 22-30 % | 21-30 % | 18-27 % | 15-21 % |
| rigid (a tack, bare wood) | +5 / +23 dB | 25-42 % | 19-38 % | 16-31 % | 14-27 % |
| rigid and 0.3 × the mass (a light, hard hammer) | +2 / +21 dB, −11 dB below 500 Hz | 44-73 % | 41-57 % | 36-48 % | 38-46 % |
| hammer 0.5 × the mass | −5 dB below 500 Hz | 9-21 % | 10-19 % | 9-17 % | 7-16 % |
| hammer 2 × the mass | +3…+5 dB below 500 Hz | 10-14 % | 10-13 % | 11-14 % | 11-13 % |
| thin felt over a hard core (reached from layer 6) | +6 / +23 dB | 0 % | 5-23 % | 14-26 % | 13-27 % |
| a plain spring, p = 1, as hard as the felt at layer 13 | −4 / +5 dB | 6-10 % | 4-9 % | 7-8 % | 9-14 % |
| p = 1.5 (leather), the same | −4 / +1 dB | 1-4 % | 2-4 % | 4-6 % | 5-9 % |
| more progressive, p + 1.5, the same | +4 / +11 dB | 4-7 % | 4-9 % | 5-10 % | 5-12 % |
| contact 3 × wider (worn flat); a point | −1 / −7 dB; 0 / +1 dB | 0-1 % | 0-1 % | 0-1 % | 1 % |
| the felt's loss × 4; none | under 0.3 dB | 0 % | 0 % | 0 % | 0 % |
| *the engine's Hardness +100 %* | | 24-47 % | 10-15 % | 1-3 % | 1-2 % |
| *the engine's Hardness −100 %* | | 43-56 % | 33-42 % | 20-26 % | 10-17 % |

What it says is worth building:

- **Harder, done as the slope.** A stiffer or rigid surface is plain at every velocity
  (10-31 % at layers 13 and 16), where Hardness +100 % is 1-3 %: the largest gap in today's
  hammer. Softer is already covered.
- **The hammer's mass.** Not in the first proposal. A lighter hammer gives the low partials
  less (−5 dB below 500 Hz at half the mass) and leaves the top: 9-17 % with levels matched.
  With a rigid surface it is the largest change here (36-48 %): thin and bright, towards an
  early piano.
- **Two layers.** Nothing below the velocity that reaches the core, 14-27 % above it: a hammer
  that is mellow until it is hit through.
- **The exponent alone is small**: 4-14 % for a plain spring as hard as the felt at one
  velocity (softer strikes brighter, loud ones a little duller in the middle). It belongs in the
  model (it is what makes a hard surface the same colour at every dynamic), not as a control of
  its own.
- **Not worth a control:** the contact's width (0-1 % up to C5; the top treble, where the felt
  covers 5-10 % of the string, isn't judged here) and the felt's loss (nothing, as far as this
  form of loss and this fit can say).
- **The form.** Two corners at 12 dB per octave, today's, leave 2-5 dB rms of these changes over
  the partials that are played; a corner and a slope both moved leave 1-4 dB.

**A hard tip on the felt** (`Tipped`, `simulate_tip`: a tack). A small rigid mass at the string,
held by the felt, with the rest of the hammer behind it. It was meant to find a surface's own
sound, and found there is little of one: what a hammer adds to a note reaches it as force on
the string, and the tip's force is the felt's with a floor under its cliff. Below 2-3 kHz
nothing changes (the string still meets the whole hammer through the felt); above, the tip
alone carries on where the felt has fallen away, and from 4-6 kHz it is the rigid hammer's. It
does chatter (7-33 separate contacts at C3-C5, 50-100 at C2, as the tip is thrown between the
string and the felt), but within the few ms of the strike, where it is part of that spectrum.

| | layer 4 | layer 8 | layer 13 | layer 16 |
|---|---|---|---|---|
| a tip of 5 % of the hammer's mass, from the felt | 7-13 % | 5-18 % | 7-10 % | 7-17 % |
| … and from the engine's Edge 25 % | 6-12 % | 6-14 % | 7-9 % | 6-14 % |
| a tip of 20 %, from the felt | 15-25 % | 10-25 % | 9-20 % | 9-22 % |
| … and from the engine's Edge 50 % | 8-16 % | 5-16 % | 7-14 % | 7-15 % |

So a tack is a moderate Edge (25-50 %, as near as Edge 100 % is to the simulated rigid hammer:
9-20 %), and no control of its own. Material's last stop, metal, at Edge 100 %, is a harder
hammer than a tack in felt.

What it can't say: a sound that lasts longer than the strike (a loose part buzzing on against
the string, as a mandolin rail's tabs do); anything above D#5; and whether a
real tack or leather hammer does this, since there are no recordings of one here. The string is
one string with fixed ends: no bridge, no unison. The predictions change the partials and the
strike by one curve, as Hardness does, and move nothing in time.

### The hammer's surface

**Edge, Weight, Core** and a **Morph** switch with its **Material** (`hammer.*`, in the Synthesis
tab) change what the hammer is made of. Not measured: there are no recordings of another hammer
here. They are the simulated hammer above, in the few curves the engine needs, applied as
Hardness is: each partial, and the strike, changes by what the surface changes in the force's
spectrum. At their defaults (Edge 0 %, Weight 100 %, Core 0 %; Morph on at Material 0 % too) the
output is bit-identical to the piano without them. Hardness is unchanged and works beside them.

**The curves** (`tools/analyze_surface.py` → `salamander_surface.json` → `surfF12`, `surfGamma`…
in the header). From A0 to D#5, where the simulated felt fits, the force's spectrum against its
level at low frequencies is

    felt    −12 (f / f12)^γ                     dB: a cliff. f12 0.8-1.7 kHz from the softest layer to
                                                the loudest at C4, γ 1.4-1.0
    rigid   −10 log10(1 + (f / 494 Hz)²)        6 dB per octave from the corner the mass sets
    mass    μ √((1 + (f/fm)²) / (1 + (μ f/fm)²))  the hammer μ times as heavy: fm 518 Hz at C4

f12 and γ are one value per layer for every key, with one slope along the keyboard each (f12
× 1.08 per octave of keys, γ −0.10, kept within 0.7-2), and fm rises × 1.19 per octave: per-key
values would make neighbouring keys answer unevenly, and above D#5 there is no fit to take them
from. The shared curves are 4.3 dB rms from each key's own simulation at 0.5-2 kHz.

**The controls.**

| Control | ID | |
|---|---|---|
| Edge | `hammer.edge` | 0-100 %: from the felt to a surface that doesn't give. Each partial changes by Edge × (rigid − felt), no more than 36 dB. At 100 % nothing in the spectrum depends on the hammer's speed any more: the same colour at every velocity, only louder |
| Weight | `hammer.weight` | 25-400 % of the hammer's mass (100 %: as measured). The mass's shelf: lighter gives the partials under fm less and leaves those above |
| Core | `hammer.core` | 0-100 %: a hard core under thin felt, which is Edge from a velocity up. The core is reached from tone layer 15 − 21 × Core (layers counted from 0), and Edge rises to full within about two layers above it (1 − e^(−layers / 1.5), as the simulated two-layer hammer does). 0 %: never; 48 %: from layer 6; 100 %: every strike |
| Morph | `hammer.morph` | On: Material sets Edge, Core and Weight, and their own values aren't read |
| Material | `hammer.material` | 0 % felt (0, 0, 100 %), 25 % worn felt (Edge 10, Core 45), 50 % leather on a light hammer (50, 45, Weight 50 %), 75 % wood (85, 70, 35 %), 100 % metal, a tack in a full-weight hammer (100, 100, 100 %); straight lines between. The stops are a judgment |

**Loudness is kept**, as Strike Point keeps it: the note's energy over its first half second
stays what it was (`surfComp`, within ±24 dB). A rigid hammer drives a treble string far harder
and a light one everything less; these controls change colour, not level (measured: within
±1.2 dB over the first half second from C1 to A7).

**The strike** (the recorded response, from A2 up) follows as near as three filter sections
come: two high shelves for Edge and Core that together reach Edge × 24 dB, centred where
rigid − felt is 12 dB, and the mass's shelf exactly. With Edge up the partials carry the top of
the spectrum: above 6 kHz the strike adds under 0.5 dB to them at Edge 100 % (C3-C7, velocity
100), so its part is small there.

All five are read at the strike, like the other hammer settings: Edge, Weight, Core and Material
are modulation destinations, so velocity, the key or a random value can give each note its own
hammer (*Shifting Hammers*).

Measured (`tools/measure/surfaces.py`: distance from the default by the perceptual distance,
levels matched; C2, C3, C4, C5; layer 13 is velocity 100's):

| | layer 4 | layer 8 | layer 13 | layer 16 |
|---|---|---|---|---|
| Edge 50 % | 11-17 % | 9-10 % | 6-8 % | 4-7 % |
| Edge 100 % | 38-49 % | 29-32 % | 21-25 % | 11-22 % |
| … against the simulated rigid hammer on the same key | 14-20 % | 11-17 % | 11-14 % | 9-12 % |
| Weight 50 % / 200 % | 6-9 / 5-9 % | 7-9 / 4-9 % | 7-9 / 4-9 % | 7-10 / 4-9 % |
| Edge 100 %, Weight 30 % | 66-84 % | 56-64 % | 47-52 % | 31-47 % |
| Core 48 % | 0 % | 18-20 % | 20-24 % | 11-22 % |
| Material 25 / 50 / 75 % | 1-2 / 24-31 / 61-77 % | 14-16 / 34-39 / 52-59 % | 20-24 / 34-40 / 43-48 % | 11-22 / 21-36 / 28-44 % |
| *Hardness +100 %, for scale* | 24-47 % | 10-15 % | 1-3 % | 1-2 % |

- **Edge is plain at every velocity** (21-25 % at velocity 100 where Hardness +100 % is 1-3 %),
  and steep at its top: 25 % is 2-3 % at velocity 100, 50 % 6-8 %, 75 % 12-15 %.
- **Weight alone is subtle at 50 and 200 %** (4-10 %, with loudness kept: the simulation's 9-17 %
  included a 5 dB change in level); its ends are plainer (25 %: 15-20 %, 400 %: 8-18 %), and with
  Edge it is the largest change here.
- **Core** does nothing below its velocity and is Edge above it: at 25 % velocity 100 is
  past it (13-16 %) and soft strikes aren't (0 %).
- **Along the keyboard**: Edge 100 % at velocity 100 is 18 % at C1, 11 % at C6 and 2-3 % at C7 and
  A7 (17-22 % there on soft strikes): the top keys' few partials are already above the felt's
  cliff. The treble's numbers come from curves carried up from D#5, where the simulation stops.
- **The engine follows the simulation's size, not each key's own simulation**: 9-20 % apart on
  a key (the shared curves, and partials the default doesn't play that Edge brings in, which
  the filtered prediction can't). Weight is 2-11 % from its simulation, Core 3-12 %.

Cost: nothing at the defaults. On, a pedalled glissando rendered in 18 % more time (Edge 100 %,
Weight 30 %, Core 60 %): Edge starts partials the default leaves under its range.

#### Wear and Uneven

Two more, on top of Edge and Weight wherever those come from (set by hand or by Material), and
both bit-identical at 0 %. Judgments, not measurements.

**Wear** (`hammer.wear`): felt packed hard by years of playing is a stiffer felt, and the
simulation's felt ten times stiffer is a rigid surface but for 1-3 dB at 2-4 kHz. So Wear adds
Edge: 0.9 × √Wear at D4, where a piano is played most, falling to 35 % of that at the ends of
the keyboard (0.35 + 0.65 e^(−((key − 62) / 17)²)). The root because Edge does little at its low
end. At velocity 100: Wear 100 % is 19 % at C4, 12 % at C5, 9 % at C3, 5 % at C2, 3 % at C1 and
C6 and nothing at C7; Wear 50 % is 11 % at C4 and 7 % at C5.

**Uneven** (`hammer.uneven`): every key its own hammer, the same each time it is struck (a
random route changes with every strike; this doesn't). Each key has two fixed numbers from a
hash of its key number, −1…1. The first is its voicing, by √(Uneven × the number): below 0 a
softer felt (Hardness down by that much), above 0 a harder one (Edge up by that much). The
second is its mass: 0.6 octaves × Uneven × the number. At velocity 100, from C3 to C5 against the
same key at 0 %: Uneven 100 % moves a key by 8 % (median; 0-22 %; 9 of 25 keys under 7 %), and
neighbouring keys' changes differ by 8 %; the softened keys are up to 2.6 dB quieter, as soft
hammers are. At 50 % it is 4 % (0-12 %) and at 25 % no key reaches 7 %: it is subtle below about
half, as an ordinary piano's voicing is.

Both are read at the strike and are modulation destinations.

What it doesn't do:
- **A sound that outlasts the strike**: a loose part buzzing on against the string. What a
  surface adds within the strike is in the force (The hammer, simulated: a hard tip), which is
  what these controls shape. The strike is the felt hammer's recording, reshaped.
- **The swell** is left as measured (the simulation's contact barely shortens for a rigid
  surface), and the **strike below A2** (band noise) and the **body's ring** aren't changed, as
  with Hardness.
- **The page doesn't show Morph's hold on the other three**: their knobs stay where they were
  and aren't read. The kit can now grey a control out (`enabledWhen`, API.md §9); using it
  for Morph is planned.
- Each key's own lumps in the force (reflections coming back under the hammer), which the
  simulation has and the shared curves leave out.

Presets: *Tack Piano*, *Early Piano*, *Hits Through*, *Shifting Hammers*, *Worn Hammers*.
Tests: `hammer-surface`, `mod-surface`, `hammer-wear`.

### Strike Point

**Strike Point** (`tone.strikepoint`, 2-50 %; 12 % is every key as recorded) moves where the
hammer meets the string. A hammer at the fraction x of the string excites partial n as sin(nπx):
the partials with a node under the hammer are weak, and those either side of a node start in
opposite senses.

*Where the recordings' hammers are* (`tools/analyze_point.py` → `salamander_point.json` →
`strikeX`, `strikeEps`, `strikeLift` in the header). The comb is fitted per measured key to the
partials' levels at the strike, over the louder layers together, with a smooth trend in log n:

    comb(n) = |sin(nπx)|                              up to the first antinode (n·x ≤ ½)
            = √( (sin²(nπx) + ε²) / (1 + ε²) )         beyond it

- **The low bass, A0-F#2, shows it**: x = 11.65, 11.68, 11.85, 12.30, 12.18, 12.03, 12.20,
  12.03 % of the string, the same within 0.1 points whichever layer is fitted, explaining 16-59 %
  of the partial-to-partial variation over the first 40 partials. Each key needs its own x: 0.3
  points turn the comb a quarter of its period by the 25th partial (12 % for every key
  explains 7-46 % with the floor fitted, and 1 % on A0 and 2 % on F#1 with the 30 dB notches
  the control used to assume).
- **The notches have a floor** (ε): the node partials sit 7-23 dB under their neighbours, not
  bottomless. ε is pooled over those keys (0.10: a partial or two per key see it). The notches
  also differ from node to node, so each partial keeps its **lift**: how far it sits below the
  median of its neighbours (n ± 1…3) on the recordings.
- **From A2 up the comb is weak in these recordings**: with x near the bass's the fits want
  ε ≥ 0.55 (notches of 2-5 dB; only the first dip, near partial 8, shows, 5-8 dB), and with x
  free they find nothing steady. Those keys take the bass's median x (12.03 %) and ε = 0.55: a
  judgment, the deepest notch the middle supports. Where the real strike point is up there (it
  moves towards the end on most grands) these recordings don't say.

*What the control does.* It scales every key's x by setting / 12 %, and each partial changes by
the ratio of the moved comb to the key's own, so at 12 % nothing changes (bit for bit):

- **Level.** A partial coming off a node rises by no more than its lift or 6 dB, whichever is
  more (the comb's broad shape), and only past the first antinode (n·x > ½; before it the comb
  is sin alone), so none is raised clear of its neighbours on the strength of a notch that wasn't
  there; a partial landing on a node falls to the floor (−20 dB in the low bass, −6 above).
  Between measured keys each side's ratio is blended like its levels.
- **Phase.** A partial whose node the hammer has crossed turns by π (all its modes, both mics),
  so the strike's waveform changes as well as its spectrum.
- Nearer the end is thinner and brighter: at 6 % partials 1-4 lose 5.9, 5.4, 4.5 and 3.3 dB.
  Further in is fuller and hollower: at 20 % they change by +4.1, +2.8, +0.5 and −3.1 dB, and
  every fifth partial sits on a node.

`tools/measure/strikepoint.py` sweeps it: between 6 and 20 % the partials follow the model within 0.1-2.5 dB rms,
and from A2 up no partial ends more than 4-10 dB clear of its neighbours (3-14 dB in the bass,
where what is left is mostly a partial between two new notches).

*Loudness.* A hammer further in drives the low partials much harder (the fundamental +8.7 dB at
50 %) and one near the end hardly at all (−11.8 dB at 3 %). The note's energy over its first half
second (each mode's power at the strike times how long it lasts) is kept at the measured
piano's, so the control changes colour, not level: within ±1 dB over the first second on most
keys (C2 at 2 %: +4.3 dB). Power at the strike alone doesn't work for this: fast modes that are
gone in milliseconds count as loudness, and notes came out up to 12 dB loud.

*Range.* 2-50 % (4-25 % before), on a log scale. At 50 % the hammer is at the middle of the
string and the even partials have their nodes there: hollow, towards a clarinet.

What it doesn't do: the hammer's force itself changes with where it strikes (reflections from the
near end come back sooner and throw it off earlier), and the recorded strike (the knock) isn't
moved. A hammer-string simulation would give both.

### Strike Depth

**Strike Depth** (`tone.strikedepth`, 0-100 %, default 0) leaves that realism on purpose. The
owner liked how far the first Strike Point went: more extreme, a different instrument. It does
two things at once, and nothing while Strike Point is at 12 %:

- **Towards an ideal string**: the comb's floor falls from the key's ε to 0.03
  (ε × (0.03/ε)^depth: notches 30 dB deep at 100 %) and the most a partial may rise goes from 6 to
  12 dB (or its lift, if more).
- **Past any string**: every partial's change in dB is multiplied by 1 + 2 × depth (3× at
  100 %; falls end at −60 dB, rises at +24), so the notches widen as well as deepen and the
  partials between them stand out. Loudness is kept as above (within −6…+7 dB at 100 %).

The first version did only the first of these, and the owner could hardly hear it. Measured, it
was 1-7 % from the realistic hammer by the perceptual distance, and so was PR #11's control: a
deeper notch still takes one partial per node. What made that control sound extreme was mostly
the tilt of the low partials, which the realistic one has too. With the multiplying, from C2 to
C5 and Strike Point 2-50 %, Depth is 4-21 % from the realistic hammer at 25 %, 10-50 % at 50 %
and 14-81 % at 100 % (C6: 7-49 % at 100 %).

At Strike Point 50 % and Depth 100 % partials 2 and 4 are 16-50 dB down and the fundamental 19-24
dB up before the loudness correction: only the odd partials are left. The *Hollow Strike* preset
is that; *Glass Strike* (3 %, Depth 70 %) is the other end. `tests/strike-depth.json` plays the
first.

What the first version of this control did, and why it was replaced: Design history.

### Key maps

The Keys tab (`keys` custom state, `KeyMaps` in src/Synth.cpp, the `keyMap` widget in
ui/custom.js): each key's own departure from the piano as set, as a worn or unevenly kept piano
has, and five more that prepare it (Preparations, below). Not measured: judgments about what a
technician would find. Twelve maps, one value per key from A0 to C8, each moving its keys away from the global settings rather than replacing them, so the
global controls still work. **Key Map Depth** (`keys.depth`, 0-200 %, modulatable) scales every
departure. The neutral maps, which every patch without them loads, are bit-identical to the piano
without them; only maps that differ from neutral are saved.

- **Tuning** (cents, ±50): added to the key's pitch in `tune`, as the measured stretch is. The
  key's free string in the sympathetic bank takes it too (`bankCents`, retuned when it changes), so
  a detuned key's string rings at its own pitch under the pedal. Read as each note starts.
- **Unison** (× the Unison setting, 0-4): how far the key's strings are out of tune with each
  other. It multiplies Unison where the voice reads it, every block, so it follows a ringing note
  as the setting does. Spread about where each partial rings (Unison, above), so a large value
  beats and shimmers without moving the note's pitch.
- **Hammer** (−1…1): the key's felt, added to Uneven's voicing (Wear and Uneven): below 0 Hardness
  down, above 0 Edge up, by the square root. In the top two octaves a softer felt also takes much of
  the level, as Hardness does there.
- **Level** (dB, −18…+6): added to the key's gain at the strike, so the strike, the body's ring and
  the partials all move together.
- **Sustain** (× the Sustain setting, 0.25-4): multiplies Sustain where the voice reads it, every
  block, and the key's free string's. Like the setting, it lengthens what rings on, not the strike's
  fast modes.
- **Dampers** (× the Dampers setting, the damper's time, 0.25-32): the voice's damping, its strike
  noise's, the key's body ring's (`dampBody`) and its free string's all take it, so a leaky damper
  lets every part of the key ring on alike. At 32 a note let go is all but undamped (D4 21 dB louder
  0.1-0.5 s after release). Keys above E6 have none unless Top Dampers is All keys.
- **Stiffness** (× the Stiffness setting, 0-4): read at the strike, as the setting is, and by the
  key's free string (`bankStiffK`), so the two agree (the reason Stiffness itself isn't a
  modulation destination). Plain in the bass and top octaves, subtle in the middle, as the setting.

Unison, Stiffness and Level move with Depth in a straight line, Sustain and Dampers (logarithmic
settings) as powers: × v^Depth.

**Age Piano** (on the page) fills all four at once with a worn piano's pattern, by Amount a: most
wear where a piano is played most (Wear's curve, 0.35 + 0.65 e^(−((key − 62) / 17)²), w):
tuning a·(−10 w·r + 7·r±) cents (flat more than sharp), unison 1 + a·(0.4 + 2.6 w·r), hammer
a·(0.7 w·r + 0.25 r±), level a·2.5 r± dB with one key in about 16 a weak one (4-10 dB down),
sustain 1 − a·(0.1 + 0.3 w·r), damper time 2^(1.5 a·r) with one key in 20/a all but undamped
(16-32), and one key in 20/a a replaced string (Stiffness × 2.5-4), with r in 0…1 and r± in −1…1,
drawn anew each time. The presets *Neglected Upright* (Amount 90 %), *Needs a
Tuner* (100 %, tuning and unison only) and *Saloon Upright* (a honky-tonk: every unison near 300 %,
hard hammers) were made the same way from a fixed seed (*Neglected Upright*'s Sustain, Dampers and
Stiffness from a second one, added later, so its first four maps stayed as they were: four keys with
dampers that hardly stop them, G#3 among them, and five replaced strings, C4 among them).

How audible (`tools/measure/keymaps.py`, one key at velocity 100 against no map; C3, D4, C5,
C6): Level −6 dB 26-30 %; Hammer ±100 % 17-26 % (harder: 9 % at C6; softer: 49 % and 12 dB
quieter at C6), ±50 % 10-14 %; Unison 400 % 13-18 %, 0 % and 200 % 9-13 %; Tuning +25 cents 2-12 %
on one note alone (a key's tuning is heard against the others, in intervals and chords, which one
note can't show); Sustain 50 % / 200 % 18-28 % / 22-39 %; Stiffness 300 % 2-5 % from C3 to C5 and
11 % at C6 (a replaced string in *Neglected Upright*: 11-16 % in the bass, 5.5 % at C4); Dampers
(let go at 1 s) × 32 16-42 % from C3 to C5 and 3.5 % at C6, × 4 3-8 %, × 0.25 0-2 % (the dampers
are already quick there). The presets against Init on a scale and a chord: *Neglected Upright* 19 % (13 %
from its maps), *Saloon Upright* 18 %, *Needs a Tuner* 5 %. Speed: unchanged (15× realtime in
`--check`); a map is one lookup per note, and per block for Unison.

### Preparations

Five more key maps prepare the piano, as Cage's was: an object on a key's strings. The mechanics
of a string with an object on it, checked against a measured prepared piano: Kurt James Werner's
recordings of the CCRMA grand prepared for Cage's *Sonatas and Interludes* (CCRMA 2011, CC BY 3.0:
43 prepared notes, 25 also with the pedal), as 10d6/instrument-research measured and fitted them
(data/prepared_piano_measurements; `tools/measure/prepared.py`, below). `Prep`, `prepOf`,
`prepRatios` and `contactGains` in src/Synth.cpp, read as each note is struck (an object stays on
the string till the next strike) and by the key's free string.

- **Point** (0.02-0.5, 0.13 when not drawn): where the object sits, a share of the string from the
  hammer's end (the hammer is at about 12 %). Alone it does nothing. The page snaps it to 1/2,
  1/3 … 1/16, where a mute leaves a harmonic, and fades the bars of keys with nothing on them.
- **Mute** (0-1): a rubber or felt wedge's damping. Touch Point's rule (`touchShare`) at a fixed
  width, `kMuteWidth` 3 % of the string, and `kMuteMaxDb` · Mute² dB/s at a whole share: partial n
  takes ½(1 − cos(2πny)·sinc(nπw)) of it, so those with a node under the wedge ring on (at 1/2, the
  even ones: D4's 2nd 6 dB down at 0.5-2 s, its 1st, 3rd and 5th 53-60 dB). At 13 % it thuds with
  its pitch: D4 1-6 dB quieter in its first 0.1 s, 15-33 dB at 0.5-1 s. Alone it moves no partial.
- **Bolt** (0-2): a bolt or screw clamped to the strings, a point mass μ = `kBoltMaxMu` · Bolt²
  times the string's own (3 at 100 %, 12 at 200 %). The string's modes are then the roots of
  sin k − μk·sin(kx)·sin(k(1−x)) = 0 (the force balance at the mass), which interlace with the bare
  string's, the n-th in ((n−1)π, nπ], so each is found by bisection between the two (`boltRatio`;
  about 9,000 sines in double precision for a strike's 96 partials, nothing measurable on a fast passage). Each partial keeps
  k/(nπ) of its frequency: a light bolt lowers it by about μ·sin²(nπx), a heavy one splits the
  string in two at x, whose two series the partials approach, and the note turns inharmonic and
  lower, the gong (D4 at 100 %, 13 %: its fundamental 296 → 155 Hz, 152 predicted; at Depth 50 %,
  247 Hz, 246.5 predicted). A partial with a node at x is left where it is. Its contact adds
  `kBoltFrictionDb` · Bolt dB/s, by the same share with no width. The range reaches 200 % because
  the same bolt weighs more against a shorter, thinner string: Werner's fits are about the string's
  own mass from C4 to C5 (M ≈ 1 at a ≈ 0.22-0.25) and 5-11 times it from C#6 up (M 4.5-11 at
  0.2-0.37), the strings' mass falling about tenfold over that span.
- **Wedge** (0-1): a stiff object pressed between the strings (rubber, wood, a coin): a point
  spring κ = `kWedgeMaxK` · Wedge² times the string's own stiffness T/L (1000 at 100 %; Werner's
  wedge fits are 20-700, most 30-130). With a mass as well (both maps), the modes are the k with
  cot(kx) + cot(k(1−x)) = μk − κ/k (instrument-research's `piano_contact.py`, in the same units).
  The left side falls from +∞ to −∞ between its poles, the two pieces' own modes mπ/x and
  mπ/(1−x); the right side rises, so exactly one root lies between two neighbouring poles and one
  below the first, and a pole both series share is a mode with a node at x, left alone
  (`contactRatios`: 48 bisections a root, 0.01-0.05 cents from a brute-force search over 40
  partials, 0.0002 cents from `boltRatio` with no spring, which stays in use then, so a bolt alone
  is bit-identical to before). A spring raises every partial towards the two pieces' series: a
  stiff wedge near the hammer rings high and thin. It adds no damping: Mute at the same Point does
  that (a rubber wedge is both).
- **Free** (0-1): the share of the key's strings the object leaves alone. Cage's objects go between
  two strings of three (one of two in the bass), so the third rings at the key's own pitch: in
  Werner's treble 11 of 17 notes from C6 keep their pitch, with the bolt's low components
  (0.22-0.4 × f0) under it. Each component a strike adds goes in twice (`add`), (1 − Free) of it
  prepared and Free of it as is (`freeStr`: no frequency share, damping or contact gain), in step
  at the strike. It does nothing without an object, and the free string in the sympathetic bank
  stays as prepared as before (one string a key there).
- **The modes' new shapes** (`contactGains`): with a bolt or wedge, mode n is A·sin(ks) before the
  object and B·sin(k(1−s)) after it (A = sin(k(1−x)), B = sin(kx)), with a modal mass of
  ∫φ² + μ·φ(x)². Scaled to the bare string's, the hammer excites it by φ at the strike point
  (averaged over the hammer's width, about 2 cm on a string of 0.62 m × 1.89^((60 − key)/12), at
  most 1.7 m) and the bridge hears its slope there, B·k, over k; the bare mode gives sin(nπ·xh)
  and 1, and each partial's measured amplitude takes the ratio (both kept above a floor of 0.1,
  the low bass's measured notch depth, so a bare notch isn't undone into a resonance). A mode the
  object splits off onto the hammer's piece is struck hard and barely heard; one past the object
  the other way round. The note's energy over its first half second is then kept at the bare
  string's, as Strike Point does (`prepComp`, the same sum as `pointComp`; within ±12 dB): Werner's
  takes don't say how loud each note was. With it, Werner's notes rendered with the research's
  preset (below) take their recorded class in 35 of 43 (32 without; `-DNO_PREP_GAINS` builds
  without), e.g. C4's bolt now sounds its lowest mode, 0.649 f0 (0.656 recorded), where before its
  strongest was 1.39 f0. Single notes stay within 3 dB of the bare note's first half second,
  except a 200 % bolt (5-9 dB under: its friction, 80 dB/s, isn't compensated). A mute alone
  changes no shape and takes none of this (bit-identical to before).
- The amounts scale with Depth (Mute, Bolt and Wedge × Depth, then squared; Free × Depth); Point
  doesn't. The free strings are solved again when a map is drawn, and when Depth alone has moved
  a preparation's amounts by more than 1 % (a modulated Depth would otherwise solve every prepared
  string each block). The strike's own sound and the body's ring aren't prepared: what an object
  does to the hammer's contact, and a rattle or buzz from a loose one, are left (a buzz is
  nonlinear; Werner's takes show little: their buzz measure is low on most notes).
- **Prepare** (on the page) puts an object on some keys from C2 to C7: each key with probability
  Amount / 2, at a point of its own (in 3 of 10, a whole division from 1/2 to 1/9, else 5-30 %,
  log-even): a bolt in half of them, its mass as Werner's (0.4 × the string's at C3 rising to 11
  at F#6, ×2^±1), with one string of three left free on 7 in 10 from C5 up; a wedge in a quarter
  (20-200 × T/L, log-even), with a mute (0.2-0.8) on 6 in 10; a mute alone (0.4-1) in the rest.
  It clears the keys it passes over and leaves the other maps alone (Age Piano leaves these).
- Presets: *Measured Preparation* (below), *Prepared Sonata* (the old Prepare at 80 % from a fixed
  seed: 11 bolts, 12 mutes), *Rubber Piano* (every key muted at 10-14 %, Mute 50-60 %), *Bolted
  Gongs* (a bolt on every key from C2 to C6, 60-90 %, at 6-26 %). The contact gains changed the
  two with bolts: *Bolted Gongs* 15 % from before by the distance (level +0.3 dB), *Prepared
  Sonata*'s test 2 %.

**Measured Preparation** (`tools/make_werner_preset.py`, from the research's tables; rebuild it
after anything that changes how a preparation sounds) prepares the 43 keys Werner recorded, from D1
to F7, and leaves the rest bare: the research's better fit where it fitted one (27 notes: a bolt,
Bolt √(M/3), or a wedge, Wedge √(k/1000), at its Point); elsewhere a bolt at a quarter of the
string whose mass puts the fundamental at the recording's lowest strong component (cot(ka) +
cot(k(1 − a)) = Mk at k = π × ratio), or nothing where the note kept its pitch; Free where the
recording keeps the key's own fundamental within 20 dB of its strongest component and the object
moves it away (1/3 on three-string keys, 1/2 on two, times the fundamental's level against the
strongest: a judgment); and its decay: each note's t20 against the same key unprepared set to the
recording's (against the Iowa Steinway's), by Mute at the same Point (shorter) or the Sustain map
(longer), solved by rendering. Notes below C5 die in about 0.3 × their unprepared time on
Werner's grand, the treble's prepared notes ring 1.5-5 × longer than the reference's (a lone free
string has no partner to share its energy with, and the reference is another piano): Sustain up to
400 % covers most of it.

Against the recordings (`tools/measure/prepared.py`, velocity 80): class as recorded (pitch kept,
partial series, detuned or inharmonic) 35 of 43; the lowest strong component within 2 % of the
recording's on 23; t20 against the unprepared key within a factor of 2 on 38 (median factor 1.04),
by register 0.29 / 0.48 / 1.59 / 2.02 (recorded 0.29 / 0.32 / 1.71 / 2.19 for A0-B3 / C4-B4 /
C5-B5 / C6-C8). Misses: C#4 (a bolt at 2 %, which a mute there can't damp), E5 and C#7 (too
short and too long a decay for the maps' reach). The research's fits rendered one object a key
(`--fits`) come within 62 cents RMS of the recordings' components (median; 37 for the fits'
own model, whose hammer and stiffness are the Iowa Steinway's): the solver matches theirs, but the
measured piano's spectrum above the 6th partial is 30-60 dB under its fundamental at velocity 80,
so components the research's 1 ms pulse sounds are faint here. The pedal: the late level (1-2 s)
with the pedal against without is +2.4 dB median (+6.7 recorded): the sympathetic strings don't
carry a prepared note's sound as far as Werner's did, as for a bare one (The sympathetic strings).

How audible (`tools/measure/keymaps.py`, at Point 13 %, C3, D4, C5, C6): Mute 50 % 30-60 %,
100 % 41-74 % (5-14 dB quieter in the first second); Bolt 30 % 35-39 %, 60 % 58-72 %, 100 %
57-85 %, 200 % 53-80 % (level within 2 dB to 100 %, 4-7 dB under at 200 %); Wedge 20 % 29-45 %,
50-100 % 36-45 % (level within 2 dB); Bolt 100 % with Free 33 % 19-32 % (the free string keeps the
note's pitch); a mute at 1/2 29-59 %. The presets against Init: *Prepared Sonata* 36 %, *Rubber
Piano* 41 %, *Bolted Gongs* 45 %, *Measured Preparation* 13 % (a scale and a chord that meet few
of its keys).

### The soft pedal

**Soft Pedal** (`play.softpedal`, 0-100 %, MIDI controller 67) is a grand's una corda: the action
shifts sideways, so the hammers meet the strings on softer, less-packed felt, and from about half
way each hammer misses one string of its unison. The Salamander set has no recordings with it
down. The felt's part is a judgment (`kUnaFelt`); the unison's is measured on 10d6/piano-model,
which simulates a hammer missing one string (`tools/measure/unacorda.py`, below).
`tools/measure/softpedal.py` reports what the whole pedal does.

- **The felt** (the whole pedal travel, every key): Hardness comes down by up to 60 %, the
  hammer's corner 1.8 octaves lower, and with it the partials, the recorded strike and the swell
  (Hardness, above). Half as much by C7: Hardness takes far more of a top note's level. And
  no lower than costs the fundamental 3 dB: a soft strike's corner is already near its
  fundamental, and a soft note with the pedal came out 16 dB quieter (now 4-6 dB at velocity 30).
- **The unison** (from half pedal to full, on the keys with two or three strings). Struck
  together, a unison's strings move in phase, press on the bridge together and lose their energy
  fast: the prompt sound. With one string left out, part of the motion is out of phase, which the
  bridge hardly feels and which lasts: the aftersound (Weinreich 1977). So each partial starts
  lower and comes back over its usual level as the prompt sound gives way: three strings 2 dB
  lower, then 2.5 dB over; two strings (F#1-E2) 3.6 dB lower, then 4 dB over; the gain moves at
  3 dB/s (`kUnaPrompt3Db`, `kUnaAfter3Db`, `kUnaPrompt2Db`, `kUnaAfter2Db`, `kUnaRate`). The
  string layout (single strings to F1, two to E2, three from F2) is piano-model's, a Steinway B's:
  the Salamander's Yamaha C5's isn't recorded.
- **Measured on piano-model** (`tools/measure/unacorda.py`: velocity 80, partials 1-6, pedal
  down against up, the median over F2-E6 and over F#1-E2; this engine built without the felt,
  `-DUNA_FELT=0.f`, since piano-model has none):

  | dB | 0.02-0.08 s | 0.1-0.3 | 0.3-0.7 | 0.7-1.5 | 1.5-3 | 3-5 | 5-7.5 |
  |---|---|---|---|---|---|---|---|
  | three strings: piano-model | −1.8 | −1.9 | −1.8 | −0.8 | +1.7 | +1.7 | +2.5 |
  | … this piano | −1.9 | −1.6 | −1.2 | −0.4 | +0.5 | +1.4 | +2.0 |
  | … before (3.5 dB, +2 dB, at the prompt's rate) | −1.7 | −0.1 | +0.9 | +1.6 | +1.9 | +2.0 | +2.0 |
  | two strings: piano-model | −3.6 | −3.6 | −3.2 | −2.4 | +1.1 | +5.2 | +2.1 |
  | … this piano | −3.3 | −2.8 | −1.9 | −0.6 | +1.1 | +2.5 | +3.3 |
  | … before (none) | 0 | 0 | 0 | 0 | 0 | 0 | 0 |

  Missing a string holds the note down through the prompt sound and lifts it only once the
  aftersound takes over (from about 1.5 s): the old rate (the prompt's, 6-60 dB/s) brought it
  back within a tenth of a second. The late values beat by several dB key to key (the unstruck
  string beats against the others), so the late sizes are medians. Velocity makes no difference
  (the missed string is linear).
- That gain over time is applied to the whole partial, g(t) = late − (late − early)·e^{−t/τ}, as
  a second, faster-fading copy of each component. Scaling a partial's modes one by one (the fast
  ones down, the slow ones up) undoes the way they were fitted to add up: C4 came out 2 dB
  *louder* at the strike that way. The copies double a soft note's components.
- **Read at the strike**, as on a piano: notes already ringing keep their tone when the pedal
  moves.

Measured (velocity 90, against the same note without the pedal): at full pedal a note is
1-6 dB quieter over its first 0.1 s (about 3-6 dB from C3 up), within −1.6…+1.2 dB at 0.5-1 s and
−2…+1.6 dB at 2-3 s, its first 0.3 s 1-23 % lower in centroid, and 11-22 % away by the
perceptual distance. At half pedal (the felt alone) it is 3-8 % away: a shade. The first
version's felt (25 %) was 0.3-3 % at half pedal, not to be heard.

Not modelled: the sympathetic ring of the string left out as a tone of its own (piano-model's
beats come from it), and the pedal's own noise.

### The strings: Stiffness and Overtone Decay

Two controls change the strings around what was measured; at their defaults (100 % and 0 %) the
output is exactly the measured piano's (bit for bit). Both reach the voices and the sympathetic
string bank alike.

**Stiffness** (`string.stiffness`, 0-800 %) scales the strings' inharmonicity. Partial n of a
string is at n·√((1 + B n²) / (1 + B)) times its fundamental, then `dev` cents off that line where
it was measured elsewhere (`partialRatio`); Stiffness scales B and those offsets alike. At 0 % the
strings are ideal, the partials at whole multiples of the fundamental (harp-like; organ-like in the
bass); at 300 % they spread three times as far (800 %, the top of the range, eight times) (C4's 12th partial: +33 cents as measured, +253 at
300 %), towards bells. The middle of the keyboard has little stiffness to scale (0 % and 300 %
are 1-2 % from the measured piano at C3-C4 by the perceptual distance, 6-11 % at C2 and C6), so
the range runs to 800 % (6-19 %; the distance sees loudness, not pitch, and underrates this).
It applies at the strike, so to the notes struck next; the stretch tuning
(Stretch) is kept as it is.

**Overtone Decay** (`string.overtonedecay`, −100…+100 %) changes how long the upper partials ring
against the fundamental: each component's measured decay times (its frequency / the
fundamental)^γ, γ = the setting / 100, the factor kept within ¼…4 and no component slower than
0.3 dB/s (`overtoneDecayDb`, applied where the poles are set, so it acts on sounding notes too).
Below 0 the upper partials ring on (bright, steely: on C3 at −100 % the 6th partial fades at
2 dB/s against the fundamental's 5.7); above, they die sooner (dark, like gut or nylon: C5's 6th
at 27 dB/s, measured 16). Even at Sustain 400 % and −100 %, the undamped top keys are silent
within 20 s.

Overtone Decay scales the measured decays rather than moving a fitted loss law (why: Design history).

### A key struck while it rings: Restrike

Not measured: no recording here holds a key struck while it still sounds. With **Restrike**
(`string.restrike`) at 0 %, the default, the handover above is all there is and the output is
bit-identical to the piano without it.

**The physics.** A hammer meeting a string that already moves adds its own motion to it: to
first order the result is the old vibration plus the new strike. Partial by partial the two
meet in step or out of it, as the moment of the strike has it, so no two repeats come out
alike, a repeat under the pedal builds on the last, and now and then a strike lands against
the string and comes out weaker. And the felt rests on the string for a few milliseconds: a
brief touch at the strike point, which takes most from the partials that move most there and
nothing from those with a node under it (Touch Point's rule).

**In the engine** (`PianoVoice::strike`, `foldOld`). At Restrike r each old partial n keeps

    k(n) = r × 10^(−6 dB × sin²(nπx) / 20)

of itself (x: the key's strike point, as Strike Point has moved it), and the rest fades as the
hammer lands, as the whole of it does at 0 %. `kRestrikeFeltDb` is now **0.6 dB** (it was a
judgment of 6), measured on 10d6/piano-model, which strikes the moving string with its simulated
hammer (`tools/measure/restrike_felt.py`: a loud strike, then a soft one at 40 moments over a few
periods, so the cross terms average out; what survives of the loud one, partials 1-10 of C3, F3,
C4, G4 and C5). The share kept is near whole: by partial, medians −0.6, −0.7, −0.4, −1.2, +0.3,
−0.3 dB for 1-6 (single keys swing ±4 dB, the hammer meeting the string coming or going), and no
sin²(nπx) pattern: the felt's take at an antinode fits as 0.0 dB by least squares, 0.6 from the
medians. The felt rests on the string a millisecond or two, too short to take much.

- **Where the partial is modes** (most of the keyboard), a mode's frequency and decay are the
  same on every strike, whatever the velocity. So the kept part goes *into* the new strike's
  component for that mode, and one component carries both strikes from then on: two components
  on one pole are one, with the gains to the two mics worked out again for the sum. A key
  struck a hundred times holds no more components than one struck twice.
- **Elsewhere** (partials without modes, modes a softer strike leaves out, the old strike's
  onset twins) the kept part goes on as a component of its own. These build up over repeats
  until they fade under the floor: C4, which has no modes, levels off at 683 components in a
  ten-a-second trill under the pedal (259 at 0 %), far under the 2048 a voice holds; with no room
  left, the old part fades as at 0 %.

The strike's knock and the body's ring are added as on any strike. What the hammer itself does
differently on a moving string (a harder or softer blow as the string comes towards it or
goes away) isn't modelled: that needs a simulated hammer.

Measured (`tools/measure/restrike.py`, C2-C6, under the pedal, Restrike 100 % against 0 %):

| | Restrike 0 % | Restrike 100 % |
|---|---|---|
| loud, then soft (velocity 115, then 35 half a second later): the second after | the soft note alone | −1.3…+7.3 dB, **40-202 %** from 0 % by the perceptual distance (with the felt's take at 6 dB: −2.4…+5.2, 29-151 %) |
| fast uneven repeats (velocity 90, 70-130 ms apart): strike to strike, levels matched | 3-11 % | **9-39 %** (9-48 %) |
| … the first six partials' spread over the strikes | 0.0-0.5 dB | 2.0-4.6 dB (1.3-3.5) |
| … the weakest strike's first 30 ms against the first strike's | −0.1…+0.2 dB | −3.7…+0.1 dB (−4.6…+0.1) |
| … the last strike against the first | +0.0…+0.4 dB | +2.0…+7.1 dB (+0.9…+5.3) |
| even repeats, four a second: the passage's distance from 0 % | | 2-7 % (1-4 %) |
| the key let go between strikes, no pedal | | 0-2 % (0-5 % with Dampers at 400 %) |

So it is heard where old vibration is still strong when the hammer lands: a soft strike on a
loud note, fast repeats, the pedal down, the undamped top keys. **At an even four strikes a
second it changes almost nothing**: by then the old vibration has faded far, and evenly spaced
strikes meet it the same way each time. Without the pedal the dampers have stopped it.

The sum itself is checked on a build with the felt at 0 dB (`-DRESTRIKE_FELT_DB=0.f`): two
strikes at Restrike 100 % against the two rendered alone and added. On keys whose partials are
all modes the difference is 46-74 dB under the sum (C3, C5; strikes 50, 137 and 500 ms apart at
different velocities). On C2, C4 and C6 it is 24-47 dB, which is not the restrike's error: there
each strike draws its own beat rates (partials without modes), and below A2 the strike is noise.

Cost: nothing at 0 %. At 100 %, 36 pedalled keys struck three times rendered in the same time
(+1 %); a ten-a-second trill on one key took up to 18 % longer.

Preset *Struck Again* (with Dampers at 400 %, so it can be heard without a pedal: press the
velocity graph at its right, then at its left). Test: `restrike-keep`.

## Space

A hybrid reverb (`src/Reverb.h`), generated, with no recorded impulses: each space's **early
reflections** are an impulse response played by the kit's convolver, and its **tail** is a
feedback delay network, so the tail's length, size and colour are continuous controls (a
convolver's impulse is fixed once audio runs).

The spaces' early reflections and levels depend only on the sample rate, so they're built once
per process and shared (`Reverb::shared`: the convolvers by `shareImpulse`, each tail copied as
its level measurement left it, so renders are bit-identical to building them per instance). A
multi holds up to eight engines, and building them eight times took a second at start-up (0.13 s
each): now 0.26 s for all eight natively, and the browser's first keys sound within 0.8 s.

**In a multi's shared Room** (API.md §5b: `ctx.bus().shared`) this part's own space isn't fed
(what it holds rings out) and the kit sends the part's output to the Room, so a part never has
two reverbs: its Reverb setting changes nothing there (renders identical at 0 % and 50 %).

| Space | Shoebox (m) | RT60 | Treble RT60 | Early part | Tail fed after |
|---|---|---|---|---|---|
| Room | 6 × 5 × 3 | 0.6 s | × 0.6 | 60 ms, as loud as the tail | 8 ms |
| Chamber | 10 × 8 × 5 | 1.3 s | × 0.55 | 90 ms, −2 dB | 15 ms |
| Hall (default) | 32 × 20 × 14 | 2.2 s | × 0.5 | 140 ms, −5 dB | 30 ms |
| Cathedral | 60 × 24 × 28 | 5.0 s | × 0.4 | 220 ms, −8 dB | 50 ms |
| Plate | (none) | 2.4 s | × 0.85 | a 12 ms bright burst, −10 dB | 0 |

- **Early reflections.** Image sources of a shoebox up to 14 bounces, from the piano to a pair of
  listeners 0.6 m apart, relative to the direct sound (which is the dry piano). Each bounce
  reflects 0.75-0.9 of the amplitude and goes through a first-order low-pass at 9 kHz; each image
  is jittered by 3 cm per bounce so the pattern isn't too regular; the last 30 % of the window
  fades into the tail.
- **Tail.** 16 delay lines through an orthogonal Hadamard matrix (lossless), their lengths
  log-spaced over 0.6-2.2 times the space's mean free path in travel time (4V/S for Room, Chamber and Hall; Cathedral's is set to 24 m, Plate's to 3.4 m). Each line
  loses, per pass, what its length takes at the RT60s below and above a first-order split at
  2 kHz, so the decay is exact for any length. Four lines are modulated ±0.3 ms at 0.3-0.9 Hz
  against ringing. Left and right take orthogonal sign patterns of the lines (decorrelated).
- **Controls.** **Decay** scales both RT60s (25-300 %). **Size** scales the delays (50-200 %,
  gliding over 150 ms; the RT60 stays). **Damping** moves the treble RT60 by 2^((50 − d)/30) from
  the space's own (at most 1.2 × the RT60). **Pre-delay** (0-200 ms) delays both parts.
  **Early** sets the reflections' level. **Low Cut** and **High Cut** are Butterworth filters on
  the wet signal only.
- **Switching.** Every space has its own convolver and network. Changing Space fades the input
  over to the new one in 10 ms; the old one rings out and then stops (its RT60 × 1.3). Reverb 0
  stops them all the same way, so the reverb costs nothing when off.
- **Level.** Each space is normalised to one energy for an impulse (weighted by a one-pole
  low-pass at 800 Hz, about a piano's spectrum), shared by the early part and the tail by the
  table's ratio. Then each was trimmed on renders of a staccato chord across the keyboard to
  within 0.1 dB of the old room's level at the same setting (`trimDb`; `kWet` sets Hall's), so
  Reverb means about what it meant before. `tools/space.py` reports each space's level against
  Hall's: re-trim from it after changing a space.
- Measured on that chord by `tools/space.py` (500-1000 Hz, T20): Room 0.64 s, Chamber 1.11 s, Hall 1.94 s, Cathedral
  4.44 s, Plate 1.89 s (somewhat under the design: the dry notes are still sounding into it).
  Hall at Decay 50 % / 200 %: 0.97 / 3.99 s; Damping 0 / 100 % moves its 4-8 kHz RT60 from 2.31
  to 0.72 s; Size 50-200 % leaves the RT60 within 3 %.
- **Cost.** About 2.6 % of a core for one space (native), against 2.8 % for the old room's 1.6 s
  convolver; two while one rings out after a change.

## Creative additions

Not part of the measured piano. Each is off by default, and off leaves the output bit-identical to the
piano without it. Touch Point, Listening Point and the partial arpeggiator are per-note effects on the
partials; the kit's arpeggiator and sequencer and the modulation matrix come from synthkit.

### Touch Point

Not part of the measured piano: with **Press** at 0 (the default) the output is bit-identical to
the piano without it. A finger resting on the strings, as a player reaches into a grand to sound
harmonics or mute a note (`touch.*`, `PianoVoice::touchBlock`).

**The physics.** A finger at the fraction y of the string, w of its length wide, takes energy
from partial n where that partial moves under it: sin²(nπs) averaged over the finger,

    share(n) = ½ (1 − cos(2πny) · sinc(nw))          sinc(x) = sin(πx) / (πx)

(`touchShare`). A partial with a node under a narrow finger is hardly touched and rings on; one
with an antinode there takes all of the finger's damping. At y = ½ the even partials have their
node there, and the note becomes its octave harmonic; at ⅓ every third partial is left (an
octave and a fifth up), at ¼ every fourth. A wider finger spans the upper partials' nodes and
antinodes alike, so they all take half: with a fingertip (1 %) a harmonic's own upper partials
fade a little sooner (the 6th at 1.8 dB/s more at Press 600), and at 15-30 % it is a strip of
felt or the flat of a hand, a mute.

**In the engine.** Each partial's components fade faster by Press × share(n) dB/s: one more
term where the poles are set (`updatePoles`), looked up by the partial number each component
carries (`pnum`). All of a partial's components (its modes, their onset twins, the soft pedal's
copies) take the same extra decay, so the partial keeps its shape and simply fades faster; its
modes are never scaled one against another. Sustain doesn't scale it: it is the finger's, not
the string's. The table is worked out again only when a setting moves.

| Control | ID | |
|---|---|---|
| Press | `touch.press` | how fast the finger stops what moves under it, 0-2000 dB/s. 100-300: the note melts into its harmonic over half a second; 500 and up: a ping, then the harmonic |
| Point | `touch.point` | where it rests, 2-50 % of the string |
| Width | `touch.width` | how much of the string it covers, 0-30 % |
| Snap | `touch.snap` | On (the default): Point goes to the nearest 1/k of the string (k = round(1 / Point), 2-50), so it steps through the harmonics. Off: exactly where Point says |
| Dry | `touch.dry` | 0-100 %, default 0: how much of the finger's damping reaches the key's ring in the body (below) |

Press, Point and Width are modulation destinations, read per voice each control block like the
strings' decay settings, so a note can be touched after it is struck (a Shape, the wheel or
aftertouch on Press: *Late Touch*) and each note can have its own harmonic (Random or Key on
Point: *Chance Harmonics*). **What the finger takes doesn't come back**: it stops the string's
partials themselves, so a finger sliding along a ringing string leaves less and less, as on a
real one. (The Partial Arp is the opposite: it scales what is heard and leaves the vibration.)

Measured (`tools/measure/touch.py`: C2-C6 at velocity 100, against the same note untouched, 0.4-0.9 s in):

| | partials with a node under the finger | the others | distance from untouched |
|---|---|---|---|
| Press 600, Point 50 % (1/2), Width 1 % | −0.1…−1.1 dB | −21 dB or more | 25-50 % |
| Press 600, Point 33.3 % (1/3), Width 1 % | −0.2…−1.1 dB | −31 dB or more | 38-54 % |
| the mute: Press 1500, Point 8 %, Width 20 %, Snap off | | 40 dB down in 0.3-1.3 s (untouched: 1.4-3.2 s) | 36-79 % |

Cost: nothing when off. On, a note is cheaper than untouched, since the stopped partials are
dropped (36 pedalled notes over 8 s rendered in 1.4 s with the finger at ½ and 1.2 s with an LFO
moving it, against 2.0 s untouched).

What it doesn't do:
- **The body's ring and the strike aren't touched.** The knock is the hammer's and the body's,
  and the ring is measured from notes left to sound. After a mute it is what remains: 35-43 dB
  under the strike a second in, and the slow end of the mute's 0.3-1.3 s above (with Body at
  −40 dB: 0.2-0.5 s). A muted string would feed the body less than a sounding one, by an amount
  these recordings can't give. **Dry** (`touch.dry`, default 0 %) is the choice of sound: the
  key's ring fades faster by Press × ½ × Dry (a wide finger's share), in `Piano::touchBody`, and
  stays stopped until the key is struck again. It isn't physics (the finger doesn't reach the
  body or the other strings). At 100 % the mute above is 40 dB down in 0.2-0.5 s (0.3-1.3 s
  without); on a harmonic it changes 1-4 % by the distance. *Felt Mute* uses it.
- **The sympathetic strings aren't touched** (the finger is on the keys played). Once a touched
  note's voice has ended, its string in the bank is free again while the key or the pedal is
  down, and can ring along with other notes.
- **The strike is the same** with the finger down. On a real string the finger also changes what
  the hammer can set going in the first place (a little, for a light touch).
- A finger doesn't move a partial's pitch here, as a heavy one does on a real string.

Presets: *Octave Harmonics*, *Felt Mute*, *Late Touch*, *Chance Harmonics*. Tests:
`touch-point`, `mod-touch`.

### Listening Point

Not part of the measured piano: with **Depth** at 0 (the default) the output is bit-identical to
the piano without it. Where along the string the sound is taken, as a pickup on an electric
instrument takes it (`listen.*`, `PianoVoice::listenBlock`).

**The physics.** At the fraction y of its length the string's partial n moves by sin(nπy):
nothing at the partial's nodes, most at its antinodes, and the other way up past each node. A
pickup w of the string wide averages that to

    heard(n) = sin(nπy) · sinc(nw)

Near the end of the string the low partials hardly move, and the sound is thin and bright; at
the middle every second partial is silent. It is Strike Point's comb again, on the way out
instead of on the way in. The piano's own sound comes from the bridge, where the measured levels
already are what they are: every partial at 1.

**In the engine.** Each partial's gain to the mics is c · ((1 − Depth) + Depth · heard(n)), signed,
so a partial passes smoothly through silence and turns over as the point crosses its node. It
is applied where the Partial Arp's gains are (`pnGain`, ramped over each control block), and
multiplies with them. c keeps the note's loudness: the note's energy over its first half second
(each component's power × how long it lasts, summed per partial as the strike adds them,
`listenPow`) stays what it was, by no more than 12 dB.

Unlike Touch Point it scales what is heard and never the vibration, so **nothing is lost when
the point moves**: Depth, Point and Width are modulation destinations, read per voice each
control block.

| Control | ID | |
|---|---|---|
| Depth | `listen.depth` | 0-100 %: the piano's own sound to the listening point alone |
| Point | `listen.point` | 2-50 % of the string |
| Width | `listen.width` | 0-20 %: wider quietens the high partials |

Measured (`tools/measure/listen.py`: C2-C6 at velocity 100, Depth 100 %, against Depth 0):

| | |
|---|---|
| partials 2-6 against the 1st, away from nodes | within 1.3 dB of sin(nπy) (mean 0.2 dB) |
| level over the first half second | −4.0…+1.1 dB (the low end where the 12 dB limit is reached: Point 4 % in the treble) |
| distance, Point 50 % / 25 % / 12 % / 4 % | 12-30 / 5-10 / 7-20 / 14-34 % |
| moving (*Wandering Ear*: the point between about 3 and 31 % at 0.25 Hz, C2-C5) | 27-136 % from the plain note window by window (0.25 s, levels matched); partials 1-6 swing 14-16 dB |

**A still point is subtle in the middle of its range** (5-20 % at 12-25 %: a notch takes one
partial per node, Strike Depth's lesson); the ends are plainer, and the sound is in the
movement. Cost: the Partial Arp's (the same path): 16-30 % on 36 pedalled notes, where the arp
measured 18-32 % on the same machine; a moving point costs two sines and two cosines a block more.

What it doesn't do:
- **The strike, the body's ring and the sympathetic strings are heard as before**: they aren't
  this string's vibration. At Point 2-6 %, where the partials are thinned most, the strike
  stands out more.
- **Loudness is kept from the strike's balance of partials**, not followed through the note:
  late in a note, when only the low partials are left, a point near the end is quieter than the
  plain note (as a pickup there would be).
- A magnetic pickup's own distortion (an electric piano's bark) isn't modelled.

Presets: *Wandering Ear*, *Opening Ear*, *Bridge Pickup*. Tests: `listening-point`, `mod-listen`.

### The partial arpeggiator

Not part of the measured piano: with **Arp Pattern** Off (the default) the output is
bit-identical to the piano without it. Turned on, each note's partials take their turn, a
melody inside the note (`PianoVoice::arpBlock`): by default dug out (a moving notch), or brought
forward with a positive Boost.

- **Which partials.** Those whose harmonic number lands, as a pitch class against the note,
  within ±35 cents of a degree of the chosen scale (`inScale`): Major Pentatonic is 1, 2, 3, 4,
  5, 6, 8, 9, 10, 12, 16, 18, 20, 24, 27…; Minor Pentatonic takes the 7th harmonic (31 cents
  flat) as its seventh; also Major Triad, every harmonic, odd harmonics. Only between Lowest
  and Highest, and only partials the voice is playing (a high key's top partials are absent or
  above Nyquist). The pitches are the strings' own, so stiffness sharpens the upper ones.
- **Grouping.** Single features one partial per step (as first built: a boosted partial
  stands out as a sine, resonant and electronic). Octaves (the default) makes each step a
  pitch class, named by its odd harmonic and walked in scale order (C D E G over C, from
  harmonics 3-16), and moves all its partials in range together: C is 4, 8 and 16, G is 3, 6
  and 12. **Width** spreads each featured partial to its neighbours within ±Width octaves,
  weighted cos² of the distance; a neighbour outside the pattern goes from its own level
  (not Rest) towards Boost. Single with Width 0 renders exactly as the first version did.
- **Timing.** Steps run from the strike, at Rate (Hz) or synced to the tempo at Division. Step
  k's partial rises and falls as sin²(π x / W) over W = 1 + Overlap steps: at 100 % one
  partial is rising while the last falls, and the two sum to a steady level.
- **Level.** A featured partial goes from Rest to Boost (dB against its natural level); the
  pattern's other partials sit at Rest; partials outside it are untouched. Boost defaults to
  −20 dB, a moving notch, which the owner found more natural than boosting (the *Partial
  Notch* preset is the first version's settings with it: Single, Up & Down, Rest −6 dB, Sustain
  200 %). *Harmonic Arp* boosts gently instead: Octaves, Width ¼ octave, +8 dB, Rest 0.
- **How.** Each component keeps its partial number (`pnum`). Per control block, the gain each
  partial should have at the block's end is computed, and each component's output to the mics
  ramps to it from the last block's gain. Only the output is scaled, not the oscillator's state,
  so a partial's natural decay carries on underneath and it comes back exactly to its own
  level. Each voice has its own random stream for Random, so the beats and noise don't change.
  It costs about 7 % more CPU when on, nothing when off.

### The kit's arpeggiator and sequencer

synthkit's arpeggiator and step sequencer (`features.arp`, API.md §4b), off by default
(`arp.on`), so the piano is unchanged until it's turned on. They run after the synth's
`processEvents`, so the keys, pedal, body ring and sympathetic bank there follow the keys
actually played; the piano handles the arpeggiator's own notes in three places:

- **Voices.** Played keys keep one voice per key (a restrike in place). The arpeggiator's notes
  take a voice of their own, so a Crossfade or a gate over 100 % can sound two notes of one key
  at once. `NoteOn` doesn't say which notes are the kit's in `allocateVoice`, so
  `processEvents` counts the keys played in the host block (`playedPending`; none in Arp mode,
  where the kit keeps the keys) and any other note is the arpeggiator's.
- **Dampers.** An arp note lifts its key's damper as it starts (`arpStarted`: the body ring is
  undamped) and holds it up each control block until released (`arpUp`). A key that no arp note
  holds up any more gets its damper back in `processGlobal` (`arpDampers`) unless it's held or
  the pedal is down. This doesn't rely on `release()`: the kit also ends notes by stealing them
  and at the end of a phrase. The arp notes themselves ignore the pedal (the kit's rule); the
  body ring follows it. Keys above E6 have no dampers (Top Dampers), so a sequencer's lanes up
  there ring on.
- **Note envelope.** The piano's default for `arp.envMode` is Off (`kitDefault`): a note ends
  with its damper when the gate ends. Multiply and Replace cut the piano's ring at the
  envelope's end; Crossfade fades between notes over the strike.

`arp.*` were the Partial Arp's IDs until patchVersion 2; `migratePatch` renames them to
`parp.*`, and `tests/migrate-v1.json` checks that an old patch renders as it did.

### Modulation

synthkit's mod matrix (`features.modSlots`: 16 routes), four standard LFOs
(`features.standardLfos`) and four Shapes (`features.shapes`: drawn, tempo-locked curves, API.md
§6a), API.md §6. With no routes every value is the parameter's own, so the
piano is byte for byte as before (`cmp`). Which parameters are destinations follows where the
engine reads them:

| Read | Destinations | What a route does |
|---|---|---|
| at the strike (`PianoVoice::strike`) | `tone.bright`, `tone.attack`, `tone.hammer`, `tone.hardness`, `tone.strikepoint`, `tone.strikedepth`, `tone.body`, `string.restrike`, `hammer.edge`, `hammer.weight`, `hammer.core`, `hammer.material`, `hammer.wear`, `hammer.uneven` | sets each note's tone as it's struck (per-voice sources: velocity, key, random, a Per Voice LFO); a note that's ringing keeps its tone |
| each control block, per voice | `string.sustain`, `string.unison`, `string.damper`, `string.overtonedecay`; `touch.press`, `touch.point`, `touch.width`; `listen.depth`, `listen.point`, `listen.width`; `parp.rate`, `parp.overlap`, `parp.boost`, `parp.others`, `parp.width` | moves ringing notes: `updatePoles` runs on any change, so a moving route recomputes every component's pole each block (about 10 % slower with 36 notes ringing under the pedal) |
| each control block, globally (`processGlobal`) | `string.resonance`, `space.room`, `space.width`, `space.decay`, `space.size`, `space.damping`, `space.highcut` | global modulation only: per-voice sources count as 0. The sympathetic bank reads Sustain, Dampers and Overtone Decay globally too (not Unison: the bank has no beating), so a per-voice route to those moves the struck strings but not the free ones |
| kit, with the arpeggiator | `arp.phraseAttack`, `arp.phraseDecay`, `arp.phraseSustain`, `arp.phraseRelease` (synthkit #26) and the kit's own arp destinations (`arp.gate`, `arp.swing`, `arp.evolve`, `arp.pattern`, `arp.xfade`, `arp.keyLevel`, `arp.seqLevel`) | the phrase envelope (each sequencer lane's too) follows global modulation once per host block; a moved Sustain is reached at the Decay rate. Per-voice sources count as 0 |
| kit | `sk.pitch`, `sk.level` | vibrato and tremolo, through `ctx.pitchHz()` and after the voice. The string bank's concert pitch is worked out from both pitch and Hz, so vibrato doesn't retune the free strings. The body's ring and the bank live in the synth, so `sk.level` doesn't reach them |

Not destinations: Stiffness and Stretch (the voices and the sympathetic bank must agree on the
strings' tuning), the velocity controls (`play.*`: `processEvents` maps velocity for the body
ring with global modulation, the voice with its own, and they must agree), Pre-delay (whole-sample
jumps click), the choices, Low Cut and Key & Pedal.

LFOs and Shapes are destinations too (`lfoN.rate`, `.phase`, `.depth`; `shapeN.rate`, `.offset`,
`.depth`; synthkit #27): a Shape can speed up an LFO, velocity can set a Per Voice LFO's depth.
An LFO driven by a Shape (or by a later LFO) follows it a block (32 samples) behind, per note
for per-note ones (synthkit #28). A Global LFO is one wave shared by all notes, so per-note
sources (velocity, key, random, a Note-triggered Shape) can set its Depth, each note its own,
but not its Rate or Phase; a global Shape's Rate, Offset and Depth follow shared sources only.

Sources: a Shape is per voice when triggered by Note (so it can give each strike its own curve
on a strike-time destination) and global otherwise (First Note, Bar, Beat, Free, Manual), which
is what the global destinations above follow. Shapes, LFOs and the matrix run in the kit; the
piano reads only the modulated values (`ctx.get`).

Seeding: the kit's Drift and S&H LFO shapes draw from a random stream that depends on how many
LFOs and shapes the synth has. Going from three LFOs to four moved *Tape Wow*'s drift to a
different (equally random) path; nothing else changed. Changing `standardLfos` or `shapes` again
would do the same.

The page puts all of this in the **Synthesis** tab with the Partial Arp, Touch Point, Listening
Point, the hammer's surface and the kit's arpeggiator: one wide accordion (`ui/layout.json`),
every panel folded but the matrix. The pattern panel's
fold toggle needed a kit fix (synthkit #26: it rewrote its own title).

## Multis

`features.multi` (synthkit, API.md §5b): up to eight parts, each a whole engine of this piano
with its own patch, voices, free strings and body, chosen by zones (key, velocity, channel). What
makes the piano right in one (Voices, dampers and the rest: a note's level; Space: the shared Room):

- **A note's level** (a zone's gain and fades, an echo's decay) reaches what the synth plays for
  the note: a −40 dB zone is 40 dB quieter in every window (test `zone-quiet`).
- **One room.** With the multi's Room on, each part plays into it and its own Space is off.
- **One pedal.** Every part is a whole piano with its own pedal: the thump and the lift's ring
  would sound once per part. **Pedal** (`tone.pedal`, Tone; dB on top of Key & Pedal, off at its
  bottom, default 0 dB: bit-identical) sets the pedal's own sound alone, so a part can keep its
  keys' noise (a split) and drop the pedal's. The factory multis turn it off on every part but
  the first; a layered part (playing the same keys as another) also has Key & Pedal and
  Resonance at the bottom, so its keys' noise and the strings' halo aren't doubled.
- **Factory multis** (`multis/`): *Prepared Below* (Grand from C4 up, *Prepared Sonata* below),
  *Felt Layer* (Grand everywhere, *Felt Mute* layered from velocity 1 to 90, fading out over the
  top 40), *Octave Bass* (Grand everywhere, *Octave Down*, the grand an octave lower at −4 dB,
  below C4, fading in over 4 keys). All three in the Room (Hall, −4 dB). Speed, native, the demo
  passage: a single voice 8.2× realtime; *Prepared Below* 6.4×, *Felt Layer* 6.6×, *Octave Bass*
  4.7×. (Those were measured before the explicit SIMD of `src/Simd.h`, which made a single voice
  about 1.9× faster natively.) The browser's Release build (what the Pages preview plays) plays a
  single voice's demo at about 14× and the pedalled glissando at about 4.4×; an earlier figure of
  1.2× came from a build without optimisation. Layers were judged for the plugin on that figure:
  worth trying again in the browser. (The kit's browser benchmark can't play a multi yet.)
- **Counter** (`sk.counter`, the kit's, API.md §4): *Counter Voice* (Above, −4 dB), *Counter Bass*
  (Below, transposed −12, −2 dB) and *Counter Melody* (Melody, transposed +12, −2 dB), each a
  second Grand over the whole keyboard, the two panned 20 % apart from the centre, in C major. The
  second voice strikes other keys than the first, so its keys' noise and its strings' halo aren't
  doubles and stay on; only its Pedal is off. Native speed (their tests, 48 kHz): 29-35× realtime.
- **Linked controls** (`links` in `synth.json`, API.md §5b): Strike Point, Sustain and Unison by
  default, and 23 more to add. Left out on purpose: Piano and other choices of kind; Key & Pedal,
  Pedal and Resonance, which layered voices turn down for themselves; Soft Pedal (CC67 reaches
  every voice already). A link sets the parameter, so a linked multi renders byte for byte as one
  with the same values in its patches. The list's order is permanent: each is a host parameter
  (`mix.link.<id>`); add only at its end.
- **Start-up**: the kit prepares a part when a layout first uses it. What parts can share they do: the
  reverb's spaces (Space, above), the noise bands, the unpacked strikes and, in the browser, the
  components' pool (Memory and size, below).

## Memory and size

None of this changes a sample: the renders are byte-identical with and without it.

- **The voices' components** live in a pool (`ComponentPool`), lent out in blocks of 64 × a power of two. A voice
  may need 2 048 (`kCapacity`), and the kit makes 256 voices a part and eight parts, so room for the most in each was
  250 MB. A block doubles as a strike fills it and halves in place as partials die away. The pool holds
  131 072 (7.7 MB); measured: single notes and chords under 3 000, a pedalled glissando over the whole keyboard
  9 300, random dense pedalled playing 9 000-12 000, all 88 keys struck at once at velocity 127, once or eight times over
  in a second, 23 000-40 000. Should it ever fill, a voice the kit has ended gives up what it kept; failing that,
  the partials with no room are left out, as they were past `kCapacity`. The browser's parts share one pool (one
  thread); natively each synth has its own.
- **The recorded strikes** are packed without loss (`tools/strike_code.py`, `src/StrikeCode.h`): each sample is
  predicted from the eight before it and only the miss is stored, as FLAC does. 9.6 MB of samples take 3.7. They
  are unpacked once per process, in `prepare`. The other tables gain too little (0.6 MB in all) to be worth it.
- **The reverb tails' energy**, which sets each space's level, is kept for 44.1 and 48 kHz (`kTailEnergy`,
  `src/Reverb.h`) rather than measured at every start. It is used only while the space's own numbers match; after
  changing one, build with `-DREVERB_MEASURE` and paste what it prints.
- **The browser's engine**, 48 kHz: 64 MB of WebAssembly memory for one part, about 6 MB more for each further part when it's first
  used (all eight took 346 MB at once before the pool and the kit's parts on demand), a 12.1 MB module (17.7 before; 9.5
  against 13.5 gzipped), a 16.6 MB page (23.7). A piano is 1.0-1.3 MB of the
  module and about 2.5 MB of memory; a microphone position about 1 MB.

## What isn't modelled (yet)

Limits of the model. How far each leaves the renders from the recordings, and the other gaps
measured against them, are in docs/TESTING.md, Known gaps in the numbers.

- **The damper's own fall** (its rate after landing): not in the Salamander's recordings
  (Dampers, above); a judgment within the measured grands'. The pianos with release recordings
  have their own.
- **Release velocity.** (The soft pedal is modelled, not measured: above.)
- **Strings coupling each other** beyond the bank's one-way drive. The bank's output doesn't feed
  back into the voices, and the pedal doesn't lengthen a note's own aftersound as a real one does
  (Sympathetic resonance).
- **The body ring follows one decay per band**, and is band noise rather than the strings it
  mostly is (What the ring is).
- **The strike's finer changes with velocity** (one response per key, shaped by a shelf and two
  gains), and **between the measured keys** (the nearer key's response).
- **The room.** The recordings are close-miked (the Iowa piano's hold a studio's reverberation,
  which isn't played); the Space reverb is generated (image sources and a feedback network), not
  measured from a hall.
- **The treble's partials** mostly keep the older description: above C6 the modal fit seldom
  beats it on these noisy envelopes.
- **Borrowed parts on the other pianos**: the Salamander's pedal noises and simulated hammer
  surface on all four, and its key release and dampers on the Iowa Steinway (Other pianos).

## Parameters

Every parameter, by the ID a patch stores, with the section that explains it.

| Parameter | ID | What it changes |
|---|---|---|
| Velocity Map | `play.velmap` | Smooth / As Recorded (Velocity, above) |
| Touch, Dynamics, Tone Range, Soft Attack | `play.touch`, `play.dynamics`, `play.tone`, `play.softattack` | velocity → level, tone, swell |
| Soft Pedal | `play.softpedal` | una corda (CC 67): softer felt, then one string of each two or three left out (The soft pedal, above) |
| Piano | `tone.piano` | which measured piano plays: Yamaha C5 (Salamander), Steinway B (Iowa), Kawai grand (VCSL), Knight upright (VCSL), Steinway B 1890s (VCSL), Steinway D (bitKlavier) (Other pianos, above) |
| Mic Position, Second Mic, Mic Blend | `mic.position`, `mic.second`, `mic.blend` | where the Steinway D is heard from, and a mix of two positions (Microphone positions, above) |
| Brightness | `tone.bright` | partial tilt, dB per octave of partial number |
| Attack | `tone.attack` | swell time τ |
| Hammer | `tone.hammer` | the strike's level (recorded from A2 up, band noise below) |
| Hardness | `tone.hardness` | the hammer's felt: its spectral corner, ±3 octaves (Hardness, above) |
| Strike Point | `tone.strikepoint` | where the hammer meets the string: each key's own strike point × setting / 12 % (12 %: as recorded) |
| Strike Depth | `tone.strikedepth` | how far Strike Point goes: 0 % what the recordings support; higher, an ideal string's comb and every change multiplied (3× at 100 %) |
| Edge, Weight, Core, Morph, Material | `hammer.*` | the hammer's surface: from felt to a surface that doesn't give, the hammer's mass, a hard core under thin felt; Morph on, Material sets the three (The hammer's surface, above) |
| Wear, Uneven | `hammer.wear`, `hammer.uneven` | felt packed hard where the piano is played most; every key its own hammer |
| Body | `tone.body` | body ring level |
| Key & Pedal | `tone.mech` | mechanical noises, and the pedal's lift ring |
| Pedal | `tone.pedal` | the sustain pedal's own sound alone (its thump and lift ring), on top of Key & Pedal; off at its bottom (Multis, below) |
| Unison | `string.unison` | beat offsets and cluster spreads |
| Stretch | `string.stretch` | stretch tuning, 0 = equal temperament |
| Stiffness | `string.stiffness` | the strings' inharmonicity, % of measured (0: harmonic) |
| Overtone Decay | `string.overtonedecay` | upper partials' decay against the fundamental's (The strings, above) |
| Sustain | `string.sustain` | all string decays (voices and bank) |
| Dampers | `string.damper` | damper speed |
| Restrike | `string.restrike` | a key struck while it rings: 0 % hands the old vibration over (the default), 100 % adds the new strike to it, less what the felt takes |
| Top Dampers | `string.topdampers` | None above E6 / All keys |
| Resonance | `string.resonance` | sympathetic drive |
| Width, Reverb, Space… | `space.*` | stereo width (`space.width`); the reverb: `space.room` (Reverb), `space.type`, `.decay`, `.size`, `.damping`, `.predelay`, `.early`, `.lowcut`, `.highcut` (Space, above) |
| Touch Point | `touch.*` | a finger on the strings: harmonics and mutes (Touch Point, above); Press 0 by default |
| Listening Point | `listen.*` | where along the string the sound is taken (Listening Point, above); Depth 0 by default |
| Key Map Depth | `keys.depth` | scales every key map's departure (Key maps, above); the maps themselves are custom state (`keys`), not parameters |
| Partial Arp | `parp.*` | the partial arpeggiator (The partial arpeggiator, above); Off by default. `arp.*` until patchVersion 2 |
| Arpeggiator / Sequencer | `arp.*` | synthkit's (API.md §4b); Off by default (The kit's arpeggiator and sequencer, above) |

## Appendix A: Glossary

- **Partial.** One frequency component of a string's sound, numbered n from the fundamental. Its
  frequency is near n·f0 but stretched by stiffness (inharmonicity B).
- **Mode.** A decaying sinusoid with its own frequency offset and decay rate. A partial is a few modes:
  the unison's strings and their polarisations (The partials, Modes).
- **Component.** One complex one-pole resonator that a voice runs. A mode is one component; so are a
  partial's older-description parts (prompt, burst, aftersound), its beating partners, its swell twin and
  the soft pedal's copies.
- **Layer (velocity layer).** One of the engine's 16 tone layers per key: the Salamander's 16 recorded
  velocities; a piano recorded at fewer has its own spread over the 16 (Other pianos). Layers are
  counted from 1 in prose (layer 13 is the one velocity 100 plays) and from 0 in the code.
- **AB pair.** The recordings' two microphones. Every level, phase and noise band is kept per mic.
- **Envelope, heterodyne.** A partial's level over time, read by shifting it down to 0 Hz and averaging
  with a triangular window.
- **Prompt sound, aftersound.** A partial's fast first decay while the unison's strings move together,
  then its slower decay as they drift apart.
- **Unison.** The two or three strings a key's hammer strikes together.
- **Cluster.** In the treble, a partial that is several components tens of Hz apart.
- **Swell (τ).** How a partial rises at the strike, as 1 − e^{−t/τ}.
- **Strike.** What the recordings hold between the partials in the first 0.3 s: the hammer's knock, the
  action and the soundboard's response.
- **Body ring.** The diffuse sound of the soundboard, case and room after a strike.
- **Free strings, sympathetic bank.** The strings whose dampers are up ring in sympathy with what is
  playing; the bank is the engine's model of them.
- **Perceptual distance.** The project's measure, in %, of how far a render is from its recording
  (`tools/measure/perceptual.py`, docs/TESTING.md). Lower is closer.
- **Calibration by resynthesis.** Rendering the model, comparing with the recordings and correcting the
  stored measurement.
- **Bit-identical (`cmp`).** A control at its default produces exactly the same samples as the build
  without it, checked by comparing renders.

## Appendix B: Design history

Earlier versions and ideas that were tried and dropped, moved out of the sections above so those
describe only what the engine does now.

### The body's ring: calibrating level and decay by resynthesis

Tried and dropped: calibrating the body ring's level and decay over its first second the same way. One line can't follow it, and the long tail high notes need came out 17–27 dB too weak at 2–3 s.

### Overtone Decay: a physical loss law

A physical loss law was tried first: string losses as b1 + b3 f² (air and internal friction), fitted per key to the partials' decays. It doesn't hold on these recordings (each partial's decay mixes a fast and a slow mode of the unison; the fit's error is 50-90 %, and b3's sign changes from key to key), so Overtone Decay scales the measured decays instead of moving a fitted law.

### Space: the 1.6 s noise room it replaced

The Space reverb replaced a 1.6 s generated noise room (one convolver, a 0.32 s amplitude decay, so an RT60 of 2.2 s, low-passed towards 600 Hz as it faded).

### Strike Depth: the first Strike Point (PR #11)

*Before this* (PR #11) every key was taken to strike at 12 %, with notches 30 dB deep, and a partial could rise 12 dB. Its comb missed the bass strings' own above about the 12th partial, and from A2 up it undid notches that aren't there: partials 8, 16, 17 and 25 came up as single ringing overtones (up to 29 dB clear of their neighbours on F#4, 10-17 dB from A2 to C4), like a comb filter.
