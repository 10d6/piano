# How the piano is tested

The piano is judged against **the recordings it was measured from**, against
**what a piano must do** (every note sounds, every note stops), and against
**the owner's ears**, through each PR's preview. This page covers the methods,
the tools, what healthy looks like today, and what to run after which kind of
change. `docs/MODEL.md` explains what is being tested.

## Principles

- **Compare with the recordings, not with intuition.** Almost every
  improvement started as a number that disagreed with the Salamander
  recordings. Problems the owner heard (a hi-hat attack, bell-like high notes,
  hiss, a missing echo, a noisy burst on a few keys) were each found and fixed
  by measuring until the number showed them.
- **Render notes the way they were recorded.** Comparisons render one note
  dry (Room 0) with the **As Recorded** velocity map, so a recorded layer's
  middle velocity plays that layer, and align it to the attack as the
  recordings are aligned (`tools/measure/common.py`). Levels undo the engine's
  −10 dB headroom.
- **Per microphone, averaged over ~0.2 s.** A single mono snapshot is thrown
  off by beating and by the phase between the AB pair's mics.
- **Separate the data from the engine.** When a note is wrong, first check
  whether the *stored* curve already disagrees with the recording (a data
  problem) or the *model* disagrees with the stored curve (an engine problem).
  That's what `tools/measure/partials.py` shows. Several bugs showed only as
  "everything else is too loud": check the fundamental first.
- **Measure the recording and the model on the same quantity** before changing
  anything the owner reports: it tells the sample's character from an engine
  fault (MODEL.md, When the owner hears something wrong).
- **Look where the error is, not only at totals.** A band's total level can
  be right while its energy is in the wrong place: flat noise between the
  partials (hiss) where the piano has it at the partials. `between.py`
  measures between the partials for that reason.
- **Aggregate before deciding.** Single notes mislead. Decisions about the
  model were made on aggregates over many keys and layers: `between.py` covers
  13 keys × 3 layers.
- **Check every velocity, not a sample of them.** PR #8's first version was
  calibrated on three layers, and the 13th, which velocity 100 (the computer
  keys) plays, had 10–25 dB too much noise on a few keys.
- **Measure the old build too.** Keep the previous binary and run the same
  measurement on both. A change is kept only if the aggregate improves, and any
  measure that got worse is reported.
- **Listen.** Before a PR, render what changed. For the treble work, a file
  plays recording | old | new for a few keys.

## The perceptual distance: hearing without listeners

The octave-band measures say where energy is wrong, in dB, but not how much of it a listener
would notice. `tools/measure/perceptual.py` does that from a simple model of the ear, and is the
first number to look at after a change to the sound:

1. Mains hum (50 Hz and harmonics, to 2 kHz) is notched out of both signals.
2. A gammatone filterbank, one band per ERB (the ear's frequency resolution), 40 Hz-16 kHz.
3. Each band's power over 8 ms, every 2 ms: beating and the attack stay; waveform phase and the
   fine structure of noise go.
4. Specific loudness per band (Zwicker's form), above the threshold of hearing, at a playback
   level where a full-scale sine is 100 dB SPL.
5. The difference per band and frame, less 5 % of the louder (about 1 dB, the ear's level
   discrimination).

The distance in a window is the audible difference summed over the recording's loudness there,
in %: the attack (0-80 ms), the early sound (80-500 ms) and the sustain (0.5-3 s). The score is
their mean. Signed versions in low (< 500 Hz), mid (0.5-4 kHz) and high (> 4 kHz) bands say
which way it's wrong. The yardstick is the distance from a recording to the recording one layer
up: the smallest step the recordings take, about 5 %.

Checks of the measure itself:
- **On test signals:** the same partials in other phases 0.3 %; +1 dB 1 %, +3 dB 14 %, +6 dB
  37 %; another draw of the same noise 0.9 % against 5.8 % with the noise missing.
- **Against the history** (`validate_perceptual.py`): every problem the owner heard and a
  commit fixed is a labelled pair. On the keys and part of the note concerned, the build after
  the fix must be nearer the recordings. 7 of 8 are: the hiss (−62 %), the buzzy attack
  (−19 %), the noise at velocity 100 (−16 %), the noisy A1-A2 strikes (−12 %), the 8-16 kHz
  hiss (−6 %), the bell-like high notes (−4 %, weakly: the body's ring is quiet next to the
  partials, so a loudness measure gives it little weight; judge body and noise changes with
  `between.py` too). The eighth, PR #4's "hole" in the treble fundamental, shows as the hole
  closing (sustain mid −17 % → −5 %) while the early sound became 8 % too loud, a wash overall.
- **Against a listener** (`tools/listen/`): a blind test of 10 notes, the recording hidden
  among main, three older builds and an anchor. Rank correlation of rating and distance −0.59
  (−0.43 over the builds alone); of the pairs of builds in one trial, the distance ordered 85 %
  as the listener did (71 % leaving out the hiss build). The listener told the recording from
  the model least well in the low bass, which they rarely hear alone; there the distance is
  the better guide.
- **The recorded strike's test** (PR #10: 12 notes from A2 up, a chord and an arpeggio; main,
  the branch, the recording hidden, an anchor): mean ratings recording 94.9, branch 93.9, main
  88.1, anchor 21.3; rank correlation −0.78 (−0.58 over the builds alone); of the 7 trials where
  the listener rated the builds differently, the distance ordered 6 as they did. The clear
  differences were where main's hiss could be heard: C5 at layers 8 and 13 (95 against 73 and
  68) and the arpeggio (98 against 71), which the distance also put furthest apart. The one
  pair it ordered otherwise was C3 at layer 13 (86 against 96; distance 3.4 against 3.8 %).
  The listener found the test hard: elsewhere the two builds and the recording sounded alike.

So the distance is what to work against while a change is in progress, and listening is for
pull requests: `tools/listen/make_test.py` builds the page (the recording hidden among the
builds given, plus an anchor), `tools/listen/analyze.py` compares the answers with the
distance. Draw most trials from the middle and upper range, where a listener's ear is surest,
and keep the bass from getting further from its recordings on the distance alone.

## Techniques worth knowing

- **Hearing one part alone by subtraction.** Renders are deterministic, so
  rendering twice with only one level changed (Resonance 0 and −40 dB, say) and
  subtracting leaves that part alone, scaled by 1 − 10^(−40/20). Turn down
  anything that shares its noise bank: the body ring shares the mechanical
  noises' bank, and band amplitudes add as √(p₁ + p₂), so the difference isn't
  linear. `mechanics.py` uses this for the release noise and the sympathetic
  ring.
- **Attribution by elimination.** To find what makes an unwanted sound,
  render with each source turned down in turn (Hammer, Body, Key & Pedal,
  Resonance at −40 dB) and see which one removes it.
- **Long spectra for low bands.** A 1024-point frame can't tell 31 Hz from
  70 Hz, and the recordings' 50 Hz hum sits right there. Band levels for
  anything below ~250 Hz come from one long spectrum, with the hum's bins
  (±1 Hz around 50·k) left out.
- **Between the partials.** Leave out each partial (and each cluster
  component) ±max(4 frequency bins, 4 % of f0, 6 Hz) and scale the remaining
  energy up to the whole band. This only works where the gaps are wide next to
  the window's resolution: for a 40 ms window, about D5 up; for 0.1 s, about
  G#3 up. Lower down it measures the partials' own spill.
- **Calibration by resynthesis.** Where an analysis can't be made exact,
  render the model and correct it towards the recording on the same measure
  the error shows on. `calibrate_noise.py` does this for the band-noise strike (below A2).
  Calibrate only what the measure can see. Calibrating A2 on a window too short
  for its partials raised its noise to match their spill, and fast repeats lost
  their attack.
- **Random stress.** Hand-written cases miss the orderings that break things;
  `stress.py` plays hundreds of random fast passages. It found a body ring left
  undamped when a release reached a voice before its strike.
- **Block sizes.** The kit renders every scenario at host blocks of 512, 1, 37
  and 4096 samples and requires the same result. This is how it was found that
  events in `processEvents` count samples from the host block's start, while
  `processGlobal` runs per 32-sample control block.
- **Temporary instrumentation.** For a puzzle (which string still rings?),
  add a `fprintf` to a scratch copy of the engine, render once, and restore.
  Never commit it: the checks fail on I/O on the audio thread.

## The tools

### Render checks (CI, every PR)

`./build/piano_render --check . --out build/renders` runs:

