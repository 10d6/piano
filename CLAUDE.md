# Piano — notes for Claude

Piano is a synth built on synthkit (the `synthkit/` submodule, pinned).
The owner plays it and gives feedback; Claude writes the code and opens PRs.
The owner tests via the PR's GitHub Pages preview, and installs the plugin zips
from CI at milestones.

## Ground rules

1. **`synthkit/API.md` is the contract.** Work in this repo needs only that
   page plus this repo. Don't read synthkit's source to build the synth; if
   the page is missing something, note it and fix the doc in a synthkit PR.
2. **Don't edit `synthkit/` here.** Kit changes go to the synthkit repo; this
   repo then moves the submodule to the new commit in its own PR.
3. **Real-time safety** (API.md §4a): no allocation, locks, I/O or exceptions
   in `start`, `release`, `render`, `processGlobal`, `processEvents`, `tune`,
   `allocateVoice`. Allocate in `prepare`. No `throw`/`catch` anywhere.
4. **Stable identifiers.** Parameter IDs, `synth.json` `id`, `pluginCode`,
   `vendorCode` and `bundleId` never change once released. Patches store real
   units.
5. **Verify by rendering** before every PR: `--check` passes, and listen to
   (or look at) the renders when the change is audible.
6. Escape hatches and custom state (API.md §4, §5a) are the way to do unusual
   things. A feature moves into the kit when a second synth needs it.
7. **Porting a browser sketch?** Use the Web Audio blocks (`sk::wa`, API.md
   §8a), which match the browser's nodes sample for sample, and compare the
   port's renders with the sketch's. Input from the page that isn't a
   parameter is a message (§9b); a look of the synth's own is `ui/page.js`
   (§9a), with `ui/style.css` for styling either page.

## This synth

- `docs/MODEL.md` (how each part is modelled and measured) and
  `docs/TESTING.md` (how it's tested, today's numbers, known gaps) are the
  reference. Keep them, README and `tools/measure/README.md` current with every
  change to the model or the tests: a PR that changes the sound updates the
  numbers it changes.
- `src/PianoData.h` and `src/PianoStrike.h` (and `src/IowaData.h`, `src/IowaStrike.h`) are generated
  (`tools/make_header.py`); never edit them by hand. The measurements are `tools/salamander*.json`
  (`tools/iowa*.json`); README has the pipeline. The Salamander recordings are CC BY 3.0: keep the attribution in
  README and in the plugin/release notes.
