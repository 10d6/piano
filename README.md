# Piano

A modelled piano built on [synthkit](https://github.com/10d6/synthkit). It
runs in the browser (one ~24 MB HTML file) and as a VST3 / AU plugin. It plays six measured
pianos, chosen with **Piano** (Tone): the Salamander's Yamaha C5 (the default, described below),
the University of Iowa's Steinway B, VCSL's Kawai grand, VCSL's Knight upright, VCSL's 1890s
Steinway B and Princeton's bitKlavier Grand, a Steinway D (**Other pianos**, below).

How it's modelled, in detail: [`docs/MODEL.md`](docs/MODEL.md). How it's
tested against the real piano: [`docs/TESTING.md`](docs/TESTING.md).

Each key is a bank of decaying sine partials, and everything about them is **measured from
recordings of a real piano**. The one thing taken from the recordings as sound is each key's
strike, 0.3 s with its partials removed (below):

- partial frequencies, from each string's stiffness (inharmonicity), and the
  instrument's stretch tuning (bass up to 22 cents flat, top octave up to 34 sharp);
- each partial as its **modes**: the unison's strings and their polarisations, 1-6 decaying
  sinusoids, each with its own frequency and decay, the same at every velocity, with a level
  and phase per velocity and microphone (`tools/analyze_modes.py`). They are fitted to the
  recordings' envelopes at once, all 16 velocities together, with the engine's own swell and
  the analysis window applied to the model, so the prompt sound, the aftersound and the
  beating come out as the recordings have them rather than being measured one by one. In the
  bass the partials are followed up the series to where they really are (A0's reach two
  semitones sharp of the stiff-string line). Where the modes don't follow a partial better
  than the older description below, mostly in the top treble, it keeps that;
- otherwise, each partial's two-stage decay (the fast "prompt" sound, then the slow
  "aftersound") and the aftersound's beating (the unison strings drifting),
  measured separately for soft, medium and loud strikes, since softly struck
  notes sustain relatively longer;
- each partial's first burst at the strike: a short transient above its
  decay line, gone within a fraction of a second;
- each partial's starting level **and phase** at 16 velocities, for both of
  the recording's microphones, so tone, loudness, stereo image and the shape
  of the waveform change with how hard a key is struck. Each partial's beat
  reaches the two microphones at its own angle, so left and right fluctuate
  independently, as with the recording's spaced pair;
- how each note swells in (hammer contact, soundboard response): fitted per
  key from the first 40 ms of the recordings, 2–15 ms;
- **the strike** (hammer, action and soundboard): from A2 up, each measured key's own, as
  recorded at velocity 100 with its partials notched out (0.3 s per mic). It is the same
  response every time a key is struck (its waveform correlates 0.9-0.99 between neighbouring
  velocities), so it is played as that response, not as noise: noise was heard as hiss in the
  attack of C5, D#5, D#6 and A7. Velocity brightens it as the felt does, through a shelf
  measured per key and layer (a soft strike has 15-30 dB less at 2-4 kHz), and sets its
  level, per mic, for the knock and the slower part after it. Below A2, where the strike is
  masked by the dense partials, it is octave bands of noise measured per key, velocity and
  microphone;
- in the treble, where each partial really is: the stiff-string formula puts
  some top-key partials 10-30 cents off (A6's third partial is 11 cents flat
  of it, F#7's 60 sharp), so they're measured from the recordings' first
  0.3 s. And there, a partial is a cluster: the unison's strings tens of Hz
  apart, sometimes with a component well to the side. Where a cluster is wide,
  the model plays its measured components rather than one tone and a beat;
- the body's ring: after each strike the soundboard, case and room ring on,
  as diffuse sound between the strings' partials a couple of dozen dB below
  the note, fading over seconds. Measured per key (from C3 up; below, the
  partials are too dense to separate it), velocity, microphone and octave
  band, and played by one shared bank of band noise. It gives high notes
  their echo-like tail; without it they're a few pure partials, like a bell.
- the mechanical noises: each key's own noise as it comes back up (all 88
  keys were recorded), and the sustain pedal's thump going down and up, as
  octave-band envelopes in 10 ms steps per microphone. They play through the
  body's noise bank, so they cost almost nothing.

