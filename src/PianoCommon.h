// What every measured piano's data has in common: the types and shapes of the tables that
// tools/make_header.py writes (one header per piano, src/<Name>Data.h and src/<Name>Strike.h), and
// the Instrument that holds pointers to one piano's tables (src/Instruments.h wires them up).
// Hand-written; the generated headers check their shapes against it.
#pragma once

namespace piano_data {

// Every piano is stored with the same keys and layers: 30 keys (each piano's own notes, about a
// minor third apart, A0-C8) and 16 velocity layers (a piano recorded at fewer dynamics has its
// layers interpolated in the header; docs/MODEL.md, Other pianos).
constexpr int kKeys = 30;
constexpr int kLayers = 16;

struct Key { unsigned char note; float cents; float B; unsigned short first, count; float loud[16]; };

// n: partial number; s1, s2: prompt and aftersound decay (dB/s); drop: the aftersound's
// level at the strike relative to the whole partial (dB, 0 = one stage); beat: Hz;
// beatDb: the aftersound's beat, peak to trough; phase: right mic against left (rad);
// x0, s0: a fast transient at the strike, its level over the decay line (dB, -100 = none) and decay (dB/s)
// s1, s2, drop, x0 and s0 come for soft, medium and loud strikes (layers 2-6, 8-12, 14-16;
// centred on 0-based layers 3, 9 and 14): soft notes sustain relatively longer
// dev: cents off the stiff-string frequency, where the partial was measured elsewhere
// nc, cc, cw: a wide cluster's components (cents from the partial, share of its power)
// fm, nm: the partial's modes (tools/analyze_modes.py), nm = 0 where it has none (then the fields
// above describe it); dch: their characteristic decay (dB/s), for blending between keys
struct Partial { unsigned char n; float s1[3], s2[3], drop[3], beat, beatDb, phase, x0[3], s0[3], dev;
                 signed char nc; float cc[4], cw[4]; unsigned short fm; unsigned char nm; float dch; };
// a mode: its offset from the partial's frequency (Hz, the unison's spread) and its decay (dB/s)
struct Mode { float off, decay; };
constexpr float kShapeLayer[3] = {3.f, 9.f, 14.f};

// The strike's noise, the body's ring and the mechanical noises: octave bands from 31.25 Hz
constexpr int kNoiseBands = 10;
constexpr float kNoiseQ = 1.2f;   // per stage
constexpr int kNoiseStages = 2;   // identical band-pass stages per band
constexpr float kNoiseLpRatio = 1.7f;   // then a 4th-order low-pass at this × the lower edge
constexpr float kNoiseBandLow[kNoiseBands] = {31.25f, 62.50f, 125.00f, 250.00f, 500.00f, 1000.00f, 2000.00f, 4000.00f, 8000.00f, 16000.00f};

// One measured piano: every table the engine reads, as its generated header holds them.
constexpr int kStrikeBlock = 32;

struct Instrument {
  const char* name;
  float levelDb;                                          // added to every level: the piano's recordings against the Salamander's
  const float* layerVel;                                  // [kLayers] MIDI velocity at the middle of each layer
  const Key* keys;                                        // [kKeys]
  int nPartials;
  const Partial* partials;                                // [nPartials]
  const short (*levels)[kLayers][2];                      // [nPartials]
  const signed char (*phases)[kLayers][2];                // [nPartials]
  int nModes;
  const Mode* modes;                                      // [nModes]
  const short (*modeLevels)[kLayers][2];                  // [nModes]
  const signed char (*modePhases)[kLayers][2];            // [nModes]
  const short (*noiseLevels)[kLayers][2][kNoiseBands];    // [kKeys]
  const float (*noiseDecay)[kNoiseBands];                 // [kKeys]
  const float (*noiseDecay2)[kNoiseBands];
  const float (*noiseDrop)[kNoiseBands];
  const short (*bodyLevels)[kLayers][2][kNoiseBands];     // [kKeys]
  const float (*bodyDecay)[kNoiseBands];
  const float (*onsetMs)[kLayers];                        // [kKeys]
  const float (*hammerFc)[kLayers];                       // [kKeys]
  const float* strikeX;                                   // [kKeys]
  const float* strikeEps;                                 // [kKeys]
  const unsigned char* strikeLift;                        // [nPartials]
  const float* surfF12;                                   // [kLayers]
  const float* surfGamma;                                 // [kLayers]
  float surfKeySlope, surfGammaSlope, surfRigidHz, surfMassHz, surfMassSlope;
  // mechanical noises (a piano recorded without them borrows another's)
  float mechFrameS;
  int releaseFrames, pedalDownFrames, pedalUpFrames;
  const signed char* releaseEnv;                          // [88][releaseFrames]
  const short (*releaseLevels)[2][kNoiseBands];           // [88]
  const signed char* pedalDownEnv;                        // [2][pedalDownFrames]
  const short (*pedalDownLevels)[2][kNoiseBands];         // [2]
  const signed char* pedalUpEnv;                          // [2][pedalUpFrames]
  const short (*pedalUpLevels)[2][kNoiseBands];           // [2]
  const short (*pedalRing)[kNoiseBands];                  // [2]
  const float* damperDelayMs;                             // [88]
  const float* damperDepth;                               // [88]
  const float* damperRing;                                // [88]
  // the recorded strike (PianoStrike.h and the like)
  int strikeRate, nStrikes, strikeLen;
  const signed char* strikeIndex;                         // [kKeys]: a response, or -1 (band noise)
  const float* strikeScale;                               // [nStrikes]
  const short* strikeStart;
  const float* strikeFc;
  const short (*strikeShelf)[kLayers];
  const short (*strikeGain)[kLayers][2][2];
  const short (*strikeLevels)[kLayers][2][2];
  const short* strikeData;                                // [nStrikes][2][strikeLen]
  // the strings' fall once the damper lands (dB/s, [88]), where the piano's release recordings measure
  // it (tools/analyze_releases.py); null: the engine's judgment (damperRate in Synth.cpp). Last, so a
  // header written before it (the Salamander's) leaves it null.
  const float* damperFall = nullptr;
  // where the landing and the fall depend on the strike (the Kawai's bass: a loud strike's damper lands
  // later and falls slower), the loudest measured layer's ([88]; damperDelayMs and damperFall are the
  // softest's), blended by the strike's layer between damperLayers; null: one landing and fall
  const float* damperDelayLoud = nullptr;
  const float* damperFallLoud = nullptr;
  float damperLayers[2] = {0, 15};
  // each partial's level over its first 0.3 s as its modes add up (hundredths of a dB, [nPartials]), for a
  // piano whose modes are balanced differently from layer to layer (all but the Salamander): between two layers it
  // plays the nearer one's modes whole, moved to the level between (docs/MODEL.md, Modes). Null: each
  // mode's own level is blended
  const short (*partialEarly)[kLayers][2] = nullptr;
  // the recorded strikes at 8 bits (strikeData then null): each sample a share, in 127ths, of its block's
  // peak (kStrikeBlock samples, 0.7 ms). For the further microphone positions, to keep the page's size down
  const signed char* strikePacked = nullptr;              // [nStrikes][2][strikeLen]
  const short* strikePeak = nullptr;                      // [nStrikes][2][strikeLen / kStrikeBlock]