- **Several pianos** (`tone.piano`; docs/MODEL.md, Other pianos): the Salamander (default), the
  Steinway B (Iowa MIS, pp/mf/ff, no formal licence: "without restrictions"; keep its credit in
  README) and the Kawai grand (VCSL, CC0; v1-v4 on 38 keys, 30 taken, whole tones in the middle; its
  layers are separate takes, so shared modes fit only part of its middle; treble takes cut at 1-4 s;
  recordings via instrument-research's `tools/fetch_vcsl_pianos.sh`, audit found at
  `$PIANO_RESEARCH` or beside this repo; its key release is its own, `tools/analyze_releases.py` from VCSL's `Releases/`: the
  key-and-damper noise and `damperFall` (null for the others: `damperRate`'s judgment), whose landing and
  fall blend by the strike's layer in the bass (loud lands ~100 ms later, falls slower); pedal still the
  Salamander's; `dampers.py --sal <kawai>` checks it), and the Knight upright (VCSL, CC0; v1-v2, 6-8
  dB apart, 45 keys in whole tones; modes fit it well; its releases have no velocity, `RELEASE_DYN`;
  its dampers are weak, as recorded: a released bass note rings for seconds, so stress it with
  `--tail 12`; run `analyze_releases.py` after `level_piano.py`), and the Steinway B 1890s (VCSL,
  CC0, `tools/steinway*.json`, `piano_source.SteinwayVCSL`; v2-v4 on 42 keys, every other semitone
  B♭0-A♭7, no pedal takes `NoSus/`; the source normalised its notes, so `LAYER_DB` restores the layers
  (−18.8 / −8.4 / 0 dB) from its unnormalised release takes `Rel/`, which `RELEASE_DB` puts on the
  notes' scale; its bass rings for a few seconds after key-up: stress with `--tail 8`). Each piano
  adds ~2.5 MB to the page (15 MB with five).
  `make_header.repair` is a robust line (it once compounded: the Iowa piano's top keys played up to
  755 cents sharp); the Salamander's header predates it. The engine reads every measured table through a `piano_data::Instrument`
  (`src/PianoCommon.h`, `src/Instruments.h`): the synth's `inst` (per host block), each voice's `vd`
  (per strike). The Salamander must stay bit-identical (`cmp`); its committed headers were converted
  from the single-piano ones, not regenerated: regenerating moves 4 lines of `noiseLevels` (the
  solver differs by scipy version). Tools open recordings through `tools/piano_source.py` and take
  either set's directory (`--sal` too); a piano with fewer layers is measured at its own and spread
  over the engine's 16 by `make_header.py` (`virtual`), and the measurement scripts number layers as
  the engine does (`common.measured`). Iowa's soft takes sit ~20 dB over a reverberant room: align
  with `Iowa.trim`, and its body ring at pp/mf follows ff's, band by band by the partials
  (`analyze_body.py`; below C3, C3's ff ring moved by the key's own partials, `make_header.py`: with
  C3's softer layers the bass rang 10-23 dB loud at 2-8 kHz, likely the rattle the owner heard). Its level offset
  (`level_db`, `tools/level_piano.py`: as loud by ear as the Salamander's layer 16, median key;
  matching summed partial power left it 2-3 dB quiet, which the owner heard) is taken back by the
  tools. Its weak bass fundamental is the piano's and the recording's, not a fault (MODEL.md). A new piano: MODEL.md, Adding a
  piano (audit the recordings first: mislabelled, normalised, separate-take and short takes all
  turned up; choose the 30 keys by checking for outlier recordings, since a key between measured ones
  plays the nearer one's modes); its licence mustn't add conditions beyond CC BY. When the owner
  hears something wrong, measure the recording and the model on the same quantity first (MODEL.md,
  When the owner hears something wrong): of three reports, one was the sample, one an engine fault,
  one the key choice.
- **Work against the perceptual distance** (`tools/measure/perceptual.py`, docs/TESTING.md):
  it agrees with the owner's ears on 7 of 8 fixes in the history and with two blind listening
  tests (rank correlation −0.59; −0.78 for the recorded strike). Use it on a branch instead of asking the owner to listen;
  listening tests (`tools/listen/make_test.py`) are for PRs, with most trials in the middle
  and upper range (the owner rarely hears the low bass alone, and rates it least reliably:
  there, trust the distance, and never let the bass get further from its recordings). It
  gives body-ring changes little weight: check those with `between.py` too.
- **Partials are modes** where `tools/analyze_modes.py` fitted them (docs/MODEL.md): 1-6
  decaying sinusoids per partial shared by all layers, with per-layer, per-mic amplitudes,
  fitted to the envelopes in engine terms. They replace the prompt/burst/aftersound/beat
  description, which partials without modes keep (mostly the top treble). The fit caches
  per key in `<tmp>/piano-modes/` (delete it after changing the script); about 40 minutes on
  two cores. After it: `analyze_noise.py`, `analyze_body.py`, `make_header.py`, build,
  `calibrate_noise.py` ×3, then `choose_modes.py` (per key, modes or not, by the distance), then `calibrate_attack.py` ×3 (the bass's strike, which the fit can't see).
  Lessons: the stiff-string line is far off in the bass (A0's partials reach 2 semitones
  sharp of it; follow them up the series, `refine_long`); modes that nearly cancel can't
  survive the header's quantisation (merge twins, refuse cancelling sets); a fit that starts
  late (the bass's long window) must not let fast modes grow back towards the strike; the
  noise analysis must keep subtracting the older description (with its burst), or a
  partial's first milliseconds become knock (heard as attack noise on C5/D#5, which the
  distance missed: it can't tell noise from tone within a band).
- After any change to the sound, run `tools/measure/run_all.py` (every
  measurement against the recordings, about 1.5 minutes; `tools/measure/README.md`
  says what each answers and what healthy looks like) and
  `synthkit/web/test/bench-web.cjs` for browser speed, and report them. For one note in
  detail, `tools/measure/partials.py --key K --layer L` separates data
  problems from engine problems. Compare per mic and averaged over ~0.2 s:
  single mono snapshots are thrown off by beating and the mics' phase.
- **Speed: the inner loops are explicit SIMD** (`src/Simd.h`: the voice's partials, the sympathetic
  bank, the body's band noise, the reverb's network; docs/MODEL.md, The partials). They do the scalar
  code's operations in its order (lane sums as pairs, a − b as a + b · (−1) only where that is the
  same number, no fused multiply-adds), so a speed change must leave every render bit-identical:
  `cmp` all of `--check`'s WAVs against the previous build, and renders at odd `--block` sizes (1, 7,
  37) and `--sr 44100`, which take the leftover-sample paths. `-DPIANO_SIMD_SCALAR` builds the plain
  path (it must match too). Profile with `perf` (`linux-tools-generic`; `--call-graph dwarf`).
  Builds default to Release (CMakeLists.txt): an unoptimised page is 5-6× slower, so never report
  `bench-web.cjs` from one. Lesson: interleaving more voice lanes (16 a pass) gained nothing; the
  voice loop is bound by its shuffles, not latency.
- **The strike is recorded from A2 up** (`tools/analyze_strike.py` → `salamander_strike.npz` →
  `PianoStrike.h`): each measured key's velocity-100 recording with every partial notched out,
  0.3 s per mic, through a first-order high shelf per key and layer (the felt's brightening:
  15-30 dB less at 2-4 kHz on a soft strike) and two gains per layer and mic (knock 0-40 ms,
  slower part 40-150 ms). It replaced band noise there, which was heard as hiss: the strike
  isn't noise (waveform correlation 0.9-0.99 between neighbouring layers). Below A2 the band
  noise stays (the strike is masked by the partials; recorded, it was no better). Lessons: fit
  the velocity shelf on unweighted bands (weighting by level hid the 2-8 kHz change that
  `velocity.py` shows); a flexible shelf, timing gains or per-layer offsets didn't help, only
  more stored layers would. Rerun it after `analyze.py`/`analyze_modes.py` (its notches follow
  the partials) and after anything that moves the engine's attack (it measures where the strike
  starts in a render). `calibrate_noise.py` skips keys with a recorded strike.
  `tools/listen/ab_strike.py` makes the A/B (current, strike off, recorded strike, recording).
  Never notch the mains hum out of a signal that is kept (only out of measurements): a 5 Hz-wide
  notch smears the attack into faint 50 Hz-harmonic tones for hundreds of ms.
- **Hammer controls: Hardness, Strike Point, Strike Depth** (`tone.hardness`, `tone.strikepoint`,
  `tone.strikedepth`; the physics, measurements and numbers are in docs/MODEL.md, Controls). Defaults
  are bit-identical to the measured piano: keep them so (check with `cmp` on renders against the
  previous build); Strike Point 12 % is bit-identical at any Depth. Rerun `analyze_hammer.py` and
  `analyze_point.py` after `analyze.py`/`analyze_modes.py`. Lessons: one x for every key puts the comb
  a quarter period off by the 25th partial; undoing notches deeper than the recordings' raises single
  partials clear of their neighbours (a comb-filter ring: PR #11's did); a floor added under sin²
  everywhere flattens the low partials' tilt, so it starts past the first antinode; deeper notches
  alone are barely audible (1-7 % by the distance), so an audible Depth has to widen them: check a new
  control's size with the distance before calling it strong; the loudness is kept by `pointComp` from
  the first half second's energy, since power at the strike alone overcounts fast modes.
  `tools/measure/strikepoint.py` sweeps it (no recordings needed). Presets *Hollow Strike*, *Glass
  Strike*; test `strike-depth`. Presets are embedded at build time: rebuild before `--check` after
  editing one.
- **The hammer, simulated** (`tools/hammer_sim.py`, offline; docs/MODEL.md): `check` (the scheme),
  `fit` (this piano's felt per key → `salamander_hammer_sim.json`, ~10 min on two cores; rerun after
  `analyze.py`/`analyze_modes.py`/`analyze_point.py`), `surfaces` + `report` (each property changed
  alone), then `tools/measure/surfaces.py` (how audible each would be: renders filtered by the force's
  change; and the engine's own surface controls beside them). Lessons: the felt's fit is good from A0
  to D#5 and poor above, so judge surfaces from C2 to C5; a contact's length isn't a usable measure of
  hardness (the string throws the hammer off and catches it again), nor is the 12 dB corner on the hard
  side (the hammer's mass sets it: the felt at velocity 100 is already there), so variants are defined
  by K, p and mass directly; the explicit step can't follow a contact stiffer than the rate allows
  (`simulate` reports `stable`; `rigid()` sets the stiffest it can); the parameters trade against each
  other (only the force's spectrum is pinned). Found: harder is the slope above the corner, which
  Hardness can't reach; mass and a hard core under thin felt are audible; the exponent alone is small;
  width and loss aren't worth a control; a hard tip (a tack) is a moderate Edge.
- **The hammer's surface: Edge, Weight, Core, Morph + Material** (`hammer.*`; `PianoVoice::strike`,
  `surfDbAt`, `surfComp`; docs/MODEL.md, The hammer's surface): not measured, the simulated hammer as
  three curves (`tools/analyze_surface.py` → `salamander_surface.json` → `surf*` in the header; rerun
  after `hammer_sim.py fit`, then `make_header.py`). Defaults, and Morph on at Material 0, must stay
  bit-identical (`cmp`); Hardness is the owner's to keep as it is. Morph on: Material sets the three
  and their own values aren't read (the owner's design; the page can't grey them out: kit gap). The
  Material stops (`kMaterial`) are a judgment. Loudness is kept (`surfComp`, its own loop: don't fold
  it into `pointComp`'s, which must stay bit-identical). Lessons: the felt's spectrum is a cliff
  (−12 (f/f12)^γ), not a corner and a slope (a rising shelf fitted to rigid − felt pegged at 48 dB per
  octave); one γ for every key made C4-C5 twice as strong as their own simulation (γ falls up the
  keyboard: it has a slope); shared curves, not per-key ones, or neighbouring keys answer unevenly;
  band levels of an Edge render against the default mislead (Edge starts partials the default leaves
  under its range: 60-80 dB "changes" in bands that were empty), so check partial by partial; the
  strike's part is small with Edge up (the partials carry the top). Weight at 50/200 % is subtle
  (4-10 %): don't call it strong; Edge is steep at its top. `tools/measure/surfaces.py` (ENGINE rows);
  stress with `hammer.edge=100 hammer.weight=30 hammer.core=60`. Presets *Tack Piano*, *Early Piano*,
  *Hits Through*, *Shifting Hammers*; tests `hammer-surface`, `mod-surface`.
- **A surface's own sound** was looked for with a hard tip on the felt (`Tipped`, `simulate_tip` in
  `hammer_sim.py`: a tack) and isn't a thing of its own: what a hammer adds within the strike reaches
  the note as force, and the tip's is the felt's with a floor under its cliff, 7-9 % from Edge 25 %
  (20 % of the mass: Edge 50 %). No control came of it. It chatters (7-97 contacts), but inside the
  strike's few ms. Left: a sound that outlasts the strike (a loose part buzzing on the string).
- **Wear and Uneven** (`hammer.wear`, `hammer.uneven`; docs/MODEL.md): judgments. Wear is Edge by
  √Wear, most at D4. Uneven is two fixed numbers per key from a hash (`keyRandom`: never the voice's
  generator), voicing (softer: Hardness down; harder: Edge up, by √) and mass. 0 % bit-identical
  (`cmp`). Lesson: linear, Uneven 100 % left 19 of 25 keys under 7 % and Wear 50 % at 2-6 %: Edge
  does little at its low end, hence the roots. Uneven is subtle below about 50 % (say so).
  `tools/measure/surfaces.py --uneven`; preset *Worn Hammers*; test `hammer-wear`.
- **Soft Pedal** (`play.softpedal`, CC 67; docs/MODEL.md, The soft pedal): no recordings with it down.
  The felt (`kUnaFelt`) is a judgment; the unison part (`kUnaPrompt*Db`, `kUnaAfter*Db`, `kUnaRate`;
  two- and three-string keys, piano-model's layout) is sized on 10d6/piano-model, which simulates a
  hammer missing a string (`tools/measure/unacorda.py`, against a `-DUNA_FELT=0.f` build; clone and
  build piano-model beside this repo). Lesson: missing a string holds the note down through the
  prompt sound, lifting it only from ~1.5 s, so the gain moves at a fixed slow rate (3 dB/s); tied
  to the prompt's rate it came back within 0.1 s. 0 % must stay bit-identical (`cmp`). Lesson:
  never scale a partial's modes one by one: they were fitted to add up, and unequal gains made C4 2 dB
  louder at the strike; the gain over time is a second, faster-fading copy of each component in
  `PianoVoice::add` (`unaEarly`/`unaLate`/`unaExtra` are set only while a strike adds partials).
  `tools/measure/softpedal.py`; test `soft-pedal`.
- **Stiffness and Overtone Decay** (`string.stiffness`, `string.overtonedecay`; docs/MODEL.md, The
  strings): `partialRatio` scales B and the `dev` offsets together (voices at the strike, the bank
  when it changes); `overtoneDecayDb` is applied in `updatePoles` and `bankPoles`. Defaults
  bit-identical (`cmp`). Don't fit a b1 + b3 f² loss law (it doesn't fit these decays). The body's
  ring is mostly strings, but the recorded ring sounded no different to the owner, so it stays band
  noise (MODEL.md, The body's ring).
- The partial fits feed the noise, onset and body fits: after `analyze.py`,
  rerun `analyze_noise.py`, `analyze_onset.py` and `analyze_body.py` too
  (`analyze_mech.py` is independent of them), then `make_header.py`, build,
  and `calibrate_noise.py` (2-3 passes, `make_header.py` and a build between):
  it renders keys and corrects the band noise's two stages per band
  against the recordings, between the partials (it skips keys with a recorded
  strike, so today it changes nothing).  Then `analyze_strike.py` (needs a build)
  and `analyze_hammer.py`, `make_header.py`, build. Re-analysing resets nothing:
  the corrections live in salamander_noise.json (`adjust1`, `adjust2`); clear
  them first if the noise analysis changes.
- Treble partials: `analyze.py` moves each partial to its peak in the first
  0.3 s (`refine_partials`; `dev` cents in the header) and records clusters
  (`clusters`: components within ±70 cents). Played as clusters where wide
  (≥ 15 % of the power off the main component, ≥ 6 Hz spread); otherwise the
  beat model. Below A5, `analyze_modes.py` moves every partial to its peak in a 3 s
  spectrum, following the series up (`refine_long`), so `dev` is set there too.
- Noise bands (the strike below A2, the body's ring, the mechanism) are 2 RBJ band-pass stages (Q 1.2) and a 4th-order low-pass
  at 1.7× the lower edge (`kNoiseLpRatio`): a top key's knock falls ~35-45 dB
  over an octave or two, and plain band-passes spill it upward as hiss that no
  gain solve or calibration can undo. Lower ratios cut the spill further but
  dig 12-17 dB notches at the octave edges. (D#6 and A7's hiss at 8-16 kHz went with the recorded strike.) Gains are solved in dB (`solve_gains`):
  solving in power let a quiet band switch its loud neighbour off.
- The band-noise strike (below A2 today) is measured between the partials only where they stand well
  apart (`between_ratio`: f0 from about G#3), and calibration uses each
  window only where it can see between them (knock from ~D5, slower part
  from ~G#3; below the fundamental, the whole band from A2). Lower keys keep
  the old cut rule: counting the bass's partial spill as knock made A1-A2's
  strikes noisy and fast repeats lose their rise.
- The noise analysis smooths each band's level across the 16 layers
  (`smooth_layers`): per-layer fits jump 20 dB and more, heard as white noise
  on some velocities only (D#5-F#5, D#6 at velocity 100 in PR #8's first
  version). Calibration measures layers 4, 8, 12, 16 for the same reason.
- Top Dampers (`string.topdampers`): E6 is the last damped key by default, as
  on a grand (measured: the top notes fade after release as when held,
  a little faster than the recordings); All keys damps every key.
- Judge the treble with `tools/measure/between.py` as well as the band
  levels: a band's total can be right with its energy in the wrong place.
- Tried and dropped: calibrating the body ring's level and decay over its
  first second (one line can't follow it; the long tail high notes need went
  17-27 dB too weak at 2-3 s).
- The page's on-screen keyboard plays louder the lower a key is clicked (velocity 20-127); the
  computer keys always play velocity 100. The owner plays from the page; the velocity graph is
  playable too (press it: soft at the left, hard at the right; `ui/custom.js`, checked by
  `panel.cjs`). Its pedal buttons (Soft, Sostenuto, Sustain; keys B, N, M) are on/off: a half
  pedal needs a MIDI pedal or a render.
- **Check a setting can be heard** (`tools/measure/settings.py`): the owner reported the Playing
  panel, Resonance and Stiffness as doing little, and measured they did (0-15 % at velocity 100;
  Resonance's strings 22-43 dB under the sound; Stiffness 1-2 % in the middle). Since then: Soft
  Attack runs to 600 % (an effect past 100 %: the felt's own swell is a few ms and inaudible),
  Stiffness to 800 %, Resonance to +24 dB with `kCoupling` 0.06 (was 0.015: the one change to the
  default sound, 0.6 dB in a pedalled tail, nothing without the pedal). Every description says
  what lower and higher do and where to listen (`paramInfo` in `ui/layout.json`): keep that up.
- **Dampers and the half pedal** (`PianoVoice::render`'s stages, `dStage`; docs/MODEL.md, Dampers):
  the damper lands after `damperDelayMs` (the KB's grands), falls at `damperRate` (a judgment, the
  same for every partial: KB §10.14) to `damperDepth` below key-up, then the residual rings at
  `damperRing` (a total). Depth and ring are the `harm*` samples set against the notes at the sfz's
  own mix (`tools/analyze_dampers.py` → `salamander_dampers.json` → `damper*` in the header). Lesson:
  `harm*` are the ring left after the damper lands, faded in, not a release recording (their level
  at the sfz's mix is 22-36 dB under the note whenever the key comes up); their late slope follows
  each layer's noise floor, so only harmL's first slope is kept. A half pedal scales every added
  rate by (1 − depth)², in the voices (`ctx.pedal()`) and, from CC64 in `processEvents`, the body
  and the free strings (`pedalDepthOf` mirrors the kit's mapping: keep them in step). An on/off
  pedal must stay as before. Voices end at −96 dBFS once landed (`kRingEndDb`). Measure with
  `tools/measure/dampers.py`; test `half-pedal`. Fast repeats at 14/s rise less in the bass (the
  damper hasn't landed by the next strike): expected, say so.
- Known gaps: the damper's own fall rate (not in the recordings). The recordings' late tails on top notes are partly mains hum (50 Hz
  and harmonics) and rumble: don't model those (the mechanics analysis leaves
  the hum's bins out).
- Mechanical noises (`tools/analyze_mech.py` → `releaseEnv`/`pedal*` tables)
  play through the body's band-noise bank. The release samples are
  normalised, so their level is the sfz's mix (−37 dB; pedal −20/−19 dB).
- The sympathetic string bank (`renderBank`, in `processGlobal`) drives a
  string only while its damper is up and it isn't sounding as a voice (voices
  set `sounding[note]` each block): a voice driving its own string would
  double it. Key and pedal changes reach it at their sample through a queue
  (`processEvents` sees the whole host block at once; `processGlobal` runs
  per control block): anything else that must follow events in
  `processGlobal` needs the same. The pedal's lift ring is calibrated
  against pedalD (`tools/measure/mechanics.py`); the note coupling
  (`kCoupling`) is a judgment (no two notes sound together in these recordings). Two measurements
  say what it doesn't do (docs/MODEL.md): the free strings above E6 ring 29 dB weaker than in the
  recordings (`tools/measure/freestrings.py`), and the pedal doesn't lengthen a note's aftersound
  as the VCSL Steinway's does (`tools/measure/pedal.py`: middle and treble ~1.0 against 1.4-1.6).
  Lessons: Resonance can't supply the pedal's effect (it overshoots the bass first); a kick from
  each strike to every free string, calibrated on the strings above E6, closed that gap but moved
  no pedal ratio and stayed 21-37 dB under a pedalled chord, so it was dropped. 10d6/piano-model's
  two-way physical coupling falls short the same way.
- Velocity: `Piano::velocityMap` is the one place velocity becomes tone layer
  and level; the strike and the page's graph (`ui/custom.js`, messages
  `vel.query` / `vel.point` / `vel.note`) both use it.
- `analyze.py` takes about 25 minutes on one core: run halves of the key list
  in parallel and combine them with `--merge` (see `main()`).
- Voices: one per key. A restrike hands the old vibration over to the new
  (it fades three times as fast as the new strike swells), so fast repeats
  can't cancel. **Restrike** (`string.restrike`, default 0 = that handover, bit-identical;
  docs/MODEL.md) adds the new strike to the old vibration instead: each old partial keeps
  a share (the felt's take, `kRestrikeFeltDb` 0.6 dB, measured on 10d6/piano-model by
  `tools/measure/restrike_felt.py`; it was a judgment of 6; the formula is in MODEL.md, Restrike). Modal components carry a
  tag (`mid`, the mode's index + 1; move it wherever components move, as `cull` does) and the
  kept part is folded into the new strike's component for the same mode (`foldOld`: one pole,
  one component, mic gains recomputed), so repeats don't add components; the rest (no modes,
  twins) is kept as components of its own and can pile up (MODEL.md has the numbers). It only works
  because a mode's frequency and decay don't depend on the layer: keep that so, or folds stop
  matching (they check, and fall back). Heard where old vibration is strong (loud then soft, fast uneven repeats); even repeats at 4/s and unpedalled playing change ~0 %: say
  so. `tools/measure/restrike.py` (`--felt0` with a `-DRESTRIKE_FELT_DB=0.f` build checks the sum);
  stress with `string.restrike=100`. Preset *Struck Again*; test `restrike-keep`. A voice ends when its total level is under −84 dBFS. The
  body ring lives in the synth, per key, and is damped from note and pedal
  events in `processEvents` (keys/pedal followed there), not by the voice.
- After any change to voices, notes or pedal handling, run
  `python3 synthkit/tools/stress.py build/piano_render 300 --keys 21-88 space.room=0` (and with `--mode overlap`; the kit's tool,
  API.md §10): random fast passages must all go silent after release.
  `--keys 21-88` keeps to the damped keys, `space.room=0` keeps the reverb's tail out.
- The top octave and a half (C6 up) is the weakest measured region (22 %; C8 42 %, D#7 32 %);
  C5 and nearby, long the weakest, is at 5.5 % since the recorded strike. Keys between the
  measured ones are ~25 % (holdout), which is what a real neighbouring key's recording, transposed, scores
  against them too (`neighbour.py`: 24.6 %): the strings' own variety, not something better interpolation can fix. Don't take it up as a gap
  (docs/TESTING.md); unevenness along the keyboard would be a fault, this distance isn't. Soft low-mid strikes (C4 layer 4) have a 62 Hz thump
  ~20 dB too strong (attack.py's worst case). The body ring is a few
  dB strong 0.4-1 s and weak at 2-3 s on many keys (one decay per band).
- **Partial Arp** (`parp.*`, `arp.*` before patchVersion 2; `PianoVoice::arpBlock`): a creative feature, not part of the
  measured piano. Off must stay bit-identical (`cmp` the renders). It scales each component's
  output gain per control block by its partial (`pnum`, set from `curPn` in `strike`), never its
  state. Its own RNG (`arpRng`): drawing from the voice's would move every beat and noise.
  Group Single + Width 0 is the first version's sound: keep it so (`cmp`). Boosting one partial
  alone sounds resonant and artificial to the owner; negative Boost (a notch, the default:
  −20 dB) or Octaves + Width sound more natural. `tests/partial-arp.json` and the *Harmonic Arp* / *Partial Notch* presets
  exercise it.
- **Touch Point** (`touch.*`; `PianoVoice::touchBlock`, `touchShare`; docs/MODEL.md, Touch Point): a
  creative feature, a finger on the strings. One term in `updatePoles` looked up by `pnum`, the same
  for all of a partial's components (never its modes one by one). Press 0 must stay bit-identical
  (`cmp`). Press, Point and Width are per-voice, per-block destinations. It is destructive, as on a
  string: what the finger takes doesn't come back, so a moving Point leaves less and less (say so;
  the Partial Arp is the non-destructive one). The body's ring, the strike and the sympathetic bank
  aren't touched unless Dry is up (`touch.dry`, `Piano::touchBody`: the owner asked for it as an
  option, not physics; *Felt Mute* uses it). Its display names are Press / Point / Width / Snap:
  `play.touch` (Touch, the velocity curve) is another thing. `tools/measure/touch.py` (no
  recordings). Presets *Octave Harmonics*, *Felt Mute*, *Late Touch*, *Chance Harmonics*; tests
  `touch-point`, `mod-touch`.
- **Listening Point** (`listen.*`; `PianoVoice::listenBlock`; docs/MODEL.md, Listening Point): a
  creative feature, where along the string the sound is taken. Its gain is multiplied into the
  Partial Arp's `pnGain` (output gain, never state), so it is the non-destructive one and can move
  while notes ring. c keeps the first half second's energy (`listenPow`, summed in `add`). Depth 0
  must stay bit-identical, and so must the Partial Arp's tests (`cmp`). A strike's new components
  take their gains at once (`struckFrom`) only while it is on. A still point is subtle; the movement
  is the sound: don't call a still setting strong. `tools/measure/listen.py`. Presets *Wandering
  Ear*, *Opening Ear*, *Bridge Pickup*; tests `listening-point`, `mod-listen`.
- **Key maps** (the Keys tab; custom state `keys`, `KeyMaps`; `keys.depth`; the `keyMap` widget;
  docs/MODEL.md, Key maps): per-key Tuning, Unison, Hammer, Level, Sustain, Dampers and Stiffness,
  judgments (not measured).
  Each moves its key away from the global settings, never replaces them. Neutral maps must stay
  bit-identical (`cmp`), and only non-neutral maps are saved. Every map that the free strings have
  (Tuning, Sustain, Dampers, Stiffness) reaches the key's own (`bank*K`, `bankCents`); Dampers
  also the body's ring (`dampBody`) and the strike noise. Voices read `maps`, a copy made once per
  host block in `processEvents`, not the custom state (2-4 % of the browser's time otherwise). The widget's state must be declared before `ctx.onCustom`, which calls back
  at once (a `let` after it threw on load). Age Piano's pattern is mirrored, seeded, in the presets
  *Neglected Upright*, *Needs a Tuner*, *Saloon Upright* (maps added later come from a second seed,
  so a preset's earlier maps don't move). **Preparations** (Point, Mute, Bolt, Wedge, Free; `Prep`,
  `prepOf`, `prepRatios`, `contactGains`; docs/MODEL.md, Preparations): read at the strike into
  `prepDb`/`prepRatio`/`prepGain` per partial number (`pnum`, as Touch Point), and by the free string
  (`bankPrep`, solved again only when drawn or when Depth moves an amount by over 1 %). The bolt is
  solved exactly (a point mass on a string), not a guess: keep the bisection's bracket ((n−1)π, nπ]
  (`boltRatio`, still used without a wedge: a bolt alone must stay as it was). A wedge (or wedge +
  bolt) is solved between the poles of cot(kx) + cot(k(1−x)) (`contactRatios`: one root between
  neighbouring poles; never merge near-coincident poles, the root between them is a node mode).
  Checked against Werner's measured prepared grand (CCRMA, CC BY 3.0; instrument-research's
  data/prepared_piano_measurements; keep the credit in README): `tools/measure/prepared.py` (class,
  lowest component, t20 against unprepared, pedal); *Measured Preparation* is built by
  `tools/make_werner_preset.py` (rerun it after changing how a preparation sounds). Lessons: the
  object changes which modes the hammer excites and the bridge hears (`contactGains`; with them 35
  of 43 notes take their recorded class, 32 without, `-DNO_PREP_GAINS`), but loudness is kept
  (`prepComp`, as `pointComp`), or *Bolted Gongs* fell 6 dB; a mute alone takes no gains (keep it
  bit-identical); Free's copies (`freeStr`) must move with components (`cull`, restrike); the
  treble's prepared notes ring longer than unprepared on Werner's grand (Sustain map in the preset);
  t20 isn't monotonic in the amount (the knock takes over), so the builder keeps its closest trial;
  the measured spectrum above the 6th partial is 30-60 dB down at velocity 80, so the research's
  fits come out 62 cents RMS from the recordings' components where their 1 ms pulse gives 37: not a
  solver error. Not modelled: a buzz or rattle, what an object does to the hammer's contact, Free
  in the sympathetic bank. Presets *Measured Preparation*, *Prepared Sonata*, *Rubber Piano*,
  *Bolted Gongs*; tests `prepared`, `prepared-gongs`, `prepared-measured`. A Dampers map at its top rings on: keep it out of
  `silentAfter` tests (the extreme test uses the quick end). `tools/measure/keymaps.py`; tests
  `key-maps`, `key-maps-extreme` (keys above E6 have no dampers: keep them out of `silentAfter`
  tests).
- **The kit's arpeggiator / sequencer** (`features.arp`, `arp.*`, docs/MODEL.md): Off must stay
  bit-identical (`cmp`). Played keys keep one voice per key; the kit's notes take their own
  voice (`allocateVoice` tells them apart by `playedPending`, counted in `processEvents`,
  since `NoteOn` has no arp flag). Arp notes lift their key's damper and hold it up each block
  (`arpUp`); `processGlobal` drops it when none does (`arpDampers`), never relying on
  `release()`. `arp.envMode` defaults to Off here (`kitDefault`). Tests: `kit-arp`, `kit-seq`,
  `kit-arp-pedal`, `migrate-v1`; presets *Arp Cascade*, *Sequencer Overtones*. Stress with
  Sequencer on needs Top Dampers All keys (lanes above E6 ring on, correctly).
- **Modulation** (`features.modSlots` 16, `standardLfos` 4, `shapes` 4; docs/MODEL.md): with no
  routes the piano must stay bit-identical (`cmp`). A parameter is a destination only where every
  reader can follow it: strike-time tone settings (per voice), the strings' decay settings, Touch Point,
  Listening Point and the Partial Arp (per voice, per block), Space and Resonance (global); the kit makes the phrase
  envelope one (global). Not Stiffness or Stretch (voices and the sympathetic bank must agree),
  not `play.*` (`processEvents` and the voice both map velocity). Changing the LFO or shape count
  moves Drift/S&H LFOs' random paths (*Tape Wow*'s render). Shape curves in presets must start and
  end level where they restart, or they click. Presets *Tape Wow*, *Tremolo Ballad*, *Living
  Hammer*, *Breathing Strings*, *Notch Sweep*, *Beat Pump*, *Tidal Arp*; tests `mod-*`.
- **The page** (`ui/layout.json`): tabs **Piano** (Playing, Tone, Strings, Space),
  **Keys** (Key Maps) and **Synthesis** (one wide accordion: Partial Arp, Touch Point, Listening Point, the kit's arp panels, LFOs, Shapes, the matrix,
  all folded but the matrix). Level, pan, transpose and the rest of the old Output panel are the
  kit's voice strip above the tabs (synthkit 8061b44: `{"kit": "master"}` shows only with
  `"voiceStrip": false`). New creative features go in the accordion.
- **Space** (`src/Reverb.h`, `space.*`): early reflections per space (image-source shoebox,
  built in `prepare`, played by `wa::Convolver`) and a 16-line feedback-network tail, so Decay,
  Size and Damping are continuous. Each space has its own instance; a change rings the old one out.
  Reverb (`space.room`) 0 must stay bit-identical to the dry piano: every measurement renders
  with it at 0. `prepare` still draws the old room's noise from the generator the noise bands'
  normalisation uses next: keep those draws. Levels are trimmed per space on a staccato chord
  (`trimDb`, `kWet`): after changing a space, `tools/space.py` gives the levels to re-trim from
  and the RT60s to report.
- Voices read parameters only in `render`, so the strike happens at the
  start of the first render after `start` (`pending`).
- **A note's level** (`MidiEvent::gain`: zones, echoes; docs/MODEL.md, Voices): the kit scales a
  voice by it; the synth applies it to what it plays for the note (body ring: `addBody` × gain²;
  release noise) from `noteGain[key]` (set in `processEvents`). Lesson: the kit scales the *whole*
  voice by the newest note's level at once, so a restruck voice (one per key) would drop what
  already rings: `strike` scales it by old ÷ new (`vGain`) first. API.md doesn't say this (a doc
  gap: what happens to a restarted voice's gain). Test `echo-restrike`. Pedal noises and the lift's
  ring are the part's, not a note's: they don't take it.
- **Multis** (`features.multi`; `multis/*.json`; docs/MODEL.md, Multis): each part is a whole piano.
  Factory multis turn **Pedal** (`tone.pedal`: the pedal's thump and lift ring alone, on top of
  Key & Pedal; its bottom is off; 0 dB bit-identical) off on every part but the first, and a layered
  part's Key & Pedal and Resonance to the bottom. Voices are inline patches where a preset's name
  would be confusing ("Grand", "Octave Down"). `--check` plays every multi; stress each with
  `--multi multis/<m>.json`; test `zone-quiet`. Layers cost a piano each (native demo: 8.2× alone,
  4.7-6.6× in the factory multis, before `src/Simd.h`): the browser was thought too slow for a
  layer (≈1.2× alone, but that was an unoptimised build; Release is ~14× on the demo), so
  layers are tested in the plugin: worth retrying in the browser. The kit's `bench-web.cjs` can't play a multi (a kit gap).
- **Space and the shared Room**: with `ctx.bus().shared` the own Space isn't fed (it rings out). The
  spaces are built once per process (`Reverb::shared`, a mutex natively; the browser's WASI build
  has no threads or `<mutex>`): keep each instance's tail a copy of the measured one, or renders
  with reverb stop being bit-identical (its modulation phasors advance during the measurement).
- **Sostenuto** (CC66, the kit's since 8061b44: it holds the caught voices, `released()` stays
  false): `processEvents` follows it for what lives in the synth (`sostDown`, `sostHeld`,
  `sustained`): a caught key's body ring and free string stay undamped until it lifts. Test
  `sostenuto`; `stress.py` changes both pedals.
- Kit gaps since closed: half-pedalling (`sk.halfPedal`, `ctx.pedal()`: used, above), sostenuto
  (used, above), keyboard velocity from where a key is clicked. Not yet used: release velocity
  (`ctx.releaseVelocity()`), greyed-out controls (`enabledWhen`, for Morph), `cc.N` mod sources,
  multis (`features.multi`), the shared Room and `MidiEvent::gain` (zones, echo), the EQ.
- Kit gaps found so far (candidates for synthkit PRs): velocity on the computer keys (always
  100), API.md silent on a restarted voice's gain (applied to the whole voice, at once), `bench-web.cjs`
  without multis, a part's own name in a multi file (other than an inline patch's), parameter
  access in `Voice::start`, an arp flag on the `NoteOn` that `allocateVoice`
  sees (`StartInfo::arp` comes only after the slot is chosen), a way for the page to show that one control
  holds others (Morph: greyed-out knobs), a random seed per LFO that
  doesn't depend on how many LFOs and shapes there are. API.md doesn't say that an
  event's `.sample` counts from the host block's start, nor that
  `processEvents` runs once per host block and `processGlobal` once per
  control block (found by rendering at different block sizes).

## Fresh workspace

A new session starts without the toolchains. Install them first (Ubuntu; the
same script CI uses):

```
git submodule update --init
synthkit/tools/ci/deps.sh native && synthkit/tools/ci/deps.sh web && synthkit/tools/ci/deps.sh plugin
```

Playwright/Chromium for the browser test: usually preinstalled (try
`NODE_PATH=$(npm root -g)`), else `npm install --no-save playwright@1.48.2 &&
npx playwright install --with-deps chromium`. synthkit's CLAUDE.md has more
(pluginval, a local JUCE checkout).

## Commands

```
cmake -S . -B build -G Ninja && cmake --build build
./build/piano_render --check . --out build/renders
./build/piano_render tests/chord.json --out x.wav
./build/piano_render --params

# browser page (API.md §11)
cmake -S . -B build-web -G Ninja -DCMAKE_TOOLCHAIN_FILE=synthkit/cmake/wasm32-wasi.cmake && cmake --build build-web
node synthkit/web/test/browser-test.cjs build-web/web/piano.html build-web/test tests/chord.json

# plugins (API.md §12)
cmake -S . -B build-plugin -G Ninja -DSYNTHKIT_PLUGIN=ON -DSYNTHKIT_WEB_UI_DIR=$PWD/build-web/web && cmake --build build-plugin
```

## CI

Every PR: native checks, the browser page (Chromium test + browser-vs-native
comparison), a Pages preview linked on the PR, and plugin builds for Windows,
macOS and Linux (plugin check, pluginval, auval) with a zip per OS. A `v*` tag
publishes a release. The steps live in `synthkit/tools/ci/`.