**Sympathetic resonance.** Every string's lower partials (to the 16th, below
4 kHz) are also a bank of resonators, at the frequencies the voices play and
with the strings' measured slow decay. A string whose damper is up (all of
them with the pedal down, and those above E6, which have none on a grand) and that isn't sounding as a
note of its own is driven by everything the piano plays, so it rings along
where its partials line up with the notes': the octave below a note sets the
upper string going, a fifth sets its twelfth, and so on, and pedalled playing
gets its halo. Pressing the pedal sets the free strings ringing on its own,
as the dampers lift: that ring is calibrated against the pedal recording
(within ~1 dB per band over its 6 s). How strongly played notes drive the
strings isn't in the recordings (they were made note by note), so its
default (**Resonance**, 0 dB) is a judgment, to be tuned by playing: the halo
sits about 30 dB under a pedalled arpeggio while it plays and 10 dB under its tail, which
the control raises to +24 dB (a wash as loud as the notes' tails); high notes are closer,
as their own sound fades sooner than the lower strings' ring. The bank runs at half
the sample rate, and only for strings that are free or still ringing.

The recordings sample every minor third; keys between are interpolated. One
voice per key: striking a key that is still sounding hands its vibration over
to the new strike. **Restrike** (Strings, 0 % by default) adds the new strike to the
old vibration instead, less what the hammer's felt takes, as on a real string: a
soft strike no longer cuts off a loud note ringing under it, and fast repeats under
the pedal differ from one another and build. Evenly spaced repeats change little.
Try *Struck Again*. As on a grand, keys above E6 have no dampers and ring on
after release (**Top Dampers** can damp every key instead).

**Dampers.** A key let go keeps ringing until its damper lands (33 ms in the bass to 9 ms at
the top, as measured on grands), which then takes the strings down to a faint residual ring,
about 28 dB under the note, that fades at its own measured rate (from the Salamander's
string-resonance release samples). A half-down sustain pedal (a continuous pedal between about
10 % and 85 %) leaves the dampers resting lightly, so let-go notes fade more slowly, as on a
piano; on/off pedals work as before.

**The hammer.** How a key brightens from soft to loud is mostly the felt: a faster hammer
stays on the string for less time, and its spectrum reaches higher. One spectral corner per key,
rising with the hammer's speed, explains 70-86 % of how the recordings' partials change with
velocity from A0 to C6 (`tools/analyze_hammer.py`). **Hardness** moves that corner (softer felt,
duller and slower to swell in, down to a felt-piano mute; harder, brighter), and the partials and
the strike change with it. (A simulated hammer on a stiff string, `tools/hammer_sim.py`, fits the
same data with a felt that stiffens as x^2.3-2.7, and says what other surfaces than felt would
change: docs/MODEL.md, The hammer, simulated.) From it come **Edge** (from felt to a surface that
doesn't give, a tack or bare wood: bright at every velocity, where Hardness runs out), **Weight** (the
hammer's mass) and **Core** (a hard core under thin felt: mellow until struck hard), in the
Synthesis tab; with **Morph** on, **Material** sets all three, from felt through worn felt, leather
and wood to metal. Not measured (no recordings of another hammer): the simulation's physics, with
loudness kept. **Wear** packs the felt hard where a piano is played most, and **Uneven** gives every
key a hammer of its own (the same each time, unlike a random route). Try *Tack Piano*, *Early
Piano*, *Hits Through*, *Shifting Hammers*, *Worn Hammers*. **Strike Point** moves where the hammer meets the string, from each key's own
strike point (measured in the low bass: 11.6-12.3 % of the string, `tools/analyze_point.py`): the partials with a node under
the hammer go quiet, the ones it leaves come back as far as the recordings show they were missing. **Strike Depth** takes that
further than a real hammer goes: an ideal string's silent nodes, then every change multiplied, up to three
times (the *Hollow Strike* and *Glass Strike* presets). Loudness is kept as either moves. At their defaults the piano is as measured.

**Key maps** (the **Keys** tab) give each key its own tuning, unison, hammer, level, sustain, damper and string stiffness, drawn
across the keyboard or filled at once by **Age Piano** (a worn piano's pattern: most wear in the
middle, where a piano is played most); **Depth** scales them all, so the piano can age and be
restored as you play. Try *Neglected Upright*, *Needs a Tuner*, *Saloon Upright*. Its **Prepared**
maps put an object on a key's strings, as on a prepared piano: a rubber **Mute** (a thud with its
pitch, or a harmonic at 1/2, 1/3…), a **Bolt** (its mass detunes every partial its own way: the
gong) or a **Wedge** (it pins the string and raises them), each at a **Point** of its own, with
**Free** for the strings the object leaves alone (the note keeps its pitch over the gong); the
hammer then strikes the prepared string's own modes. **Prepare** fills them at once, sized as on a
measured prepared grand. Try *Measured Preparation* (the 43 keys of Kurt James Werner's recordings
of a grand prepared for Cage's *Sonatas and Interludes*, matched note by note), *Prepared Sonata*,
*Rubber Piano*, *Bolted Gongs*.

**The soft pedal** (**Soft Pedal**, MIDI controller 67) shifts the hammers as a grand's una corda does: softer
felt, then one string of each three left out, so notes start quieter and rounder and sing on as long.
It is modelled from the physics, not measured: these recordings have none with it down.

**The strings.** **Stiffness** scales their measured inharmonicity, from ideal harmonic strings
(harp-like) through the recorded piano to eight times as stiff (bell-like; the middle of the keyboard has little stiffness to scale, so it is plainest in the bass and the top). **Overtone Decay**
makes the upper partials ring on longer than the fundamental (bright, steely) or die sooner
(dark, gut-like). At their defaults the piano is as measured.

**Velocity.** Velocity is mapped onto each key's measured loudness range
(its softest recording to its loudest) along a smooth curve, whatever the
recorded layers' own velocity spacing, and the tone comes from the recorded
layer with that loudness. The Playing panel shapes it: **Touch** (how hard
you have to play), **Dynamics** (the loudness range), **Tone Range** (how
much the tone darkens as you play softer) and **Soft Attack** (how much
softer notes swell in more slowly), with a graph of loudness and tone across
velocity for the last key played. These settings shape soft and medium notes: click lower on
an on-screen key to play it louder (the computer keys play velocity 100, where they do
little), press the graph to play that key at any velocity (soft at the left, hard at the
right), or use a MIDI keyboard. The keyboard's Soft, Sostenuto and Sustain buttons (keys B, N
and M) work the pedals.

**How close is it?** `tools/measure/perceptual.py` measures how different a note sounds from
its recording, from a model of the ear (an ERB filterbank, loudness, a ~1 dB tolerance), in the
attack, the early sound and the sustain. It agrees with the owner's ears on 7 of the 8 problems
fixed in the history and with a blind listening test (`tools/listen/`). The 30 measured keys
are a median 8.5 % from their recordings (bass 8.7 %, middle 4.9 %, treble 22 %), against 9.8 %
with the strike as noise and 24 % before the modes; two neighbouring velocity layers of the
recordings are 5 % apart. In octave bands (`tools/compare.py`) measured keys land within
0.2–3.0 dB. Keys the model never heard (held out and interpolated) are 25 % from their
recordings. That is not a fault to fix: a real neighbouring key's recording, played at the same
pitch, is as far (24.6 %, `tools/measure/neighbour.py`). It is how much one string differs from
the next.
`docs/TESTING.md` has every measure, today's numbers and the known gaps.

**Load.** A pedalled glissando over all 88 keys, the heaviest thing a pianist
can do, plays at about 4.4× realtime in the browser (docs/TESTING.md, Speed). A
load guard drops the quietest partials first if more than 4000 are sounding.

## Other pianos

**Piano** (Tone) chooses which measured grand plays. Each is a real instrument measured from its
own recordings by the same pipeline, and every control and creative feature works the same on
each; notes already ringing keep their piano when you switch.

- **Yamaha C5 (Salamander)**, the default: everything above.
- **Steinway B (Iowa)**: the University of Iowa Musical Instrument Samples' Steinway model B
  (2001), recorded at pp, mf and ff on every key in a teaching studio, measured on the same 30
  keys. Its three dynamics are spread over the engine's 16 layers (the tone changes smoothly
  between them; no softer or harder strike than recorded is made up). It has no release, pedal or
  damper recordings, so it borrows the Salamander's key and pedal noises and damper measurements.
  Its own balance is kept (its microphones sat over the bass and treble strings: the mid treble is
  brighter and louder, the low bass quieter: its fundamental is weaker than the Yamaha's from E2 to
  D♯4, partly the piano, partly the recording), and it is set to sound as loud as the Yamaha by ear.
  It lands a median 11.5 % from its recordings (the Salamander 8.5 %; docs/TESTING.md), weakest at
  pp in the top octave, where its recordings are near the room's noise. Try *Steinway B*.
