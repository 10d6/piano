# Piano — notes for Claude

Piano is a synth built on synthkit (the `synthkit/` submodule, pinned).
The owner plays it and gives feedback; Claude writes the code and opens PRs.
The owner tests via the PR's GitHub Pages preview, and installs the plugin zips
from CI at milestones.

## Ground rules

1. **`synthkit/API.md` is the contract.** Work in this repo needs only that
   page plus this repo (`synthkit/PAGE.md` says what the kit's page gives a player). Don't read synthkit's source to build the synth; if
   the page is missing something, note it and fix the doc in a synthkit PR.
2. **Don't edit `synthkit/` here.** Kit changes go to the synthkit repo; this
   repo then moves the submodule to the new commit in its own PR.
3. **Real-time safety** (API.md §4a, its last subsection, Real-time rules): no allocation, locks, I/O or exceptions
   in `start`, `release`, `render`, `processGlobal`, `processEvents`, `tune`,
   `allocateVoice`. Allocate in `prepare`. No `throw`/`catch` anywhere.
4. **Stable identifiers.** Parameter IDs, `synth.json` `id`, `pluginCode`,
   `vendorCode`, `bundleId` and the order of `links` never change once released (add at the end). Patches store real
   units. Choices are append-only (patches store the index: `tone.piano`).
5. **Verify by rendering** before every PR: `--check` passes, and listen to
   (or look at) the renders when the change is audible.
6. Escape hatches and custom state (API.md §4, §5a) are the way to do unusual
   things. A feature moves into the kit when a second synth needs it.
7. **Porting a browser sketch?** Use the Web Audio blocks (`sk::wa`, API.md
   §8a), which match the browser's nodes sample for sample, and compare the
   port's renders with the sketch's. Input from the page that isn't a
   parameter is a message (§9b); a look of the synth's own is `ui/page.js`
   (§9a), with `ui/style.css` for styling either page.

## Where things are written down

Each fact lives in one place; this file holds the rules and lessons for working here and points
to the rest.

- `docs/MODEL.md`: how each part is modelled and measured, with its numbers (the reference).
- `docs/TESTING.md`: how it's tested, today's numbers per piano, what to run after which change,
  the known gaps.
- `README.md`: the short version for players, the attribution, and the measurement pipeline's
  commands and rerun order.
- `tools/measure/README.md`: what each measurement answers and what healthy looks like.

Keep all four current with every change to the model or the tests: a PR that changes the sound
updates the numbers it changes, in the one place they live.

## Invariants: check with `cmp`

- **CI checks it**: `.github/workflows/identical.yml` runs `tools/identical.sh` on every PR, the
  PR's renders against its base branch's and its `-DPIANO_SIMD_SCALAR` build against its SIMD one
  (docs/TESTING.md, Renders stay identical). A PR meant to change the sound gets the
  `sound-change` label, and its list of differing renders is the review: only what the change
  should reach may differ. Run it locally before pushing (main built in a worktree), not against
  renders saved from an older main.
- **Defaults are the measured piano, bit for bit.** Every control that departs from it (the list
  is in docs/TESTING.md, Controls that change the model) must render byte-identical at its
  default. A change to one piano leaves the others bit-identical.
- **Generated headers are never edited by hand**: `src/PianoData.h`/`PianoStrike.h` (the
  Salamander) and `src/<Name>Data.h`/`<Name>Strike.h` come from `tools/make_header.py`. The
  Salamander's committed headers were converted from the single-piano ones, not regenerated
  (regenerating moves 4 lines of `noiseLevels`: the solver differs by scipy version), and predate
  `make_header.repair`'s robust line: keep them.
- **Speed changes are bit-identical.** The inner loops are explicit SIMD (`src/Simd.h`: the voice's
  partials, the sympathetic bank, the body's band noise, the reverb's network; docs/MODEL.md, The
  partials). They do the scalar code's operations in its order (lane sums as pairs, a − b as
  a + b · (−1) only where that is the same number, no fused multiply-adds). `tools/identical.sh`
  covers `--check`'s WAVs, renders at `--block` 1, 7, 37 and `--sr 44100` (the leftover-sample
  paths), and the `-DPIANO_SIMD_SCALAR` build. Profile with `perf` (`linux-tools-generic`; `--call-graph
  dwarf`). Builds default to Release (CMakeLists.txt): an unoptimised page is 5-6× slower, so
  never report `bench-web.cjs` from one. Lesson: interleaving more voice lanes (16 a pass) gained
  nothing; the voice loop is bound by its shuffles, not latency.