  const signed char* releaseEnvOf(int i) const { return releaseEnv + i * releaseFrames; }
  const signed char* pedalDownEnvOf(int i) const { return pedalDownEnv + i * pedalDownFrames; }
  const signed char* pedalUpEnvOf(int i) const { return pedalUpEnv + i * pedalUpFrames; }
  const short* strikeDataOf(int i, int mic) const { return strikeData + (2 * i + mic) * strikeLen; }
  float strikePackedAt(int i, int mic, int j) const {
    const int at = (2 * i + mic) * strikeLen + j;         // (strikeLen is a whole number of blocks)
    return static_cast<float>(strikePacked[at]) * static_cast<float>(strikePeak[at / kStrikeBlock]) * (1.f / 127.f);
  }
};

// A microphone position modelled for a piano recorded from one place: what it adds to the piano's own tables
// (src/ModelledMics.h, tools/model_positions.py; hundredths of a dB, turns in pi/127), at every layer alike.
struct Move {
  float levelDb;
  int nPartials, nStrikes;                  // the piano's, to check against
  const short (*gain)[2];                   // [nPartials]: each partial, per mic
  const signed char (*turn)[2];             // [nPartials]
  const short (*body)[2][kNoiseBands];      // [kKeys]
  const short (*noise)[2][kNoiseBands];     // [kKeys]
  const short (*decay)[kNoiseBands];        // [kKeys]: the body ring's decay, thousandths of the piano's own
  const short (*strike)[2][2];              // [nStrikes]: the recorded strike, per mic and window
};

}  // namespace piano_data