- **Kawai grand (VCSL)**: the Versilian Community Sample Library's Kawai grand (CC0), recorded at
  four velocities on 38 keys at their natural levels. The engine takes 30 of them (in the middle the
  recorded whole tones nearest a minor third apart). It has the widest dynamics of the six (about
  34 dB from its softest layer to its loudest): as loud as the Yamaha by ear from velocity 100 up,
  6 dB quieter at velocity 40 (Dynamics narrows that). Its four layers are separate takes whose
  strings drifted a little between them, so most of its middle partials keep the per-layer decay
  description rather than shared modes, and its treble's soft takes are cut short (1-4 s). It lands a
  median 18.0 % from its recordings (bass 13.1, middle 14.4, C6 up 32). Its key-up is its own,
  from VCSL's release recordings: the key and damper's noise, and dampers that land and fall as the
  Kawai's do (in the bass, later and slower after a loud strike); the pedal's noises are the
  Salamander's (not recorded). Try *Kawai Grand*.
- **Knight upright (VCSL)**: the Versilian Community Sample Library's Knight upright (CC0), recorded
  at two velocities on 45 keys a whole tone apart. Its two layers are close (6-8 dB apart), so its
  dynamics are the narrowest of the six: as loud as the Yamaha at velocity 100-127, 7 dB louder at
  40 (Dynamics widens that). It lands a median 9.8 % from its recordings (bass 8.9, middle 8.0, C6 up
  17). Its key-up is its own, from VCSL's release recordings, and
  its dampers are an old upright's: weak in the bass, so a released bass note rings on for several
  seconds, as in the recordings. Its pedal's noises are still the Salamander's. Try *Knight Upright*.