- **The kit's generic checks:** every preset loads, survives a save/load,
  renders at 44.1, 48 and 96 kHz and goes silent after all-notes-off. The
  output matches across block sizes. 25 random patches stay finite,
  allocation-free and end in silence. Any allocation, lock or NaN on the audio
  thread fails.
- **The scenarios in `tests/`:**

| Scenario | What it guards |
|---|---|
| `chord.json` | a chord sounds within 20 ms, is still above −48 dB at 1.4 s, silent 2.1 s after release, limiter under 1 dB |
| `pedal.json` | a pedalled phrase still rings at 3.5 s and has stopped 2.8 s after the pedal lifts |
| `restrike.json` | restrikes of a sounding key, silent at the end |
| `restrike-keep.json` | Restrike 100 % under the pedal: loud then soft on three keys, then ten fast uneven repeats on two (each above −45 dB in its first 20 ms: a strike that cancelled), silent after the pedal lifts |
| `fast-repeats.json` | 20 fast strikes, each above −45 dB in its first 20 ms (a strike that didn't sound) |
| `undamped-treble.json` | a key above E6 rings on after release (no damper) |
| `glissando-pedal.json` | the heaviest load: rings at 4.9 s, stops after the pedal |
| `soft-pedal.json` | a phrase with the soft pedal down (CC 67), then a chord with it up |
| `half-pedal.json` | a chord let go under a half pedal (CC64 at 64) fades more slowly than with the pedal up (above −52 dB 0.1 s after), and the body's ring and free strings follow (under −70 dB by 1.3 s) |
| `echo-restrike.json` | Restrike 100 % with an echo 24 dB down on a ringing C3: the ringing note keeps its level through the echo (above −40 dB just after it; the kit's level for the echo once took it down 14 dB) |
| `zone-quiet.json` | a multi with one zone at −40 dB: the chord 40 dB under its usual level held, just after release and 0.3 s on (the body's ring and the release noise take a note's level) |
| `counter-voice.json`, `counter-bass.json`, `counter-melody.json` | the three counter multis: a tune in C major (a bass line for Counter Melody), sounds within 50 ms, silent at the end, limiter under 1 dB |
| `scale-bayati.json`, `scale-19.json` | the kit's scales: Bayati on D with the pedal, and 19 equal steps over the keyboard: sounds at once, silent after release |
| `multi-linked.json` | a split of *Init* and *Felt Mute* with Strike Point 40 %, Sustain 30 % and Unison 250 % linked, the second voice's Unison unlinked: byte for byte the render with those values written in the patches |
| `prepared-measured.json` | *Measured Preparation* (bolts to 190 %, wedges, free strings, Sustain maps): a run over 22 of its keys from D2 to D#7, then five held under the pedal: sounds within 20 ms, limiter under 1 dB |
| `sostenuto.json` | a key caught by the sostenuto (CC 66) rings on through a staccato chord after its key comes up (above −55 dB at 2.5 s), and stops once it lifts (under −75 dB at 3.6 s) |
| `pedal-noise.json` | the pedal's thump and the strings' ring when it goes down; silence after it comes up |
| `demo.json` | a musical passage: sounds, limiter under 3 dB |
| `partial-arp.json` | the *Harmonic Arp* settings over a held chord: sounds within 20 ms, still above −48 dB at 4.2 s, silent at 6.8 s, limiter under 1 dB |
| `touch-point.json` | Touch Point at 1/2 (Press 600 dB/s): four notes from C2 to E4 ring on as their octave harmonics (above −50 dB at 2.8 s), silent 1.6 s after release |
| `mod-touch.json` | *Late Touch* (Shape 1 on Note → Touch Press, Point 1/3): a chord rings, then melts into its third partials; a later note does the same on its own clock; silent after release |
| `listening-point.json` | Listening Point at 4 % of the string (Depth 100 %, Width 1 %): notes from C2 to E4 and a restrike, still above −50 dB at 2.8 s, silent 1.6 s after release |
| `mod-listen.json` | *Wandering Ear* (a Per Voice LFO on the listening point): a pedalled phrase, still sounding at 4 s, silent after the pedal lifts |
| `migrate-v1.json` | the same as a patchVersion 1 patch (the Partial Arp's old `arp.*` IDs): migrates and renders byte for byte as `partial-arp.json` did before the rename |
| `kit-arp.json` | the kit's arpeggiator, Up/Down over two octaves on a held triad: plays through the hold, silent by 5 s |
| `kit-seq.json` | the sequencer with Crossfade (two voices on one key) on two keys entered at different times: silent by 6 s |
| `kit-arp-pedal.json` | the arpeggiator with the pedal down: keys let go stay in the chord until the pedal lifts, then silence |
| `mod-wow.json` | *Tape Wow* (a Drift LFO and a fast sine on `sk.pitch`): a chord still sounding at 3.5 s, silent after |
| `mod-tremolo.json` | *Tremolo Ballad* (a synced triangle on `sk.level`): a 6 Hz, ~6.5 dB ripple at 120 bpm |
| `strike-depth.json` | *Hollow Strike* (Strike Point 50 %, Strike Depth 100 %): an arpeggio from C2 to C6 and a chord |
| `hammer-surface.json` | *Tack Piano* (Edge 100 %): an arpeggio from C2 to C6 and a chord |
| `hammer-wear.json` | *Worn Hammers* (Wear 80 %, Uneven 70 %): every key from C3 to C5 in turn, then a chord |
| `mod-surface.json` | *Shifting Hammers* (Morph on; random and velocity on Material): a fast phrase |
| `mod-strike.json` | *Living Hammer* (random and key on Hardness and Strike Point, velocity on Overtone Decay): a fast phrase |
| `mod-strings.json` | *Breathing Strings* (LFOs on Unison, Reverb and Brightness): a pedalled-length chord in the Cathedral |
| `mod-parp.json` | *Notch Sweep* (a Per Voice LFO on the Partial Arp's Width, another on Boost, velocity on Rate) |
| `mod-shape.json` | *Beat Pump* (Shape 1 on Beat, a dip and recovery, on `sk.level`): a chord pumping at 2 Hz (120 bpm), ~10 dB deep. The curve starts and ends at full level: a curve that jumps at its restart clicks, and its click lands in a different block in the browser (the comparison failed at −20 dB) |
| `mod-lfo-rate.json` | a tremolo (LFO 1 on `sk.level`) whose rate a 4-bar Shape ramps up (`shape1` → `lfo1.rate`, synthkit #27): 3.4 Hz at 0.5-2 s, 7.7 Hz at 2.5-4 s, 17 Hz at 4.5-6 s. Before #27 such a route did nothing |
| `mod-lfo-depth.json` | the owner's report: Shape 1 (Note, the default curve falling over a bar) → LFO 1 Depth −100 %, LFO 1 (Global) → Pitch Offset 2 %. The vibrato fades in: 61, 81, 91, 96 cents p-p in successive half seconds from 0.25 s (before synthkit #28: 99, 97, 95, 96, the same as no route; with a Per Voice LFO too) |
| `key-maps.json` | *Neglected Upright* (every key map): a phrase, above −48 dB at 4.3 s, silent at 6.6 s, limiter under 1 dB |
| `key-maps-extreme.json` | every map at its extreme, Key Map Depth 200 %: loud chords across the keyboard and soft single notes, silent at 3.6 s (keys above E6 kept out: they have no dampers) |
| `prepared.json` | *Prepared Sonata* (bolts and mutes): a phrase, above −48 dB at 3.2 s, silent at 5.6 s, limiter under 1 dB |
| `prepared-gongs.json` | *Bolted Gongs* (a bolt on every key from C2 to C6): a staccato run, limiter under 1 dB |
| `mic-model-yamaha.json`, `-iowa`, `-kawai`, `-1890s`, `-blend` | the same phrase on the other grands at modelled positions, and the Yamaha's Lip with House at 50 % |
| `mic-harp.json`, `mic-stage.json`, `mic-house.json`, `mic-blend.json` | the Steinway D's phrase from its other microphone positions, and Harp with House at 50 % |
| `iowa.json`, `kawai.json`, `knight.json`, `steinway-vcsl.json`, `steinway-d.json` | the other pianos (`tone.piano` 1-5, Restrike 50 %): a pedalled phrase and single notes down to A0, sounds within 20 ms, holds its level at 1-5.2 s, limiter under 3 dB, silent 0.4 s before the end (8 s; the Knight 16 s and the 1890s Steinway 12 s, for their weak dampers) |
| `mod-phrase.json` | *Tidal Arp* (Shape 1 Free over 4 bars on `arp.phraseSustain`, LFO 4 on Hardness): a latched arpeggio swelling ~10 dB and back over 8.7 s, silent after all-notes-off |

CI also compares every PR's renders with its base branch's, byte for byte (below: Renders stay
identical), and builds the browser page and runs `synthkit/web/test/browser-test.cjs`
in Chromium. It boots on desktop and phone sizes with no console errors, plays
from the computer keyboard and a MIDI keyboard, and renders through the
worklet. CI then compares the browser's render of `tests/chord.json` with the
native one: the worst 100 ms must be under −40 dB (it's about −71, with the default Hall
reverb in it). Finally
it builds and checks the plugins (pluginval, auval).

### Measurements against the recordings (`tools/measure/`)

`python3 -I tools/measure/run_all.py --sal ../salamander` runs all of these in
about 1.5 minutes and prints the summaries; `tools/measure/README.md` describes
each. Run it after any change to the sound.

| Measure | Today | Healthy |
|---|---|---|
| `perceptual.py`: perceptual distance, 30 keys × 4 layers | median 8.5 %, mean 11.9 % (11.8 before a recording shorter than 3 s was compared over its own length only: C8 at layer 4), attack 8.6 (main before the recorded strike: 9.8 / 15.0 / 12.8; before the modes: 24.4 / 26.5); bass 8.7, middle 4.9, treble 22.3 % (main: 8.7 / 6.9 / 29.2, split at C3 and C6); no note more than 0.3 points further from its recording than on main | median well under ~15 %; yardstick 5.4 % |
| `compare.py`: octave bands over time, median \|error\| | 0.2–3.0 dB (all), 0.2–2.1 dB (first 0.5 s) | 2–5 dB |
| `levels.py`: overall level by time | −0.8 … −0.0 dB | within ~3 dB |
| `groups.py`: partials 1-2 / 3-6 / 7-12 / 13-24 at 0.05 / 0.4 / 1.4 s | within ~1 dB, except 13-24 at 0.4 s (−5 dB) | within ~3 dB |
| `ring.py`: body ring between partials | +0…+7 dB to 1.5 s; −5…−13 dB at 2–3 s | within ~5 dB to 1.5 s |
| `balance.py`: sustain spectrum vs fundamental | 5.1 dB mean \|diff\| | ~5–7 dB |
| `fluctuation.py`: beating, L/R independence | 4.1 dB vs 3.6; correlation 0.55 vs 0.36 | ~3.6 dB; low correlation |
| `decay_by_velocity.py`: stored curves vs recordings | within ~2 dB | within ~2–4 dB |
| `attack.py`: attack bands at 5–500 ms | medians −6…+0 dB (62 Hz −1.1, was −4.1); worst +20 dB (62 Hz, soft C4), +8 dB at 8 kHz (was +18) | no band far above |
| `velocity.py`: even steps; soft→loud changes | even; loudness changes within ~1 dB; the attack brightens from soft to loud within ~4-10 dB of the recordings at 2–8 kHz (A6 still ~10-15 dB short at 2-4 kHz) | match within a few dB |
| `between.py`: between the partials, mean \|diff\| | 1.7 / 2.2 / 2.7 / 6.5 dB at 0–40 ms / –150 ms / –400 ms / –1 s (before the recorded strike: 4.6 / 3.8 / 3.1 / 6.9) | ≤ ~5 dB to 0.4 s |
| `mechanics.py`: pedal, release noise | pedal 1.0 dB, release 1.5 dB | ~1–3 dB |
| `notes.py`: repeats, orderings, release, lifetime, consistency | every strike sounds at its level (steady within ~1.5 dB); the rise into it is 0.8-8.8 dB at 8/s, and at 14/s −2.2 (A0), −0.8 (A1), 0.1-0.3 (A2, C4), 4.9 dB (C5): since the dampers land 22-33 ms after key-up there (measured on grands), a key let go 28 ms before its next strike still rings into it (before: 4.6-12.2 and −0.5-7.9); the same strike repeated varies by 0.0-0.1 dB in its first 40 ms from A2 up | every strike at its level; the rise at 14/s small or below 0 in the bass (the damper hasn't landed) |
| `freestrings.py`: the undamped strings above E6 ringing along (layer 12) | 29 dB weak (quartiles 24-35; layer 4: 34) | not a target yet (MODEL.md, Sympathetic resonance) |
| `pedal.py` (needs instrument-research beside this repo): the aftersound with the pedal down against up, by register | 1.08 / 0.99 / 0.97 / 1.09 against VCSL's 0.99 / 0.98 / 1.41 / 1.62 | the middle and treble short: open (MODEL.md) |
| `dampers.py`: after key-up against `harm*` at the sfz's mix, from where the residual starts | median by register −3.1…+2.1 dB at 0.1-0.6 s on (was 10-58 dB under it by +0.3 s, then gone) | within ~3 dB |
| `unacorda.py` (needs a `-DUNA_FELT=0.f` build and piano-model's render): the soft pedal's unison part against piano-model | three strings within 1.1 dB at every window to 7.5 s, two strings within 1.8 dB but 3-5 s (−2.6 dB, where piano-model beats) | within ~2 dB |
| `restrike_felt.py` (piano-model only): the share of a ringing string kept by a new strike | medians −1.2…+0.3 dB on partials 1-6; the felt's take 0.0-0.6 dB (`kRestrikeFeltDb` 0.6) | — |
| `prepared.py` (needs instrument-research beside this repo): *Measured Preparation* against Werner's 43 prepared notes, through the research's own analysis | class as recorded 35 of 43 (32 without the contact gains); lowest strong component within 2 % on 23; t20 against unprepared within ×2 on 38 (median ×1.04; by register 0.29 / 0.48 / 1.59 / 2.02 against 0.29 / 0.32 / 1.71 / 2.19); the pedal's late level +2.4 dB (+6.7 recorded). `--fits`: the research's fits, one object a key, 62 cents RMS median (37 for its own model) | class and t20 as recorded on most notes; the pedal short, as for a bare note |

#### The other pianos

Every measurement runs on another piano's recordings given to `--sal` (`tools/piano_source.py`
knows the set; the renders then play that piano and take back its level offset; the scripts' fixed
keys move to the piano's nearest measured ones, and `perceptual.py` measures its own keys and takes
the floor it adds under the model from the quietest stretches of its soft takes, since VCSL's end in
digital silence and the Iowa piano's top notes ring through their last seconds). For the Steinway B
(Iowa), `--sal ../instrument-research/audio/iowa_mis/piano`; a piano with fewer layers answers for
each engine layer with its nearest measured one (MODEL.md, How a piano with fewer layers is
stored). `mechanics.py` and `dampers.py` measure the Salamander's release, pedal and `harm*`
recordings (the Iowa piano borrows them); `dampers.py` measures the Kawai, the Knight and the VCSL
Steinway against their own release recordings. Today:

| Measure | Steinway B (Iowa) | Note |
|---|---|---|
| `perceptual.py`: 30 keys × pp, mf, ff (engine layers 4, 10, 15) | median 11.5 %, mean 16.1 %, attack 13.9, early 8.1, sustain 12.6; bass 11.2, middle 8.6, C6 up 20.7 %; pp 14.1, mf 11.0, ff 9.6 (before the soft layers' ring followed their partials band by band, PR #56's review: 11.8 / 16.3, bass 12.0; before calibrating the noise and attack and recording the strike: 13.2 / 23.3; before the top keys' tuning repair, PR #56: C6 up 22.8, C8 ff 33.9 now 20.9) | the yardstick is meaningless here: its layers are 122 % apart |
| `sweep.py`: how far a note falls under a softer strike's level, velocity 20-125, 88 keys | none over 1.5 dB (5 keys, up to 4.3 dB, before the modes were morphed between layers: MODEL.md, How a piano with fewer layers is stored) | the Salamander: none |
| worst notes | pp D♯7-C8 50-100 %, pp F♯7 / A7 sustain 100 %+ (a note little above the room's noise), C8 at every layer 34-53 %, D♯6 pp 27 % | the top octave as on the Salamander (C6 up 22 %), its pp worse |
| `compare.py` | 0.5–2.4 dB (all), 0.4–2.6 dB (first 0.5 s) | |
| `levels.py` | −0.3 / −0.3 / −0.6 / −1.3 / −8.1 dB at 0.1 / 0.5 / 1 / 2 / 4 s | at 4 s the recordings' room and noise |
| `groups.py` | within ~1.3 dB to 0.4 s; 13-24 −4.4 dB at 1.4 s | |
| `ring.py` | −28…+2 dB at 0.3-0.6 s (the top band: the soft layers' ring follows their partials there); 11-41 dB weak at 1-1.5 s, 36-65 dB at 2-3 s | the room's reverberation in the recordings: not played (MODEL.md) |
| `balance.py` | 21.4 dB mean \|diff\| (19.1 before the soft rings followed their partials) | bands away from the partials hold the room and its noise (~−63 dBFS), which the model leaves empty |
| `fluctuation.py` | 3.2 dB against 3.4; L/R correlation 0.29 against 0.33 | |
| `decay_by_velocity.py` | within 1 dB | |
| `attack.py` | medians −0.7…+1.1 dB, 8 kHz −16 dB (the recordings' 44.1 kHz stops at 22 kHz; the strike's top), worst +22 dB at 62 Hz | |
| `velocity.py` | even steps (C3 and C7 have a 0.5-dB wobble near velocity 80) | |
| `between.py` | 3.7 / 5.3 / 9.4 / 22.5 dB at 0–40 ms / –150 ms / –400 ms / –1 s | from 0.15 s the room again |
| `freestrings.py` | 50.8 dB weak (Salamander 29) | not a target (as on the Salamander) |
| loudness against the Salamander, rendered at velocity 40-127 (`perceptual.loudness`, median of 30 keys) | within 0.5 dB-equivalent at every velocity; A0-B2 2.1-3.3 quieter, C5-B6 0.6-1.5 louder | the median within ~1 dB; the bass is the piano's (MODEL.md, The Steinway B) |
| peaks: `tests/iowa.json`'s velocity-120 chord | limiter 2.5 dB (the Salamander's pedalled glissando 1.0) | its notes' crest factors follow the recordings |
| `stress.py` with `tone.piano=1`, balanced and overlap, and with `string.restrike=100` | 0 of 300 passages ringing | |
| `bench-web.cjs` with `tone.piano=1`, pedalled glissando | 4.3× realtime (the Salamander's 4.2× on the same machine) | |

The Kawai grand (VCSL), `--sal "<VCSL>/Chordophones/Zithers/Grand Piano, Kawai"` (engine layers 4, 8,
12, 15 are its v1-v4):

| Measure | Kawai grand (VCSL) | Note |
|---|---|---|
| `perceptual.py`: 30 keys × v1-v4 | median 18.0 %, mean 26.2 %, attack 14.4, early 12.8, sustain 24.9; bass 13.1, middle 14.4, C6 up 32.2 %; v1 25.1, v2 20.6, v3 16.2, v4 14.9 (before the soft layers' ring followed their partials band by band, PR #56's review: 19.2 / 27.0, bass 15.1, v2 21.5, v3 17.4; before calibrating and recording the strike: 21.1 / 35.0) | layers 104 % apart (yardstick) |
| `sweep.py`: how far a note falls under a softer strike's level, velocity 20-125, 88 keys | none over 1.5 dB (35 keys, up to 14.4 dB, before the modes were morphed between layers: MODEL.md, How a piano with fewer layers is stored) | the Salamander: none |
| worst notes | E5-C8 at v1-v2 40-230 % (short, near-silent takes: the sustain's percentages are of almost nothing); C4, E4, A♯4 20-40 % (sustain 20-60 %: beats) | its layers are separate takes: MODEL.md, The Kawai grand |
| `compare.py` | 0.4–8.8 dB (A4 at v3 8.8; the rest ≤ 3.7) | |
| `levels.py` | +0.4 / +0.0 / −0.3 / −0.5 / −2.7 dB at 0.1 / 0.5 / 1 / 2 / 4 s | |
| `groups.py` | within ~2.5 dB but n7-12 at 1.4 s (−5.8) | |
| `ring.py` | −2…+6 dB at 0.3-0.6 s; 2-36 dB weak at 1-1.5 s, 22-52 dB at 2-3 s | |
| `balance.py` | 16.0 dB mean \|diff\| | the recordings' noise in empty bands, as on the Iowa piano |
| `fluctuation.py` | 4.1 dB against 5.0; L/R correlation 0.84 against 0.46 | the per-layer description's beats are less independent between the mics than the modes' |
| `decay_by_velocity.py` | within 2.2 dB to 0.75 s; −2 to −5 dB at 1.5-2.5 s | |
| `attack.py` | medians −1.0…+1.0 dB; worst +27 dB at 62 Hz | |
| `between.py` | 3.5 / 3.4 dB at 0–40 ms / –150 ms | |
| `freestrings.py` | 38.4 dB weak | not a target |
| `dampers.py`: each of its 79 release takes, rendered at its velocity, held 1.5 s and let go | partials 1-6 against key-up at 0.05 / 0.1 / 0.2 / 0.3 s, median by register: A0-B2 +0.9 / −1.3 / −3.0 / +2.0, C3-B4 −0.9 / −1.7 / +3.7 / +5.9, C5-D♯6 −0.2 / +0.4 / +5.6 / +1.2 dB (borrowing the Salamander's: up to +10.6 / +15.5 / +12.8 at 0.3 s); by layer, v3-v4 within ~4 dB but a loud A0-B2 (−6 / −11 at 0.2 / 0.3 s), v2 +10…+14 from 0.2 s; key-and-damper noise within 3 dB per band 62 Hz-4 kHz and register (borrowed: −12…+6) | the bass's landing and fall follow the strike (MODEL.md, Dampers); the soft takes' residual is weaker than the model's |
| loudness against the Salamander, rendered (median of 30 keys) | +0.6 / −0.5 / −1.3 / −6.7 dB-equivalent at velocity 127 / 100 / 70 / 40 | its dynamics are the widest (~34 dB v1-v4) |
| `stress.py` with `tone.piano=2` (balanced, overlap, `string.restrike=100`) | 0 of 300 passages ringing | |
| `bench-web.cjs` with `tone.piano=2`, pedalled glissando | 4.3× realtime (the Salamander's 3.7-4.5× on the same machine) | |

The Knight upright (VCSL), `--sal "<VCSL>/Chordophones/Zithers/Upright Piano, Knight"` (engine layers 4
and 15 are its v1 and v2):

| Measure | Knight upright (VCSL) | Note |
|---|---|---|
| `perceptual.py`: 30 keys × v1-v2 | median 9.8 %, mean 12.3 %, attack 10.4, early 7.5, sustain 10.8; bass 8.9, middle 8.0, C6 up 17.3 %; v1 11.6, v2 8.0 | layers 56 % apart (yardstick) |
| `sweep.py`: how far a note falls under a softer strike's level, velocity 20-125, 88 keys | none over 1.5 dB (6 keys, up to 5.3 dB, before the modes were morphed between layers: MODEL.md, How a piano with fewer layers is stored) | the Salamander: none |
| worst notes | G7-C8 at v1 34-40 %, at v2 25-31 % | the top keys' few partials |
| `compare.py` | 0.5–5.7 dB (median \|err\| per note) | |
| `levels.py` | +0.2 / −0.2 / −0.1 / −0.2 / −3.9 dB at 0.1 / 0.5 / 1 / 2 / 4 s | |
| `groups.py` | within ~2 dB | |
| `ring.py` | −1…+3 dB at 0.3-0.6 s; +1 to −16 dB at 1-1.5 s, 10-42 dB weak at 2-3 s | |
| `balance.py` | 13.3 dB mean \|diff\| | the recordings' noise in empty bands |
| `fluctuation.py` | 3.8 dB against 4.1; L/R correlation 0.83 against 0.69 | |
| `decay_by_velocity.py` | within 0.8 dB to 2.5 s | |
| `attack.py` | medians −3.3…0 dB; worst +10 dB at 62 Hz | |
| `between.py` | 1.8 / 2.3 / 3.9 / 5.7 dB at 0–40 ms / –150 ms / –400 ms / –1 s | |
| `freestrings.py` | 64.0 dB weak | its weak dampers let the recordings' other strings ring along (MODEL.md, The Knight upright) |
| `dampers.py`: its 45 release takes (velocity unrecorded: halfway between the layers'), held 1.5 s and let go | partials 1-6 against key-up at 0.05 / 0.1 / 0.2 / 0.3 s, median by register: A0-B2 −0.5 / −1.5 / −3.9 / −2.2, C3-B4 −0.3 / −0.7 / −6.0 / −2.3, C5-D♯6 −1.6 / +1.3 / +4.7 / −5.8 dB; key-and-damper noise within ~4 dB per band (62 Hz up to +6) | weak dampers: a released bass note rings on for seconds |
| loudness against the Salamander, rendered (median of 30 keys) | −0.8 / +0.1 / +3.3 / +7.4 dB-equivalent at velocity 127 / 100 / 70 / 40 | its two layers are 6-8 dB apart: the narrowest dynamics |
| `stress.py` with `tone.piano=3` (balanced, overlap) | 0 of 300 passages ringing 12 s after release (`--tail 12`); at the usual 3 s most still ring | the weak dampers, as recorded |
| `bench-web.cjs` with `tone.piano=3`, pedalled glissando | 4.4× realtime (the Salamander's 4.5× on the same machine) | |

The Steinway B 1890s (VCSL), `--sal "<VCSL>/Chordophones/Zithers/Grand Piano, Steinway B"` (engine
layers 4, 10, 15 are its v2-v4, their levels restored: MODEL.md, The Steinway B 1890s):

| Measure | Steinway B 1890s (VCSL) | Note |
|---|---|---|
| `perceptual.py`: 30 keys × v2-v4 | median 11.4 %, mean 14.5 %, attack 10.7, early 8.5, sustain 14.3; bass 9.6, middle 9.1, C6 up 23.1 %; v2 13.5, v3 10.9, v4 10.9 | layers 78 % apart (yardstick) |
| `sweep.py`: how far a note falls under a softer strike's level, velocity 20-125, 88 keys | none over 1.5 dB (14 keys, up to 6.5 dB, before the modes were morphed between layers: MODEL.md, How a piano with fewer layers is stored) | the Salamander: none |
| worst notes | A♭7 at v2 71 %, D7 43 %, F♯7 37 %, C7 35 % | the top keys' few partials at the soft layer |
| the swell after the strike (partials 2-8, rise after their dip within 0.6 s, median at v3 / v4) | recordings: F♯4 0.9 / 0.7 dB, G♯4 7.1 / 4.4, A♯4 5.4 / 3.1; model: F♯4 4.0 / 1.3, G4 1.0 / 0.5, G♯4 6.5 / 4.9 (with G♯4 measured instead of F♯4: F♯4 8.3 / 3.8, G4 6.6 / 4.4) | the recordings' own beating unisons from G♯4 up (MODEL.md, The Steinway B 1890s) |
| `compare.py` | 0.4–15.6 dB (C4 at v2 15.6; the rest lower) | |
| `levels.py` | −0.5 / −0.1 / −0.1 / −0.1 / −2.4 dB at 0.1 / 0.5 / 1 / 2 / 4 s | |
| `groups.py` | within ~2 dB | |
| `ring.py` | −9…+3 dB at 0.3-0.6 s; +3 to −19 dB at 1-1.5 s, 9-39 dB weak at 2-3 s | |
| `balance.py` | 14.8 dB mean \|diff\| | the recordings' noise in empty bands |
| `fluctuation.py` | 3.3 dB against 4.3; L/R correlation 0.68 against 0.35 | |
| `decay_by_velocity.py` | within 1.4 dB to 2.5 s | |
| `attack.py` | medians −0.2…+0.5 dB but 8 kHz −9.5; worst +17 dB at 250 Hz | |
| `between.py` | 2.4 / 3.7 / 8.6 / 13.1 dB at 0–40 ms / –150 ms / –400 ms / –1 s | mostly the 8-16 kHz band (−8 to −36 dB from 40 ms), likely the recordings' hiss |
| `freestrings.py` | 52.3 dB weak | not a target |
| `dampers.py`: its 99 release takes (v2-v4), held 1.5 s and let go | partials 1-6 against key-up at 0.05 / 0.1 / 0.2 / 0.3 s within ~5 dB by register and layer; key-and-damper noise within ~2 dB per band, the treble's top two +6 / +8 | the bass rings on for a few seconds after key-up, as recorded |
| loudness against the Salamander, rendered (median of 30 keys) | +0.5 / +0.1 / +1.1 / +1.2 dB-equivalent at velocity 127 / 100 / 70 / 40 | the restored layer offsets |
| `stress.py` with `tone.piano=4` (balanced, overlap) | 0 of 300 passages ringing 8 s after release (`--tail 8`; at 3 s about a fifth still ring) | |
| `bench-web.cjs` with `tone.piano=4`, pedalled glissando | 4.3× realtime (the Salamander's 4.4× on the same machine) | |

The Steinway D (bitKlavier), `--sal <the bitKlavier Grand's LipCardioid package>` (all 16 layers its own):

| Measure | Steinway D (bitKlavier) | Note |
|---|---|---|
| `perceptual.py`: 30 keys × layers 4, 8, 13, 16 | median 8.5 %, mean 12.3 %, attack 9.3, early 6.3, sustain 9.6; bass 8.6, middle 5.5, C6 up 23.4 %; by layer 9.0 / 7.5 / 7.1 / 10.2 | nearer than its next layer up (yardstick 10.0 %) |
| worst notes | C8 30-47 %, A7 34-42 % at layers 4-8, D♯7 37-41 %, C7 34 % at layer 4 | the top keys' few partials, as on every piano |
| `sweep.py`: every velocity from 20 to 125 (steps of 3), how far a note falls under a softer one's level (first 0.3 s) | none of the 30 measured keys over 1.5 dB (before `partialEarly` and the guards: 6, C6 8.6 dB, D♯7 6.4); of the 58 between, C♯6 2.1 dB from velocity 107 up | the Salamander: none of 88 |
| `compare.py` | 0.2–5.3 dB (A5 at layer 16 5.3, 2.0 in the first 0.5 s; the rest ≤ 2.7) | |
| `levels.py` | −0.1 / 0.0 / 0.0 / 0.0 / 0.0 dB at 0.1 / 0.5 / 1 / 2 / 4 s | |
| `groups.py` | within 0.5 dB to 0.4 s; n7-24 −2 at 1.4 s | |
| `ring.py` | +1…+3 dB at 0.3-0.6 s; −9…+8 at 1-1.5 s, 24-51 dB weak at 2-3 s | |
| `balance.py` | 9.8 dB mean \|diff\| | |
| `fluctuation.py` | 3.9 dB against 3.7; L/R correlation 0.45 against 0.37 | |
| `decay_by_velocity.py` | within 0.9 dB, but layers 14 and 16 −2.5 / −1.8 dB at 2.5 / 1.5 s | |
| `attack.py` | medians −1.1…−0.1 dB but 8 kHz −5.4; worst +22 dB at 62 Hz | |
| `between.py` | 2.7 / 2.6 / 2.0 / 5.0 dB at 0–40 ms / –150 ms / –400 ms / –1 s | |
| `freestrings.py` | 30.3 dB weak (Salamander 29) | not a target |
| loudness against the Salamander, rendered (median of 30 keys) | −0.1 / +0.7 / −0.5 / −2.3 dB-equivalent at velocity 127 / 100 / 70 / 40; C7 up −3.6 / −5.7 at 70 / 40 | |
| `stress.py` with `tone.piano=5` (300 balanced, 200 overlap, 200 with `string.restrike=100`) | 0 passages ringing | |
| `bench-web.cjs` with `tone.piano=5`, pedalled glissando | 3.0× realtime (the Salamander 3.5×, main's page 3.0×, on the same, noisy machine) | |

The Steinway D's other microphone positions, `--sal <the bitKlavier Grand's package>` (each against its own recordings):

| Measure | Harp (`HarpOmni`) | Stage Lid (`StageLidORTF`) | House (`HouseORTF`) |
|---|---|---|---|
| `perceptual.py` median (yardstick) | 9.3 % (10.1) | 11.0 % (10.4) | 11.5 % (9.8) |
| … bass / middle / C6 up | 8.6 / 6.8 / 26.7 | 9.5 / 8.1 / 31.7 | 9.2 / 8.5 / 34.9 |
| … layers 4 / 8 / 13 / 16 | 9.3 / 8.8 / 7.7 / 11.5 | 11.4 / 9.2 / 8.6 / 12.1 | 13.0 / 10.8 / 9.2 / 13.2 |
| `sweep.py --params mic.position=N`, 88 keys over 1.5 dB | C♯6 1.8 dB | C♯6 2.2 dB | A4 2.4, A♯4 1.5 dB (at 125) |
| `levels.py` at 0.1 / 0.5 / 1 / 2 / 4 s | −0.1 / 0.0 / 0.0 / 0.0 / −0.6 | −0.5 / −0.1 / 0.0 / −0.1 / +0.2 | −0.8 / −0.1 / +0.2 / +0.5 / −0.4 |
| `fluctuation.py`, model (recording) | 3.6 dB (4.0) | 3.9 (4.4) | 3.0 (4.2) |
| … L/R correlation | 0.62 (0.58) | 0.48 (0.37) | 0.75 (0.40) |
| `between.py` at the four windows | 2.6 / 3.0 / 2.9 / 7.0 dB | 2.7 / 3.3 / 4.2 / 9.2 | 2.6 / 3.2 / 4.6 / 9.5 |

Blends, `sweep.py` at `mic.blend=50`: Lip with House 1 key (C♯6, 1.8 dB); Harp with House none; Harp with Stage Lid
4 (F6 5.7 dB, F♯6 2.6, C♯6, G6). `stress.py`: 0 of 450 passages ringing (a 50 % blend; House and a 40 % blend with
Restrike 100 %). `bench-web.cjs`, pedalled glissando: 2.7× realtime for the lip, 2.3× House, 2.7× a 50 % blend, on the
same machine.

Also:

- `partials.py --key K --layer L`: one note, partial by partial, recording |
  model | stored curve.
- `holdout.py --keys 45,60`: rebuild without some measured keys and compare
  them interpolated. Today A2 and C4 left out land at 3.3–5.0 dB median band
  error (main before the modes: 3.4–4.7), against 0.1–0.8 dB when measured.
  With `--perceptual`, six keys left out at once (F#1 … F#6, each then 6
  semitones from its neighbours, twice the real gap) are 26.3 % from their
  recordings, the same as main before the modes (26.3 %), against 5.5 % when
  measured (main: 18 %). With the recorded strike (left-out keys take the nearer
  key's response): 25.1 % mean, attack 19.5 (26.0 / 21.0 before it, measured on the same
  machine), measured 7.6 % (9.2). **The modes made the 30 measured keys much nearer
  their recordings, and left the keys between where they were. That is not a gap to work on
  (`neighbour.py`, next): it is the strings' own variety.** What a key holds of its
  own (where the hammer strikes against its partials, how its unison beats) its
  neighbours can't predict, and the per-partial levels of a key differ from its
  neighbours' by 5-10 dB here and there. A strike-position comb (partial levels
  ∝ |sin(π n x0)|) explains 16-59 % of that variation in the low bass (A0-F#2, x0
  11.65-12.30 %, each key its own: `tools/analyze_point.py`) and under 10 % from A2 up, where
  the notches are shallow. An earlier fit put 35-60 % up to C4 with one x0 ≈ 1/8.3; it wasn't
  kept, and with the recordings at hand it should be rechecked. The bass keys' x0 differ by up to
  0.5 points, so blending their combs by partial number misplaces the notches between them
  (not worth fixing for the distance's sake, given `neighbour.py`). Blending partly by frequency rather than partial number
  (`BY_FREQUENCY` in Synth.cpp) was inconclusive (25.6 % against 26.3 %
  perceptually, a little worse in octave bands at A2) and is off.
- `neighbour.py`: the yardstick for that. Each left-out key's measured neighbours (the ones it
  is interpolated from), their *recordings* played at its pitch, against its own recording:
  **24.6 %** for the nearer neighbour and 27.0 % for either, where the interpolated model is at
  **25.1 %** (key by key: F#1 20-22 against the model's 21-24, F#2 17-20 / 18-22, F#3 22-29 /
  24-29, F#4 24-27 / 22-24, F#5 25-30 / 24-27, F#6 28-38 / 31-39). So a left-out key is already
  as near its recording as a real string a minor third away is: the 25 % is how much one string
  differs from the next, not a fault of the interpolation, and better interpolation has nothing
  left to find in the neighbours. (Held out, the gap is 6 semitones; the 58 real ones are 1 or 2
  from a measured key and have no recording to be wrong against.) What would show a fault is
  unevenness along the keyboard, not this distance.
- `../diagnose.py`: attack rise time, attack brightness, noise between the
  partials, partial pitch (within ~2 cents).
- `strikepoint.py`: Strike Point swept per key, against the default (no recordings needed). The
  partials follow each key's comb within 0.1-2.5 dB rms; from A2 up no partial ends more than
  4-10 dB clear of its neighbours (PR #11's: 5-29 dB from A2 to F#4), in the bass 3-14 dB
  (3-18; F#2 at 10 % shows 19 in both), where most of what is left is a partial between two new
  notches. Those are for Strike Point 6-20 % at Strike
  Depth 0. `--depth D` sweeps Strike Depth, where standing clear is the point. Its size is judged
  by the perceptual distance from the realistic hammer (MODEL.md: 14-81 % at 100 % from C2 to C5;
  the first version, deeper notches only, was 1-7 % and the owner could hardly hear it).
- `surfaces.py`: which properties of a hammer's surface could be heard, before any is built
  (no recordings needed; about 4 minutes). `tools/hammer_sim.py` gives each change's effect on
  the hammer's force; it is applied to a render's partials and strike and judged by the
  perceptual distance, levels matched. At velocity 100 (layer 13), C2-C5: a rigid surface 16-31 %,
  felt ten times stiffer 11-25 %, half the hammer's mass 9-17 %, a hard core under thin felt
  14-26 %, the exponent alone 4-10 %, width and loss 0-1 %; the engine's Hardness +100 % is 1-3 %
  there (MODEL.md, The hammer, simulated). `python3 -I tools/hammer_sim.py check` checks the
  simulation itself (energy, a rigid hammer's analytic pulse, convergence). It also sizes the
  engine's own surface controls and sets each beside the simulated change it follows: at layer
  13 Edge 100 % 21-25 % (11-14 % from the simulated rigid hammer on the same key), Weight 50 %
  7-9 %, Core 48 % 20-24 % and 0 % at layer 4, Material 75 % 43-48 %; level within ±1.2 dB
  (MODEL.md, The hammer's surface). A hard tip on the felt (a tack) is 7-10 % from the felt and
  7-9 % from Edge 25 %: no control of its own. Wear 100 % is 5-19 % (C2-C5; most at C4).
  `--uneven` plays each key from C3 to C5 at Uneven 100 %: 8 % (median; 0-22 %), neighbours 8 %
  apart.
- `scales.py`: does the piano follow the kit's scales, its free strings too? Bayati must match the same tuning
  drawn in Key Maps (the same samples), and a key in 19 equal steps the key of its pitch (−39 to −48; limit −30).
- `panel.cjs`: plays the page in Chromium. The velocity graph must fill in, pressing it at its
  left, middle and right strikes velocity 19, 64 and 121 (as the engine reports them), and
  nothing reaches the console. It also prints the velocity a click near a key's top, middle and
  bottom plays (the kit's keyboard plays louder towards the front edge since 8061b44).
- `multi-page.cjs`: the multis in the page. The counter multis load and their strip shows the
  Counter; Link starts with Strike Point, Sustain and Unison; each shared knob moves both voices;
  an unlinked voice keeps its own value; nothing reaches the console.
- `settings.py`: can the Playing settings, Stiffness and Resonance be heard? Each at its ends
  against the default, by the perceptual distance (no recordings needed). Playing at velocity
  30 / 64 / 100: Touch 33-84 / 42 / 6-15 %, Dynamics 38-103 / 18-37 / 2-5 %, Tone Range 3-52 /
  17-23 / 1-2 %, As Recorded 17 / 12 / 0 %, Soft Attack at 600 % 22 / 16 / 2 % (at 100 %: under
  1 %), Soft Pedal 23 / 41 / 16 %; nothing but the Soft Pedal at 127. Stiffness at 0, 300 and
  800 %: 1-6, 2-11 and 6-19 %. Resonance: MODEL.md's table.

- `touch.py`: what Touch Point does to a note, against the same note untouched (no recordings
  needed). At 1/2 and 1/3 of the string (Press 600 dB/s, Width 1 %), C2-C6: the partials with a
  node under the finger change −0.1…−1.1 dB by 0.4-0.9 s and the others fall 21 dB or more; 25-50 %
  and 38-54 % from untouched by the perceptual distance. The mute (Press 1500, Point 8 %, Width
  20 %): 40 dB down in 0.3-1.3 s against 1.4-3.2 s, 36-79 % from untouched; its tail is the body's
  ring, which the finger doesn't reach (MODEL.md) unless Dry is up (at 100 %: 0.2-0.5 s).
- `listen.py`: what Listening Point does to a note, against the same note at Depth 0 (no
  recordings needed). C2-C6 at Depth 100 %: partials 2-6 against the 1st within 1.3 dB of
  sin(nπy) away from nodes; the first half second's level −4.0…+1.1 dB; 12-30, 5-10, 7-20 and
  14-34 % from Depth 0 at Point 50, 25, 12 and 4 %. Moving (*Wandering Ear*): 27-136 % from the
  plain note window by window, partials 1-6 swinging 14-16 dB.
- `restrike.py`: what Restrike does when a key is struck while it rings (no recordings hold one).
  C2-C6 under the pedal, 100 % against 0 %: loud then soft, the second after is 29-151 % from
  0 %; fast uneven repeats differ from one another by 9-48 % (3-11 % at 0 %), their partials
  spread 1.3-3.5 dB, the weakest attack −4.6 dB; even repeats four a second 1-4 %; the key let go
  between strikes 0 %. With `--felt0` (a build with the felt at 0 dB) the sum: a restrike is the
  two strikes added to 46-74 dB on modal keys (C3, C5).

### Note handling: `synthkit/tools/stress.py`

`python3 synthkit/tools/stress.py build/piano_render 300 --keys 21-88 space.room=0` (and `… 200 --mode overlap`; settings can follow as
`id=value`, e.g. `… 300 --mode overlap --keys 21-88 space.room=0 string.restrike=100`)
plays random passages of fast repeats, chords, overlapping notes and pedal
changes. It is the kit's (synthkit API.md §10; it began here). `--keys 21-88` keeps the keys to
A0–E6, so every key has a damper, and `space.room=0` keeps the reverb's tail out: with both, it
plays exactly the passages this repo's own version did. It reports any passage
still sounding (above −80 dBFS) 3 s after everything was released (`--tail S` changes that:
8 s for the 1890s Steinway, 12 s for the Knight, whose released bass rings for seconds as
recorded; `tone.piano=N` picks the piano). Run it on each factory multi too (`--multi
multis/<m>.json`). Healthy: 0 failures in both modes. A failing passage is saved as
`/tmp/stuck_<seed>.json` to render and investigate.

### Speed: `synthkit/web/test/bench-web.cjs`

`node synthkit/web/test/bench-web.cjs build-web/web/piano.html tests/glissando-pedal.json` (the kit's; it began here)
renders a scenario offline through the page's real AudioWorklet in headless
Chromium. The machine's speed varies, so compare with main's build on the same
machine, and build both optimised: CMakeLists.txt makes Release the default (CI's build type,
and the Pages preview's); without it the compilers don't optimise and the page ran 5-6× slower,
which is where the table's earlier figures came from (0.6× worst case, 2.1× demo). Today, Release,
best of 5:

| Scenario | This build | Main, same machine |
|---|---|---|
| Pedalled 88-key glissando (worst case) | 4.4× realtime (1.61 s for 7 s) | 2.9× (2.41 s) |
| Demo (ordinary playing) | 14.0× | 9.9× |
| Pedal (`tests/pedal.json`) | 13.5× | 10.5× |
| Chord | 11.5× | 9.7× |
| Fast repeats | 9.3× | 7.6× |

Natively the same build is 1.7-1.9× faster than main (demo 9.3× → 17.6×; `--check` 14× → 22×).
That's the explicit SIMD of `src/Simd.h` (docs/MODEL.md, The partials), bit for bit the same
sound: every render of `--check` compares equal with `cmp`, and so do renders at block sizes 1, 7,
37 and 513 and at 44.1 and 96 kHz, and the browser's render of `tests/chord.json`. Most of what is
left with the Space on is the kit's convolver (a quarter of the demo natively), then the voices
and the sympathetic bank.

What costs what: the modes cost the same as the description they replace (a modal partial is
4-12 components, where the prompt, burst and aftersound with their beating partners were up to
18); the sympathetic bank and the steep noise filters are the rest of the voice's cost. The Space
reverb (Hall, the default) costs about 2.6 % of a core natively; the Partial Arp adds about 7-13 %
when on; the recorded strike is about 9 % cheaper than the band noise it replaced. Healthy: the
worst case no slower than main's on the same machine.

**The page's size and memory** (MODEL.md, Memory and size). 16.6 MB with six pianos and the Steinway D's three further
microphone positions: each piano adds about 1.6 MB, each position 1.4. Before the recorded strikes were packed it was
23.7 MB. The engine takes 64 MB in the browser with one part. After a change to voices, strikes or anything allocated in `prepare`,
check both: the module's size, and `memory.buffer.byteLength` after `sk_prepare`. Loading pianos on demand is
worth considering before adding more.

**After a change to the components' pool**, compare with the base build under more than the tests play: all 88 keys at
once at velocity 127 with the pedal down, repeated every 0.12 s, with Restrike and the soft pedal at 100 %, on
each piano. The tests alone passed with a pool too small for that.

### The reverb: `tools/space.py`

`python3 -I tools/space.py build/piano_render` renders a staccato chord across the keyboard dry
and in each space, and reports each space's wet level against Hall's (healthy: within ±0.5 dB;
the spaces are trimmed to sound equally loud at the same Reverb setting) and its RT60 at
500-1000 Hz and 4-8 kHz, then Hall's with Decay, Damping and Size moved. Today: Room 0.64 s,
Chamber 1.11, Hall 1.94, Cathedral 4.44, Plate 1.89 (500-1000 Hz; somewhat under the design,
since the dry notes still sound into it); Decay 50/200 % gives 0.97/3.99 s; Damping 0-100 % moves
the 4-8 kHz RT60 from 2.31 to 0.72 s; Size leaves the RT60 within 3 %. The reverb isn't part of
any measurement against the recordings: they all render with Reverb 0.

### Renders stay identical: `tools/identical.sh` (CI, every PR)

`tools/identical.sh <base dir> <base render> <head dir> <head render> <out>` renders each build's
own `--check` (every test, preset and multi) and ten scenarios again at `--block` 1, 7, 37 and
`--sr 44100` (the SIMD loops' leftover-sample paths; the other pianos among them), 132 WAVs a side,
and compares those both sides have with `cmp`. It lists what is identical, different, new and
removed, and fails on any difference unless `--allow-diff`. About 3 minutes on two cores.

In CI (`.github/workflows/identical.yml`) it runs on every PR twice: the PR merged into its base
against the base branch, and the PR's plain path (`-DPIANO_SIMD_SCALAR`) against its SIMD build. A
PR meant to change the sound carries the **`sound-change`** label: the first comparison then
passes, and its list (in the job's summary) is what to review: only the files the change should
reach may differ (a change to the Kawai leaves the other pianos' renders alone). Locally, build
main in a worktree (`git worktree add ../base origin/main`) and run it against this checkout; the
same binary twice must pass.

### Controls that change the model: defaults stay exact

Every control that departs from the measured piano must leave it exactly as measured at its
default: renders with the previous build and this one are compared byte for byte (`cmp`, which
`tools/identical.sh` does on every PR). Today that covers Hardness 0 %, Strike Point 12 % (at any Strike Depth), Edge, Weight and
Core at their defaults and Morph on at Material 0 %, Wear and Uneven 0 %, Soft Pedal 0 %, Stiffness
100 %, Overtone Decay 0 %, Restrike 0 %, Pedal 0 dB, neutral key maps (and a Mute alone, without a
bolt or wedge), Touch Point at Press 0, Listening Point at Depth 0, the Partial Arp Off (and, on,
Group Single with Width 0 must render as its first version did), the kit's arpeggiator off, no
modulation routes, and Reverb 0, which must be the dry piano (every measurement renders with it).
A change to one piano leaves the others bit-identical, and a speed change leaves everything
bit-identical (below). What the controls do is checked by sweeping them (MODEL.md has the numbers)
and by listening (a page of renders on the PR).

## What to run after which change

| Change | Run |
|---|---|
| anything | `--check`, `tools/identical.sh` against main (CI does it too; label a PR `sound-change` when it should differ, and check the list), and listen to what changed |
| the sound (engine or data) | + `run_all.py` (the perceptual distance first), `bench-web.cjs`; report both in the PR, with a listening test from `tools/listen/make_test.py` |
| the interpolation between keys | + `holdout.py --perceptual` over several keys at once, against `neighbour.py` (a real neighbouring key, transposed) |
| voices, notes, pedal, events | + `stress.py` 300 and 200 overlap, `notes.py`, `dampers.py` |
| the dampers (`analyze_dampers.py`) | + `make_header`, build, `dampers.py`, `notes.py` (release, repeats), and listen to staccato and fast repeats |
| the treble or the noise | + `between.py`, and compare per key at velocity 100 (the on-screen keyboard's) and across layers |
| a control that changes the model (Hardness, Strike Point) | + renders at default against the previous build, byte for byte; a sweep and a page of renders; for Strike Point, `tools/measure/strikepoint.py` on both builds (the partials follow the model; no partial left standing clear of its neighbours) |
| the body's ring | + `between.py` and `ring.py`, and `tools/listen/ab_ring.py` for an A/B against the recording's own ring |
| the recorded strike (`analyze_strike.py`) | + `make_header`, build, `perceptual.py`, `velocity.py` (its brightening from soft to loud), `between.py`, `holdout.py --perceptual`, and `tools/listen/ab_strike.py` for an A/B by ear; rerun it after `analyze.py` or `analyze_modes.py` (its notches follow the partials) |
| `analyze.py` | + rerun `analyze_onset`, `analyze_modes` (clear its cache), `analyze_noise`, `analyze_body`, `make_header`, build, `calibrate_noise` ×3, `choose_modes` |
| `analyze_modes.py` | + `analyze_noise`, `analyze_body`, `make_header`, build, `calibrate_noise` ×3, `choose_modes`, `calibrate_attack` ×3 (clear `attack_adjust` first), then `perceptual.py` and `holdout.py --perceptual` |
| Touch Point | + renders with Press 0 against the previous build, byte for byte; `tools/measure/touch.py` (partials with a node under the finger kept within ~1 dB, the others 20 dB or more down; the mute's fall time); `stress.py` |
| Restrike | + renders at 0 % against the previous build, byte for byte; `tools/measure/restrike.py --felt0 <a build with -DRESTRIKE_FELT_DB=0.f>` (the sum on modal keys, the weakest attack, the variation); `stress.py` in both modes with `string.restrike=100` |
| Listening Point | + renders with Depth 0 against the previous build, byte for byte (and the Partial Arp's own tests: it shares their path); `tools/measure/listen.py` (partials against sin(nπy), the level kept, the distances, the moving case) |
| the Partial Arp | + renders with it Off against the previous build, byte for byte (and Single, Width 0 on `tests/partial-arp.json`); its spectrum over time (`tools/measure/partials.py` or a spectrogram) to see the steps; `stress.py` with it on |
| the kit's arpeggiator / sequencer | + renders with it Off against the previous build, byte for byte; `stress.py` with Arp and with Sequencer on (pass extra params into the scenario; with Sequencer, Top Dampers All keys, or lanes above E6 ring on as they should) |
| the Space reverb | + renders at Reverb 0 against the previous build, byte for byte; `tools/space.py` (re-trim `trimDb` if a level moved); `bench-web.cjs`; switch spaces and move Size while a tail rings, and listen for clicks |
| modulation (destinations, LFOs, Shapes) | + renders with no routes against the previous build, byte for byte (a scenario that routes a Drift or S&H LFO changes when the LFO or shape count does: see MODEL.md); the `mod-*` scenarios, and a look at what moves (the tremolo's ripple and the pump's rate, the wow's pitch track, the phrase's swell); `stress.py` with a route moving the strings; browser vs native on `mod-shape.json` |
| the preparations (Bolt, Wedge, Free, their gains) | + renders with no Prepared maps against the previous build, byte for byte (and a Mute alone); `tools/make_werner_preset.py` then `tools/measure/prepared.py` (and `--fits`), `keymaps.py`; `stress.py` with *Measured Preparation*'s maps |
| the page (UI) | + `browser-test.cjs`, `panel.cjs`, and screenshots of every tab (the browser test shows only the first: click **Keys** and **Synthesis** and open a few panels with Playwright) |
| speed (the SIMD loops, `src/Simd.h`) | + `cmp` every `--check` WAV against the previous build, and renders at `--block` 1, 7 and 37 and `--sr 44100` (the leftover-sample paths), and a `-DPIANO_SIMD_SCALAR` build; `bench-web.cjs` on a Release build only |
| a grand's tables, or a position of the Steinway D | + `tools/model_positions.py` (and `--levels`), then `--check`; `sweep.py --params mic.position=2` (and 3, 4) |
| one piano's data, or a new piano | + `sweep.py --piano N` (no note quieter as it is struck harder: the other measurements only render the layers' own velocities); `cmp` the other pianos' renders against a worktree build of main; `run_all.py --sal <its recordings>`; `stress.py` with `tone.piano=N` and its `--tail`; loudness against the Yamaha; `dampers.py` against its release takes (MODEL.md, Adding a piano) |
| the key maps | + renders with neutral maps against the previous build, byte for byte; `keymaps.py`; `stress.py` with a preset's maps |
| a multi, or what a note's level reaches | + `zone-quiet`, `echo-restrike`; `stress.py --multi multis/<m>.json` for each factory multi; `multi-page.cjs` |

## Known gaps in the numbers

These are tracked rather than hidden. (The keys between the measured ones are not among them:
left out, they are 25 % from their recordings, and so is a real neighbouring key's recording
played at their pitch. See `neighbour.py`, above.)

- **The Steinway D's C♯6** (between measured keys) falls about 2 dB from velocity 107 up instead of rising; and its
  key release, pedal and dampers are borrowed (MODEL.md, The Steinway D).
- **The modelled positions can't be checked against the pianos they are for**: none was recorded from there. What is
  checked: the method returns the D's real positions; the unevenness stays a recording's; the moves are as large by ear
  as the D's; `sweep.py` finds no key over 1.5 dB on any of the four grands at any position, or at 50 % blends of
  As Recorded with House and Lip with Stage Lid; `stress.py` 0 of 630 passages ringing. They have no hall of their own.
- **The Steinway D's House position is narrower than its recording** (L/R correlation 0.75 against 0.40) and beats less:
  the hall reaches the two microphones differently from moment to moment, and modes held at the lip's poles can't
  follow that. Its top octave is the furthest from its recordings of the four (34.9 %).
- **Harp with Stage Lid at F6** falls 5.7 dB at velocity 107 at 50 % (its measured neighbour's few partials cancel).
- **The Salamander's F♯3** renders 3.5-5.3 dB louder than its recording over 0.02-0.5 s at layers 4-16 (every other
  key within 1.5 dB, bar A7 and C8's loudest). Found while checking the Steinway D; not looked into.
- **The treble** (C6 up, 22.3 %; C8 42 %, D#7 32 %, C#8 28 %) is now the weakest measured region:
  most of its partials are too noisy for the modal fit to beat the older description, which they
  keep. (C5 and nearby, long the weakest, is at 5.5 % since the recorded strike.)
- **The bass's strike correction** (`calibrate_attack.py`) matches the recordings' 10-40 ms
  level, and the owner heard the strike as weak without it, but the distance's attack score
  for C3-F#3 went slightly up with it (9.0 → 10.1 %): it places the energy as a fast mode on
  each partial, which isn't quite where the recording has it.
- **The distance can't tell noise from tone within a band.** In PR #9's first version the
  strike's band noise was re-measured against the modes, which hold less of a partial's energy in its
  first milliseconds than the older burst does; the difference became knock, up to 25 dB too
  strong at 1-2 kHz on C5 and D#5. The owner heard it as noise in the attack; the distance
  said those notes were better, since the band levels were right. So after any change to the
  noise or to how partials start, compare the knock levels per key with main's
  (`salamander_noise.json`), not only the distance and `between.py`'s averages.
- **Body ring:** a few dB strong at 0.4–1 s, and 5–13 dB weak at 2–3 s.
- **Upper partials 13–24** come out ~5 dB weak at 0.4 s.
- **A soft C4's 62 Hz thump** is ~20 dB strong (attack.py's worst case).
- **The strike's finer changes with velocity.** One response per key (velocity 100), shaped by
  a shelf and two gains: exact at velocity 100, ~2 points of attack distance short of the
  exact per-layer strikes in the middle and ~4 in the treble at other velocities (offline).
- **A6:** the attack brightens less from soft to loud than the recordings at 2-4 kHz.
- **A7 at 8 kHz:** a little too much between the partials 40-150 ms in, from the body ring's
  band noise (it is there with the strike off too).
- **Sympathetic coupling strength** is a judgment, not a measurement. The free strings above E6
  ring in every recording (MODEL.md, What the ring is), so it could be measured from them.