- **Presets are embedded at build time**: rebuild before `--check` after editing one.
- **Licences.** The Salamander recordings are CC BY 3.0: keep the attribution in README and in
  the plugin/release notes. Keep the Iowa set's credit, Werner's (CC BY 3.0)
  and the bitKlavier Grand's (CC BY 4.0) in README and the release notes. A new
  piano's licence mustn't add conditions beyond CC BY.

## Working on the sound

- **Work against the perceptual distance** (`tools/measure/perceptual.py`, docs/TESTING.md):
  it agrees with the owner's ears on 7 of 8 fixes in the history and with two blind listening
  tests (rank correlation −0.59; −0.78 for the recorded strike). Use it on a branch instead of
  asking the owner to listen; listening tests (`tools/listen/make_test.py`) are for PRs, with most
  trials in the middle and upper range (the owner rarely hears the low bass alone, and rates it
  least reliably: there, trust the distance, and never let the bass get further from its
  recordings). It gives body-ring changes little weight, and can't tell noise from tone within a
  band: check those with `between.py` too, and judge the treble with `between.py` as well as the
  band levels (a band's total can be right with its energy in the wrong place).
- After any change to the sound, run `tools/measure/run_all.py` (about 1.5 minutes) and
  `synthkit/web/test/bench-web.cjs`, and report them. For one note in detail,
  `tools/measure/partials.py --key K --layer L` separates data problems from engine problems.
  Compare per mic and averaged over ~0.2 s: single mono snapshots are thrown off by beating and
  the mics' phase.
- After any change to voices, notes or pedal handling, run
  `python3 synthkit/tools/stress.py build/piano_render 300 --keys 21-88 space.room=0` (and with
  `--mode overlap`; the kit's tool, API.md §10): random fast passages must all go silent after
  release. `--keys 21-88` keeps to the damped keys, `space.room=0` keeps the reverb's tail out.
  Other pianos: `tone.piano=N`, with `--tail 12` for the Knight and `--tail 8` for the 1890s
  Steinway (their released bass rings for seconds, as recorded). Each factory multi: `--multi
  multis/<m>.json`. With the Sequencer on, Top Dampers All keys (lanes above E6 ring on, correctly).
- **When the owner hears something wrong**, measure the recording and the model on the same
  quantity first (docs/MODEL.md, When the owner hears something wrong): of three reports, one was
  the sample, one an engine fault, one the key choice.
- **Check a setting can be heard** (`tools/measure/settings.py`, `keymaps.py`, `surfaces.py`):
  the owner reported the Playing panel, Resonance and Stiffness as doing little, and measured they
  did. Check a new control's size with the distance before calling it strong, and say when it is
  subtle. Every description says what lower and higher do and where to listen (`paramInfo` in
  `ui/layout.json`): keep that up.
- The measurement pipeline (commands, order, what to rerun after what) is in README, Measurement
  data; the checks per kind of change in docs/TESTING.md, What to run after which change.
- Known gaps are in docs/TESTING.md. Two things not to take up as gaps: the keys between the
  measured ones (~25 % from their recordings, as far as a real neighbouring key's recording,
  transposed: `neighbour.py`; unevenness along the keyboard would be a fault, this distance isn't),
  and the recordings' mains hum and rumble in the top notes' late tails (don't model them; the
  analyses leave the hum's bins out).

## The pianos

- **Six** (`tone.piano`; docs/MODEL.md, Other pianos): the Salamander's Yamaha C5 (default), the
  Iowa Steinway B, VCSL's Kawai grand, Knight upright and 1890s Steinway B, and the bitKlavier
  Grand (a Steinway D, `steinwayd`, its lip mic pair). The engine reads every
  measured table through a `piano_data::Instrument` (`src/PianoCommon.h`, `src/Instruments.h`): the
  synth's `inst` (per host block), each voice's `vd` (per strike). Each piano adds ~1.6 MB to the
  page, each further microphone position 1.4 MB (16.6 MB with six pianos, three positions and the modelled ones).
- Tools open recordings through `tools/piano_source.py` and take any set's directory (`--sal`
  too). A piano with fewer layers is measured at its own and spread over the engine's 16 by
  `make_header.py` (`virtual`); the measurement scripts number layers as the engine does
  (`common.measured`). VCSL's file names slip: read them through instrument-research's audit
  (found at `$PIANO_RESEARCH` or beside this repo; `tools/fetch_vcsl_pianos.sh` there fetches the
  recordings).
- **A new piano**: docs/MODEL.md, Adding a piano. Audit the recordings first (mislabelled,
  normalised, separate-take and short takes all turned up); choose the 30 keys by checking for
  outlier recordings, since a key between measured ones plays the nearer one's modes. Run
  `analyze_releases.py` after `level_piano.py` (the key noise is stored at the piano's level).
- Lessons per piano (details in MODEL.md):
  - `make_header.repair` is a robust line: the old one compounded, and the Iowa piano's top keys
    played up to 755 cents sharp.
  - Iowa: its soft takes sit ~20 dB over a reverberant room: align with `Iowa.trim`. A piano with
    fewer layers takes its loudest layer's body ring, moved band by band by its own partials
    (`analyze_body.py`; below C3, C3's, `make_header.py`): with C3's softer layers the bass rang
    10-23 dB loud at 2-8 kHz, likely the rattle the owner heard. Its weak bass fundamental is the
    piano's and the recording's, not a fault.
  - Level (`level_db`, `tools/level_piano.py`): as loud by ear as the Salamander's layer 16, median
    key; matching summed partial power left the Iowa piano 2-3 dB quiet, which the owner heard.
    It matches the loudest layer only: check loudness by velocity against the Yamaha.
  - Kawai: its layers are separate takes, so shared modes fit only part of its middle; its key
    release and dampers are its own (`damperFall`, blended by layer in the bass; null for the
    Salamander and Iowa: `damperRate`'s judgment); `dampers.py --sal <kawai>` checks it.
  - Knight: its release takes have no velocity (`RELEASE_DYN`, a judgment); its dampers are weak,
    as recorded.
  - 1890s Steinway: the source normalised its notes, so `LAYER_DB` restores the layers from its
    unnormalised release takes (`Rel/`), which `RELEASE_DB` puts on the notes' scale. G♯4's
    beating unisons spread a "wow" to F♯4-G4 until F♯4 was measured instead.
  - Steinway D: right at every layer, it still dropped out *between* two (C6 by 8.6 dB): its layers
    balance a partial's modes differently, so the engine plays the nearer layer's modes whole
    (`partialEarly`). The pianos with 2-4 layers had it worse (the Kawai's A1 by 14 dB, blended across
    wide gaps): `make_header.morph` blends their modes as complex amplitudes, one set turned to agree
    with the other; taking the nearer set whole cured the dropouts but jumped halfway. After adding a piano, sweep every velocity (`tools/measure/sweep.py`), not only the
    layers' own: the distance and `compare.py` render only those. Its top keys' pitch needed the
    fundamental and the stiffness line (`top_b`); its key releases' level is lost.
  - Microphone positions (`mic.*`; MODEL.md, Microphone positions): Lip (default), Harp, Stage Lid, House, all recorded.
    A position shares the lip's partials and modes and has its own gains: change the lip's tables and every position
    is measured again (`make_header.py` refuses otherwise). Lessons: check blends with `sweep.py --params` as well as
    each position (a phase relation that wandered between layers made blends drop out by 10 dB while each
    position alone was right); a median over layers hid single layers gone wild (140 dB), so check per layer.
    Not the free strings: they already carry the position's tone. Choice 0 is
    As Recorded (the D's lip).
  - Modelled positions for the other grands (`tools/model_positions.py`, `src/Modelled.h`; MODEL.md, Modelled
    positions): always labelled as modelled. Computed from the finished headers: rerun after any grand's or position's
    tables change. Lessons: adding the D's whole change per partial would make a piano more uneven than any recording (keep
    `share` of its own, replace the rest); don't read a decay where the D has only its hall's floor (a 49 Hz hum after
    release, caught by `silentAfter`).

## The engine, part by part: rules and lessons

Descriptions and numbers are in docs/MODEL.md under each part's name.

- **Partials are modes** where `tools/analyze_modes.py` fitted them (1-6 decaying sinusoids per
  partial, shared by all layers); the rest (mostly the top treble) keep the older
  prompt/burst/aftersound/beat description. `choose_modes.py` decides per key. Lessons: the
  stiff-string line is far off in the bass (A0's partials reach 2 semitones sharp of it; follow
  them up the series, `refine_long`); modes that nearly cancel can't survive the header's
  quantisation (merge twins, refuse cancelling sets); a fit that starts late (the bass's long
  window) must not let fast modes grow back towards the strike; the noise analysis must keep
  subtracting the older description (with its burst), or a partial's first milliseconds become
  knock (heard as attack noise on C5/D#5, which the distance missed). Never scale a partial's
  modes one by one: they were fitted to add up (the soft pedal made C4 2 dB louder that way).
- **The strike is recorded from A2 up** (`analyze_strike.py` → `<piano>_strike.npz` →
  `PianoStrike.h`), band noise below (masked by the partials; recorded, it was no better). It
  isn't noise (waveform correlation 0.9-0.99 between layers): as noise it was heard as hiss.
  Lessons: fit the velocity shelf on unweighted bands (weighting by level hid the 2-8 kHz change
  that `velocity.py` shows); a flexible shelf, timing gains or per-layer offsets didn't help, only
  more stored layers would. Never notch the mains hum out of a signal that is kept (only out of
  measurements): a 5 Hz-wide notch smears the attack into faint 50 Hz-harmonic tones for hundreds
  of ms. `tools/listen/ab_strike.py` makes the A/B.
- **Band noise** (the strike below A2, the body's ring, the mechanism): 2 RBJ band-pass stages and
  a 4th-order low-pass at `kNoiseLpRatio` × the lower edge; plain band-passes spill a top key's
  knock upward as hiss no gain can undo, lower ratios dig notches at the octave edges. Gains are
  solved in dB (`solve_gains`): in power a quiet band switched its loud neighbour off. Levels are
  smoothed across the 16 layers (`smooth_layers`): per-layer fits jumped 20 dB, heard as white
  noise on some velocities only; calibration measures layers 4, 8, 12, 16 for the same reason. The
  strike's noise is measured between the partials only where they stand well apart (from about
  G#3): counting the bass's partial spill as knock made A1-A2 noisy and fast repeats lose their
  rise. `calibrate_noise.py` skips keys with a recorded strike, so today it changes nothing.
- **The body's ring** lives in the synth, per key, damped from note and pedal events in
  `processEvents`, not by the voice. It is mostly strings, but the recorded ring sounded no
  different to the owner, so it stays band noise. Calibrating its level and decay over the first
  second was tried and dropped.
- **Hammer: Hardness, Strike Point, Strike Depth** (`tone.*`). Strike Point 12 % is bit-identical at
  any Depth. Rerun `analyze_hammer.py` and `analyze_point.py` after `analyze.py`/
  `analyze_modes.py`. Lessons: one x for every key puts the comb a quarter period off by the 25th
  partial; undoing notches deeper than the recordings' raises single partials clear of their
  neighbours (a comb-filter ring: PR #11's did); a floor added under sin² everywhere flattens the
  low partials' tilt, so it starts past the first antinode; deeper notches alone are barely
  audible, so an audible Depth has to widen them; loudness is kept by `pointComp` from the first
  half second's energy, since power at the strike alone overcounts fast modes.
- **The hammer, simulated** (`tools/hammer_sim.py`: `check`, `fit` → `salamander_hammer_sim.json`,
  `surfaces` + `report`; then `tools/measure/surfaces.py`). Lessons: the felt's fit is good from
  A0 to D#5 and poor above, so judge surfaces from C2 to C5; a contact's length isn't a usable
  measure of hardness, nor is the 12 dB corner on the hard side, so variants are defined by K, p
  and mass; the explicit step can't follow a contact stiffer than the rate allows (`simulate`
  reports `stable`; `rigid()` sets the stiffest it can); the parameters trade against each other
  (only the force's spectrum is pinned). A hard tip (a tack) is a moderate Edge, not a sound of
  its own; left unexplored: a sound that outlasts the strike (a loose part buzzing).
- **The hammer's surface: Edge, Weight, Core, Morph + Material** (`hammer.*`; `strike`,
  `surfDbAt`, `surfComp`): the simulated hammer as three curves (`analyze_surface.py` →
  `salamander_surface.json`). Hardness is the owner's to keep as it is. Morph on: Material sets the
  three and their own values aren't read (the owner's design). **Planned**: grey Edge, Weight and
  Core out while Morph is on, with the kit's `enabledWhen` (API.md §9; the owner agreed). The Material stops (`kMaterial`) are a judgment. `surfComp` is its own loop:
  don't fold it into `pointComp`'s, which must stay bit-identical. Lessons: the felt's spectrum is
  a cliff (−12 (f/f12)^γ), not a corner and a slope; one γ for every key made C4-C5 twice as strong
  as their own simulation; shared curves, not per-key ones, or neighbouring keys answer unevenly;
  check Edge partial by partial, not by band levels (it starts partials the default leaves under
  its range); Weight at 50/200 % is subtle: don't call it strong. Stress with
  `hammer.edge=100 hammer.weight=30 hammer.core=60`.
- **Wear and Uneven** (`hammer.wear`, `hammer.uneven`): judgments. Uneven's two numbers per key
  come from a hash (`keyRandom`: never the voice's generator). Lesson: linear, they did little
  (Edge does little at its low end), hence the roots. Uneven is subtle below about 50 % (say so).
- **Soft Pedal** (`play.softpedal`): no recordings with it down. The felt (`kUnaFelt`) is a
  judgment; the unison part (`kUnaPrompt*Db`, `kUnaAfter*Db`, `kUnaRate`) is sized on 10d6/piano-model (`tools/measure/unacorda.py`, against a
  `-DUNA_FELT=0.f` build; clone and build piano-model beside this repo). Lesson: missing a string
  holds the note down through the prompt sound, lifting it only from ~1.5 s, so the gain moves at a
  fixed slow rate. The gain over time is a second, faster-fading copy of each component in
  `PianoVoice::add` (`unaEarly`/`unaLate`/`unaExtra` are set only while a strike adds partials).
- **Stiffness and Overtone Decay** (`string.*`): `partialRatio` scales B and the `dev` offsets
  together (voices at the strike, the bank when it changes); `overtoneDecayDb` is applied in
  `updatePoles` and `bankPoles`. Don't fit a b1 + b3 f² loss law (it doesn't fit these decays).
- **Dampers and the half pedal** (`PianoVoice::render`'s stages, `dStage`): lands after
  `damperDelayMs`, falls at `damperRate` (a judgment) or the piano's own `damperFall`, to
  `damperDepth`, then the residual at `damperRing`. Lesson: `harm*` are the ring left after the
  damper lands, faded in, not a release recording; their late slope follows each layer's noise
  floor, so only harmL's first slope is kept. A half pedal scales every added rate by
  (1 − depth)², in the voices (`ctx.pedal()`) and, from CC64 in `processEvents`, the body and the
  free strings (`pedalDepthOf` mirrors the kit's mapping: keep them in step). An on/off pedal must
  stay as before. Voices end at −96 dBFS once landed (`kRingEndDb`). Fast repeats at 14/s rise less
  in the bass (the damper hasn't landed by the next strike): expected, say so.
- **Mechanical noises** (`analyze_mech.py` → `releaseEnv`/`pedal*`) play through the body's
  band-noise bank. The Salamander's release samples are normalised, so their level is the sfz's
  mix (−37 dB; pedal −20/−19 dB).
- **The sympathetic string bank** (`renderBank`, in `processGlobal`) drives a string only while
  its damper is up and it isn't sounding as a voice (voices set `sounding[note]` each block: a
  voice driving its own string would double it). Key and pedal changes reach it at their sample
  through a queue (`processEvents` sees the whole host block at once; `processGlobal` runs per
  control block): anything else that must follow events in `processGlobal` needs the same.
  `kCoupling` is a judgment. Lessons: Resonance can't supply the pedal's lengthening of a note's
  aftersound (it overshoots the bass first); a kick from each strike to every free string closed
  the free strings' gap above E6 but moved no pedal ratio, so it was dropped; piano-model's
  two-way coupling falls short the same way.
- **Scales** (the kit's, API.md §4c; MODEL.md, Sympathetic resonance): two numbers per note. `note` is the key (key maps,
  what's held, its noises, `sounding`); `str` / `strOf[key]` is the string it plays: every measured table, the stretch and
  the damper are read by that. `tune` returns only the piano's own offset. After touching either, run
  `tools/measure/scales.py`.
- **Velocity**: `Piano::velocityMap` is the one place velocity becomes tone layer and level; the
  strike and the page's graph (`ui/custom.js`, messages `vel.query` / `vel.point` / `vel.note`)
  both use it.
- **Memory** (MODEL.md, Memory and size): the voices' components live in `ComponentPool`; call `room(n)` before adding
  any, and don't keep a pointer into `re`, `im`… across it (the block may move). Nothing big goes in
  `PianoVoice`: there are 2 048 of them. The strikes are packed (`tools/strike_code.py`): `strikeData` is empty until
  `prepare`. Lesson: the test suite passed with a pool that ran out under all 88 keys at once: check extremes.
- **Voices**: one per key; voices read parameters only in `render`, so the strike happens at the
  start of the first render after `start` (`pending`). A restrike hands the old vibration over to
  the new (it fades three times as fast as the new strike swells), so fast repeats can't cancel.
  A voice ends when its total level is under −84 dBFS.
- **Restrike** (`string.restrike`; `strike`, `foldOld`; formula in MODEL.md): modal components
  carry a tag (`mid`, the mode's index + 1; move it wherever components move, as `cull` does), and
  the kept part folds into the new strike's component for the same mode, so repeats don't add
  components; the rest (no modes, twins) can pile up. It only works because a mode's frequency and
  decay don't depend on the layer: keep that so, or folds stop matching (they check, and fall
  back). `kRestrikeFeltDb` 0.6 dB is measured on piano-model (`restrike_felt.py`). Heard where old
  vibration is strong; even repeats at 4/s and unpedalled playing change ~0 %: say so.
  `restrike.py --felt0` with a `-DRESTRIKE_FELT_DB=0.f` build checks the sum; stress with
  `string.restrike=100`.
- **A note's level** (`MidiEvent::gain`: zones, echoes): the synth applies it to what it plays for
  the note (body ring: `addBody` × gain²; release noise) from `noteGain[key]`. Lesson: the kit
  scales the *whole* voice by the newest note's level at once, so a restruck voice would drop what
  already rings: `strike` scales it by old ÷ new (`vGain`) first. Pedal noises and the lift's ring
  are the part's, not a note's: they don't take it.
- **Sostenuto** (CC66, the kit's: it holds the caught voices, `released()` stays false):
  `processEvents` follows it for what lives in the synth (`sostDown`, `sostHeld`, `sustained`).
- **Partial Arp** (`parp.*`, `arp.*` before patchVersion 2; `PianoVoice::arpBlock`): scales each
  component's output gain per block by its partial (`pnum`, set from `curPn` in `strike`), never
  its state. Its own RNG (`arpRng`): drawing from the voice's would move every beat and noise.
  Group Single + Width 0 is the first version's sound: keep it so. Boosting one partial alone
  sounds resonant and artificial to the owner; the notch (the default) or Octaves + Width sound
  more natural.
- **Touch Point** (`touch.*`; `touchBlock`, `touchShare`): one term in `updatePoles` looked up by
  `pnum`, the same for all of a partial's components. Destructive, as on a string: a moving Point
  leaves less and less (say so). Dry (`Piano::touchBody`) is the owner's option, not physics. Its
  display names are Press / Point / Width / Snap: `play.touch` (Touch, the velocity curve) is
  another thing.
- **Listening Point** (`listen.*`; `listenBlock`): its gain multiplies the Partial Arp's `pnGain`
  (output gain, never state), so the Partial Arp's tests must stay bit-identical too. c keeps the
  first half second's energy (`listenPow`, summed in `add`). A strike's new components take their
  gains at once (`struckFrom`) only while it is on. A still point is subtle; the movement is the
  sound.
- **Key maps** (the Keys tab; custom state `keys`, `KeyMaps`; `keys.depth`; the `keyMap` widget):
  judgments. Each moves its key away from the global settings, never replaces them; only
  non-neutral maps are saved. Every map the free strings have (Tuning, Sustain, Dampers,
  Stiffness) reaches the key's own (`bank*K`, `bankCents`); Dampers also the body's ring
  (`dampBody`) and the strike noise. Voices read `maps`, a copy made once per host block in
  `processEvents`, not the custom state (2-4 % of the browser's time otherwise). The widget's state
  must be declared before `ctx.onCustom`, which calls back at once (a `let` after it threw on
  load). Age Piano's pattern is mirrored, seeded, in *Neglected Upright*, *Needs a Tuner*, *Saloon
  Upright* (maps added later come from a second seed, so a preset's earlier maps don't move). Keep
  keys above E6 (no dampers) and a Dampers map at its top out of `silentAfter` tests.
- **Preparations** (Point, Mute, Bolt, Wedge, Free; `Prep`, `prepOf`, `prepRatios`,
  `contactGains`): read at the strike into `prepDb`/`prepRatio`/`prepGain` per partial number, and by the free string (`bankPrep`,
  solved again only when drawn or when Depth moves an amount by over 1 %). The bolt is solved
  exactly: keep the bisection's bracket ((n−1)π, nπ] (`boltRatio`, still used without a wedge: a
  bolt alone must stay as it was). A wedge is solved between the poles of cot(kx) + cot(k(1−x))
  (`contactRatios`); never merge near-coincident poles (the root between them is a node mode).
  Rerun `tools/make_werner_preset.py` after changing how a preparation sounds, then
  `tools/measure/prepared.py`. Lessons: `contactGains` (35 of 43 notes in their recorded class, 32
  without, `-DNO_PREP_GAINS`) must keep loudness (`prepComp`), or *Bolted Gongs* fell 6 dB; a mute
  alone takes no gains (keep it bit-identical); Free's copies (`freeStr`) must move with
  components (`cull`, restrike); t20 isn't monotonic in the amount, so the builder keeps its
  closest trial; the research's fits come out 62 cents RMS from the recordings because the
  measured spectrum above the 6th partial is faint, not from a solver error.
- **The kit's arpeggiator / sequencer** (`features.arp`, `arp.*`): played keys keep one voice per
  key; the kit's notes take their own (`allocateVoice` tells them apart by `playedPending`,
  counted in `processEvents`, since `NoteOn` has no arp flag). Arp notes lift their key's damper
  and hold it up each block (`arpUp`); `processGlobal` drops it when none does (`arpDampers`),
  never relying on `release()`. `arp.envMode` defaults to Off here (`kitDefault`).
- **Modulation** (16 routes, 4 LFOs, 4 Shapes): a parameter is a destination only where every
  reader can follow it (MODEL.md's table). Not Stiffness or Stretch (voices and the sympathetic
  bank must agree), not `play.*` (`processEvents` and the voice both map velocity). Changing the
  LFO or shape count moves Drift/S&H LFOs' random paths (*Tape Wow*'s render). Shape curves in
  presets must start and end level where they restart, or they click.
- **Space** (`src/Reverb.h`, `space.*`): `prepare` still draws the old room's noise from the
  generator the noise bands' normalisation uses next: keep those draws. Levels are trimmed per
  space (`trimDb`, `kWet`): after changing a space, `tools/space.py` gives the levels to re-trim
  from and the RT60s to report. The spaces are built once per process (`Reverb::shared`, a mutex
  natively; the browser's WASI build has no threads or `<mutex>`): keep each instance's tail a copy
  of the measured one, or renders with reverb stop being bit-identical. With `ctx.bus().shared`
  (a multi's Room) the own Space isn't fed.
- **Multis** (`features.multi`; `multis/*.json`): each part is a whole piano. Factory multis turn
  **Pedal** (`tone.pedal`) off on every part but the first, and a layered part's Key & Pedal and
  Resonance to the bottom. Voices are inline patches where a preset's name would be confusing.
  The counter multis' second voice plays other keys, so only its Pedal is off. **Links**
  (`synth.json`; MODEL.md, Multis, says what is left out and why): Strike Point, Sustain and Unison
  are the owner's defaults. `--check` plays every multi; tests `zone-quiet`, `multi-linked`,
  `counter-*`; the page's part is `multi-page.cjs`. Layers were judged too slow for the browser on
  an unoptimised build: worth retrying (`bench-web.cjs` can't play a multi: a kit gap).
- **The page** (`ui/layout.json`): tabs **Piano** (Playing, Tone, Strings, Space), **Keys** (Key
  Maps) and **Synthesis** (one wide accordion: Partial Arp, Touch Point, Listening Point, Hammer
  Surface, the kit's arp panels, LFOs, Shapes, the matrix, all folded but the matrix). Level, pan,
  transpose and the rest are the kit's voice strip above the tabs. New creative features go in the
  accordion. The owner plays from the page: the on-screen keyboard plays louder nearer a key's
  front edge (velocity 20-127), the computer keys always velocity 100, and the velocity graph is
  playable (`ui/custom.js`, checked by `panel.cjs`). Its pedal buttons (Soft, Sostenuto, Sustain;
  keys B, N, M) are on/off: a half pedal needs a MIDI pedal or a render.

## Kit gaps

- Closed, and used: half-pedalling (`sk.halfPedal`, `ctx.pedal()`), sostenuto, keyboard velocity
  from where a key is clicked, multis (`features.multi`), the shared Room and `MidiEvent::gain`.
- Closed, not yet used: release velocity (`ctx.releaseVelocity()`), greyed-out controls
  (`enabledWhen`: planned for Morph), `cc.N` mod sources, the EQ.
- Open (candidates for synthkit PRs): velocity on the computer keys (always 100); API.md silent on
  a restarted voice's gain (applied to the whole voice, at once); `bench-web.cjs` without multis;
  a part's own name in a multi file (other than an inline patch's); parameter access in
  `Voice::start`; an arp flag on the `NoteOn` that `allocateVoice` sees (`StartInfo::arp` comes
  only after the slot is chosen); a random seed per LFO that doesn't depend on how many LFOs and
  shapes there are. API.md doesn't say that an event's `.sample` counts from the host block's
  start, nor that `processEvents` runs once per host block and `processGlobal` once per control
  block (found by rendering at different block sizes).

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
publishes a release. The steps live in `synthkit/tools/ci/` (`ci.yml` is
generated from synthkit's template). This repo's own workflow,
`identical.yml`, compares the renders with the base branch's (above,
Invariants); it reruns when the `sound-change` label is added or removed.