- **Steinway B 1890s (VCSL)**: the Versilian Community Sample Library's 1890s Steinway B grand
  (CC0), recorded at three velocities on 42 keys a whole tone apart. The library evened out every
  note's level, so its velocity layers' loudness was lost; its release recordings weren't, and they
  put the layers back (the soft one 19 dB, the middle one 8 dB under the loud one). Rendered, it
  follows the Yamaha's loudness within about 2 dB at every velocity. It lands a median 11.4 % from
  its recordings (bass 9.6, middle 9.2, C6 up 23). Its key-up is its own, from those release
  recordings (the bass rings on for a few seconds); its pedal's noises are the Salamander's. Try
  *Steinway B 1890s*.
- **Steinway D (bitKlavier)**: the bitKlavier Grand (Princeton University, 2021; CC BY 4.0), a new
  Steinway D concert grand with its lid open, recorded at 16 velocities on the same 30 keys as the
  Yamaha. It was recorded through nine pairs of microphones at once, and four of them are here (**Mic
  Position**): at the piano's lip (the default), over the harp, on the stage facing the lid, and out in the
  house. They are real recordings of the same strikes. **Second Mic** and **Mic Blend** mix two, such as a close
  pair with some of the hall. The microphones change from the next note. The other grands were
  recorded from one place each, close over the strings; for them Lip, Stage Lid and House are **modelled**: the
  piano's own recording, moved as the Steinway D's sound changes between the same places. They show what such a
  position does to a grand, not how that very piano sounded there. Try *Yamaha Stage Lid*, *Yamaha Close and Far*,
  *Steinway B House* and *Kawai Lip*. The upright has only its own microphones.
  It lands a median 8.5 % from its recordings (bass 8.6, middle 5.5, C6 up 23), the closest of the other
  pianos, and follows the Yamaha's loudness within about a dB from velocity 70 up. Its key and pedal
  noises and its dampers are the Salamander's. Try *Steinway D*, *Steinway D Harp*, *Steinway D Stage Lid*,
  *Steinway D House* and *Steinway D Close and Far*.

docs/MODEL.md (Other pianos) has the details and how to add another.

## Around the piano

**Space.** The recordings are close-miked, so the room is added: a reverb with five spaces
(Room, Chamber, **Hall** by default, Cathedral, Plate). Each space's early reflections come from
a model of the room, played by synthkit's convolver; its tail is a smooth feedback network, so
**Decay**, **Size** and **Damping** move freely, with **Pre-delay**, **Early** (the reflections'
level) and **Low/High Cut** on the reverb only. **Reverb** at 0 is the dry piano as measured.
Try the *Concert Hall* and *Cathedral* presets.

**Touch Point** (a creative extra, off by default): a finger resting on the strings, as a player
reaches into a grand. It stops the partials that move under it and leaves those with a still
point there: at half the string each note rings on as its octave harmonic, at a third an octave
and a fifth up, and so on down the string (**Point**, which **Snap** keeps on the harmonics).
**Press** is how fast it stops them, from a slow melt into the harmonic to a ping; **Width** goes
from a fingertip to a strip of felt, a mute. All three can be modulated, so a note can be touched
after it is struck, or each note given its own harmonic. What the finger takes doesn't come back
until the key is struck again. Try the *Octave Harmonics*, *Late Touch*, *Chance Harmonics* and
*Felt Mute* presets. At Press 0, the piano is as measured. **Dry** lets the finger stop the ring
the note leaves in the piano's body too (a real finger wouldn't): a drier mute.

**Listening Point** (a creative extra, off by default): where along the string the sound is
taken, as a pickup takes it. Each partial is heard as strongly as the string moves there: thin
and bright near the end, hollow at the middle. Nothing is taken from the vibration, so **Point**
can move while notes ring (an LFO or a Shape on it) and the partials rise and fall one after
another; **Depth** blends it with the piano's own sound and **Width** rounds the top off. A still
point is subtle in the middle of its range: the sound is in the movement. Try the *Wandering
Ear*, *Opening Ear* and *Bridge Pickup* presets. At Depth 0, the piano is as measured.

**Partial Arp** (a creative extra, off by default): each note's partials take their turn, as a
melody inside the note. By default a turn digs the partials out (a moving notch, −20 dB);
positive **Boost** brings them forward instead. The pattern walks a scale through the harmonic
series (pentatonic, minor pentatonic, triad, all or odd harmonics), one partial at a time or a
whole pitch with its octaves (**Group**), spread to the neighbouring partials by **Width**. Try
the *Partial Notch* and *Harmonic Arp* presets. Off, the piano is as measured.

**Arpeggiator and sequencer** (synthkit's, off by default): **Arp** plays the keys you hold one
after another (up, down, random, chord, or a pattern drawn in the piano roll or generated);
**Sequencer** lets each key sound and adds its own pattern of notes at intervals above it, in
any scale. Each note is a full piano strike that ends with its damper (the note envelope is Off
by default; Crossfade and the others are there too). Keys above E6 have no dampers, so notes the
arpeggiator plays up there ring on, as on a grand. Try the *Arp Cascade* and *Sequencer
Overtones* presets.

**Modulation** (synthkit's mod matrix, 16 routes, four LFOs and four Shapes): route an LFO, a
Shape, velocity, the key, a random value per note, the mod wheel, aftertouch, the beat or the
arpeggiator's envelopes to the piano's controls, or to pitch and level (vibrato, tremolo). A
**Shape** is a curve you draw, locked to the tempo: it can restart with each note, with the first
note of a phrase, every bar or beat, or run freely with the song. LFOs and Shapes can modulate
each other's rate and depth (a Shape that speeds up a tremolo, velocity setting vibrato depth).
Tone and hammer settings
(Brightness, Hardness, Strike Point, Attack, Hammer, Body, the hammer's Edge, Weight, Core and Material) are read as each note is struck, so a
route gives each note its own tone; the strings' Sustain, Unison, Dampers and Overtone Decay, Touch Point, Listening Point and
the Partial Arp, move while notes ring; Space and the arpeggiator's phrase envelope (Attack,
Decay, Sustain, Release) follow sources shared by all notes (Global LFOs, Shapes on First Note,
Bar, Beat or Free, the wheel, the beat). With no routes the piano is as measured. Try *Tape Wow*,
*Tremolo Ballad*, *Living Hammer*, *Breathing Strings*, *Notch Sweep*, *Beat Pump* (a Shape
pumping the level on every beat) and *Tidal Arp* (a 4-bar Shape swelling the arpeggiator's
phrase).

**Multis** (synthkit's): up to eight pianos at once, each a whole piano with its own preset,
split across the keyboard or layered, by key and velocity (**Layers**), into one shared room
(**FX**: the Room; a voice with **Own FX** keeps its own Space). The sound menu has three factory
multis: *Prepared Below* (the grand above middle C, *Prepared Sonata* below), *Felt Layer* (a
felt-muted piano joining the grand as you play softer) and *Octave Bass* (below middle C, the
grand doubled an octave down); and three with a second line of their own (below). In them the extra voices don't make a second pedal sound (the
**Pedal** control, in Tone), and a layered voice doesn't make its keys' noise or the strings' halo
twice either (Key & Pedal and Resonance down; not in the counter multis, whose second voice
plays other keys). Each voice costs as much as a piano: a layer
plays smoothly in the plugin; in the browser it hasn't been tried since the page got faster
(docs/MODEL.md, Multis).

**Counter** (a voice's strip): instead of your keys, that voice plays a second line chosen note by
note against them, in the multi's **Key**. *Counter Voice* sings above the tune, mostly in thirds
and sixths; *Counter Bass* puts a bass under it; *Counter Melody* plays a tune over the bass line
you play. They start in C major: set Key to the piece's. The counter follows one line best (every
key of a chord counts as its next note), so with both hands, keep its voice to one hand's keys in
**Layers**.

**Link** (the multi's tab): one knob for a control in every voice. It starts with Strike Point,
Sustain and Unison, at the selected voice's values; *+ Link a control…* offers the others that make
sense across pianos (tone, strings, playing, Reverb, LFO 1 and 2…). A voice's dot on the bar, or
the cover on its own knob, takes that voice out. Off by default.

**The page** has three tabs. **Piano** holds the instrument (Playing, Tone, Strings, Space).
**Keys** holds the key maps. **Synthesis** holds the creative parts, each folding at its title:
Partial Arp, Touch Point, Listening Point, Hammer Surface, Arp / Sequencer, its pattern, note and
phrase envelopes, LFO 1-4, Shape 1-4 and the Mod Matrix (open by default).
Level, pan, transpose, scale and echo are on the voice strip above the tabs. The page remembers which tab and panels you left open; **Modulate…**
(right-click a knob) opens the matrix wherever it is.

docs/MODEL.md has how these work.

## Measurement data

The model data (`src/PianoData.h`) is derived from the **Salamander Grand
Piano V3** by Alexander Holm, licensed under
[CC BY 3.0](https://creativecommons.org/licenses/by/3.0/). It was changed
from audio recordings into measured model parameters, except for each
measured key's strike from A2 up (`src/PianoStrike.h`): 0.3 s per microphone of
its velocity-100 recording with the partials notched out.

The Steinway B (`src/IowaData.h`, `src/IowaStrike.h`, `tools/iowa*.json`) is derived from the
**University of Iowa Musical Instrument Samples** (University of Iowa Electronic Music Studios),
piano, Steinway model B, 2001: changed from audio recordings into measured model
parameters, except for each measured key's strike from A2 up (0.3 s per microphone of its ff
recording with the partials notched out). The University describes the samples as freely
available for any project without restrictions; they carry no formal licence, so this adds no
condition to the Salamander's (instrument-research's `LICENSES.md` suggests written confirmation
from the University before a commercial release). The recordings are read through
10d6/instrument-research's copy (`audio/iowa_mis/piano`) and its audit of their file names.

The Kawai grand (`src/KawaiData.h`, `src/KawaiStrike.h`, `tools/kawai*.json`) is derived from the
**Versilian Community Sample Library** (VCSL, Versilian Studios), `Chordophones/Zithers/Grand
Piano, Kawai`, dedicated to the public domain under
[CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/): no condition, credited here anyway.
The recordings are read through 10d6/instrument-research's audit of their file names
(`tools/fetch_vcsl_pianos.sh` fetches them).

The Knight upright (`src/KnightData.h`, `src/KnightStrike.h`, `tools/knight*.json`) is derived from
the same library's `Chordophones/Zithers/Upright Piano, Knight` (sampled by Simon Dalzell of Ivy Audio
for VSCO 2 Pro), likewise [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/) and read the
same way. So is the 1890s Steinway B (`src/SteinwayData.h`, `src/SteinwayStrike.h`,
`tools/steinway*.json`), from `Chordophones/Zithers/Grand Piano, Steinway B`.

The Steinway D (`src/Steinwayd*.h`, `tools/steinwayd*`) is derived from
**The bitKlavier Grand** by Daniel Trueman, Andrés Villalta, Matthew Wang, Jeffrey Gordon, Katie Chou
and Christien Ayers (Princeton University, 2021-22; https://bitklavier.com/the-bitklavier-grand/),
licensed under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). It was changed from audio
recordings (the Lip Cardioid, Harp Omni, Stage Lid ORTF and House ORTF pairs) into measured model parameters, except for each measured key's strike
from A2 up (0.3 s per microphone of its layer-13 recording with the partials notched out).

The preset *Measured Preparation* (`presets/measured-preparation.json`, built by
`tools/make_werner_preset.py`) is derived from **prepared piano samples by Kurt James Werner**
(CCRMA, 2011), licensed under [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/), as
measured and fitted by 10d6/instrument-research (`data/prepared_piano_measurements`): the
objects, points and decays of its 43 prepared keys come from those measurements, not the audio.

To measure again:

```
git clone https://github.com/sfzinstruments/SalamanderGrandPiano ../salamander   # ~700 MB
python3 -I tools/analyze.py ../salamander tools/salamander.json          # partials (~25 min; see --merge)
python3 -I tools/analyze_onset.py ../salamander tools/salamander.json tools/salamander_onset.json
python3 -I tools/analyze_modes.py ../salamander tools/salamander.json --procs 2   # modes (~40 min; cached per key)
python3 -I tools/analyze_noise.py ../salamander tools/salamander.json tools/salamander_noise.json
python3 -I tools/analyze_body.py ../salamander tools/salamander.json tools/salamander_body.json
python3 -I tools/analyze_mech.py ../salamander tools/salamander_mech.json         # key release and pedal noises
python3 -I tools/analyze_dampers.py ../salamander tools/salamander_dampers.json   # the residual ring after the dampers land (harm*), and when they land
python3 -I tools/analyze_hammer.py tools/salamander.json tools/salamander_hammer.json   # the hammer's spectrum (from the partials)
python3 -I tools/analyze_point.py tools/salamander.json tools/salamander_point.json     # each key's strike point (from the partials)
python3 -I tools/hammer_sim.py fit      # optional: the simulated hammer's felt per key → tools/salamander_hammer_sim.json (~10 min on two cores; `check` first)
python3 -I tools/analyze_surface.py     # the hammer's surface curves, from the simulated felt → tools/salamander_surface.json
python3 -I tools/make_header.py tools/salamander.json src/PianoData.h
# then build, and calibrate the band noise against the recordings (3 passes, make_header and a build between;
# it skips keys with a recorded strike, so today it changes nothing):
python3 -I tools/calibrate_noise.py ../salamander build/piano_render tools/salamander_noise.json
python3 -I tools/make_header.py tools/salamander.json src/PianoData.h
python3 -I tools/choose_modes.py ../salamander build/piano_render tools/salamander.json   # per key: modes or not
python3 -I tools/make_header.py tools/salamander.json src/PianoData.h                    # and build again
python3 -I tools/calibrate_attack.py ../salamander build/piano_render tools/salamander.json  # the bass's strike (3 passes, make_header and a build between)
python3 -I tools/analyze_strike.py ../salamander build/piano_render tools/salamander.json tools/salamander_strike.npz  # the recorded strike, A2 up
python3 -I tools/make_header.py tools/salamander.json src/PianoData.h                    # writes PianoStrike.h too; build again
python3 -I tools/measure/perceptual.py --sal ../salamander                              # how different it sounds
python3 -I tools/compare.py ../salamander build/piano_render compare-out  # check against the recordings
python3 -I tools/diagnose.py ../salamander build/piano_render diag-out    # attack, noise, brightness, pitch
python3 -I tools/measure/run_all.py --sal ../salamander                   # every measurement (tools/measure/README.md)
node synthkit/web/test/bench-web.cjs build-web/web/piano.html tests/glissando-pedal.json  # browser speed
python3 synthkit/tools/stress.py build/piano_render 300 --keys 21-88 space.room=0  # every note stops
python3 -I tools/space.py build/piano_render                                   # the reverb's levels and decay times
```

The Steinway B is measured the same way, from instrument-research's copy of the recordings, with
`tools/iowa.json` (and `iowa_*`) in place of `tools/salamander.json` and `src/IowaData.h` in place of
`src/PianoData.h`; `analyze_mech.py`, `analyze_dampers.py`, `hammer_sim.py` and `analyze_surface.py`
are skipped (it borrows the Salamander's), and after `analyze_point.py`, `tools/level_piano.py
tools/iowa.json` sets its level and what it borrows:

```
IOWA=../instrument-research/audio/iowa_mis/piano
python3 -I tools/analyze.py $IOWA tools/iowa.json                       # ~20 min (see --merge)
python3 -I tools/analyze_onset.py $IOWA tools/iowa.json tools/iowa_onset.json
python3 -I tools/analyze_modes.py $IOWA tools/iowa.json --procs 2       # ~10 min
python3 -I tools/analyze_noise.py $IOWA tools/iowa.json tools/iowa_noise.json
python3 -I tools/analyze_body.py $IOWA tools/iowa.json tools/iowa_body.json
python3 -I tools/analyze_hammer.py tools/iowa.json tools/iowa_hammer.json
python3 -I tools/analyze_point.py tools/iowa.json tools/iowa_point.json
python3 -I tools/level_piano.py tools/iowa.json $IOWA ../salamander       # as loud by ear as the Salamander
python3 -I tools/make_header.py tools/iowa.json src/IowaData.h          # and src/IowaStrike.h; build
# then calibrate_noise.py ×3, choose_modes.py, calibrate_attack.py ×3, analyze_strike.py (→ tools/iowa_strike.npz),
# make_header.py and a build, as above, each with $IOWA and the iowa files
python3 -I tools/measure/run_all.py --sal $IOWA
```

The Kawai likewise, from `KAWAI="<VCSL>/Chordophones/Zithers/Grand Piano, Kawai"` (instrument-research's
`tools/fetch_vcsl_pianos.sh` fetches VCSL's pianos; its audit, beside this repo or at `$PIANO_RESEARCH`,
names the files), with `tools/kawai.json` and `src/KawaiData.h`. Its key release comes from its own
release recordings instead of borrowing the Salamander's (the pedal is still borrowed: none recorded):

```
python3 -I tools/analyze_releases.py "$KAWAI" tools/kawai.json tools/kawai_mech.json tools/kawai_dampers.json --report
python3 -I tools/make_header.py tools/kawai.json src/KawaiData.h      # uses them when both are there; build
python3 -I tools/measure/dampers.py --sal "$KAWAI"                     # against the release recordings
```

The Knight upright the same way, from `"<VCSL>/Chordophones/Zithers/Upright Piano, Knight"`, with
`tools/knight.json` and `src/KnightData.h`; run `analyze_releases.py` after `level_piano.py` (the
key noise's level is stored at the piano's level). The 1890s Steinway B likewise, from
`"<VCSL>/Chordophones/Zithers/Grand Piano, Steinway B"`, with `tools/steinway.json` and
`src/SteinwayData.h` (its note files were normalised: `piano_source.SteinwayVCSL` restores the
layers' levels from its release takes).

The Steinway D, from the bitKlavier Grand's LipCardioid package (instrument-research's
`tools/fetch_bitklavier.sh <dir> LipCardioid`), with `tools/steinwayd.json` and `src/SteinwaydData.h`: as the
Iowa piano (it borrows the Salamander's noises and dampers), and after `choose_modes.py`:

```
python3 -I tools/calibrate_plain.py <dir>/LipCardioid build/piano_render tools/steinwayd.json   # the top keys without modes; then make_header.py, build
```

Its other microphone positions (packages `HarpOmni`, `StageLidORTF`, `HouseORTF`; names `steinwaydharp`,
`steinwaydstage`, `steinwaydhouse`), after the lip's own data and header are final (rerun them when those change):

```
python3 -I tools/analyze_position.py <dir>/LipCardioid <dir>/HarpOmni tools/steinwayd.json tools/steinwaydharp.json
```

then `analyze_noise.py`, `analyze_body.py`, `level_piano.py`, `make_header.py` (to `src/SteinwaydharpData.h`) and build,
`calibrate_noise.py` and `calibrate_attack.py` three times each with a header and build between, and `analyze_strike.py`,
header, build: as for a piano, with the position's own directory and files. The steps left out (onset, modes,
hammer, point, `choose_modes.py`, `calibrate_plain.py`) are the lip's.

The other grands' modelled positions are computed from the finished headers, so run this last, after a change to any
grand's or any position's tables (the build stops if the counts no longer match):

```
python3 -I tools/model_positions.py                                # src/ModelledMics.h; then build
python3 -I tools/model_positions.py --levels build/piano_render    # as loud as recorded; then the first line and build again
```

(needs `pip install numpy scipy soundfile matplotlib`; the browser tools need
Playwright with Chromium)

What to rerun after what (docs/TESTING.md, What to run after which change, has the checks):

- Everything downstream of `analyze.py` uses its partials: after it, rerun `analyze_onset.py`,
  `analyze_modes.py` and the rest above. `analyze_mech.py` is independent of them.
- `analyze_modes.py` caches each key in `<tmp>/piano-modes/`: delete it after changing the script.
  After it: `analyze_noise.py`, `analyze_body.py`, `make_header.py`, build, `calibrate_noise.py`
  ×3, `choose_modes.py`, `calibrate_attack.py` ×3 (clear `attack_adjust` first).
- Re-analysing resets nothing: the noise corrections live in `salamander_noise.json` (`adjust1`,
  `adjust2`); clear them first if the noise analysis changed.
- `analyze_strike.py` (its notches follow the partials) after `analyze.py` or `analyze_modes.py`,
  and after anything that moves the engine's attack; `analyze_hammer.py` and `analyze_point.py`
  after `analyze.py` or `analyze_modes.py`; `hammer_sim.py fit` after those, then
  `analyze_surface.py` and `make_header.py`.
- `analyze.py` takes about 25 minutes on one core: run halves of the key list in parallel and
  combine them with `--merge` (see `main()`).
- The Salamander's committed headers were converted from the single-piano ones, not regenerated:
  regenerating moves 4 lines of `noiseLevels` (the solver differs by scipy version) and, by
  today's `repair`, its F♯7 and C8 (docs/MODEL.md). Its renders must stay bit-identical.

## Playing it

- **In the browser:** every PR gets a preview link (posted on the PR), and
  `main` is at the repo's GitHub Pages site. This needs GitHub Pages turned
  on once: Settings → Pages → Deploy from a branch → `gh-pages` / root.
- **In your DAW:** each PR's CI run has a **plugin-windows**, **plugin-macos**
  and **plugin-linux** download (under *Checks → CI → Summary → Artifacts*).
  Unzip it and follow `INSTALL.md` inside. Tagging a version (`v0.2.0`)
  publishes them as a release.

## Building

```
git clone --recursive <this repo>
cmake -S . -B build && cmake --build build
./build/piano_render --check . --out renders     # every check; WAVs into renders/
```

The browser page and the plugins are built the same way as in synthkit: see
[`synthkit/API.md`](synthkit/API.md) §11–12.

## Layout

| | |
|---|---|
| `synth.json` | identity (name, IDs, plugin codes) and kit features |
| `src/` | the sound engine (`Synth.cpp`), the reverb (`Reverb.h`), each piano's measured data and recorded strikes (`PianoData.h`/`PianoStrike.h` for the Salamander, `IowaData.h`/`IowaStrike.h` for the Steinway B, `KawaiData.h`/`KawaiStrike.h` for the Kawai, `KnightData.h`/`KnightStrike.h` for the Knight, `SteinwayData.h`/`SteinwayStrike.h` for the 1890s Steinway, `SteinwaydData.h`/`SteinwaydStrike.h` for the Steinway D, all generated), their shared shapes (`PianoCommon.h`) and the list of pianos (`Instruments.h`) |
| `docs/` | how it's modelled (`MODEL.md`) and tested (`TESTING.md`) |
| `tools/` | measuring the recordings (`piano_source.py` opens each set; `analyze_releases.py` for a piano's own release takes; `level_piano.py` its level), calibrating, writing the headers (`make_header.py`), comparing with the recordings, the simulated hammer (`hammer_sim.py`), *Measured Preparation*'s builder (`make_werner_preset.py`), the reverb's levels and decays (`space.py`), and whether two builds render identically (`identical.sh`). The stress test and browser benchmark are synthkit's (`synthkit/tools/stress.py`, `synthkit/web/test/bench-web.cjs`) |
| `tools/measure/` | every measurement against the recordings (`README.md` there), the perceptual distance first |
| `tools/listen/` | a blind listening test page against the recordings, and its analysis against the perceptual distance; A/Bs of the strike (`ab_strike.py`) and the body's ring (`ab_ring.py`) against their recorded versions |
| `presets/` | factory presets (`init.json` is what a new instance starts on) |
| `multis/` | factory multis (API.md §5b) |
| `tests/` | render scenarios checked in CI |
| `ui/` | the panel layout (`layout.json`, with each control's description in `paramInfo`), the custom widgets (`custom.js`: the playable velocity graph, the key maps) and styles (`style.css`) (API.md §9) |
| `synthkit/` | the kit, as a pinned submodule |
