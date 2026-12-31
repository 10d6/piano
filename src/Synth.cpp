// Piano: a modal piano whose strings are measured from a real one (a choice of five: the
// Salamander's Yamaha C5, the Iowa MIS Steinway B, VCSL's Kawai grand, Knight upright and
// 1890s Steinway B, and the bitKlavier Grand, a Steinway D, src/Instruments.h; the Salamander below).
//
// Each key is a bank of decaying sine partials. Everything about them comes
// from measurements of the Salamander Grand Piano V3 recordings
// (tools/analyze.py → src/PianoData.h), taken every minor third and
// interpolated between:
//
//   - the partial frequencies, from each string's measured stiffness
//     (inharmonicity B), and the instrument's stretch tuning; in the treble,
//     where each partial actually peaks, and the unison's clusters;
//   - each partial's two-stage decay: a fast "prompt" sound, then a slow
//     "aftersound" (the 2-3 strings of a unison drifting out of phase), and
//     the aftersound's beating;
//   - each partial's starting level at 16 velocities, for both of the
//     recording's microphones, and the phase between them, so loudness,
//     tone and the stereo picture all change with how hard a key is struck,
//     as on the recordings;
//   - how each note swells in, and the strike: from A2 up each measured key's
//     own, recorded at velocity 100 with its partials notched out
//     (PianoStrike.h), brightened by velocity through a shelf as the felt
//     does; below A2 octave bands of noise (the knock and a slower part).
//
// One voice per key, as on a piano: striking a key that is still sounding
// hands its vibration over to the new strike. docs/MODEL.md describes every
// part, and where its numbers come from.
//
// Around the voices, in the synth: the body's ring after each strike, the
// mechanical noises (keys coming up, the pedal), all as octave bands of
// noise; and the strings' sympathetic ring, a bank of every string's lower
// partials that the strings with their dampers up pick up from the playing.
#include <synthkit/synth.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include "Instruments.h"
#include "Modelled.h"
#include "Reverb.h"
#include "Simd.h"
#include "StrikeCode.h"

#ifndef BY_FREQUENCY
#define BY_FREQUENCY 0.f   // an experiment, off: inconclusive on held-out keys, which are at their limit anyway (docs/TESTING.md, neighbour.py)
#endif

using namespace sk;
namespace pd = piano_data;
using piano_simd::F4;
using piano_simd::load;
using piano_simd::store;
using piano_simd::splat;
using piano_simd::half4;
using piano_simd::half8;
using piano_simd::finish4;
using piano_simd::finish1;
using piano_simd::lane0;
using piano_simd::lane1;

namespace {
constexpr int kMaxPartials = 96;
constexpr int kLanes = 8;   // PianoVoice::render takes them as two groups of four (Simd.h)
static_assert(kLanes == 8, "PianoVoice::render works in two groups of four");
constexpr int kCapacity = 2048;           // components per voice: room for fast restrikes of the lowest keys
constexpr float kVoiceEndDb = -84.f;      // a voice whose total level falls below this (dBFS) has finished: about 75 dB under a loud note
constexpr float kRingEndDb = -96.f;       // the same once its damper has landed: the residual ring is 20-35 dB under the note
constexpr int kLastDamper = 88;           // E6: keys above have no dampers, as on a grand
constexpr float kFloorDb = -105.f;        // components quieter than this (dBFS) are dropped
constexpr int kBudget = 4000;             // components sounding across all keys before the quietest are dropped early
constexpr float kRangeDb = 70.f;          // and partials this far below a note's loudest one aren't started
constexpr float kTwoPi = 6.28318530718f;
constexpr float kTrimDb = -10.f;
constexpr float kWet = 0.1062f;            // the reverb's level: Hall at a given Reverb % as loud as the old room was          // headroom: the recordings peak near 0 dBFS on one loud note

constexpr float kReleaseDb = -37.f;       // the release and pedal recordings' level against the notes
constexpr float kPedalDownDb = -20.f;     // (the Salamander sfz's own mix: the release takes are normalised)
constexpr float kPedalUpDb = -19.f;
constexpr float kReleaseVelTrack = 0.82f; // how much the release noise follows the strike's velocity, as in the sfz
constexpr int kBankMaxPartial = 16;       // the string bank: each string's partials up to the 16th…
constexpr float kBankMaxHz = 4000.f;      // …and 4 kHz
constexpr float kStrikePointRef = 0.12f;  // Strike Point's default: every key's own measured strike point (D.strikeX, about 12 %)
constexpr float kCoupling = 0.06f;        // how strongly sound at a free string's partial drives it (1/s)
constexpr float kUnisonCentreS = 0.2f;    // Unison spreads a partial's modes about their energy-weighted mean from this time (s) on

inline float dbToGain(float db) { return std::pow(10.f, db * 0.05f); }

// Where a key sits between the measured keys.
struct KeySpan {
  int a = 0, b = 0;
  float w = 0;   // 0 = all a, 1 = all b
};
KeySpan spanFor(const pd::Instrument& D, int note) {
  KeySpan s;
  if (note <= D.keys[0].note) return s;
  if (note >= D.keys[pd::kKeys - 1].note) {
    s.a = s.b = pd::kKeys - 1;
    return s;
  }
  for (int i = 0; i + 1 < pd::kKeys; ++i)
    if (note < D.keys[i + 1].note) {
      s.a = i;
      s.b = i + 1;
      s.w = static_cast<float>(note - D.keys[i].note) / static_cast<float>(D.keys[i + 1].note - D.keys[i].note);
      return s;
    }
  return s;
}

// The recording's stretch tuning at a key, in cents (A4 = 0).
float measuredCents(const pd::Instrument& D, int note) {
  KeySpan s = spanFor(D, note);
  return D.keys[s.a].cents + (D.keys[s.b].cents - D.keys[s.a].cents) * s.w;
}
}  // namespace

// Key maps (the Keys tab; docs/MODEL.md, Key maps): each key's own departure from the piano, as a
// worn or unevenly kept instrument has. Custom state "keys" (API.md §5a), one value per key from A0
// (index 0) to C8 (87), drawn on the page (ui/custom.js, keyMap). Each moves that key away from the
// global settings, never replaces them, and Key Map Depth scales every departure (0 %: none,
// 200 %: twice as far). The neutral maps, which every patch without them loads, change nothing
// (bit-identical).
//   tune    cents, ±50: the key's pitch, and its free string's for the sympathetic resonance
//   unison  × the Unison setting, 0-4: how far out of tune the key's strings are with each other
//   hammer  −1…1: below 0 a softer felt (Hardness down), above 0 a harder one (Edge up), as
//           Uneven's voicing does (by the square root: Edge does little at its low end)
//   level   dB, −18…+6: how loud the key is against its neighbours
//   sustain × the Sustain setting, 0.25-4: how long the key rings
//   damper  × the Dampers setting (the time a damper takes), 0.25-32: a worn or leaky damper is
//           slow; at 32 the key all but rings on, as if it had none
//   stiff   × the Stiffness setting, 0-4: a string replaced with another gauge, or a corroded one
// and three that prepare a key (docs/MODEL.md, Preparations):
//   point   where along the string an object sits, a share of its length from the nearer end,
//           0.02-0.5 (0.13 when not drawn; alone it does nothing)
//   mute    a rubber or felt wedge there, 0-1: damping, most on the partials with an antinode there
//   bolt    a bolt or screw there, 0-2: its mass, which detunes every partial its own way
//   wedge   a stiff wedge there, 0-1: its stiffness, which raises every partial its own way
//   free    the share of the key's strings left without the object, 0-1 (a trichord with a bolt
//           between two of its strings: 1/3), which ring on at the key's own pitch
// Unison, Stiffness and Level move with Depth in a straight line; Sustain and Dampers, whose
// settings are logarithmic, as powers (× v^Depth).
constexpr int kMapKeys = 88, kMapLow = 21;
struct KeyMaps {
  std::array<float, kMapKeys> tune{}, unison{}, hammer{}, level{}, sustain{}, damper{}, stiff{}, point{}, mute{}, bolt{}, wedge{}, free{};
  KeyMaps() {
    point.fill(0.13f);
    unison.fill(1.f);
    sustain.fill(1.f);
    damper.fill(1.f);
    stiff.fill(1.f);
  }
};
inline int mapIndex(int note) { return std::clamp(note - kMapLow, 0, kMapKeys - 1); }
// a map's value at Depth d: a factor that moves in a straight line, or as a power
inline float mapLinear(float v, float d) { return v == 1.f ? 1.f : std::max(0.f, 1.f + (v - 1.f) * d); }
inline float mapPower(float v, float d) { return v == 1.f ? 1.f : std::pow(v, d); }


// The damper on a key: how fast it stops the strings (dB/s); keys above E6 have none.
// Stiffness: partial n of a string with inharmonicity B is at n·√((1 + B n²) / (1 + B)) times its
// fundamental, then `dev` cents off that line where it was measured elsewhere. Stiffness scales B
// and those offsets alike (0 %: an ideal, harmonic string; 100 %: as measured).
inline float partialRatio(int n, float B, float devCents, float stiff) {
  if (stiff == 1.f) return n * std::sqrt((1 + B * n * n) / (1 + B)) * std::exp2(devCents / 1200.f);
  float b = B * stiff;
  return n * std::sqrt((1 + b * n * n) / (1 + b)) * std::exp2(stiff * devCents / 1200.f);
}

// Overtone Decay: each component's measured decay times (its frequency / the fundamental)^γ, γ
// from −1 to +1: upper partials ring on longer (bright, steely) or die sooner (dark, gut-like)
// than measured; the fundamental's is kept. The factor stays within ¼…4, so the top keys, which
// have no dampers, still fade within seconds, and no component rings longer than 0.3 dB/s.
inline float overtoneDecayDb(float decayDb, float ratio, float gamma) {
  if (gamma == 0.f || ratio <= 0.f) return decayDb;
  return std::min(decayDb * std::clamp(std::pow(ratio, gamma), 0.25f, 4.f), -0.3f);
}

// Touch Point: a finger (or a strip of felt) resting on the string at the fraction y of its
// length, w of the length wide. It takes energy from partial n where that partial moves under it:
// sin²(nπs) averaged over the finger, ½(1 − cos(2πny)·sinc(nw)). A partial with a node under a
// narrow finger (the 2nd, 4th, 6th… at ½; every third at ⅓) is hardly touched and rings on, a
// harmonic; one with an antinode there takes the whole of the finger's damping. A wide finger
// spans the upper partials' nodes and antinodes alike, and they all take half: a mute.
inline float touchShare(int n, float y, float w) {
  float a = 0.5f * kTwoPi * n * w;
  float sinc = a > 1e-4f ? std::sin(a) / a : 1.f;
  return 0.5f * (1.f - std::cos(kTwoPi * n * y) * sinc);
}

// A prepared string (Key maps: Point, Mute, Bolt, Wedge, Free; docs/MODEL.md, Preparations). A bolt or screw
// clamped to the string at x (a fraction of its length) is a point mass mu times the string's own.
// The string's modes are then k with
//     sin k − mu·k·sin(kx)·sin(k(1−x)) = 0
// (cot(kx) + cot(k(1−x)) = mu·k, the force balance at the mass, without its poles). The n-th lies
// in ((n−1)π, nπ] (they interlace), and the two ends have opposite signs unless the mass sits on
// a node of mode n, which it then leaves alone. Returns k/(nπ): the share of its frequency the
// n-th partial keeps (≤ 1). A light bolt lowers each partial by mu·sin²(nπx), a heavy one splits
// the string in two at x, whose own series the partials approach: the gong.
inline float boltRatio(int n, float x, float mu) {
  constexpr double pi = 3.14159265358979323846;
  double s = std::sin(n * pi * x);
  if (mu <= 0 || s * s < 1e-9) return 1.f;
  auto h = [&](double k) { return std::sin(k) - mu * k * std::sin(k * x) * std::sin(k * (1 - x)); };
  double a = (n - 1) * pi + 1e-9, b = n * pi, ha = h(a), hb = h(b);
  if (ha * hb > 0) {   // the left end sits on the mode below (a node there): look for the change
    bool found = false;
    for (int m = 1; m < 32 && !found; ++m) {
      double k = (n - 1) * pi + pi * m / 32, hk = h(k);
      if (hk * hb <= 0) {
        a = k;
        ha = hk;
        found = true;
      }
    }
    if (!found) return 1.f;
  }
  for (int it = 0; it < 28; ++it) {
    double m = 0.5 * (a + b), hm = h(m);
    if (hm * ha > 0) {
      a = m;
      ha = hm;
    } else {
      b = m;
    }
  }
  return static_cast<float>(0.5 * (a + b) / (n * pi));
}
// A mass and a spring at x together (Bolt and Wedge; a spring alone, mu = 0): the modes are the k
// with
//     cot(kx) + cot(k(1−x)) = mu·k − kap/k
// (kap: the spring's stiffness × L / T, as Werner's prepared grand was fitted; instrument-research
// tools/analysis/piano_contact.py). The left side falls from +∞ to −∞ between its poles, k = mπ/x
// and mπ/(1−x) (the two pieces' own modes); the right side rises, so exactly one root lies between
// two neighbouring poles, and one below the first. A pole the two series share is a mode with a
// node at x, which the object leaves where it is. So the n-th root is the n-th partial, found by
// bisection, and out[n] = k/(nπ) for n = 1…N (a spring raises them: > 1).
inline void contactRatios(float xf, float muf, float kapf, float* out, int N) {
  constexpr double pi = 3.14159265358979323846;
  const double x = xf, mu = muf, kap = kapf, sa = pi / x, sb = pi / (1 - x);
  auto F = [&](double k) { return 1 / std::tan(k * x) + 1 / std::tan(k * (1 - x)) - mu * k + kap / k; };
  int ma = 1, mb = 1, n = 1;
  double lo = 1e-9;
  while (n <= N) {
    double pa = ma * sa, pb = mb * sb, p = std::min(pa, pb);
    double a = lo, b = p;
    for (int it = 0; it < 48; ++it) {
      double m = 0.5 * (a + b);
      if (F(m) > 0) a = m; else b = m;
    }
    out[n] = static_cast<float>(0.5 * (a + b) / (n * pi));
    ++n;
    if (std::fabs(pa - pb) <= 1e-9 * p) {   // a node at x: this mode is the bare string's
      if (n <= N) out[n] = static_cast<float>(p / (n * pi));
      ++n;
      ++ma;
      ++mb;
    } else if (pa < pb) {
      ++ma;
    } else {
      ++mb;
    }
    lo = p;
  }
}
// How strongly a prepared string's modes are struck and heard, against the bare string's
// (docs/MODEL.md, Preparations). Mode n of a string with an object at x is A·sin(ks) before it and
// B·sin(k(1−s)) after (A = sin(k(1−x)), B = sin(kx): they meet at x), with a modal mass of
// ∫φ² + mu·φ(x)². Scaled to the bare string's (½), the hammer at xh excites it by φ(xh) and the
// bridge (s = 1) hears its slope, B·k, over k. The bare mode gives sin(nπ·xh) and 1. A mode the
// object splits off onto the hammer's piece is struck hard but hardly reaches the bridge, and one
// that lives past the object the other way round: what Werner's prepared grand shows (the
// strongest components of a wedge near the hammer are the short piece's, 5-10 × f0). The hammer
// is wh of the string wide (its sin is averaged over that: × sinc), and both excitations keep a
// floor of 0.1, the low bass's measured notch depth (Strike Point's eps), so a bare notch isn't
// undone into a resonance.
inline void contactGains(float xf, float muf, float xhf, float whf, const float* ratio, float* gain, int N) {
  constexpr double pi = 3.14159265358979323846;
  const double x = xf, mu = muf, xh = xhf, hw = 0.5 * whf, e2 = 0.01;
  auto wide = [&](double k) { double u = k * hw; return u > 1e-9 ? std::sin(u) / u : 1.0; };
  for (int n = 1; n <= N; ++n) {
    double k = static_cast<double>(ratio[n]) * n * pi, A = std::sin(k * (1 - x)), B = std::sin(k * x);
    if (std::fabs(A) < 1e-12 && std::fabs(B) < 1e-12) {   // a node at x: the bare mode
      gain[n] = 1.f;
      continue;
    }
    double sx = std::sin(k * x);
    double m = A * A * (x / 2 - std::sin(2 * k * x) / (4 * k)) + B * B * ((1 - x) / 2 - std::sin(2 * k * (1 - x)) / (4 * k)) +
               mu * A * A * sx * sx;
    double sc = 1 / std::sqrt(2 * std::max(m, 1e-30));
    double ep = sc * (xh < x ? A * std::sin(k * xh) : B * std::sin(k * (1 - xh))) * wide(k), op = sc * B;
    double eb = std::sin(n * pi * xh) * wide(n * pi);
    gain[n] = static_cast<float>(std::sqrt((ep * ep + e2) / (eb * eb + e2)) * std::fabs(op));
  }
}
constexpr float kMuteWidth = 0.03f;      // a rubber or felt wedge's width, as a share of the string
constexpr float kMuteMaxDb = 1500.f;     // its damping (dB/s) at Mute 100 %, where its share is whole
constexpr float kBoltMaxMu = 3.f;        // a bolt's mass at Bolt 100 %, × the string's
constexpr float kBoltFrictionDb = 40.f;  // and the damping its contact adds at 100 % (dB/s, whole share)
constexpr float kWedgeMaxK = 1000.f;     // a wedge's stiffness at Wedge 100 %, × T / L (Werner's: 20-700)
// A key's preparation, as Depth leaves it: where, the mute's damping, the bolt's mass, the wedge's
// stiffness and the share of the strings left free.
struct Prep {
  float y = 0.13f, muteDb = 0, mu = 0, boltDb = 0, kap = 0, free = 0;
  bool any() const { return muteDb > 0 || mu > 0 || kap > 0; }
};
// every partial's frequency share under a preparation, out[1…N]
inline void prepRatios(const Prep& p, float* out, int N) {
  if (p.kap > 0) {
    contactRatios(p.y, p.mu, p.kap, out, N);
  } else {
    for (int n = 1; n <= N; ++n) out[n] = boltRatio(n, p.y, p.mu);
  }
}
// The extra damping (dB/s) and the frequency share of partial n under a preparation.
inline float prepDbOf(const Prep& p, int n) {
  return (p.muteDb > 0 ? p.muteDb * touchShare(n, p.y, kMuteWidth) : 0.f) +
         (p.boltDb > 0 ? p.boltDb * touchShare(n, p.y, 0.f) : 0.f);
}
// a key's preparation from the maps at Depth d (the amounts scale with it, the point doesn't)
inline Prep prepOf(const KeyMaps& m, int note, float d) {
  int i = mapIndex(note);
  Prep p;
  p.y = std::clamp(m.point[i], 0.02f, 0.5f);
  float mute = m.mute[i] * d, bolt = m.bolt[i] * d, wedge = m.wedge[i] * d;
  if (mute > 0) p.muteDb = kMuteMaxDb * mute * mute;
  if (bolt > 0) {
    p.mu = kBoltMaxMu * bolt * bolt;
    p.boltDb = kBoltFrictionDb * bolt;
  }
  if (wedge > 0) p.kap = kWedgeMaxK * wedge * wedge;
  p.free = std::clamp(m.free[i] * d, 0.f, 1.f);
  return p;
}

inline float damperRate(int note, int last = kLastDamper) {
  if (note > last) return 0.f;
  float t = std::clamp((note - 21) / 67.f, 0.f, 1.f);
  return 70.f * std::pow(300.f / 70.f, t);   // A0 ≈ 70 (about 0.9 s to silence), E6 ≈ 300
}

// the piano's own, where its release recordings measure it (the Kawai's), else the judgment above
inline float damperRate(const pd::Instrument& D, int note, int last) {
  if (note > last) return 0.f;
  int k = std::clamp(note - 21, 0, 87);
  if (!D.damperFall) return damperRate(note, last);
  // without a strike to go by (the free strings, the body's ring): halfway between soft and loud
  return D.damperFallLoud ? 0.5f * (D.damperFall[k] + D.damperFallLoud[k]) : D.damperFall[k];
}

// a strike's share of the loud layer's landing and fall, for a piano that measured both
inline float damperLoudShare(const pd::Instrument& D, float layer) {
  return std::clamp((layer - D.damperLayers[0]) / (D.damperLayers[1] - D.damperLayers[0]), 0.f, 1.f);
}

// A partial's characteristic decay (dB/s, positive): its modes' where it has them, else its
// aftersound's for a medium strike.
inline float charDecay(const pd::Instrument& D, int i) {
  const pd::Partial& p = D.partials[i];
  return std::max(p.nm > 0 ? -p.dch : -p.s2[1], 0.05f);
}

// How much between-key blending goes by frequency rather than by partial number (0-1).
constexpr float kByFrequency = BY_FREQUENCY;
// Restrike: what the hammer's felt takes from the vibration it lands on, in dB, at the partials
// that move most under it. No recording here holds a string struck while it rings; measured on
// 10d6/piano-model, which strikes the moving string (tools/measure/restrike_felt.py: 0.0-0.6
// dB by fit, partials 1-6 of C3-C5; it was a judgment of 6). 0 makes a restrike at 100 % a plain
// sum of the two strikes, which tools/measure/restrike.py checks on a build with it at 0.
#ifndef RESTRIKE_FELT_DB
#define RESTRIKE_FELT_DB 0.6f
#endif
constexpr float kRestrikeFeltDb = RESTRIKE_FELT_DB;

// Measured key k's level (per mic, dB, at layer l0 + lf) and log characteristic decay at the
// frequency `rat` times the pitch of `note`: interpolated along k's own partials, in log frequency.
inline void atFrequency(const pd::Instrument& D, int k, int note, float rat, int l0, float lf, float& lvL, float& lvR, float& logDec) {
  const pd::Key& K = D.keys[k];
  float x = std::log(rat) + std::log(2.f) * ((note - K.note) / 12.f + (measuredCents(D, note) - K.cents) / 1200.f);
  auto level = [&](int i, int mic) {
    const auto& L = D.levels[i];
    return 0.01f * (L[l0][mic] + (L[l0 + 1][mic] - L[l0][mic]) * lf);
  };
  int prev = -1;
  float xp = 0;
  for (int i = K.first; i < K.first + K.count; ++i) {
    const pd::Partial& p = D.partials[i];
    float xi = std::log(p.n * std::sqrt((1 + K.B * p.n * p.n) / (1 + K.B))) + p.dev * (std::log(2.f) / 1200.f);
    if (xi >= x) {
      float u = prev < 0 ? 0.f : (x - xp) / std::max(xi - xp, 1e-6f);
      int a = prev < 0 ? i : prev;
      lvL = level(a, 0) + (level(i, 0) - level(a, 0)) * u;
      lvR = level(a, 1) + (level(i, 1) - level(a, 1)) * u;
      logDec = std::log(charDecay(D, a)) + (std::log(charDecay(D, i)) - std::log(charDecay(D, a))) * u;
      return;
    }
    prev = i;
    xp = xi;
  }
  int a = prev < 0 ? K.first : prev;   // above the key's last partial: its last one's
  lvL = level(a, 0);
  lvR = level(a, 1);
  logDec = std::log(charDecay(D, a));
}

// Adds a partial bank's output to a block: `step` advances its components one sample and returns
// that sample's half-done sums (Simd.h, half8/half4). Four samples at a time are finished and added
// together (each output sample still gets one addition, of the same sum, as one at a time did).
template <class Step>
inline void addTo(Buffer& out, int frames, Step&& step) {
  int i = 0;
  for (; i + 4 <= frames; i += 4) {
    F4 h0 = step(), h1 = step(), h2 = step(), h3 = step(), l, r;
    finish4(h0, h1, h2, h3, l, r);
    store(out.left + i, load(out.left + i) + l);
    store(out.right + i, load(out.right + i) + r);
  }
  for (; i < frames; ++i) {
    F4 s = finish1(step());
    out.left[i] += lane0(s);
    out.right[i] += lane1(s);
  }
}

struct Piano;
struct PianoVoice;

// Where the voices' components live: a pool, lent out in blocks of whole units. A voice can need kCapacity
// components, but all of them together far fewer, so room for the most in every voice (two slots a note, in
// each of a multi's eight parts) was 250 MB, nearly all of it never used. A pedalled glissando over the
// whole keyboard takes 9 000, all 88 keys struck at full force at once 40 000 for a moment (docs/MODEL.md, Memory).
// Allocated in prepare; take, give and grow only move marks and copy components, so a strike may call them.
struct ComponentPool {
  static constexpr int kUnit = 64;
  static constexpr int kUnits = 2048;
  static constexpr int kSize = kUnit * kUnits;
  // struct of arrays over the whole pool, so a voice's block is the same offset into each
  // (what each holds: PianoVoice, components)
  alignas(32) float re[kSize], im[kSize], pr[kSize], pi[kSize], wl[kSize], wrr[kSize], wri[kSize];
  float ratio[kSize], offset[kSize], centre[kSize], decay[kSize], extra[kSize], damp[kSize], gPrev[kSize];
  short mid[kSize];
  unsigned char pnum[kSize];
  bool freeStr[kSize];
  PianoVoice* owner[kUnits] = {};
  long long clock = 0;              // control blocks so far, every part's
  static constexpr long long kIdle = 2048;   // a voice that hasn't rendered for this long has been ended (well over a host block's worth, all parts')

  // The browser's build has one thread, so a page's parts share one pool. Elsewhere hosts play instances on
  // threads of their own: each synth has its own (and the system only backs the pages it touches).
  static std::shared_ptr<ComponentPool> make() {
#ifdef __wasi__
    static std::shared_ptr<ComponentPool> one(new ComponentPool);
    return one;
#else
    return std::shared_ptr<ComponentPool>(new ComponentPool);
#endif
  }

  bool isFree(int at, int units) const {
    for (int k = 0; k < units; ++k)
      if (owner[at + k]) return false;
    return true;
  }
  // A free run of `units` (a power of two, at a multiple of itself), or −1. Beside a taken one where there
  // is one, so the pool's wider runs stay whole.
  int take(PianoVoice* v, int units) {
    int found = -1;
    for (int at = 0; at < kUnits; at += units) {
      if (!isFree(at, units)) continue;
      if (found < 0) found = at;
      if (units < kUnits && !isFree(at ^ units, units)) { found = at; break; }
    }
    if (found >= 0)
      for (int k = 0; k < units; ++k) owner[found + k] = v;
    return found;
  }
  void give(int at, int units) {
    for (int k = 0; k < units; ++k) owner[at + k] = nullptr;
  }
};

struct PianoVoice : Voice {
  explicit PianoVoice(Piano& s) : synth(s) {
    for (float& g : pnGain) g = 1;
  }
  void prepare(const PrepareInfo& info) override { sr = static_cast<float>(info.sampleRate); }
  void start(const NoteOn& n, const StartInfo& s) override;
  void strike(VoiceContext& ctx, float vel);
  void release() override;
  void render(VoiceContext& ctx, Buffer& out) override;
  bool active() const override { return pending || count > 0 || knocking || striking; }

  // adds a component; with onset > 0 (dB/s) also a short-lived negative twin, so the
  // component swells in as 1 − e^{−t/τ} over the hammer's contact instead of starting at full level
  void add(float amp, float decayDb, float ratio, float offsetHz, float phase, float damp, float wl, float wr,
           float stereoPhase, float onset);
  void addOne(float amp, float decayDb, float ratio, float offsetHz, float phase, float damp, float wl, float wr,
              float stereoPhase, float extraDb);
  // dampMul: the damper's added rates' scale (the half pedal's (1 − depth)² over the Dampers time)
  void updatePoles(float pitchHz, float sustainScale, float unisonScale, float dampMul, float gamma);
  bool touchBlock(VoiceContext& ctx);
  bool listenBlock(VoiceContext& ctx);
  void cull();
  bool room(int more);   // makes sure `more` components fit after count, moving to a bigger block if need be
  void bind(int unitAt, int units);
  void giveBack();
  void arpBlock(VoiceContext& ctx, int frames, int pattern);
  void arpSequence(int scale, int lo, int hi, bool octaves);

  Piano& synth;
  float sr = 48000;
  int note = -1;
  int str = 60;   // the string it plays (Piano::strOf), as of its strike
  const pd::Instrument* vd = pd::kInstruments[0];   // the piano of its last strike
  bool pending = false;
  float pendingVel = 0;
  int count = 0;      // components in use; arrays are zero-padded to a multiple of kLanes
  // the soft pedal, while a strike adds its partials: each one's gain at the strike and later, and
  // how fast it moves from one to the other (dB/s; 0: no soft pedal)
  float unaEarly = 1, unaLate = 1, unaExtra = 0;
  bool damped = false;
  float vGain = 1;   // the level the kit scales this voice by (its note's MidiEvent::gain)
  // After key-up (docs/MODEL.md, Dampers): 0 the strings ring free (the damper is on its way, or the
  // key is held), 1 the damper's fall at dampRate, 2 the residual ring. relS counts from the
  // release; fallDb how far the strings have fallen in stage 1.
  int dStage = 0;
  float relS = 0, fallDb = 0, dampRate = 0;
  float dampDelayMs = 0;   // when the damper lands after key-up (ms), set at the strike
  bool arpVoice = false;   // started by the kit's arpeggiator or sequencer (StartInfo::arp)

  // components (struct of arrays, so the inner loop vectorises), in a block of the synth's pool
  // (ComponentPool): `capacity` of them, none while the voice is silent
  int capacity = 0, unitAt = 0;
  long long lastRender = 0;   // the pool's clock when it last rendered
  float *re = nullptr, *im = nullptr;   // state: amplitude and phase
  float *pr = nullptr, *pi = nullptr;   // pole: radius · e^{jω}
  float *wl = nullptr, *wrr = nullptr, *wri = nullptr;  // to left / right
  float *ratio = nullptr;     // frequency / the key's pitch
  float *offset = nullptr;    // beat offset (Hz), scaled by the unison setting
  float *centre = nullptr;    // where Unison spreads the offset from (Hz): its partial's sustained frequency
  float *decay = nullptr;     // natural decay (dB/s, negative), scaled by Sustain
  float *extra = nullptr;     // extra decay not scaled by Sustain (dB/s, positive): the onset twins
  float *damp = nullptr;      // extra decay with the damper down (dB/s, positive)

  // The partial arpeggiator (arp.*): each component's output gain, ramped across the control
  // block from gPrev to its partial's pnGain. It scales what the component sends to the mics, not
  // its state, so a partial comes back to exactly its natural level when its step has passed.
  unsigned char* pnum = nullptr;   // the partial number each component belongs to
  float* gPrev = nullptr;          // its output gain at the end of the last block (1 when idle)
  float pnGain[kMaxPartials + 1];  // per partial number, this block's target gain
  int curPn = 0;                   // the partial strike() is adding
  bool gainsLive = false;          // gains differ from 1 (or are ramping back): the slower path
  double arpPh = 0;                // steps since the strike
  int arpNext = 0;                 // the next step to choose a partial for
  unsigned char arpHist[4] = {};   // the partial of step k, at k & 3 (0: none)
  unsigned arpRng = 1, strikes = 0;
  int seq[kMaxPartials] = {}, seqN = 0, seqKey = -1;
  bool inSeq[kMaxPartials + 1] = {};   // the partials the pattern covers (in the scale and range)

  // Touch Point (touch.*): the finger's extra decay per partial number (dB/s, positive; all 0
  // with no finger on the string), and the settings it was worked out from
  float touchDb[kMaxPartials + 1] = {};
  // the key's preparation (Key maps: Point, Mute, Bolt, Wedge, Free), set at each strike: each partial's extra
  // damping (dB/s) and the share of its frequency it keeps. Unused unless prepared.
  bool prepared = false;
  float prepDb[kMaxPartials + 1] = {}, prepRatio[kMaxPartials + 1] = {}, prepGain[kMaxPartials + 1] = {};
  float prepX = 0.13f, prepMu = 0;   // where the object sits and its mass, for prepGain
  bool prepShaped = false;           // a bolt or wedge: the modes change shape (a mute alone doesn't)
  float prepComp = 1;                // and the loudness kept (as pointComp)
  // Free: the share of the strike that goes to the strings without the object, as components of
  // their own (freeStr) that the preparation doesn't touch; freeNext marks the ones addOne makes
  float freeShare = 0;
  bool freeNext = false;
  bool* freeStr = nullptr;
  float lastTouchPress = 0, lastTouchPoint = -1, lastTouchWidth = -1;
  bool lastTouchSnap = false;

  // Listening Point (listen.*): each partial's share of the note's first half second (set as the
  // strike adds its components), and the gain per partial number the settings and those give
  float listenPow[kMaxPartials + 1] = {};
  float listenGain[kMaxPartials + 1] = {};
  float lastListenDepth = 0, lastListenPoint = -1, lastListenWidth = -1;
  bool listenStruck = false;       // a strike since the gains were worked out
  int struckFrom = -1;             // this block's strike added the components from here on

  // Restrike (string.restrike): which measured mode a component is (its index in D.modes + 1),
  // so a new strike can add itself to the vibration already there; 0 for the rest (onset twins,
  // the soft pedal's copies, partials without modes), −1 for what a strike has left to fade
  short* mid = nullptr;
  short tagNext = 0;
  float centreNext = 0;   // the centre the next components take (addOne)
  float feltKeep[kMaxPartials + 1] = {};
  void foldOld(int j, int at, int old, float fade);

  // pole inputs last used, to recompute only on change
  float lastPitch = -1, lastSustain = -1, lastUnison = -1, lastDamper = -1, lastGamma = 0;
  bool lastDamped = false;
  int lastStage = 0;
  float lastDampMul = -1;

  // the strike's noise: octave bands of noise, per mic, each fading at its measured rate
  bool knocking = false;
  float nzEnv[2][pd::kNoiseBands] = {}, nzMul[pd::kNoiseBands] = {};
  float nzEnv2[2][pd::kNoiseBands] = {}, nzMul2[pd::kNoiseBands] = {};   // its slower second part,
  float nzDec2[pd::kNoiseBands] = {};   // dB/s, which the damper stops along with the strings
  bool nzDamped = false;
  float nzS[2][pd::kNoiseBands][2 * pd::kNoiseStages + 4] = {};
  float nzRise = 0, nzRiseMul = 0;   // the noise swells in with the partials: × (1 − nzRise)

  // the strike as recorded (tools/analyze_strike.py), from A2 up: the key's response, played back
  // at its level for this velocity, the knock's (0-40 ms) crossing over to its slower part's
  // (30-50 ms). A few at once, so a fast repeat doesn't cut the last one off.
  struct StrikePlay {
    bool on = false, damped = false;
    int index = 0;
    const pd::Instrument* src = nullptr;   // the piano whose response it is
    float pos = 0, step = 1;      // in the response's samples
    float g1[2] = {}, g2[2] = {}, env = 1, envMul = 1;
    float b0 = 1, b1 = 0, a1 = 0, x1[2] = {}, y1[2] = {};   // the brightness shelf, per mic
    // Hardness: the hammer spectrum's ratio, (1 + (f/fc)²) / (1 + (f/fc')²), as two first-order
    // sections, per mic
    bool hard = false;
    float hb0 = 1, hb1 = 0, ha1 = 0, hx[2][2] = {}, hy[2][2] = {};
    // The hammer's surface: up to three second-order sections per mic (two high shelves for Edge and
    // Core, one first-order shelf for Weight) and the gain that keeps the note's loudness
    int surf = 0;
    float sc[3][5] = {}, sz[3][2][2] = {}, sg = 1;
  };
  static constexpr int kStrikeSlots = 4;   // strikes sounding at once (each from two microphone positions: Mic Blend)
  StrikePlay plays[2 * kStrikeSlots];
  bool striking = false;
  void renderStrikes(Buffer& out, int frames, float damperDbPerS);
};

struct Piano : Synth {
  Param touch, dynamics, toneRange, softAttack, softPedal, velMap, bright, attack, hammer, hardness, strikePoint, strikeDepth, body, mech, pedalNoise, unison, stretch, stiffness, overtoneDecay, sustain, damper,
      resonance, topDampers, width, room, piano, micPosition, micSecond, micBlend, arpPattern, arpScale, arpLow, arpHigh, arpRate, arpSync, arpDivision,
      arpOverlap, arpBoost, arpOthers, arpGroup, arpWidth, touchPress, touchPoint, touchWidth, restrike, touchSnap, touchDry, listenDepth, listenPoint, listenWidth, spaceType, spaceDecay, spaceSize, spacePredelay,
      spaceDamping, spaceEarly, spaceLowCut, spaceHighCut, hamEdge, hamWeight, hamCore, hamMorph, hamMaterial, hamWear, hamUneven, keysDepth;
  Custom<KeyMaps> keyMaps;
  // the maps as of this host block (processEvents), for the voices and the bank: a plain copy, so
  // a voice's every block doesn't go through the custom state's read (2-4 % of the browser's time
  // in a pedalled glissando). mapsMoved: changed since the bank last looked.
  KeyMaps maps;
  bool mapsMoved = true;
  float lastMapDepth = -1;
  float eventMapDepth = 1;   // Key Map Depth as of this host block (processEvents)
  static constexpr std::array<float, 128> kOnes = [] { std::array<float, 128> a{}; for (float& v : a) v = 1.f; return a; }();
  std::array<float, 128> bankSusK = kOnes, bankDampK = kOnes, bankStiffK = kOnes;   // each free string's map factors (× Depth)
  Prep bankPrep[128];   // each free string's preparation (Key maps: Point, Mute, Bolt, Wedge; the bank's one string a key takes no Free)
  // a key's damper time from its map (× the Dampers setting)
  float damperMap(int key, float depth) const { return mapPower(maps.damper[mapIndex(key)], depth); }

  void defineParams(ParamBuilder& b) override {
    touch = b.add("play.touch").name("Touch").range(-1, 1).def(0).group("Playing");
    dynamics = b.add("play.dynamics").name("Dynamics").range(25, 150).def(100).unit("%").group("Playing");
    toneRange = b.add("play.tone").name("Tone Range").range(0, 150).def(100).unit("%").group("Playing");
    velMap = b.add("play.velmap").name("Velocity Map").choices({"Smooth", "As Recorded"}).group("Playing");
    softAttack = b.add("play.softattack").name("Soft Attack").range(0, 600).def(25).unit("%").group("Playing");
    softPedal = b.add("play.softpedal").name("Soft Pedal").range(0, 100).def(0).unit("%").cc(67).group("Playing");
    bright = b.add("tone.bright").name("Brightness").range(-6, 6).def(0).unit("dB").modulatable().group("Tone");
    attack = b.add("tone.attack").name("Attack").range(25, 400).log().def(100).unit("%").modulatable().group("Tone");
    body = b.add("tone.body").name("Body").range(-40, 12).def(0).unit("dB").modulatable().group("Tone");
    hammer = b.add("tone.hammer").name("Hammer").range(-40, 12).def(0).unit("dB").modulatable().group("Tone");
    hardness = b.add("tone.hardness").name("Hardness").range(-100, 100).def(0).unit("%").modulatable().group("Tone");
    strikePoint = b.add("tone.strikepoint").name("Strike Point").range(2, 50).log().def(12).unit("%").modulatable().group("Tone");
    strikeDepth = b.add("tone.strikedepth").name("Strike Depth").range(0, 100).def(0).unit("%").modulatable().group("Tone");
    mech = b.add("tone.mech").name("Key & Pedal").range(-40, 12).def(0).unit("dB").group("Tone");
    // the sustain pedal's own sound alone, on top of Key & Pedal (its thump, and the strings' ring as
    // the dampers lift): a multi's extra voices turn it off, so the pedal isn't heard twice
    pedalNoise = b.add("tone.pedal").name("Pedal").range(-40, 12).def(0).unit("dB").group("Tone");
    unison = b.add("string.unison").name("Unison").range(0, 300).def(100).unit("%").modulatable().group("Strings");
    stretch = b.add("string.stretch").name("Stretch").range(0, 200).def(100).unit("%").group("Strings");
    stiffness = b.add("string.stiffness").name("Stiffness").range(0, 800).def(100).unit("%").group("Strings");
    overtoneDecay = b.add("string.overtonedecay").name("Overtone Decay").range(-100, 100).def(0).unit("%").modulatable().group("Strings");
    sustain = b.add("string.sustain").name("Sustain").range(25, 400).log().def(100).unit("%").modulatable().group("Strings");
    damper = b.add("string.damper").name("Dampers").range(25, 400).log().def(100).unit("%").modulatable().group("Strings");
    topDampers = b.add("string.topdampers").name("Top Dampers").choices({"None above E6", "All keys"}).group("Strings");
    // Restrike (PianoVoice::strike): a key struck while it rings. 0 hands the old vibration over (bit-identical)
    restrike = b.add("string.restrike").name("Restrike").range(0, 100).def(0).unit("%").modulatable().group("Strings");
    resonance = b.add("string.resonance").name("Resonance").range(-40, 24).def(0).unit("dB").modulatable().group("Strings");
    width = b.add("space.width").name("Width").range(0, 150).def(100).unit("%").modulatable().group("Space");
    room = b.add("space.room").name("Reverb").range(0, 100).def(12).unit("%").modulatable().group("Space");
    // the reverb (Reverb.h): early reflections by convolution, a feedback-network tail
    spaceType = b.add("space.type").name("Space").choices({"Room", "Chamber", "Hall", "Cathedral", "Plate"}).def(2).group("Space");
    spaceDecay = b.add("space.decay").name("Decay").range(25, 300).log().def(100).unit("%").modulatable().group("Space");
    spaceSize = b.add("space.size").name("Size").range(50, 200).log().def(100).unit("%").modulatable().group("Space");
    spacePredelay = b.add("space.predelay").name("Pre-delay").range(0, 200).def(0).unit("ms").group("Space");
    spaceDamping = b.add("space.damping").name("Damping").range(0, 100).def(50).unit("%").modulatable().group("Space");
    spaceEarly = b.add("space.early").name("Early").range(-30, 6).def(0).unit("dB").group("Space");
    spaceLowCut = b.add("space.lowcut").name("Low Cut").range(20, 1000).log().def(50).unit("Hz").group("Space");
    spaceHighCut = b.add("space.highcut").name("High Cut").range(1000, 20000).log().def(16000).unit("Hz").modulatable().group("Space");
    // the partial arpeggiator (PianoVoice::arpBlock): Off leaves the piano bit-identical
    arpPattern = b.add("parp.pattern").name("Partial Arp Pattern").choices({"Off", "Up", "Down", "Up & Down", "Random"}).group("Partial Arp");
    arpScale = b.add("parp.scale").name("Partial Arp Partials")
                   .choices({"Major Pentatonic", "Minor Pentatonic", "Major Triad", "All Harmonics", "Odd Harmonics"})
                   .group("Partial Arp");
    arpLow = b.add("parp.low").name("Partial Arp Lowest").range(1, 48).def(3).integer().group("Partial Arp");
    arpHigh = b.add("parp.high").name("Partial Arp Highest").range(2, 96).def(16).integer().group("Partial Arp");
    arpRate = b.add("parp.rate").name("Partial Arp Rate").range(0.25, 20).log().def(5).unit("Hz").modulatable().group("Partial Arp");
    arpSync = b.add("parp.sync").name("Partial Arp Sync").toggle().group("Partial Arp");
    arpDivision = b.add("parp.division").name("Partial Arp Division")
                      .choices({"1/2", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"}).def(4).group("Partial Arp");
    arpOverlap = b.add("parp.overlap").name("Partial Arp Overlap").range(0, 200).def(100).unit("%").modulatable().group("Partial Arp");
    arpBoost = b.add("parp.boost").name("Partial Arp Boost").range(-40, 24).def(-20).unit("dB").modulatable().group("Partial Arp");
    arpOthers = b.add("parp.others").name("Partial Arp Rest").range(-40, 0).def(0).unit("dB").modulatable().group("Partial Arp");
    arpGroup = b.add("parp.group").name("Partial Arp Group").choices({"Single", "Octaves"}).def(1).group("Partial Arp");
    arpWidth = b.add("parp.width").name("Partial Arp Width").range(0, 1).def(0).unit("oct").modulatable().group("Partial Arp");
    // Touch Point (PianoVoice::touchBlock): a finger on the strings. Press 0 leaves the piano bit-identical
    touchPress = b.add("touch.press").name("Touch Press").range(0, 2000).exp(3).def(0).unit("dB/s").modulatable().group("Touch Point");
    touchPoint = b.add("touch.point").name("Touch Point").range(2, 50).log().def(50).unit("%").modulatable().group("Touch Point");
    touchWidth = b.add("touch.width").name("Touch Width").range(0, 30).exp(3).def(1).unit("%").modulatable().group("Touch Point");
    touchSnap = b.add("touch.snap").name("Touch Snap").toggle().def(1).group("Touch Point");
    // Listening Point (PianoVoice::listenBlock): where along the string the sound is taken. Depth 0 leaves the piano bit-identical
    listenDepth = b.add("listen.depth").name("Listening Depth").range(0, 100).def(0).unit("%").modulatable().group("Listening Point");
    listenPoint = b.add("listen.point").name("Listening Point").range(2, 50).log().def(12).unit("%").modulatable().group("Listening Point");
    listenWidth = b.add("listen.width").name("Listening Width").range(0, 20).exp(3).def(0).unit("%").modulatable().group("Listening Point");
    touchDry = b.add("touch.dry").name("Touch Dry").range(0, 100).def(0).unit("%").group("Touch Point");
    // The hammer's surface (PianoVoice::strike; docs/MODEL.md): other surfaces than this piano's felt. At
    // their defaults (and Morph on at Material 0) the piano is bit-identical. Morph on: Material sets
    // Edge, Weight and Core, and their own values aren't read
    hamEdge = b.add("hammer.edge").name("Hammer Edge").range(0, 100).def(0).unit("%").modulatable().group("Hammer Surface");
    hamWeight = b.add("hammer.weight").name("Hammer Weight").range(25, 400).log().def(100).unit("%").modulatable().group("Hammer Surface");
    hamCore = b.add("hammer.core").name("Hammer Core").range(0, 100).def(0).unit("%").modulatable().group("Hammer Surface");
    hamMorph = b.add("hammer.morph").name("Hammer Morph").toggle().group("Hammer Surface");
    hamMaterial = b.add("hammer.material").name("Hammer Material").range(0, 100).def(0).unit("%").modulatable().group("Hammer Surface");
    // Wear: the felt packed hard where the piano is played most. Uneven: every key its own hammer. On top
    // of Edge and Weight wherever those come from (set by hand or by Material); 0 is bit-identical
    hamWear = b.add("hammer.wear").name("Hammer Wear").range(0, 100).def(0).unit("%").modulatable().group("Hammer Surface");
    keysDepth = b.add("keys.depth").name("Key Map Depth").range(0, 200).def(100).unit("%").modulatable().group("Keys");
    hamUneven = b.add("hammer.uneven").name("Hammer Uneven").range(0, 100).def(0).unit("%").modulatable().group("Hammer Surface");
    // Which measured piano plays (src/Instruments.h; docs/MODEL.md, Other pianos). Append only: a
    // patch stores the index.
    piano = b.add("tone.piano").name("Piano").choices({"Yamaha C5 (Salamander)", "Steinway B (Iowa)", "Kawai grand (VCSL)",
                                                         "Knight upright (VCSL)", "Steinway B 1890s (VCSL)", "Steinway D (bitKlavier)"}).group("Tone");
    // The microphones (src/Instruments.h's MicPosition, append only; docs/MODEL.md, Microphone positions):
    // recorded for the Steinway D, modelled for the other grands. Read at each strike.
    micPosition = b.add("mic.position").name("Mic Position").choices({"As Recorded", "Harp", "Stage Lid", "House", "Lip"}).def(0).group("Microphones");
    micSecond = b.add("mic.second").name("Second Mic").choices({"As Recorded", "Harp", "Stage Lid", "House", "Lip"}).def(3).group("Microphones");
    micBlend = b.add("mic.blend").name("Mic Blend").range(0, 100).def(0).unit("%").modulatable().group("Microphones");
    // the kit's arpeggiator and sequencer (features.arp, API.md §4b): a piano's notes end with their
    // dampers, so its notes have no note envelope unless one is chosen
    b.kitDefault("arp.envMode", 0);
  }

  // patchVersion 2: the Partial Arp's parameters moved from arp.* to parp.*, which the kit's
  // arpeggiator now owns
  void migratePatch(int fromVersion, PatchData& p) override {
    if (fromVersion < 2)
      for (const char* id : {"pattern", "scale", "low", "high", "rate", "sync", "division", "overlap", "boost",
                             "others", "group", "width"}) {
        std::string from = std::string("arp.") + id;
        if (p.hasParam(from)) p.renameParam(from, std::string("parp.") + id);
      }
  }

  void defineCustom(CustomBuilder& b) override {
    keyMaps = b.add<KeyMaps>("keys", {
      // only the maps that differ from neutral are saved, so a patch that doesn't use them stays as it was
      .save = [](const KeyMaps& k, Json& j) {
        j = Json::object();
        auto put = [&](const char* id, const std::array<float, kMapKeys>& a, float neutral) {
          for (float v : a)
            if (v != neutral) {
              j[id] = a;
              return;
            }
        };
        put("tune", k.tune, 0.f);
        put("unison", k.unison, 1.f);
        put("hammer", k.hammer, 0.f);
        put("level", k.level, 0.f);
        put("sustain", k.sustain, 1.f);
        put("damper", k.damper, 1.f);
        put("stiff", k.stiff, 1.f);
        put("point", k.point, 0.13f);
        put("mute", k.mute, 0.f);
        put("bolt", k.bolt, 0.f);
        put("wedge", k.wedge, 0.f);
        put("free", k.free, 0.f);
      },
      .load = [](const Json& j, KeyMaps& k) {
        k = KeyMaps{};
        auto get = [&](const char* id, std::array<float, kMapKeys>& a, float lo, float hi) {
          if (!j.contains(id)) return;
          j[id].to(a);
          for (float& v : a) v = std::isfinite(v) ? std::clamp(v, lo, hi) : (lo + hi) * 0.5f;
        };
        get("tune", k.tune, -50.f, 50.f);
        get("unison", k.unison, 0.f, 4.f);
        get("hammer", k.hammer, -1.f, 1.f);
        get("level", k.level, -18.f, 6.f);
        get("sustain", k.sustain, 0.25f, 4.f);
        get("damper", k.damper, 0.25f, 32.f);
        get("stiff", k.stiff, 0.f, 4.f);
        get("point", k.point, 0.02f, 0.5f);
        get("mute", k.mute, 0.f, 1.f);
        get("bolt", k.bolt, 0.f, 2.f);
        get("wedge", k.wedge, 0.f, 1.f);
        get("free", k.free, 0.f, 1.f);
      },
      .initial = {},
    });
  }

  // the piano being played (the Piano choice, tone.piano): read once per host block (processEvents)
  const pd::Instrument* inst = pd::kInstruments[0];
  const pd::ModelledPositions* modelled = nullptr;   // the grands' positions, shared by every instance (prepare)
  // a piano heard from a position: itself, where it was recorded or has no other
  const pd::Instrument* positionOf(const pd::Instrument* piano, int position) const {
    if (position < 0 || position >= pd::kMicPositions) return piano;
    if (piano == &pd::steinwayd::instrument) return pd::kSteinwayDPositions[position];
    const pd::Instrument* m = modelled ? modelled->of(piano, position) : nullptr;
    return m ? m : piano;
  }

  std::shared_ptr<ComponentPool> pool;   // the voices' components (prepare)

  std::unique_ptr<Voice> makeVoice() override { return std::make_unique<PianoVoice>(*this); }

  // The recording's stretch tuning, scaled by Stretch, on top of the scale's pitch (API.md §4c).
  double tune(const NoteContext& n) override {
    const pd::Instrument& D = *inst;
    double t = n.get(stretch) * 0.01 * measuredCents(D, strOf[n.note & 127]) * 0.01;
    float c = keyMaps.read().tune[mapIndex(n.note)];   // the key's own tuning (Key maps)
    if (c != 0) t += c * n.get(keysDepth) * 0.0001;
    return t;
  }

  // Velocity → loudness and tone, smoothly, across the key's measured range (its softest
  // recording to its loudest), whatever the recorded layers' own velocity spacing. The
  // tone comes from the recorded layer with that loudness, and Tone Range moves it towards the
  // loudest layer (< 100 %) or further down (> 100 %). Dynamics scales the loudness range alone.
  struct VelMap {
    float layer;    // 0-based layer position for tone and decay
    float gainDb;   // level change to apply to that layer's measurements
    float relDb;    // loudness against the hardest strike (for the page's graph)
    float v;        // velocity after Touch, 1…127
  };
  static constexpr float kBelowSoftest = 6.f;
  static constexpr float kVelCurve = 1.5f;   // a feather-light strike: this far under the softest recording
  VelMap velocityMap(int note, float vel01, float touchV, float dynPct, float tonePct, int mapMode = 0) const {
    const pd::Instrument& D = *inst;
    KeySpan s = spanFor(D, note);
    const pd::Key& ka = D.keys[s.a];
    const pd::Key& kb = D.keys[s.b];
    float loud[pd::kLayers], mono[pd::kLayers];
    for (int i = 0; i < pd::kLayers; ++i) {
      loud[i] = ka.loud[i] + (kb.loud[i] - ka.loud[i]) * s.w;
      mono[i] = i == 0 ? loud[0] : std::max(mono[i - 1], loud[i]);   // made monotonic to invert
    }
    VelMap m;
    m.v = 1.f + 126.f * std::pow(std::clamp(vel01, 0.f, 1.f), std::exp2(touchV));
    float top = mono[pd::kLayers - 1], bottom = mono[0] - kBelowSoftest;
    if (mapMode == 1) {
      // As Recorded: the sample library's own velocity ranges (the middle of each layer's range
      // plays that layer), for comparing with the recordings layer by layer
      float lpL = 0, below = 0;
      if (m.v <= D.layerVel[0]) {
        below = 6.f * std::log2(std::max(m.v, 1.f) / D.layerVel[0]);
      } else if (m.v >= D.layerVel[pd::kLayers - 1]) {
        lpL = pd::kLayers - 1;
      } else {
        int i = 0;
        while (i + 2 < pd::kLayers && m.v >= D.layerVel[i + 1]) ++i;
        lpL = i + (m.v - D.layerVel[i]) / (D.layerVel[i + 1] - D.layerVel[i]);
      }
      int a0 = std::min(static_cast<int>(lpL), pd::kLayers - 2);
      float target = loud[a0] + (loud[a0 + 1] - loud[a0]) * (lpL - a0) + below;
      return finish(m, loud, lpL, target, loud[pd::kLayers - 1], dynPct, tonePct);
    }
    // loudness falls slowly from the top and faster towards the softest touch, (1 − u)^1.5:
    // half velocity is about a third of the range down
    float target = top - (top - bottom) * std::pow(1.f - (m.v - 1.f) / 126.f, kVelCurve);
    float lpL = 0;
    if (target > mono[0]) {
      int i = 0;
      while (i + 2 < pd::kLayers && target > mono[i + 1]) ++i;
      float d = mono[i + 1] - mono[i];
      lpL = std::min(i + (d > 1e-6f ? (target - mono[i]) / d : 1.f), static_cast<float>(pd::kLayers - 1));
    }
    return finish(m, loud, lpL, target, top, dynPct, tonePct);
  }
  // Tone Range moves the tone layer; Dynamics scales the loudness's distance from the top; the
  // level change makes up the difference between the tone layer's own loudness and the target.
  static VelMap finish(VelMap m, const float* loud, float lpL, float target, float top, float dynPct, float tonePct) {
    float last = static_cast<float>(pd::kLayers - 1);
    m.layer = std::clamp(last - (last - lpL) * tonePct * 0.01f, 0.f, last);
    int l0 = std::min(static_cast<int>(m.layer), pd::kLayers - 2);
    float lf = m.layer - l0;
    float loudAtTone = loud[l0] + (loud[l0 + 1] - loud[l0]) * lf;
    float finalDb = top + dynPct * 0.01f * (target - top);
    m.gainDb = finalDb - loudAtTone;
    m.relDb = finalDb - top;
    return m;
  }

  // The page's velocity graph: it asks for a key's curve; each strike reports its point.
  MessageId velQuery, velPoint, velNote;
  void defineMessages(MessageBuilder& b) override {
    velQuery = b.add("vel.query");   // page → engine: [key]
    velPoint = b.add("vel.point");   // engine → page: [index, velocity, dB, tone 0-1]
    velNote = b.add("vel.note");     // engine → page: [key, velocity, dB, tone 0-1] for each strike
  }
  void reportCurve(EventContext& ctx, int key) {
    constexpr int kPoints = 32;
    for (int i = 0; i < kPoints; ++i) {
      float v01 = static_cast<float>(i) / (kPoints - 1);
      VelMap m = velocityMap(strOf[key & 127], std::max(v01, 1.f / 127.f), ctx.get(touch), ctx.get(dynamics), ctx.get(toneRange),
                             ctx.choice(velMap));
      ctx.post(velPoint, {static_cast<float>(i), v01 * 127.f, m.relDb, m.layer / (pd::kLayers - 1)});
    }
  }

  // One voice per played key: a key that is still sounding is struck again in place. Notes from
  // the kit's arpeggiator or sequencer take a voice of their own, so its crossfades and overlapping
  // gates can sound two notes of one key at once. NoteOn doesn't say which notes are the kit's,
  // so the synth counts the keys played this host block (processEvents) and the rest are its.
  int allocateVoice(const NoteOn& n, VoicePool& pool) override {
    int key = n.note & 127;
    bool played = playedPending[key] > 0;
    if (played) --playedPending[key];
    if (played || arpType == 0)
      for (int i = 0; i < pool.size(); ++i)
        if (pool.note(i) == n.note && pool.state(i) != VoicePool::State::Free &&
            pool.state(i) != VoicePool::State::Fading)
          return i;
    int f = pool.findFree();
    return f >= 0 ? f : pool.defaultAllocate(n);
  }

  // Load guard: voices add up their components each block; when the total
  // passes kBudget, the floor below which components are dropped rises.
  int compsNow = 0;
  float floorDb = kFloorDb;

  // Band-pass filters for the strike's noise: two identical RBJ band-pass
  // stages per octave band and a 4th-order low-pass just above it (the top
  // keys' knock falls ~45 dB over two octaves, which plain band-passes spill
  // across as hiss), each band scaled so white noise through it comes out at
  // unit RMS.
  // tools/make_header.py solves the band gains against these same filters.
  struct Band {
    float b0 = 0, a1 = 0, a2 = 0, norm = 0;   // the band-pass stages (b1 = 0, b2 = −b0)
    float lp[2][5] = {};                      // the low-pass above it: two biquads b0 b1 b2 a1 a2
    bool hasLp = false;
  };
  Band bands[pd::kNoiseBands];

  // The reverb (Reverb.h): its input and output for one control block.
  piano_reverb::Reverb reverb;
  float revL[32] = {}, revR[32] = {}, wetL[32] = {}, wetR[32] = {};
  float sr = 48000;

  void prepare(const PrepareInfo& info) override {
    sr = static_cast<float>(info.sampleRate);
    if (!pool) pool = ComponentPool::make();
    for (short& v : modeSlot) v = -1;
    for (float& g : noteGain) g = 1.f;
    arpOn = info.param("arp.on");
    halfPedal = info.param("sk.halfPedal");
    a4 = info.param("sk.a4");
    reverb.prepare(sr);
    pd::unpackStrikes();
    modelled = &pd::ModelledPositions::shared();
    buildBank();
    for (int c = 0; c < 2; ++c)
      for (int b = 0; b < pd::kNoiseBands; ++b) bandRng[c][b].seed(0x51ed270bu + 977u * static_cast<unsigned>(b + 16 * c));
    std::copy_n(sharedBands(info.sampleRate).bands, pd::kNoiseBands, bands);
  }

  // The bands depend only on the sample rate: worked out once per process (a page has eight parts, and
  // measuring the noise took each of them 20 ms at start-up), as the reverb's spaces are (Reverb.h).
  struct BandSet {
    double sampleRate = 0;
    Band bands[pd::kNoiseBands];
  };
  static const BandSet& sharedBands(double sampleRate) {
    static std::vector<std::unique_ptr<BandSet>> made;
#ifndef __wasi__   // (the browser's build has one thread)
    static std::mutex m;
    std::lock_guard<std::mutex> lock(m);   // prepare only, never on the audio thread
#endif
    for (auto& p : made)
      if (p->sampleRate == sampleRate) return *p;
    made.push_back(std::make_unique<BandSet>());
    made.back()->sampleRate = sampleRate;
    Band(&bands)[pd::kNoiseBands] = made.back()->bands;
    const float sr = static_cast<float>(sampleRate);
    // The noise bands' normalisation below draws from this generator after the old room's impulse
    // (1.6 s of two noise channels) did: keep those draws, so the dry piano stays bit-identical.
    dsp::Rng rng;
    rng.seed(0x9e3779b9u);
    for (int i = 0, len = static_cast<int>(1.6 * sampleRate); i < 2 * len; ++i) rng.bipolar();
    for (int b = 0; b < pd::kNoiseBands; ++b) {
      Band& bd = bands[b];
      float fc = pd::kNoiseBandLow[b] * 1.41421356f;
      if (fc * 1.41421356f > 0.49f * sr) { bd = Band{}; continue; }
      float w0 = kTwoPi * fc / sr, alpha = std::sin(w0) / (2 * pd::kNoiseQ), a0 = 1 + alpha;
      bd.b0 = alpha / a0;
      bd.a1 = -2 * std::cos(w0) / a0;
      bd.a2 = (1 - alpha) / a0;
      // a 4th-order Butterworth low-pass at kNoiseLpRatio × the band's lower edge, so a loud band
      // spills little into the quieter ones above it (the knock's spectrum falls with frequency)
      float fl = pd::kNoiseBandLow[b] * pd::kNoiseLpRatio;
      bd.hasLp = fl < 0.45f * sr;
      const float qs[2] = {0.5411961f, 1.3065630f};
      for (int k = 0; k < 2 && bd.hasLp; ++k) {
        float wl = kTwoPi * fl / sr, al = std::sin(wl) / (2 * qs[k]), c = std::cos(wl), n0 = 1 + al;
        bd.lp[k][0] = (1 - c) / 2 / n0;
        bd.lp[k][1] = (1 - c) / n0;
        bd.lp[k][2] = (1 - c) / 2 / n0;
        bd.lp[k][3] = -2 * c / n0;
        bd.lp[k][4] = (1 - al) / n0;
      }
      float st[2 * pd::kNoiseStages + 4] = {};
      double var = 0;
      int n = static_cast<int>(sr);
      for (int i = 0; i < n + 2000; ++i) {
        float y = bandStep(bd, rng.bipolar(), st);
        if (i >= 2000) var += double(y) * y;
      }
      bd.norm = static_cast<float>(1.0 / std::sqrt(var / n));
    }
    return *made.back();
  }

  // one sample of a band: identical band-pass stages (transposed direct form II; b1 = 0, b2 = −b0)
  static float bandStep(const Band& b, float x, float* st) {
    for (int k = 0; k < pd::kNoiseStages; ++k) {
      float y = b.b0 * x + st[2 * k];
      st[2 * k] = -b.a1 * y + st[2 * k + 1];
      st[2 * k + 1] = -b.b0 * x - b.a2 * y;
      x = y;
    }
    if (b.hasLp)
      for (int k = 0; k < 2; ++k) {
        const float* c = b.lp[k];
        float* s = st + 2 * pd::kNoiseStages + 2 * k;
        float y = c[0] * x + s[0];
        s[0] = c[1] * x - c[3] * y + s[1];
        s[1] = c[2] * x - c[4] * y;
        x = y;
      }
    return x;
  }

  // The body's ring: after each strike the soundboard, case and room ring on, as diffuse
  // sound between the strings' partials (tools/analyze_body.py). Kept per key here rather than
  // in the voice, so it rings on after a short note's voice has finished. One shared bank of
  // octave-band noise plays it: the keys' powers add per band, as independent noises do.
  static constexpr float kBodyRiseS = 0.03f;   // it builds up over the first tens of ms
  float bodyPow[128][2][pd::kNoiseBands] = {};
  float bodyDec[128][pd::kNoiseBands] = {};     // dB/s
  float bodyRise[128] = {};                     // × (1 − bodyRise)², bodyRise falling from 1
  float bodyDamp[128] = {};                     // the key's damper is down: its rate (dB/s), else 0
  // renderBody's power decay per block, kept while bodyDec and the block's length stay as they were
  float bodyMul[128][pd::kNoiseBands] = {}, bodyMulDec[128][pd::kNoiseBands] = {};
  int bodyMulN[128] = {};
  bool bodyOn[128] = {};
  float bodyState[2][pd::kNoiseBands][2 * pd::kNoiseStages + 4] = {};
  dsp::Rng bandRng[2][pd::kNoiseBands];

  void addBody(int key, const float (&powL)[pd::kNoiseBands], const float (&powR)[pd::kNoiseBands],
               const float (&dec)[pd::kNoiseBands]) {
    key = std::clamp(key, 0, 127);
    for (int b = 0; b < pd::kNoiseBands; ++b) {
      bodyPow[key][0][b] += powL[b];
      bodyPow[key][1][b] += powR[b];
      // a strike whose key was already let go (note-on and note-off in one block, the strike
      // coming at the next render) rings damped from the start
      bodyDec[key][b] = bodyDamp[key] > 0 ? std::min(dec[b], -bodyDamp[key]) : dec[b];
    }
    bodyRise[key] = 1;
    bodyOn[key] = true;
  }
  // the key's damper falls: its ring fades as its strings do (keys without dampers ring on)
  void dampBody(int key, float dampDbPerS) {
    key = std::clamp(key, 0, 127);
    bodyDamp[key] = std::max(dampDbPerS, 0.f);
    if (dampDbPerS <= 0) return;
    for (int b = 0; b < pd::kNoiseBands; ++b) bodyDec[key][b] = std::min(bodyDec[key][b], -dampDbPerS);
  }
  // Touch Point's Dry: the finger stops the key's ring in the body too. A choice of sound, not
  // physics: the ring is the body and the other strings answering the strike, which a finger on
  // this key's strings doesn't reach. It stays stopped until the key is struck again.
  void touchBody(int key, float dbPerS) {
    key = std::clamp(key, 0, 127);
    for (int b = 0; b < pd::kNoiseBands; ++b) bodyDec[key][b] = std::min(bodyDec[key][b], -dbPerS);
  }
  void clearBody() {
    for (int k = 0; k < 128; ++k) {
      bodyOn[k] = false;
      for (auto& ch : bodyPow[k]) for (float& v : ch) v = 0;
    }
    for (auto& ch : bodyState) for (auto& b : ch) for (float& v : b) v = 0;
  }


  // ---- mechanical noises: a key coming up, the pedal going down and up (tools/analyze_mech.py).
  // Each is a recorded envelope over octave bands of noise; they play through the body's band bank,
  // their powers adding to its, so they cost almost nothing.
  struct Mech {
    const signed char* env = nullptr;
    int frames = 0;
    float pos = 0;        // samples since it started (negative: still to come in this block)
    float pw[2][pd::kNoiseBands] = {};
    bool on = false;
  };
  static constexpr int kMechSlots = 16;
  Mech mechs[kMechSlots];
  float noteVel[128] = {};
  // each key's level from its last note-on (MidiEvent::gain: a multi's zone, an echo; API.md §5b).
  // The kit scales a voice's output by it; what the synth plays itself (the body's ring, the key's
  // release noise) takes it here, and a voice struck again at another level keeps what already
  // rings at its old one (PianoVoice::strike).
  float noteGain[128];
  int pedalTake = 0;

  void startMech(const signed char* env, int frames, const short (&lv)[2][pd::kNoiseBands], float gainDb, int offset) {
    int slot = 0;
    for (int i = 0; i < kMechSlots; ++i) {
      if (!mechs[i].on) { slot = i; break; }
      if (mechs[i].pos > mechs[slot].pos) slot = i;   // all busy: replace the oldest
    }
    Mech& m = mechs[slot];
    m.env = env;
    m.frames = frames;
    m.pos = -static_cast<float>(offset);
    for (int c = 0; c < 2; ++c)
      for (int b = 0; b < pd::kNoiseBands; ++b)
        m.pw[c][b] = lv[c][b] > -14000 ? std::pow(10.f, (0.01f * lv[c][b] + gainDb) * 0.1f) : 0.f;
    m.on = true;
  }
  // a mechanical noise's power at a moment (relative to its peak)
  float mechEnvAt(const Mech& m, float pos) const {
    const pd::Instrument& D = *inst;
    if (pos <= 0) return 0;
    float f = pos / (D.mechFrameS * sr);
    int i = static_cast<int>(f);
    if (i >= m.frames || m.env[i] == -128) return 0;
    float a = m.env[i];
    float b = (i + 1 < m.frames && m.env[i + 1] != -128) ? m.env[i + 1] : a - 20.f;   // the last frame fades out
    return std::pow(10.f, (a + (b - a) * (f - i)) * 0.1f);
  }

  // ---- the strings' sympathetic ring. Every string's lower partials (to the 16th, below 4 kHz) are
  // a bank of resonators at the same frequencies the voices play, with the strings' measured slow
  // decay. A string whose damper is up (the pedal is down, its key is held, or it has no damper)
  // and which isn't sounding as a voice of its own is driven by everything the piano plays, so it
  // picks up the partials near its own: an octave below sets the upper string's fundamental going,
  // a fifth sets the twelfth's, and so on. Lifting the dampers with the pedal sets the free strings
  // ringing too (pedalRing). Damped strings fade at the damper's rate.
  static constexpr int kBankLanes = 4;   // one group of four (Simd.h, renderBank)
  static constexpr int kBankCap = 88 * kBankMaxPartial;
  // The bank runs at half the sample rate (its partials are all below 4 kHz): the input is averaged
  // over pairs of samples and the output interpolated back, two samples late.
  float dAcc = 0, dPrevL = 0, dPrevR = 0, dCurL = 0, dCurR = 0;
  int dPhase = 0;
  float dIn[kControlBlock / 2 + 1] = {}, dOutL[kControlBlock / 2 + 1] = {}, dOutR[kControlBlock / 2 + 1] = {};
  alignas(32) float bRe[kBankCap] = {}, bIm[kBankCap] = {}, bPr[kBankCap] = {}, bPi[kBankCap] = {};
  alignas(32) float bWl[kBankCap] = {}, bWr[kBankCap] = {}, bWi[kBankCap] = {}, bIn[kBankCap] = {};
  float bRatio[kBankCap] = {}, bDecay[kBankCap] = {}, bDampMul[kBankCap] = {};
  float bB[kBankCap] = {}, bDev[kBankCap] = {};   // for Stiffness: the string's B and the partial's offset
  unsigned char bPn[kBankCap] = {};
  signed char bBand[kBankCap] = {};
  int keyFirst[128] = {}, keyLen[128] = {};      // lanes per key (a multiple of kBankLanes; the padding has bIn = 0)
  bool keyLive[128] = {}, keyPoles[128] = {};
  float keyDamped[128] = {};   // how far its damper is down: (1 − pedal depth)², 0 when held or lifted
  float liftAmp[pd::kNoiseBands] = {};           // the pedal's lift: amplitude given to each partial, per band
  bool sounding[128] = {};                       // set by voices with partials sounding, each block
  // Restrike: where in the striking voice each mode's component is (−1: nowhere). Filled and
  // emptied within one strike.
  short modeSlot[pd::kMaxModes];
  bool liftPending = false;
  // Concert pitch for the string bank: the setting with the modulation all voices share, not one
  // voice's own (a vibrato would retune 88 strings every block, to whichever note came last).
  // While it moves, in steps of half a cent.
  Param a4;
  float a4Hz = 440.f, a4Seen = 440.f;
  void followA4(float hz) {
    if (std::fabs(hz - a4Hz) > (hz == a4Seen ? 0.01f : 0.13f)) a4Hz = hz;
    a4Seen = hz;
  }
  // The scale being played (API.md §4c). A key's string is the one its tone, decay and damper come
  // from: the key's own, moved by the scale's few cents, unless the scale puts it over a semitone
  // away (19 equal steps: key 79 sounds 72), where it's the string nearest its pitch.
  std::array<int, 128> strOf = [] { std::array<int, 128> a{}; for (int k = 0; k < 128; ++k) a[static_cast<std::size_t>(k)] = k; return a; }();
  float scaleCents[128] = {};   // the key's pitch against that string's
  bool scaled = false;
  void readScale(const EventContext& ctx) {
    if (!ctx.retuned() && !scaled) return;
    scaled = ctx.retuned();
    bool other = false;
    for (int key = 0; key < 128; ++key) {
      const double at = scaled ? ctx.scalePitch(key) : key;
      const int str = std::fabs(at - key) <= 1.0 ? key : std::clamp(static_cast<int>(std::lround(at)), 0, 127);
      const float c = static_cast<float>((at - str) * 100.0);
      if (str != strOf[key]) other = true;
      if (c != scaleCents[key]) keyPoles[key] = false;
      strOf[key] = str;
      scaleCents[key] = c;
    }
    if (other) {   // the free strings are others too
      buildBank();
      lastStretch = -1;
    }
  }
  dsp::Rng liftRng;   // its own stream, so the lift's phases don't depend on the block size
  // The bank follows keys and pedal at their own sample in the host's block (processEvents sees the
  // whole host block at once; processGlobal runs per control block): changes wait here till then.
  // what: 0 key down, 1 key up, 2 pedal down, 3 pedal up (past half: the lift), 4 the pedal's depth
  // (h: the dampers' share left on, (1 − depth)²)
  struct Change { int at; int what; int key; float h = 1; };
  static constexpr int kMaxChanges = 512;
  Change changes[kMaxChanges];
  int nChanges = 0, hostPos = 0;
  bool bankKeys[128] = {};
  bool bankPedal = false;
  float bankH = 1;
  void applyChange(const Change& c) {
    if (c.what == 4) bankH = c.h;
    else if (c.what == 0) bankKeys[c.key] = true;
    else if (c.what == 1) bankKeys[c.key] = false;
    else if (c.what == 2) { liftPending = !bankPedal; bankPedal = true; }
    else bankPedal = false;
  }
  void queueChange(int at, int what, int key, float h = 1) {
    Change c{at, what, key, h};
    if (nChanges < kMaxChanges) changes[nChanges++] = c;
    else applyChange(c);
  }
  float bankCents[128] = {};   // each free string's own tuning from the key map (cents, × Depth)
  float lastStretch = -1, lastSus = -1, lastDampScale = -1, lastA4 = -1, lastStiff = -1, lastGamma = -2;

  // string partial frequencies and decays, as the voices' strikes compute them (medium strike)
  void buildBank() {
    const pd::Instrument& D = *inst;
    int at = 0;
    for (int key = 21; key <= 108; ++key) {
      keyFirst[key] = at;
      const int str = strOf[key];
      KeySpan s = spanFor(D, str);
      const pd::Key& ka = D.keys[s.a];
      const pd::Key& kb = D.keys[s.b];
      float B = std::exp(std::log(ka.B) + (std::log(kb.B) - std::log(ka.B)) * s.w);
      float f0 = 440.f * std::exp2((str + measuredCents(D, str) * 0.01f - 69.f) / 12.f);
      int ia = ka.first, ea = ka.first + ka.count, ib = kb.first, eb = kb.first + kb.count;
      constexpr int kLayer = 9;
      for (int pn = 1; pn <= kBankMaxPartial; ++pn) {
        float rat = pn * std::sqrt((1 + B * pn * pn) / (1 + B));
        if (f0 * rat > kBankMaxHz) break;   // (at Stiffness 100 %: the bank keeps the same partials at any setting)
        while (ia < ea && D.partials[ia].n < pn) ++ia;
        while (ib < eb && D.partials[ib].n < pn) ++ib;
        bool hasA = ia < ea && D.partials[ia].n == pn, hasB = ib < eb && D.partials[ib].n == pn;
        if (!hasA && !hasB) continue;
        float wa = hasA && hasB ? 1 - s.w : (hasA ? 1.f : 0.f), wb = 1 - wa;
        int pa = hasA ? ia : ib, pb = hasB ? ib : ia;
        float dev = wa * D.partials[pa].dev + wb * D.partials[pb].dev;
        rat = partialRatio(pn, B, dev, 1.f);   // as the voices play it
        float s2 = wa * D.partials[pa].s2[1] + wb * D.partials[pb].s2[1];
        float lvl[2];
        for (int mic = 0; mic < 2; ++mic)
          lvl[mic] = 0.01f * (wa * D.levels[pa][kLayer][mic] + wb * D.levels[pb][kLayer][mic]);
        float gl = dbToGain(lvl[0]), gr = dbToGain(lvl[1]);
        float norm = std::sqrt(0.5f * (gl * gl + gr * gr));
        int pp = hasA && hasB ? (s.w < 0.5f ? pa : pb) : pa;
        constexpr float kPhaseStep = 3.14159265f / 127.f;
        float st = (D.phases[pp][kLayer][1] - D.phases[pp][kLayer][0]) * kPhaseStep;
        bRatio[at] = rat;
        bPn[at] = static_cast<unsigned char>(pn);
        bB[at] = B;
        bDev[at] = dev;
        bDecay[at] = std::min(s2, -0.5f);
        bDampMul[at] = 1;   // the same for every partial, as the voices' (KB §10.14)
        bWl[at] = gl / norm;
        bWr[at] = gr / norm * std::cos(st);
        bWi[at] = -gr / norm * std::sin(st);
        bIn[at] = 1;
        int band = static_cast<int>(std::floor(std::log2(f0 * rat / pd::kNoiseBandLow[0])));
        bBand[at] = static_cast<signed char>(std::clamp(band, 0, pd::kNoiseBands - 1));
        ++at;
      }
      while ((at - keyFirst[key]) % kBankLanes) bIn[at++] = 0;   // padding lanes stay silent
      keyLen[key] = at - keyFirst[key];
    }
    // the lift: each band's free strings together ring at the measured level 0.3-1.0 s after it
    double pw[pd::kNoiseBands] = {};
    for (int key = 21; key <= kLastDamper; ++key)
      for (int i = keyFirst[key]; i < keyFirst[key] + keyLen[key]; ++i) {
        if (bIn[i] == 0) continue;
        double m = 0;
        for (int k = 0; k < 8; ++k) m += std::pow(10.0, bDecay[i] * (0.3 + 0.1 * k) / 10.0) / 8;
        pw[bBand[i]] += 0.5 * m;   // a unit partial's power, averaged over the two mics
      }
    for (int b = 0; b < pd::kNoiseBands; ++b) {
      double target = 0.5 * (std::pow(10.0, D.pedalRing[0][b] * 0.001) + std::pow(10.0, D.pedalRing[1][b] * 0.001)) *
                      std::pow(10.0, (kPedalDownDb + kTrimDb) / 10.0);
      liftAmp[b] = pw[b] > 0 && pd::kNoiseBandLow[b] < kBankMaxHz ? static_cast<float>(std::sqrt(target / pw[b])) : 0.f;
    }
  }

  void bankPoles(int key, float stretchPct, float sus, float dampScale, float stiff, float gamma) {
    const pd::Instrument& D = *inst;
    sus *= bankSusK[key];        // the key's own maps (Key maps; 1 where it has none)
    dampScale *= bankDampK[key];
    stiff *= bankStiffK[key];
    float f0 = a4Hz * std::exp2((strOf[key] + stretchPct * 0.01f * measuredCents(D, strOf[key]) * 0.01f + bankCents[key] * 0.01f + scaleCents[key] * 0.01f - 69.f) / 12.f);
    float dmp = keyDamped[key] > 0 ? damperRate(*inst, strOf[key], topDamper) / dampScale * keyDamped[key] : 0.f;
    float rate = 0.5f * sr, nyq = 0.47f * rate;
    const Prep& pp = bankPrep[key];
    bool prep = pp.any();
    float pRat[kMaxPartials + 1];
    if (prep) {
      int top = 1;
      for (int i = keyFirst[key]; i < keyFirst[key] + keyLen[key]; ++i) top = std::max<int>(top, bPn[i]);
      prepRatios(pp, pRat, std::min(top, kMaxPartials));
    }
    for (int i = keyFirst[key]; i < keyFirst[key] + keyLen[key]; ++i) {
      float rat = stiff == 1.f || bIn[i] == 0 ? bRatio[i] : partialRatio(bPn[i], bB[i], bDev[i], stiff);
      float f = prep ? f0 * rat * pRat[std::min<int>(bPn[i], kMaxPartials)] : f0 * rat;
      float db = overtoneDecayDb(bDecay[i], rat, gamma) / sus - dmp * bDampMul[i] - (prep ? prepDbOf(pp, bPn[i]) : 0.f);
      float rad = bIn[i] != 0 && f < nyq ? std::pow(10.f, db * 0.05f / rate) : 0.f;
      bPr[i] = rad * std::cos(kTwoPi * f / rate);
      bPi[i] = rad * std::sin(kTwoPi * f / rate);
    }
    keyPoles[key] = true;
  }

  void clearBank() {
    for (int i = 0; i < kBankCap; ++i) bRe[i] = bIm[i] = 0;
    for (bool& l : keyLive) l = false;
    dAcc = dPrevL = dPrevR = dCurL = dCurR = 0;
    dPhase = 0;
  }

  void renderBank(GlobalContext& ctx, Buffer& io) {
    followA4(ctx.get(a4));
    const int n = io.frames;
    float stretchPct = ctx.get(stretch), sus = ctx.get(sustain) * 0.01f;
    float dampScale = std::max(ctx.get(damper) * 0.01f, 0.25f);
    float stiff = ctx.get(stiffness) * 0.01f, gamma = ctx.get(overtoneDecay) * 0.01f;
    bool changed = stretchPct != lastStretch || sus != lastSus || dampScale != lastDampScale || a4Hz != lastA4 ||
                   stiff != lastStiff || gamma != lastGamma;
    if (changed) {
      lastStretch = stretchPct; lastSus = sus; lastDampScale = dampScale; lastA4 = a4Hz; lastStiff = stiff; lastGamma = gamma;
      for (bool& p : keyPoles) p = false;
    }
    float mapDepth = ctx.get(keysDepth) * 0.01f;
    if (mapsMoved || mapDepth != lastMapDepth) {   // a key whose map tuning has moved retunes its free string
      mapsMoved = false;
      lastMapDepth = mapDepth;
      bool drawn = mapsMoved;
      for (int key = kMapLow; key < kMapLow + kMapKeys; ++key) {
        int m = key - kMapLow;
        float c = maps.tune[m] * mapDepth, su = mapPower(maps.sustain[m], mapDepth),
              dm = mapPower(maps.damper[m], mapDepth), st = mapLinear(maps.stiff[m], mapDepth);
        if (c != bankCents[key] || su != bankSusK[key] || dm != bankDampK[key] || st != bankStiffK[key]) {
          bankCents[key] = c;
          bankSusK[key] = su;
          bankDampK[key] = dm;
          bankStiffK[key] = st;
          keyPoles[key] = false;
        }
        // a preparation: solved again when it's drawn, and when Depth alone has moved its amounts
        // by more than 1 % (a modulated Depth would otherwise solve every prepared string a block)
        Prep pp = prepOf(maps, key, mapDepth), &old = bankPrep[key];
        auto moved = [&](float a, float b) { return drawn ? a != b : std::fabs(a - b) > 0.01f * std::max(a, b); };
        if (pp.y != old.y || moved(pp.muteDb, old.muteDb) || moved(pp.mu, old.mu) || moved(pp.kap, old.kap) || pp.any() != old.any()) {
          old = pp;
          keyPoles[key] = false;
        }
      }
    }
    float drive = kCoupling * dbToGain(ctx.get(resonance)) * 2.f / sr;   // per half-rate step
    int applied = 0;
    while (applied < nChanges && changes[applied].at < hostPos + n) applyChange(changes[applied++]);
    if (applied > 0) {
      for (int i = applied; i < nChanges; ++i) changes[i - applied] = changes[i];
      nChanges -= applied;
    }
    hostPos += n;
    float pedalDb = ctx.get(pedalNoise);
    float lift = liftPending && pedalDb > -40.f ? dbToGain(ctx.get(mech)) * (pedalDb != 0 ? dbToGain(pedalDb) : 1.f) : 0.f;
    // the input, averaged over pairs of samples
    int steps = 0, ph = dPhase;
    float inPow = 0;
    for (int i = 0; i < n; ++i) {
      float x = 0.5f * (io.left[i] + io.right[i]);
      inPow += x * x;
      dAcc += x;
      if (++ph == 2) {
        dIn[steps] = 0.5f * dAcc;
        dOutL[steps] = dOutR[steps] = 0;
        ++steps;
        dAcc = 0;
        ph = 0;
      }
    }
    dsp::Rng& rng = liftRng;
    for (int key = 21; key <= 108; ++key) {
      // a half pedal leaves the dampers partly on: damped by (1 − depth)², and driven
      float dampF = bankKeys[key] || strOf[key] > topDamper ? 0.f : bankH;
      bool free = dampF < 1;
      bool driven = free && !sounding[key];
      if (keyDamped[key] != dampF) {
        keyDamped[key] = dampF;
        keyPoles[key] = false;
      }
      if (lift > 0 && strOf[key] <= topDamper && !bankKeys[key] && !sounding[key]) {
        for (int i = keyFirst[key]; i < keyFirst[key] + keyLen[key]; ++i) {
          if (bIn[i] == 0) continue;
          float a = liftAmp[bBand[i]] * lift, phase = rng.uniform(0.f, kTwoPi);
          bRe[i] += a * std::cos(phase);
          bIm[i] += a * std::sin(phase);
        }
        keyLive[key] = true;
      }
      // nothing to drive it (under −120 dBFS) and nothing left ringing: skip it
      if (!keyLive[key] && (!driven || inPow < 1e-12f * static_cast<float>(n))) continue;
      if (!keyPoles[key]) bankPoles(key, stretchPct, sus, dampScale, stiff, gamma);
      float c = driven ? drive : 0.f;
      float energy = 0;
      const int end = keyFirst[key] + keyLen[key];
      int ch = keyFirst[key];
      // two groups of four at once where there are (their steps don't wait on each other); each
      // group's sum still goes into the output on its own, first then second, as one at a time did
      for (; ch + 2 * kBankLanes <= end; ch += 2 * kBankLanes) {
        const int c2 = ch + kBankLanes;
        F4 r = load(bRe + ch), m = load(bIm + ch), r2 = load(bRe + c2), m2 = load(bIm + c2);
        const F4 a = load(bPr + ch), b = load(bPi + ch), a2 = load(bPr + c2), b2 = load(bPi + c2);
        const F4 gl = load(bWl + ch), gr = load(bWr + ch), gi = load(bWi + ch), cin = load(bIn + ch) * splat(c);
        const F4 gl2 = load(bWl + c2), gr2 = load(bWr + c2), gi2 = load(bWi + c2), cin2 = load(bIn + c2) * splat(c);
        int i = 0;
        F4 h[4], h2[4];
        auto step = [&](int j) {
          const F4 x = splat(dIn[i + j]);
          F4 nr = r * a - m * b + cin * x, nr2 = r2 * a2 - m2 * b2 + cin2 * x;
          F4 ni = r * b + m * a, ni2 = r2 * b2 + m2 * a2;
          r = nr; m = ni; r2 = nr2; m2 = ni2;
          h[j] = half4(nr * gl, nr * gr + ni * gi);
          h2[j] = half4(nr2 * gl2, nr2 * gr2 + ni2 * gi2);
        };
        for (; i + 4 <= steps; i += 4) {
          step(0); step(1); step(2); step(3);
          F4 lA, rA, lB, rB;
          finish4(h[0], h[1], h[2], h[3], lA, rA);
          finish4(h2[0], h2[1], h2[2], h2[3], lB, rB);
          store(dOutL + i, (load(dOutL + i) + lA) + lB);
          store(dOutR + i, (load(dOutR + i) + rA) + rB);
        }
        for (; i < steps; ++i) {
          step(0);
          F4 s = finish1(h[0]), s2 = finish1(h2[0]);
          dOutL[i] = (dOutL[i] + lane0(s)) + lane0(s2);
          dOutR[i] = (dOutR[i] + lane1(s)) + lane1(s2);
        }
        store(bRe + ch, r); store(bIm + ch, m); store(bRe + c2, r2); store(bIm + c2, m2);
        for (int k = 0; k < 2 * kBankLanes; ++k) energy += bRe[ch + k] * bRe[ch + k] + bIm[ch + k] * bIm[ch + k];
      }
      for (; ch < end; ch += kBankLanes) {
        // four lanes at once (Simd.h): the same operations, in the same order, as one lane at a time
        F4 r = load(bRe + ch), m = load(bIm + ch);
        const F4 a = load(bPr + ch), b = load(bPi + ch);
        const F4 gl = load(bWl + ch), gr = load(bWr + ch), gi = load(bWi + ch), cin = load(bIn + ch) * splat(c);
        int i = 0;
        auto step = [&] {
          const F4 x = splat(dIn[i]);
          F4 nr = r * a - m * b + cin * x;
          F4 ni = r * b + m * a;
          r = nr;
          m = ni;
          ++i;
          return half4(nr * gl, nr * gr + ni * gi);
        };
        for (; i + 4 <= steps;) {
          const int at = i;
          F4 h0 = step(), h1 = step(), h2 = step(), h3 = step(), l, rr;
          finish4(h0, h1, h2, h3, l, rr);
          store(dOutL + at, load(dOutL + at) + l);
          store(dOutR + at, load(dOutR + at) + rr);
        }
        while (i < steps) {
          const int at = i;
          F4 s = finish1(step());
          dOutL[at] += lane0(s);
          dOutR[at] += lane1(s);
        }
        store(bRe + ch, r);
        store(bIm + ch, m);
        for (int k = 0; k < kBankLanes; ++k) energy += bRe[ch + k] * bRe[ch + k] + bIm[ch + k] * bIm[ch + k];
      }
      keyLive[key] = energy > 1e-10f;   // −100 dBFS
      if (!keyLive[key] && !driven)
        for (int i = keyFirst[key]; i < keyFirst[key] + keyLen[key]; ++i) bRe[i] = bIm[i] = 0;
    }
    // back to the full rate: linear between the half-rate outputs, two samples late
    int k = 0;
    for (int i = 0; i < n; ++i) {
      float l, r;
      if (++dPhase == 2) {
        dPhase = 0;
        dPrevL = dCurL; dPrevR = dCurR;
        dCurL = dOutL[k]; dCurR = dOutR[k];
        ++k;
        l = dPrevL; r = dPrevR;
      } else {
        l = 0.5f * (dPrevL + dCurL); r = 0.5f * (dPrevR + dCurR);
      }
      io.left[i] += l;
      io.right[i] += r;
    }
    liftPending = false;
    for (bool& v : sounding) v = false;
  }

  // Which keys are down and whether the pedal is, followed here so a key's ring is damped when
  // its damper falls, whether or not its voice is still sounding (a very quiet note's voice can
  // finish while the key is held, and then its note-off has no voice to release).
  int keysDown[128] = {};
  bool pedalDown = false;
  // The sostenuto pedal (CC66, the kit's: API.md §4): pressed, it catches the keys down and the notes
  // the sustain pedal holds (sustained: let go while it's down), and keeps their dampers up until
  // it lifts. The kit holds their voices; this keeps their body ring and free strings in step.
  bool sostDown = false;
  bool sostHeld[128] = {}, sustained[128] = {};

  // the kit's arpeggiator / sequencer (arp.on: 0 Off, 1 Arp, 2 Sequencer). It runs after
  // processEvents, so the keys and pedal followed there are the ones played. Its own notes lift
  // their key's damper as they start (arpStarted) and mark it each block until released
  // (arpUp); a key no arp note holds up any more gets its damper back in processGlobal
  // (arpDampers) unless it's held or the pedal is down. That doesn't rely on release(): the kit
  // also ends arp notes by stealing them or at the end of a phrase.
  Param arpOn;
  int arpType = 0;
  unsigned char playedPending[128] = {};   // keys played this host block, not yet given a voice
  bool arpUp[128] = {}, arpWasUp[128] = {};
  float damperDiv = 1;                     // the Damper parameter's scaling of damperRate
  void arpStarted(int key) {
    key &= 127;
    arpUp[key] = true;
    bodyDamp[key] = 0;   // the damper lifts
  }
  void arpDampers() {
    for (int k = 0; k < 128; ++k) {
      // the kit's notes ignore the pedal themselves, but the body ring is the key's own and follows it
      if (arpWasUp[k] && !arpUp[k] && !keysDown[k] && !pedalDown && !sostHeld[k]) dampBody(k, damperRate(*inst, strOf[k], topDamper) / (damperDiv * damperMap(k, eventMapDepth)));
      arpWasUp[k] = arpUp[k];
      arpUp[k] = false;
    }
  }
  void damperFalls(EventContext& ctx, int key, float h = 1) {
    dampBody(key, damperRate(*inst, strOf[key & 127], topDamper) / (std::max(ctx.get(damper) * 0.01f, 0.25f) * damperMap(key, eventMapDepth)) * h);
  }
  // The sustain pedal's depth, as the kit reads CC64 for voices (ctx.pedal(), API.md §4): with
  // sk.halfPedal on, up below 10 %, down above 85 %, in between in proportion; off, down from half.
  // pedalH, (1 − depth)², is how much of the dampers' rate is left on the strings.
  Param halfPedal;
  float pedalH = 1;
  float pedalDepthOf(float v, bool half) const {
    if (!half) return v >= 0.5f ? 1.f : 0.f;
    return std::clamp((v - 0.1f) / 0.75f, 0.f, 1.f);
  }

  // the highest key with a damper: E6 on a grand (the top strings ring on after release, as recorded),
  // or every key, as on many digital pianos (Top Dampers)
  int topDamper = kLastDamper;

  void processEvents(EventContext& ctx) override {
    {
      const pd::Instrument* want = pd::kInstruments[std::clamp(ctx.choice(piano), 0, pd::kInstrumentCount - 1)];
      if (want != inst) {   // another piano: its strings' bank (voices take it at their next strike)
        inst = want;
        buildBank();
        lastStretch = -1;
      }
    }
    const pd::Instrument& D = *inst;
    readScale(ctx);
    {
      const KeyMaps& k = keyMaps.read();
      if (std::memcmp(&k, &maps, sizeof(KeyMaps)) != 0) {
        maps = k;
        mapsMoved = true;
      }
      eventMapDepth = ctx.get(keysDepth) * 0.01f;
    }
    topDamper = ctx.choice(topDampers) == 1 ? 108 : kLastDamper;
    damperDiv = std::max(ctx.get(damper) * 0.01f, 0.25f);
    arpType = ctx.choice(arpOn);
    for (auto& p : playedPending) p = 0;
    for (int i = 0; i < nChanges; ++i) applyChange(changes[i]);   // (none left over normally)
    nChanges = 0;
    hostPos = 0;
    for (auto& msg : ctx.messages())
      if (msg.is(velQuery)) reportCurve(ctx, static_cast<int>(msg.value()));
    for (auto& e : ctx.in()) {
      int offset = std::max(e.sample, 0);   // within the host's block: the noises and the bank follow it
      float mechDb = ctx.get(mech) + kTrimDb;
      float pedalDb = ctx.get(pedalNoise) <= -40.f ? -200.f : ctx.get(pedalNoise);   // its bottom is off
      if (e.isCC(120) || e.isCC(123)) {   // all sound off / all notes off (the kit's buttons too)
        for (int k = 0; k < 128; ++k) if (keysDown[k] || sostHeld[k]) queueChange(offset, 1, k);
        for (int& k : keysDown) k = 0;
        for (bool& k : sostHeld) k = false;   // the kit lifts the sostenuto too
        sostDown = false;
        if (e.isCC(120)) {
          clearBody();
          clearBank();
          for (Mech& m : mechs) m.on = false;
        } else {
          for (int k = 0; k < 128; ++k) damperFalls(ctx, k);
        }
      }
      if (e.isCC(64)) {
        bool down = e.value >= 0.5f;     // the pedal's noises and the lift: past half way
        float d = pedalDepthOf(e.value, ctx.on(halfPedal));
        float h = (1 - d) * (1 - d);
        if (h != pedalH) {
          // the dampers come down as far as the pedal lets them (a half pedal: partly)
          if (h > 0) for (int k = 0; k < 128; ++k) if (keysDown[k] == 0 && !sostHeld[k]) damperFalls(ctx, k, h);
          pedalH = h;
          queueChange(offset, 4, 0, h);
        }
        if (pedalDown && !down) {
          startMech(D.pedalUpEnvOf(pedalTake & 1), D.pedalUpFrames, D.pedalUpLevels[pedalTake & 1],
                    kPedalUpDb + mechDb + pedalDb, offset);
          ++pedalTake;
        } else if (!pedalDown && down) {
          startMech(D.pedalDownEnvOf(pedalTake & 1), D.pedalDownFrames, D.pedalDownLevels[pedalTake & 1],
                    kPedalDownDb + mechDb + pedalDb, offset);
        }
        if (down != pedalDown) queueChange(offset, down ? 2 : 3, 0);
        pedalDown = down;
        if (!down) for (bool& k : sustained) k = false;
      }
      if (e.isCC(66)) {
        bool down = e.value >= 0.5f;   // as the kit reads it: down from half way, no depth
        if (down && !sostDown) {
          for (int k = 0; k < 128; ++k) {
            sostHeld[k] = keysDown[k] || sustained[k];
            if (sostHeld[k] && !keysDown[k]) queueChange(offset, 0, k);   // its free string stays free
          }
        } else if (!down && sostDown) {
          for (int k = 0; k < 128; ++k) {
            if (sostHeld[k] && !keysDown[k]) {
              queueChange(offset, 1, k);
              if (pedalH > 0) damperFalls(ctx, k, pedalH);
            }
            sostHeld[k] = false;
          }
        }
        sostDown = down;
      }
      int key = e.note & 127;
      if (e.isNoteOn() && e.vel > 0) {
        keysDown[key] = 1;
        sustained[key] = false;
        bodyDamp[key] = 0;   // the damper lifts
        // in Arp mode the kit keeps the keys and plays its own notes; otherwise the key gets a voice
        if (arpType != 1 && playedPending[key] < 255) ++playedPending[key];
        queueChange(offset, 0, key);
        noteVel[key] = e.vel;
        noteGain[key] = e.gain;
      }
      else if (e.isNoteOff() || (e.isNoteOn() && e.vel <= 0)) {
        if (keysDown[key] && key >= 21 && key <= 108) {
          // the key coming up (and its damper landing), louder after a harder strike, as in the sfz
          float velDb = kReleaseVelTrack * 40.f * std::log10(std::max(noteVel[key], 0.01f));
          if (noteGain[key] != 1.f) velDb += 20.f * std::log10(std::max(noteGain[key], 1e-6f));
          startMech(D.releaseEnvOf(key - 21), D.releaseFrames, D.releaseLevels[key - 21],
                    kReleaseDb + velDb + mechDb, offset);
        }
        keysDown[key] = 0;
        if (pedalDown && !e.moved) sustained[key] = true;
        if (!sostHeld[key]) {   // a key the sostenuto caught keeps its damper up
          queueChange(offset, 1, key);
          if (pedalH > 0) damperFalls(ctx, key, pedalH);
        }
      }
      if (e.isNoteOn()) {
        VelMap m = velocityMap(strOf[key], e.vel, ctx.get(touch), ctx.get(dynamics), ctx.get(toneRange), ctx.choice(velMap));
        ctx.post(velNote, {static_cast<float>(e.note), e.vel * 127.f, m.relDb, m.layer / (pd::kLayers - 1)});
      }
      ctx.out(e);
    }
  }

  void renderBody(Buffer& io) {
    const int n = io.frames;
    float p0[2][pd::kNoiseBands] = {}, p1[2][pd::kNoiseBands] = {};
    float riseMul = std::exp(-static_cast<float>(n) / (kBodyRiseS * sr));
    bool any = false;
    for (int k = 0; k < 128; ++k) {
      if (!bodyOn[k]) continue;
      float r0 = 1 - bodyRise[k], r1 = 1 - bodyRise[k] * riseMul;
      bodyRise[k] *= riseMul;
      float peak = 0;
      if (bodyMulN[k] != n) {
        bodyMulN[k] = n;
        for (float& d : bodyMulDec[k]) d = std::nanf("");   // (never equal: worked out again below)
      }
      for (int b = 0; b < pd::kNoiseBands; ++b) {
        if (bodyDec[k][b] != bodyMulDec[k][b]) {   // power decay over the block (only when it changes)
          bodyMulDec[k][b] = bodyDec[k][b];
          bodyMul[k][b] = std::pow(10.f, bodyDec[k][b] * 0.1f * static_cast<float>(n) / sr);
        }
        float m = bodyMul[k][b];
        for (int c = 0; c < 2; ++c) {
          float& pw = bodyPow[k][c][b];
          p0[c][b] += pw * r0 * r0;
          pw *= m;
          p1[c][b] += pw * r1 * r1;
          peak = std::max(peak, pw);
        }
      }
      if (peak < 3e-10f) {   // −95 dB: done
        bodyOn[k] = false;
        for (auto& ch : bodyPow[k]) for (float& v : ch) v = 0;
      }
      any = true;
    }
    for (Mech& m : mechs) {
      if (!m.on) continue;
      float e0 = mechEnvAt(m, m.pos), e1 = mechEnvAt(m, m.pos + static_cast<float>(n));
      m.pos += static_cast<float>(n);
      for (int c = 0; c < 2; ++c)
        for (int b = 0; b < pd::kNoiseBands; ++b) {
          p0[c][b] += m.pw[c][b] * e0;
          p1[c][b] += m.pw[c][b] * e1;
        }
      if (m.pos > 0 && mechEnvAt(m, m.pos) == 0) m.on = false;
      any = true;
    }
    // Each band and side draws its own noise every sample, sounding or not, so the noise doesn't
    // depend on where blocks start (the host's block size).
    float a0[pd::kNoiseBands][2], a1[pd::kNoiseBands][2];
    bool live[pd::kNoiseBands];
    bool anyLive = false;
    for (int b = 0; b < pd::kNoiseBands; ++b) {
      const Band& bd = bands[b];
      for (int c = 0; c < 2; ++c) {
        a0[b][c] = any ? std::sqrt(p0[c][b]) * bd.norm : 0.f;
        a1[b][c] = any ? std::sqrt(p1[c][b]) * bd.norm : 0.f;
      }
      live[b] = !(bd.norm == 0 || a0[b][0] + a0[b][1] + a1[b][0] + a1[b][1] < 1e-9f);
      anyLive = anyLive || live[b];
    }
    if (!anyLive || n > kControlBlock) {   // (processGlobal's blocks are never longer than a control block)
      for (int b = 0; b < pd::kNoiseBands; ++b) {
        if (!live[b]) {
          for (int i = 0; i < n; ++i) {
            bandRng[0][b].bipolar();
            bandRng[1][b].bipolar();
          }
          continue;
        }
        for (int i = 0; i < n; ++i) {
          float u = static_cast<float>(i + 1) / static_cast<float>(n);
          io.left[i] += bandStep(bands[b], bandRng[0][b].bipolar(), bodyState[0][b]) * (a0[b][0] + (a1[b][0] - a0[b][0]) * u);
          io.right[i] += bandStep(bands[b], bandRng[1][b].bipolar(), bodyState[1][b]) * (a0[b][1] + (a1[b][1] - a0[b][1]) * u);
        }
      }
      return;
    }
    // Four filters at a time (Simd.h): two bands, left and right, in the lanes {b L, b R, b+1 L, b+1 R},
    // each doing what bandStep does, in the same order. A band that isn't sounding still draws its
    // noise but keeps its filters as they were. The bands' outputs are then added to the block one band
    // after another, as before.
    static_assert(pd::kNoiseBands % 2 == 0 && pd::kNoiseStages == 2, "renderBody takes the bands in pairs");
    alignas(16) float outL[pd::kNoiseBands][kControlBlock], outR[pd::kNoiseBands][kControlBlock];
    const float fn = static_cast<float>(n);
    for (int b = 0; b < pd::kNoiseBands; b += 2) {
      const Band &p = bands[b], &q = bands[b + 1];
      if (!live[b] && !live[b + 1]) {
        for (int i = 0; i < n; ++i) {
          bandRng[0][b].bipolar(); bandRng[1][b].bipolar();
          bandRng[0][b + 1].bipolar(); bandRng[1][b + 1].bipolar();
        }
        continue;
      }
      auto pair = [](float x, float y) { return piano_simd::set4(x, x, y, y); };
      const F4 b0 = pair(p.b0, q.b0), na1 = pair(-p.a1, -q.a1), nb0 = pair(-p.b0, -q.b0), a2 = pair(p.a2, q.a2);
      F4 lp[2][5];
      for (int k = 0; k < 2; ++k)
        for (int j = 0; j < 5; ++j) lp[k][j] = pair(p.lp[k][j], q.lp[k][j]);
      const bool lpP = p.hasLp, lpQ = q.hasLp, lpAny = lpP || lpQ;
      const F4 lpMask = piano_simd::laneMask(lpP, lpP, lpQ, lpQ);
      float* st[4] = {bodyState[0][b], bodyState[1][b], bodyState[0][b + 1], bodyState[1][b + 1]};
      auto lanes = [&](int j) { return piano_simd::set4(st[0][j], st[1][j], st[2][j], st[3][j]); };
      F4 s[8];
      for (int j = 0; j < 8; ++j) s[j] = lanes(j);
      const F4 e0 = piano_simd::set4(a0[b][0], a0[b][1], a0[b + 1][0], a0[b + 1][1]);
      const F4 e1 = piano_simd::set4(a1[b][0], a1[b][1], a1[b + 1][0], a1[b + 1][1]);
      const F4 de = e1 - e0;
      for (int i = 0; i < n; ++i) {
        F4 x = piano_simd::set4(bandRng[0][b].bipolar(), bandRng[1][b].bipolar(), bandRng[0][b + 1].bipolar(),
                                bandRng[1][b + 1].bipolar());
        for (int k = 0; k < 2; ++k) {   // the band-pass stages (transposed direct form II; b1 = 0, b2 = −b0)
          F4 y = b0 * x + s[2 * k];
          s[2 * k] = na1 * y + s[2 * k + 1];
          s[2 * k + 1] = nb0 * x - a2 * y;
          x = y;
        }
        if (lpAny) {
          F4 xin = x;
          for (int k = 0; k < 2; ++k) {   // the low-pass above it
            const F4* c = lp[k];
            F4 y = c[0] * x + s[4 + 2 * k];
            s[4 + 2 * k] = c[1] * x - c[3] * y + s[4 + 2 * k + 1];
            s[4 + 2 * k + 1] = c[2] * x - c[4] * y;
            x = y;
          }
          if (!(lpP && lpQ)) x = piano_simd::blend(lpMask, x, xin);
        }
        const float u = static_cast<float>(i + 1) / fn;
        alignas(16) float o[4];
        store(o, x * (e0 + de * splat(u)));
        outL[b][i] = o[0]; outR[b][i] = o[1]; outL[b + 1][i] = o[2]; outR[b + 1][i] = o[3];
      }
      // the filters' new state, for the bands that sound (the others' stay as they were)
      alignas(16) float sv[8][4];
      for (int j = 0; j < 8; ++j) store(sv[j], s[j]);
      for (int l = 0; l < 4; ++l) {
        if (!live[b + l / 2]) continue;
        const bool hasLp = l < 2 ? lpP : lpQ;
        for (int j = 0; j < (hasLp ? 8 : 4); ++j) st[l][j] = sv[j][l];
      }
    }
    for (int b = 0; b < pd::kNoiseBands; ++b) {
      if (!live[b]) continue;
      for (int i = 0; i < n; ++i) {
        io.left[i] += outL[b][i];
        io.right[i] += outR[b][i];
      }
    }
  }

  void processGlobal(GlobalContext& ctx, Buffer& io) override {
    ++pool->clock;
    arpDampers();
    renderBody(io);
    renderBank(ctx, io);
    float over = static_cast<float>(compsNow - kBudget) / kBudget;
    floorDb = kFloorDb + std::clamp(over * 40.f, 0.f, 40.f);
    compsNow = 0;
    Ramp w = ctx.ramp(width), mix = ctx.ramp(room);   // both in %
    const int n = std::min(io.frames, 32);
    bool on = false;
    for (int i = 0; i < n; ++i) {
      float l = io.left[i], r = io.right[i];
      float m = 0.5f * (l + r), s = 0.5f * (l - r) * w.at(i) * 0.01f;
      revL[i] = m + s;
      revR[i] = m - s;
      on = on || mix.at(i) > 0;
    }
    // In a multi playing into the shared Room (API.md §5b), the Room is the space: this part's own
    // stops being fed and rings out what it holds; the kit sends the part's output to the Room.
    if (ctx.bus().shared) on = false;
    piano_reverb::Reverb::Settings st{ctx.choice(spaceType), ctx.get(spaceDecay) * 0.01f, ctx.get(spaceSize) * 0.01f,
                                      ctx.get(spaceDamping),  ctx.get(spacePredelay),      ctx.get(spaceEarly),
                                      ctx.get(spaceLowCut),   ctx.get(spaceHighCut),       on};
    reverb.process(st, revL, revR, wetL, wetR, n);
    for (int i = 0; i < n; ++i) {
      float k = mix.at(i) * 0.01f * kWet;
      io.left[i] = revL[i] + k * wetL[i];
      io.right[i] = revR[i] + k * wetR[i];
    }
  }
};

// ---------------------------------------------------------------- voice

void PianoVoice::add(float amp, float decayDb, float rat, float offHz, float phase, float dmp, float gl, float gr,
                     float stereoPhase, float onset) {
  // a component and its onset twin go in together or not at all: either alone would click.
  // Below −80 dBFS the twin is left out: so quiet a component's start can't be heard as a click.
  if (std::fabs(amp) < 1e-4f) onset = 0;
  // Listening Point's loudness: what this component adds to the note's first half second, roughly
  // (its power × how long it lasts: ½ s for a slow one, 1/k for a fast one; changes no sound)
  listenPow[curPn] += amp * amp * 0.5f * (gl * gl + gr * gr) / (2.f + 0.2302585f * std::fabs(decayDb));
  // the soft pedal: amp × (late − (late − early)·e^{−t/τ}), the second term as a copy that fades
  // faster by unaExtra (and is left out under −80 dBFS, like the onset twin)
  float back = unaExtra > 0 ? amp * (unaLate - unaEarly) : 0.f;
  if (std::fabs(back) < 1e-4f) back = 0;
  if (unaExtra > 0) amp *= back != 0 ? unaLate : unaEarly;
  int each = onset > 0 ? 2 : 1;
  // Free (Key maps): the strings without the object take their share as a copy of their own
  int copies = freeShare > 0 ? 2 : 1;
  if (!room(copies * each * (back != 0 ? 2 : 1))) return;
  short tag = tagNext;
  for (int c = 0; c < copies; ++c) {
    float sh = copies == 1 ? 1.f : c == 0 ? 1.f - freeShare : freeShare;
#ifndef NO_PREP_GAINS   // a test build without them (tools/measure/prepared.py)
    if (prepShaped && prepared) sh *= c == 0 ? prepGain[curPn] * prepComp : prepComp;
#endif   // the object's own modes, struck and heard
    float a = amp * sh, bk = back * sh;
    freeNext = c == 1;
    addOne(a, decayDb, rat, offHz, phase, dmp, gl, gr, stereoPhase, 0);
    tagNext = 0;   // only the component itself: its twin and the pedal's copies are passing things
    if (onset > 0) addOne(-a, decayDb, rat, offHz, phase, dmp, gl, gr, stereoPhase, onset);
    if (bk != 0) {
      addOne(-bk, decayDb, rat, offHz, phase, dmp, gl, gr, stereoPhase, unaExtra);
      if (onset > 0) addOne(bk, decayDb, rat, offHz, phase, dmp, gl, gr, stereoPhase, unaExtra + onset);
    }
  }
  freeNext = false;
  tagNext = tag;
}

void PianoVoice::addOne(float amp, float decayDb, float rat, float offHz, float phase, float dmp, float gl, float gr,
                        float stereoPhase, float extraDb) {
  int i = count++;
  re[i] = amp * std::cos(phase);
  im[i] = amp * std::sin(phase);
  wl[i] = gl;
  wrr[i] = gr * std::cos(stereoPhase);    // right = Re(z · e^{jφ}) · gain
  wri[i] = -gr * std::sin(stereoPhase);
  ratio[i] = rat;
  offset[i] = offHz;
  centre[i] = centreNext;
  decay[i] = decayDb;
  extra[i] = extraDb;
  damp[i] = dmp;
  pr[i] = pi[i] = 0;
  pnum[i] = static_cast<unsigned char>(curPn);
  gPrev[i] = pnGain[curPn];
  mid[i] = tagNext;
  freeStr[i] = freeNext;
}

// Restrike: the mode j has just been added at `at` by a new strike, and the vibration from
// before may hold the same mode (same frequency, same decay). Then the part of the old one the
// felt leaves (feltKeep) goes into the new component, which carries both from here on, and the
// old component keeps only the rest, fading as the hammer lands. Two components on one pole are
// one: left = Re(z₁)·wl₁ + Re(z₂)·wl₂ = Re(ZL), right = Re(z₁c₁ + z₂c₂) = Re(ZR) with c the complex
// gain to the right mic; so z = ZL / wl and c = ZR / z, with wl chosen to keep wl² + |c|² = 2 as
// every component has (so |z|² stays the power, for the floor and the voice's end).
void PianoVoice::foldOld(int j, int at, int old, float fade) {
  int i = synth.modeSlot[j];
  if (i < 0 || i >= old || mid[i] != j + 1) return;
  if (ratio[i] != ratio[at] || offset[i] != offset[at] || centre[i] != centre[at] || decay[i] != decay[at] || damp[i] != damp[at]) return;
  float k = feltKeep[pnum[at]];
  const double kd = k, ar = re[at], ai = im[at];
  double kr = kd * re[i], ki = kd * im[i];
  double zlr = ar * wl[at] + kr * wl[i], zli = ai * wl[at] + ki * wl[i];
  // z·c with c = wrr − j·wri
  double zrr = ar * wrr[at] + ai * wri[at] + kr * wrr[i] + ki * wri[i];
  double zri = ai * wrr[at] - ar * wri[at] + ki * wrr[i] - kr * wri[i];
  double pl = zlr * zlr + zli * zli, prw = zrr * zrr + zri * zri;
  if (pl + prw > 1e-24) {
    if (prw > 1e6 * pl) {   // the left mic's parts cancel: the right carries it
      re[at] = static_cast<float>(zrr * 0.70710678);
      im[at] = static_cast<float>(zri * 0.70710678);
      wl[at] = 0;
      wrr[at] = 1.41421356f;
      wri[at] = 0;
    } else {
      double w = std::sqrt(2.0 / (1.0 + prw / pl));
      double zr = zlr / w, zi = zli / w, n = zr * zr + zi * zi;
      re[at] = static_cast<float>(zr);
      im[at] = static_cast<float>(zi);
      wl[at] = static_cast<float>(w);
      wrr[at] = static_cast<float>((zrr * zr + zri * zi) / n);    // c = ZR · conj(z) / |z|²
      wri[at] = static_cast<float>(-(zri * zr - zrr * zi) / n);
    }
  }
  re[i] *= 1 - k;
  im[i] *= 1 - k;
  extra[i] = std::max(extra[i], fade);
  mid[i] = -1;
  synth.modeSlot[j] = -1;
}

void PianoVoice::start(const NoteOn& n, const StartInfo& s) {
  if (n.note != note) {   // a different key in this slot: start clean
    count = 0;
    knocking = false;
    for (auto& ch : nzEnv) for (float& e : ch) e = 0;
    for (auto& ch : nzEnv2) for (float& e : ch) e = 0;
    note = n.note;
  }
  damped = false;
  dStage = 0;
  relS = fallDb = 0;
  arpVoice = s.arp;
  if (arpVoice) synth.arpStarted(n.note);
  // The strike needs parameter values, which a voice reads in render(): it
  // happens at the start of the next render, the same sample.
  pendingVel = n.vel;
  pending = true;
}

void PianoVoice::strike(VoiceContext& ctx, float vel) {
  // The piano it is struck on. What still rings from a strike on another piano (the Piano choice
  // changed in between) can't be folded into this one's modes (Restrike): it goes on as it is.
  // The microphones (Mic Position, Second Mic, Mic Blend) are part of the strike too: another position of
  // the same piano has the same modes, so what rings can still be folded in.
  const pd::Instrument* second = nullptr;   // the second position, when both are heard
  float micA = 1, micB = 0;                 // their gains: equal power
  {
    const pd::Instrument* now = synth.positionOf(synth.inst, ctx.choice(synth.micPosition));
    const pd::Instrument* other = synth.positionOf(synth.inst, ctx.choice(synth.micSecond));
    float blend = std::clamp(ctx.get(synth.micBlend) * 0.01f, 0.f, 1.f);
    if (other != now && blend > 0) {
      if (blend >= 1) {
        now = other;
      } else {
        second = other;
        micA = std::cos(0.5f * 3.14159265f * blend);
        micB = std::sin(0.5f * 3.14159265f * blend);
      }
    }
    if (vd->modes != now->modes)
      for (int i = 0; i < count; ++i) mid[i] = 0;
    vd = now;
  }
  if (const int now = synth.strOf[note & 127]; now != str) {   // another string (the scale changed): its modes aren't the ones ringing
    for (int i = 0; i < count; ++i) mid[i] = 0;
    str = now;
  }
  const pd::Instrument& D = *vd;
  lastPitch = -1;         // recompute every pole
  for (float& v : listenPow) v = 0;
  listenStruck = true;
  // the arpeggiator starts its pattern again with each strike; its own random stream, so the
  // voice's (the beats, the noise) is the same with it on or off
  arpPh = 0;
  arpNext = 0;
  seqKey = -1;
  arpRng = 0x9E3779B9u * static_cast<unsigned>(note + 1) + 0x7F4A7C15u * ++strikes;

  // The kit scales the whole voice by the new note's level (an echo's, a zone's) from now on; what
  // already rings belongs to the earlier note, so it keeps its own level: scaled by old / new.
  {
    float g = synth.noteGain[note & 127];
    if (g > 0 && g != vGain) {
      float k = vGain / g;
      for (int i = 0; i < count; ++i) { re[i] *= k; im[i] *= k; }
      for (auto& ch : nzEnv) for (float& e : ch) e *= k;
      for (auto& ch : nzEnv2) for (float& e : ch) e *= k;
      for (StrikePlay& p : plays) if (p.on) p.env *= k;
      vGain = g;
    }
  }

  // velocity → tone layer and level (Piano::velocityMap)
  Piano::VelMap vm = synth.velocityMap(str, vel, ctx.get(synth.touch), ctx.get(synth.dynamics),
                                                ctx.get(synth.toneRange), ctx.choice(synth.velMap));
  float v = vm.v;
  float lp = vm.layer;
  int l0 = std::min(static_cast<int>(lp), pd::kLayers - 2);
  float lf = lp - l0;
  // the decay shape: between the soft, medium and loud measurements
  int gi = lp < pd::kShapeLayer[1] ? 0 : 1;
  float gw = std::clamp((lp - pd::kShapeLayer[gi]) / (pd::kShapeLayer[gi + 1] - pd::kShapeLayer[gi]), 0.f, 1.f);
  auto shape = [&](const float (&arr)[3]) { return arr[gi] + (arr[gi + 1] - arr[gi]) * gw; };

  KeySpan s = spanFor(D, str);
  const pd::Key& ka = D.keys[s.a];
  const pd::Key& kb = D.keys[s.b];
  float B = std::exp(std::log(ka.B) + (std::log(kb.B) - std::log(ka.B)) * s.w);

  auto layerLevel = [&](int pIdx, int mic) {
    const auto& L = D.levels[pIdx];
    return 0.01f * (L[l0][mic] + (L[l0 + 1][mic] - L[l0][mic]) * lf);
  };
  // the second position, on this one's scale
  const float secondDb = second ? second->levelDb - D.levelDb : 0.f;
  const float micADb = second ? 20 * std::log10(micA) : 0.f, micBDb = second ? 20 * std::log10(micB) + secondDb : 0.f;
  auto powerSum = [](float a, float b) { return 10 * std::log10(std::pow(10.f, 0.1f * a) + std::pow(10.f, 0.1f * b) + 1e-30f); };
  float gainDb = vm.gainDb + kTrimDb + D.levelDb;   // (the piano's level offset: 0 for the Salamander)
  // Key maps: the key's own level and hammer, read as it is struck
  const KeyMaps& keyMap = synth.maps;
  float mapDepth = ctx.get(synth.keysDepth) * 0.01f;
  float mapHammer = keyMap.hammer[mapIndex(static_cast<int>(note))] * mapDepth;
  float mapLevel = keyMap.level[mapIndex(static_cast<int>(note))] * mapDepth;
  {   // the key's preparation, as it is struck: it stays on the string until the next strike
    Prep pp = prepOf(keyMap, static_cast<int>(note), mapDepth);
    prepared = pp.any();
    freeShare = prepared ? pp.free : 0.f;
    if (prepared) {
      for (int n = 1; n <= kMaxPartials; ++n) prepDb[n] = prepDbOf(pp, n);
      prepRatios(pp, prepRatio, kMaxPartials);
      prepX = pp.y;
      prepMu = pp.mu;
      prepShaped = pp.mu > 0 || pp.kap > 0;
    }
  }
  if (mapLevel != 0) gainDb += mapLevel;
  float bright = ctx.get(synth.bright);
  float stiff = ctx.get(synth.stiffness) * 0.01f;
  stiff *= mapLinear(keyMap.stiff[mapIndex(static_cast<int>(note))], mapDepth);   // the key's own (Key maps)
  // The hammer (tools/analyze_hammer.py): its force spectrum 1 / (1 + (f / fc)²), with the corner
  // measured per key and layer from how the partials brighten as the felt is struck harder.
  // Hardness moves the corner (a harder felt, a shorter contact: ±3 octaves at ±100 %), and every
  // partial, and the strike, changes by the ratio of the moved spectrum to the measured one.
  // The soft pedal (una corda) shifts a grand's action sideways: the hammers meet the strings on
  // softer, less-packed felt, and from about half way down each hammer misses one string of its
  // unison. There are no recordings of it here: the felt is a judgment (kUnaFelt), the unison
  // part is sized on a simulation:
  //   - the felt: Hardness down by kUnaFelt (the hammer's corner 1.8 octaves lower at full pedal).
  //     At 25 it was 0.3-3 % by the perceptual distance at half pedal: not to be heard;
  //   - the unison, from half pedal to full, on the keys with two or three strings: struck
  //     together, the strings move in phase, press on the bridge together and lose their energy
  //     fast (the prompt sound); with one left out, part of the motion is out of phase, which the
  //     bridge hardly feels and which lasts (the aftersound; Weinreich 1977). So each partial
  //     starts lower and, as the prompt sound gives way, comes back over its usual level: sizes
  //     and rate measured on 10d6/piano-model, which simulates it (tools/measure/unacorda.py). The whole partial takes that gain over time,
  //     g(t) = late − (late − early)·e^{−t/τ}, as a second, faster-fading copy of each component
  //     (PianoVoice::add): scaling its modes one by one would undo the way they were fitted to
  //     add up (C4 came out 2 dB louder at the strike that way).
  // It is read at the strike, as on a piano: notes already ringing keep their tone.
#ifndef UNA_FELT
#define UNA_FELT 60.f   // (0 for tools/measure/unacorda.py, which compares the unison part alone)
#endif
  constexpr float kUnaFelt = UNA_FELT;
  // the unison part, against 10d6/piano-model (tools/measure/unacorda.py): three strings start
  // kUnaPrompt3Db and come back to kUnaAfter3Db, two strings (F#1-E2) kUnaPrompt2Db and kUnaAfter2Db,
  // both at kUnaRate (the gain's copy fades that much faster than its component)
  constexpr float kUnaPrompt3Db = -2.f, kUnaAfter3Db = 2.5f, kUnaPrompt2Db = -3.6f, kUnaAfter2Db = 4.f, kUnaRate = 3.f;
  constexpr int kFirstBichord = 30, kFirstTrichord = 41;   // F#1, F2: piano-model's (a Steinway B's) layout
  float una = std::clamp(ctx.get(synth.softPedal) * 0.01f, 0.f, 1.f);
  bool bi = str >= kFirstBichord && str < kFirstTrichord;
  float unaStr = una > 0.5f && str >= kFirstBichord ? (una - 0.5f) * 2 : 0.f;
  unaEarly = unaStr > 0 ? dbToGain((bi ? kUnaPrompt2Db : kUnaPrompt3Db) * unaStr) : 1.f;
  unaLate = unaStr > 0 ? dbToGain((bi ? kUnaAfter2Db : kUnaAfter3Db) * unaStr) : 1.f;
  unaExtra = 0;
  // (less in the top two octaves, where Hardness takes far more of a note's level: half by C7)
  float unaFelt = kUnaFelt * una * (1 - 0.5f * std::clamp((str - 72) / 24.f, 0.f, 1.f));
  float hard = ctx.get(synth.hardness) * 0.01f;
  // Uneven (docs/MODEL.md, Wear and Uneven): every key its own hammer, the same each time it is struck.
  // Two fixed numbers per key, −1…1: its voicing (below 0 a softer felt: Hardness down by as much as
  // kUnevenSoft; above 0 a harder one: Edge up by as much as kUnevenEdge, further down) and its
  // mass (kUnevenOct octaves either way). The voicing goes by the square root of Uneven × the key's
  // number: Edge does little at its low end, and half the keys' numbers are small (linear, 19 of 25
  // keys were under 7 % by the distance at Uneven 100 %). Their own hash: nothing is drawn from the
  // voice's generator.
  constexpr float kUnevenSoft = 1.f, kUnevenEdge = 1.f, kUnevenOct = 0.6f, kWearEdge = 0.9f;
  auto keyRandom = [](int key, uint32_t salt) {
    uint32_t h = static_cast<uint32_t>(key) * 2654435761u ^ salt;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    h *= 3266489917u;
    h ^= h >> 16;
    return h * (2.f / 4294967296.f) - 1.f;
  };
  float uneven = std::clamp(ctx.get(synth.hamUneven) * 0.01f, 0.f, 1.f);
  float keyVoicing = 0;
  if (uneven > 0) {
    float r = keyRandom(static_cast<int>(note), 0x9e3779b9u);
    keyVoicing = std::copysign(std::sqrt(uneven * std::fabs(r)), r);
  }
  float keyMass = uneven > 0 ? uneven * keyRandom(static_cast<int>(note), 0x85ebca6bu) : 0.f;
  // the key map's hammer (Key maps): this key's felt, softer or harder, on top of Uneven's
  if (mapHammer != 0)
    keyVoicing = std::clamp(keyVoicing + std::copysign(std::sqrt(std::fabs(mapHammer)), mapHammer), -1.f, 1.f);
  if (keyVoicing < 0) hard = std::clamp(hard + kUnevenSoft * keyVoicing, -1.f, 1.f);
  auto fcAt = [&](int k) { return D.hammerFc[k][l0] + (D.hammerFc[k][l0 + 1] - D.hammerFc[k][l0]) * lf; };
  float hammerFc = std::exp(std::log(fcAt(s.a)) + (std::log(fcAt(s.b)) - std::log(fcAt(s.a))) * s.w);
  if (una > 0) {
    // A soft strike's corner is already near its fundamental, and 1.8 octaves lower took the
    // fundamental with it: a soft note with the pedal came out 16 dB quieter. The pedal's felt
    // lowers the corner only as far as costs the fundamental kUnaMaxDb.
    constexpr float kUnaMaxDb = 3.f;
    float f0 = 440.f * std::exp2((str - 69) / 12.f);
    float fcUser = hammerFc * std::exp2(3.f * hard), a = f0 / fcUser;
    float fcFloor = f0 / std::sqrt(std::max((1 + a * a) * dbToGain(kUnaMaxDb) - 1, 1e-6f));
    float fcPedal = std::max(fcUser * std::exp2(-0.03f * unaFelt), std::min(fcUser, fcFloor));
    hard = std::clamp(std::log2(fcPedal / hammerFc) / 3.f, -1.f, 1.f);
  }
  float hammerFcNew = hammerFc * std::exp2(3.f * hard);
  auto hammerDb = [&](float f) {
    if (hard == 0) return 0.f;
    float a = f / hammerFc, b = f / hammerFcNew;
    return 20.f * std::log10((1 + a * a) / (1 + b * b));
  };
  // Strike Point: where along the string the hammer strikes. Partial n is excited as sin(nπx): weak
  // where it has a node under the hammer, and of opposite sign either side of one. Each measured
  // key has its own x (D.strikeX, tools/analyze_point.py: 11.6-12.3 % in the low bass, where
  // the comb shows in the partials) and its own notch depth: past the first antinode the comb has
  // a floor, (sin² + ε²) / (1 + ε²), since the recordings' notches are 6-20 dB deep, not bottomless.
  // The control scales every key's x by setting / 12 %, and each partial changes by the ratio of
  // the moved comb to the key's own, so at 12 % nothing changes.
  float strikeScale = ctx.get(synth.strikePoint) * 0.01f / kStrikePointRef;
  bool strikeMoved = std::fabs(strikeScale - 1.f) > 1e-5f;
  auto combPower = [](float n, float x, float eps) {
    float sn = std::sin(0.5f * kTwoPi * n * x), s2 = sn * sn;
    return n * x <= 0.5f ? std::max(s2, 1e-4f) : (s2 + eps * eps) / (1 + eps * eps);
  };
  // Giving back: the notches differ from node to node (one partial 20 dB under its neighbours, the
  // next 8), so a partial rises by no more than it sits below its neighbours on the recordings
  // (D.strikeLift), or 6 dB (the comb's broad shape). Past that it would stand clear of them, a
  // resonance no moved hammer makes. The partials before the first antinode follow sin alone.
  //
  // Strike Depth leaves that realism on purpose, two ways at once.
  // Towards an ideal string: the floor falls from the key's ε to 0.03 (notches 30 dB deep) and
  // the most a partial may rise goes from 6 to 12 dB. On its own that is subtle (1-7 % by the
  // perceptual distance, as PR #11's control was against the realistic one: a deeper notch still
  // takes one partial per node).
  // And past any string: every partial's change in dB is multiplied, up to 3× at 100 %, so the
  // notches widen as well as deepen and the partials between them stand out.
  // Loudness: a hammer further in drives the low partials much harder (+9 dB on the fundamental
  // at 50 %) and one near the end hardly at all, so the note's energy over its first half second
  // is kept at the measured piano's (pointComp): both controls change colour, not level.
  float strikeDeep = std::clamp(ctx.get(synth.strikeDepth) * 0.01f, 0.f, 1.f);
  auto pointDbAt = [&](int n, int k, int pIdx, float deep) {
    float ideal = deep, times = 1 + 2 * deep;
    float x0 = D.strikeX[k], x = std::min(x0 * strikeScale, 0.5f);
    float eps = ideal > 0 ? D.strikeEps[k] * std::pow(0.03f / D.strikeEps[k], ideal) : D.strikeEps[k];
    float db = 10.f * std::log10(combPower(n, x, eps) / combPower(n, x0, eps));
    if (n * x0 > 0.5f) db = std::min(db, std::max(static_cast<float>(D.strikeLift[pIdx]), 6.f + 6.f * ideal));
    db = std::clamp(db, -24.f - 6.f * ideal, 24.f);
    return times > 1 ? std::clamp(db * times, -60.f, 24.f) : db;
  };
  float pointComp = 0;
  if (strikeMoved) {
    double p0 = 0, p1 = 0;
    for (const auto& side : {std::pair<int, float>{s.a, 1 - s.w}, std::pair<int, float>{s.b, s.w}}) {
      const pd::Key& kk = D.keys[side.first];
      for (int i = kk.first; i < kk.first + kk.count; ++i) {
        // what a partial adds to the note's first half second: its modes' power at the strike
        // (its level's, without modes) times how long each lasts. At the strike alone, fast modes
        // that are gone in milliseconds would count as loudness
        const pd::Partial& Q = D.partials[i];
        auto lasts = [](float dec) {   // ∫ 10^(dec·t/10) dt over 0.5 s, dec in dB/s (negative)
          double k = std::max(0.1f, -dec) * 0.2302585;
          return (1 - std::exp(-0.5 * k)) / k;
        };
        double g = 0;
        if (Q.nm > 0) {
          for (int j = Q.fm; j < Q.fm + Q.nm; ++j)
            for (int mic = 0; mic < 2; ++mic) {
              const auto& ML = D.modeLevels[j];
              g += 0.5 * std::pow(10.0, 0.01f * (ML[l0][mic] + (ML[l0 + 1][mic] - ML[l0][mic]) * lf) / 10.0) * lasts(D.modes[j].decay);
            }
        } else {
          g = 0.5 * (std::pow(10.0, layerLevel(i, 0) / 10.0) + std::pow(10.0, layerLevel(i, 1) / 10.0)) * lasts(shape(Q.s1));
        }
        g *= side.second;
        p0 += g;
        p1 += g * std::pow(10.0, pointDbAt(D.partials[i].n, side.first, i, strikeDeep) / 10.0);
      }
    }
    if (p0 > 0 && p1 > 0) pointComp = static_cast<float>(-10.0 * std::log10(p1 / p0));
  }
  auto pointDb = [&](int n, int k, int pIdx) { return strikeMoved ? pointDbAt(n, k, pIdx, strikeDeep) + pointComp : 0.f; };
  // a partial whose node the hammer has crossed starts the other way up: its phase turns by π
  auto pointFlip = [&](int n, int k) {
    if (!strikeMoved) return false;
    float x0 = D.strikeX[k], x = std::min(x0 * strikeScale, 0.5f);
    return std::sin(0.5f * kTwoPi * n * x) * std::sin(0.5f * kTwoPi * n * x0) < 0;
  };
  // The hammer's surface (docs/MODEL.md, The hammer's surface). A simulated hammer on this piano's
  // strings (tools/hammer_sim.py, tools/analyze_surface.py) gives the force's spectrum, in dB against
  // its level at low frequencies, as
  //   felt   −12 (f / f12)^γ              falling like a cliff: a soft surface is a smooth pulse
  //   rigid  −10 log10(1 + (f / fr)²)     6 dB per octave from a corner the hammer's mass sets
  // and each partial, and the strike, changes by what the surface changes in that spectrum:
  //   Edge    from the felt to a surface that doesn't give (a tack, bare wood): rigid − felt, by its
  //           share, no more than kSurfMaxDb. The rigid hammer's spectrum doesn't depend on its speed,
  //           so at 100 % a note is the same colour at every velocity, only louder;
  //   Core    a hard core under thin felt: Edge from a velocity up. Below it the felt alone is
  //           pressed; above, the hammer hits through (within two layers, as the simulation has it);
  //   Weight  the hammer's mass × μ: the partials under the mass's corner take μ times as much and
  //           those above it are left, a first-order shelf.
  // The note's energy over its first half second is kept (surfComp, as Strike Point's): a rigid
  // hammer drives the treble's strings far harder and a light one everything less, and these
  // controls change colour, not level. Morph on: Material sets all three along felt, worn felt,
  // leather on a light hammer, wood, metal (kMaterial: a judgment), and their own values aren't read.
  constexpr float kSurfMaxDb = 36.f, kSurfStrikeMaxDb = 24.f, kCoreLayers = 1.5f;
  float sEdge, sCore, sMu;
  if (ctx.on(synth.hamMorph)) {
    // Edge %, Core %, log2 of Weight at Material 0, 25, 50, 75, 100 %
    static constexpr float kMaterial[5][3] = {{0, 0, 0}, {10, 45, 0}, {50, 45, -1}, {85, 70, -1.5f}, {100, 100, 0}};
    float m = std::clamp(ctx.get(synth.hamMaterial) * 0.04f, 0.f, 4.f);
    int mi = std::min(static_cast<int>(m), 3);
    float mf = m - mi;
    auto at = [&](int j) { return kMaterial[mi][j] + (kMaterial[mi + 1][j] - kMaterial[mi][j]) * mf; };
    sEdge = at(0) * 0.01f;
    sCore = at(1) * 0.01f;
    sMu = std::exp2(at(2));
  } else {
    sEdge = std::clamp(ctx.get(synth.hamEdge) * 0.01f, 0.f, 1.f);
    sCore = std::clamp(ctx.get(synth.hamCore) * 0.01f, 0.f, 1.f);
    sMu = std::clamp(ctx.get(synth.hamWeight) * 0.01f, 0.25f, 4.f);
  }
  // Wear: felt packed hard by use is a stiffer felt, which is Edge (the simulation's felt ten times
  // stiffer is a rigid surface but for 1-3 dB): up to kWearEdge at D4, a third of that at the ends of
  // the keyboard, which are played least. Uneven's harder keys and each key's mass go on here too.
  float wear = std::clamp(ctx.get(synth.hamWear) * 0.01f, 0.f, 1.f);
  if (wear > 0) {
    float away = (str - 62) / 17.f;
    sEdge += kWearEdge * std::sqrt(wear) * (0.35f + 0.65f * std::exp(-away * away));   // (the root: as Uneven's)
  }
  if (keyVoicing > 0) sEdge += kUnevenEdge * keyVoicing;
  if (wear > 0 || keyVoicing > 0) sEdge = std::min(sEdge, 1.f);
  if (keyMass != 0) sMu = std::clamp(sMu * std::exp2(kUnevenOct * keyMass), 0.25f, 4.f);
  if (std::fabs(sMu - 1.f) < 1e-4f) sMu = 1;
  if (sCore > 0) {   // the layer from which the core is reached: none at 0 %, every one at 100 %
    float from = (pd::kLayers - 1) - (pd::kLayers + 5) * sCore;
    if (lp > from) sEdge += (1 - sEdge) * (1 - std::exp(-(lp - from) / kCoreLayers));
  }
  bool surfOn = sEdge > 0 || sMu != 1;
  float surfF12 = (D.surfF12[l0] + (D.surfF12[l0 + 1] - D.surfF12[l0]) * lf) * std::exp(D.surfKeySlope * (str - 60));
  float surfGamma = std::clamp(D.surfGamma[l0] + (D.surfGamma[l0 + 1] - D.surfGamma[l0]) * lf + D.surfGammaSlope * (str - 60), 0.7f, 2.f);
  float surfMassHz = D.surfMassHz * std::exp(D.surfMassSlope * (str - 60));
  auto rigidOverFelt = [&](float f) {   // dB
    float r = f / D.surfRigidHz;
    return 12.f * std::pow(f / surfF12, surfGamma) - 10.f * std::log10(1 + r * r);
  };
  auto surfDbAt = [&](float f) {
    float db = 0;
    if (sEdge > 0) db += sEdge * std::clamp(rigidOverFelt(f), -6.f, kSurfMaxDb);
    if (sMu != 1) {
      float a = f / surfMassHz;
      db += 20.f * std::log10(sMu) + 10.f * std::log10((1 + a * a) / (1 + sMu * sMu * a * a));
    }
    return db;
  };
  float surfComp = 0;
  if (surfOn) {
    double p0 = 0, p1 = 0;
    float f0n = 440.f * std::exp2((str - 69) / 12.f);
    for (const auto& side : {std::pair<int, float>{s.a, 1 - s.w}, std::pair<int, float>{s.b, s.w}}) {
      const pd::Key& kk = D.keys[side.first];
      for (int i = kk.first; i < kk.first + kk.count; ++i) {
        // as pointComp: each partial's power at the strike times how long it lasts in half a second
        const pd::Partial& Q = D.partials[i];
        auto lasts = [](float dec) {
          double k = std::max(0.1f, -dec) * 0.2302585;
          return (1 - std::exp(-0.5 * k)) / k;
        };
        double g = 0;
        if (Q.nm > 0) {
          for (int j = Q.fm; j < Q.fm + Q.nm; ++j)
            for (int mic = 0; mic < 2; ++mic) {
              const auto& ML = D.modeLevels[j];
              g += 0.5 * std::pow(10.0, 0.01f * (ML[l0][mic] + (ML[l0 + 1][mic] - ML[l0][mic]) * lf) / 10.0) * lasts(D.modes[j].decay);
            }
        } else {
          g = 0.5 * (std::pow(10.0, layerLevel(i, 0) / 10.0) + std::pow(10.0, layerLevel(i, 1) / 10.0)) * lasts(shape(Q.s1));
        }
        g *= side.second * std::pow(10.0, hammerDb(f0n * partialRatio(Q.n, B, Q.dev, stiff)) / 10.0);
        if (strikeMoved) g *= std::pow(10.0, pointDbAt(Q.n, side.first, i, strikeDeep) / 10.0);
        p0 += g;
        p1 += g * std::pow(10.0, surfDbAt(f0n * partialRatio(Q.n, B, Q.dev, stiff)) / 10.0);
      }
    }
    if (p0 > 0 && p1 > 0) surfComp = std::clamp(static_cast<float>(-10.0 * std::log10(p1 / p0)), -24.f, 24.f);
  }
  // keep a note's loudness when Brightness tilts it: compare the power with and without the tilt
  float brightComp = 0;
  if (std::fabs(bright) > 1e-3f) {
    double p0 = 0, p1 = 0;
    for (int i = ka.first; i < ka.first + ka.count; ++i) {
      float lv = 0.5f * (layerLevel(i, 0) + layerLevel(i, 1));
      double g = std::pow(10.0, lv / 10.0);
      p0 += g;
      p1 += g * std::pow(10.0, bright * std::log2(static_cast<float>(D.partials[i].n)) / 10.0);
    }
    if (p0 > 0 && p1 > 0) brightComp = static_cast<float>(-10.0 * std::log10(p1 / p0));
  }

  // dampers: faster in the treble, slower and weaker in the bass
  float dampBase = damperRate(*vd, str, synth.topDamper);
  {
    int dk = std::clamp(str - 21, 0, 87);
    dampDelayMs = D.damperDelayMs[dk];
    if (D.damperFallLoud && dampBase > 0) {   // the piano's own landing and fall, by the strike
      float w = damperLoudShare(D, lp);
      dampBase = D.damperFall[dk] + w * (D.damperFallLoud[dk] - D.damperFall[dk]);
      dampDelayMs += w * (D.damperDelayLoud[dk] - dampDelayMs);
    }
  }
  dampRate = dampBase;

  // the loudest partial at this velocity, for the range cut
  float loudest = -200.f;
  for (const pd::Key* k : {&ka, &kb})
    for (int i = k->first; i < k->first + k->count; ++i)
      loudest = std::max(loudest, std::max(layerLevel(i, 0), layerLevel(i, 1)));
  float cut = std::max(kFloorDb + 6, loudest + gainDb - kRangeDb);

  // How long each partial takes to swell in (the hammer's contact, the soundboard's response):
  // measured per key and layer (tools/analyze_onset.py), scaled by Attack.
  auto tauAt = [&](int k) {
    return D.onsetMs[k][l0] + (D.onsetMs[k][l0 + 1] - D.onsetMs[k][l0]) * lf;
  };
  float tauMs = std::exp(std::log(tauAt(s.a)) + (std::log(tauAt(s.b)) - std::log(tauAt(s.a))) * s.w);
  // Soft Attack: softer strikes swell in more slowly (the felt stays on the string longer);
  // at 100 % a strike at half velocity takes twice as long as the hardest
  float soft = ctx.get(synth.softAttack) * 0.01f * 2.f * (1.f - (v - 1.f) / 126.f);
  // Hardness: a harder felt leaves the string sooner, so the note swells in faster (the contact
  // time goes as 1 / the hammer's corner; the swell is partly the soundboard's, so half that)
  float hardSwell = std::exp2(-1.5f * hard);
  float tau = std::max(tauMs * ctx.get(synth.attack) * 0.01f * std::exp2(soft) * hardSwell, 0.05f) * 0.001f;
  // Up to 100 % this is the felt's doing and small (a few ms: 0-0.5 % by the perceptual distance,
  // not to be heard). The range goes on to 600 % as an effect: soft notes swell in over tens to
  // hundreds of ms, no further than kSwellMax.
  constexpr float kSwellMax = 0.3f;
  if (ctx.get(synth.softAttack) > 100.f) tau = std::min(tau, kSwellMax);
  float onset = 8.6858896f / tau;   // dB/s of the twin's extra decay: 1 − e^{−t/τ}
  // Struck again while still sounding: the old vibration hands over to the new one, fading as the
  // new strike swells in. Adding the new partials on top of the old ones would let them cancel
  // where their phases disagree, and a fast repeat could make no attack at all.
  // It fades three times as fast as the new strike swells, as the hammer's contact stops the
  // string, so the two barely overlap.
  //
  // Restrike turns that into what a string does: the new strike is added to the vibration
  // already there, less what the felt takes while it rests on the string. The felt is a brief
  // touch at the strike point, so it takes most from the partials that move most there
  // (kRestrikeFeltDb × sin²(nπx)) and nothing from those with a node under it. Partial by
  // partial the two strikes then meet in or out of step, as their timing has it: no two repeats
  // alike, and a pedalled repeat builds. At 0 % (the default) the handover above is all there is.
  const int old = count;
  const float fade = 3.f * onset;
  const float keep = std::clamp(ctx.get(synth.restrike) * 0.01f, 0.f, 1.f);
  if (keep <= 0 || old == 0) {
    for (int i = 0; i < count; ++i) extra[i] = std::max(extra[i], fade);
  } else {
    float x = std::min((D.strikeX[s.a] + (D.strikeX[s.b] - D.strikeX[s.a]) * s.w) * strikeScale, 0.5f);
    for (int n = 1; n <= kMaxPartials; ++n) {
      float sn = std::sin(0.5f * kTwoPi * n * x);
      feltKeep[n] = keep * dbToGain(-kRestrikeFeltDb * sn * sn);
    }
    for (int i = 0; i < old; ++i)
      if (mid[i] > 0) synth.modeSlot[mid[i] - 1] = static_cast<short>(i);
  }
  if (prepared) {   // where the hammer meets the prepared string, and how deep its notches are
    float xh = std::min((D.strikeX[s.a] + (D.strikeX[s.b] - D.strikeX[s.a]) * s.w) * strikeScale, 0.5f);
    // the hammer's width, about 2 cm, on a string about 0.62 m long at C4, ×1.89 an octave down
    // (to 1.7 m: a grand's bass is shortened)
    float len = std::min(0.62f * std::pow(1.89f, (60.f - str) / 12.f), 1.7f);
    if (prepShaped) {
      contactGains(prepX, prepMu, xh, std::clamp(0.02f / len, 0.005f, 0.25f), prepRatio, prepGain, kMaxPartials);
      // Loudness, as Strike Point keeps it (pointComp): the note's energy over its first half
      // second stays the bare string's, so an object changes the sound's colour, not its level
      // (Werner's takes don't say how loud each note was against the bare piano). The free
      // strings' share starts in step with the prepared one: (1 − s)·gain + s.
      double p0 = 0, p1 = 0;
      for (const auto& side : {std::pair<int, float>{s.a, 1 - s.w}, std::pair<int, float>{s.b, s.w}}) {
        const pd::Key& kk = D.keys[side.first];
        for (int i = kk.first; i < kk.first + kk.count; ++i) {
          const pd::Partial& Q = D.partials[i];
          auto lasts = [](float dec) {
            double k = std::max(0.1f, -dec) * 0.2302585;
            return (1 - std::exp(-0.5 * k)) / k;
          };
          double g = 0;
          if (Q.nm > 0) {
            for (int j = Q.fm; j < Q.fm + Q.nm; ++j)
              for (int mic = 0; mic < 2; ++mic) {
                const auto& ML = D.modeLevels[j];
                g += 0.5 * std::pow(10.0, 0.01f * (ML[l0][mic] + (ML[l0 + 1][mic] - ML[l0][mic]) * lf) / 10.0) * lasts(D.modes[j].decay);
              }
          } else {
            g = 0.5 * (std::pow(10.0, layerLevel(i, 0) / 10.0) + std::pow(10.0, layerLevel(i, 1) / 10.0)) * lasts(shape(Q.s1));
          }
          g *= side.second;
          double a = Q.n <= kMaxPartials ? (1.0 - freeShare) * prepGain[Q.n] + freeShare : 1.0;
          p0 += g;
          p1 += g * a * a;
        }
      }
      prepComp = p0 > 0 && p1 > 0 ? std::clamp(static_cast<float>(std::sqrt(p0 / p1)), 0.25f, 4.f) : 1.f;   // ±12 dB at most
    } else {
      for (float& g : prepGain) g = 1.f;
      prepComp = 1.f;
    }
  }
  nzRise = 1;
  nzRiseMul = std::exp(-1.f / (tau * sr));
  int layerNear = static_cast<int>(std::lround(lp));


  dsp::Rng& r = ctx.rng();
  float pitchNow = static_cast<float>(ctx.pitchHz());
  int ia = ka.first, ea = ka.first + ka.count, ib = kb.first, eb = kb.first + kb.count;
  for (int pn = 1; pn <= kMaxPartials; ++pn) {
    curPn = pn;
    while (ia < ea && D.partials[ia].n < pn) ++ia;
    while (ib < eb && D.partials[ib].n < pn) ++ib;
    bool hasA = ia < ea && D.partials[ia].n == pn;
    bool hasB = ib < eb && D.partials[ib].n == pn;
    if (!hasA && !hasB) continue;
    float wa = hasA && hasB ? 1 - s.w : (hasA ? 1.f : 0.f);
    float wb = 1 - wa;
    int pa = hasA ? ia : ib, pb = hasB ? ib : ia;
    const pd::Partial& A = D.partials[pa];
    const pd::Partial& Bp = D.partials[pb];
    // a partial measured on only one side fades out towards the other
    float missing = (hasA && hasB) ? 0.f : -24.f * (hasA ? s.w : 1 - s.w);

    float rat = partialRatio(pn, B, wa * A.dev + wb * Bp.dev, stiff);
    float extra = gainDb + missing + brightComp + bright * std::log2(static_cast<float>(pn)) +
                  hammerDb(pitchNow * rat) + wa * pointDb(pn, s.a, pa) + wb * pointDb(pn, s.b, pb);
    if (surfOn) extra += surfDbAt(pitchNow * rat) + surfComp;
    float Ll = wa * layerLevel(pa, 0) + wb * layerLevel(pb, 0);
    float Lr = wa * layerLevel(pa, 1) + wb * layerLevel(pb, 1);
    float logDecay = 0;   // the blended characteristic decay, log(dB/s), for the modes
    if (hasA && hasB) logDecay = wa * std::log(charDecay(D, pa)) + wb * std::log(charDecay(D, pb));
    if (hasA && hasB && kByFrequency > 0) {
      // Between measured keys, what a partial takes from each side is partly a matter of its
      // number (the hammer's spectrum, where it strikes the string) and partly of its frequency
      // (the soundboard's response and the microphones', and the strings' losses, which grow
      // with frequency). By frequency: each side's level and decay where that side has a partial
      // at this one's frequency, interpolated along its own partials.
      float fl[2], fr[2], fd[2];
      atFrequency(D, s.a, str, rat, l0, lf, fl[0], fr[0], fd[0]);
      atFrequency(D, s.b, str, rat, l0, lf, fl[1], fr[1], fd[1]);
      Ll += kByFrequency * (wa * fl[0] + wb * fl[1] - Ll);
      Lr += kByFrequency * (wa * fr[0] + wb * fr[1] - Lr);
      logDecay += kByFrequency * (wa * fd[0] + wb * fd[1] - logDecay);
    }
    Ll += extra;
    Lr += extra;
    // the second position's level for the partial, the same way
    const float ownL = Ll, ownR = Lr;
    float secL = 0, secR = 0;
    auto secondLevel = [&](int pIdx, int mic) {
      const auto& L = second->levels[pIdx];
      return 0.01f * (L[l0][mic] + (L[l0 + 1][mic] - L[l0][mic]) * lf);
    };
    if (second) {
      secL = wa * secondLevel(pa, 0) + wb * secondLevel(pb, 0);
      secR = wa * secondLevel(pa, 1) + wb * secondLevel(pb, 1);
      if (hasA && hasB && kByFrequency > 0) {
        float fl[2], fr[2], fd[2];
        atFrequency(*second, s.a, str, rat, l0, lf, fl[0], fr[0], fd[0]);
        atFrequency(*second, s.b, str, rat, l0, lf, fl[1], fr[1], fd[1]);
        secL += kByFrequency * (wa * fl[0] + wb * fl[1] - secL);
        secR += kByFrequency * (wa * fr[0] + wb * fr[1] - secR);
      }
      secL += extra;
      secR += extra;
      Ll = powerSum(Ll + micADb, secL + micBDb);
      Lr = powerSum(Lr + micADb, secR + micBDb);
    }
    if (std::max(Ll, Lr) < cut) continue;
    float s1 = wa * shape(A.s1) + wb * shape(Bp.s1);
    float s2 = wa * shape(A.s2) + wb * shape(Bp.s2);
    float drop = wa * shape(A.drop) + wb * shape(Bp.drop);
    float beat = wa * A.beat + wb * Bp.beat;
    float beatDb = wa * A.beatDb + wb * Bp.beatDb;
    // phases at the strike, measured per layer and mic, from the nearer measured key
    int pp = hasA && hasB ? (s.w < 0.5f ? pa : pb) : pa;
    constexpr float kPhaseStep = 3.14159265f / 127.f;
    // Strike Point: the phases' key is the one whose nodes count for the turn
    int ppKey = hasA && hasB ? (s.w < 0.5f ? s.a : s.b) : (hasA ? s.a : s.b);
    float flip = pointFlip(pn, ppKey) ? 3.14159265f : 0.f;
    const pd::Instrument& Dp = second && micB > micA ? *second : D;   // (a blend: the louder position's)
    float phL = Dp.phases[pp][layerNear][0] * kPhaseStep;
    float stereoPhase = Dp.phases[pp][layerNear][1] * kPhaseStep - phL;
    if (flip != 0) phL += flip;

    float gl = dbToGain(Ll), gr = dbToGain(Lr);
    float amp = std::sqrt(0.5f * (gl * gl + gr * gr));
    gl /= amp;
    gr /= amp;
    float dmp = dampBase;   // the same for every partial (KB §10.14: flat within ±20 % on five pianos)

    float after = drop < -0.01f ? amp * dbToGain(drop) : amp;
    float prompt = amp - after;
    if (unaStr > 0) unaExtra = kUnaRate;   // the soft pedal's gain moves from early to late
    float q = 0;
    if (beat > 0.05f) {
      float rr = dbToGain(beatDb);
      q = (rr - 1) / (rr + 1);
    }
    // each partial's unison drifts on its own: a beat rate within ±25 % of the measured one
    float bt = q > 0.02f ? beat * r.uniform(0.75f, 1.25f) : 0.f;
    // The prompt, the first burst and the main aftersound are one mode decaying at different
    // rates: they share a frequency, so they don't beat against each other (which would dig a
    // hole at the knee, where prompt and aftersound are equally loud). Only the second
    // aftersound component, bt away, beats against them.
    float main = -0.5f * bt;
    // The unison's strings beat against each other from the strike on, not only in the aftersound:
    // each part of the partial (prompt, first burst, aftersound) has beating partners at q of its
    // level. Each mic hears its own partner, at its own rate near the measured one, so the two
    // channels beat independently, as with the recording's spaced pair; both start (nearly) in
    // phase with the partial, since the hammer strikes the unison's strings together, so a strike
    // is never cancelled in either channel.
    float btR = bt * r.uniform(0.8f, 1.25f);
    float phBL = r.uniform(-0.3f, 0.3f), phBR = r.uniform(-0.3f, 0.3f);
    auto withBeat = [&](float a, float dec) {
      add(a, dec, rat, main, phL, dmp, gl, gr, stereoPhase, onset);
      if (q > 0.02f && a * q > 3e-5f) {   // a beat under −90 dBFS can't be heard
        add(a * q, dec, rat, main + bt, phL + phBL, dmp, gl, 0.f, stereoPhase, onset);
        add(a * q, dec, rat, main + btR, phL + phBR, dmp, 0.f, gr, stereoPhase, onset);
      }
    };
    // A wide cluster (in the treble, the unison's strings tens of Hz apart, and components off to
    // the side) plays as its measured components, from the nearer measured key, instead of one
    // partial and its beat: they start together, as the hammer strikes the strings together, and
    // drift apart; each reaches the two mics at its own angle, so left and right differ.
    const pd::Partial& P = D.partials[pp];
    if (P.nm > 0) {
      // The partial as its measured modes (tools/analyze_modes.py): the unison's strings and their
      // polarisations, each decaying at its own rate and a little apart in frequency, so the prompt
      // sound, the aftersound and the beating all come from them, as on the recordings. They come
      // from the nearer measured key; between keys, their levels follow the blended partial level
      // and their decays the blended characteristic decay.
      float shiftL = ownL - layerLevel(pp, 0), shiftR = ownR - layerLevel(pp, 1);
      float decScale = hasA && hasB ? std::exp(logDecay - std::log(charDecay(D, pp))) : 1.f;
      // the soft pedal's swell-back follows the partial's prompt sound: its loudest mode's decay
      if (unaStr > 0) unaExtra = kUnaRate;
      // Unison spreads the modes from where the partial rings, not from their mean at the strike:
      // a loud mode gone in a tenth of a second (the strike's, its frequency loosely defined) can
      // sit far from the modes that ring on, so the measured frequency, their energy-weighted mean,
      // lies between. Scaled about that, Unison moved the ringing modes as a block (D#4's
      // fundamental, which D4 and E4 share, by +4.8 Hz × (Unison − 1): 60 cents sharp of its
      // partials at 300 %, as a bell's is). The centre is the modes' mean weighted by the energy
      // each has left from kUnisonCentreS on, so 100 % is unchanged, 0 % puts every mode on the
      // pitch the note rings at, and above 100 % the strings spread around it.
      {
        float wSum = 0, wOff = 0;
        for (int j = P.fm; j < P.fm + P.nm; ++j) {
          const auto& ML = synth.inst->modeLevels[j];   // (the piano's own pair, so no microphone moves it)
          float ml = 0.01f * (ML[l0][0] + (ML[l0 + 1][0] - ML[l0][0]) * lf);
          float mr = 0.01f * (ML[l0][1] + (ML[l0 + 1][1] - ML[l0][1]) * lf);
          float dec = std::min(D.modes[j].decay * decScale, -0.3f);   // dB/s, negative
          // power from kUnisonCentreS on: 10^((level + decay·t)/10) / (|decay| · ln10/10)
          float w = (dbToGain(ml + dec * kUnisonCentreS) * dbToGain(ml + dec * kUnisonCentreS) +
                     dbToGain(mr + dec * kUnisonCentreS) * dbToGain(mr + dec * kUnisonCentreS)) / (-dec);
          wSum += w;
          wOff += w * D.modes[j].off;
        }
        centreNext = wSum > 1e-30f ? wOff / wSum : 0.f;
      }
      // A piano whose layers balance a partial's modes differently (PianoCommon.h, partialEarly): blended one
      // by one, with the nearer layer's phases, modes that nearly cancel lose their balance halfway between
      // two layers, and the note drops out (the Steinway D's C6 by 8.6 dB). It plays the nearer layer's modes
      // whole instead, all moved by one gain to the partial's level between the layers.
      const bool whole = D.partialEarly != nullptr;
      float wholeL = 0, wholeR = 0, wholeL2 = 0, wholeR2 = 0;
      if (whole) {
        const auto& E = D.partialEarly[pp];
        wholeL = 0.01f * (E[l0][0] + (E[l0 + 1][0] - E[l0][0]) * lf - E[layerNear][0]) + shiftL;
        wholeR = 0.01f * (E[l0][1] + (E[l0 + 1][1] - E[l0][1]) * lf - E[layerNear][1]) + shiftR;
      }
      if (second && !second->partialEarly) {   // each mode's own level is blended, as the piano's are
        wholeL2 = secL - secondLevel(pp, 0);
        wholeR2 = secR - secondLevel(pp, 1);
      } else if (second) {
        const auto& E = second->partialEarly[pp];
        wholeL2 = 0.01f * (E[l0][0] + (E[l0 + 1][0] - E[l0][0]) * lf - E[layerNear][0]) + secL - secondLevel(pp, 0);
        wholeR2 = 0.01f * (E[l0][1] + (E[l0 + 1][1] - E[l0][1]) * lf - E[layerNear][1]) + secR - secondLevel(pp, 1);
      }
      for (int j = P.fm; j < P.fm + P.nm; ++j) {
        const auto& ML = D.modeLevels[j];
        float ml = whole ? 0.01f * ML[layerNear][0] + wholeL : 0.01f * (ML[l0][0] + (ML[l0 + 1][0] - ML[l0][0]) * lf) + shiftL;
        float mr = whole ? 0.01f * ML[layerNear][1] + wholeR : 0.01f * (ML[l0][1] + (ML[l0 + 1][1] - ML[l0][1]) * lf) + shiftR;
        float ph0 = D.modePhases[j][layerNear][0] * kPhaseStep;
        float sp = D.modePhases[j][layerNear][1] * kPhaseStep - ph0;
        if (second) {
          // Two microphone positions hear the same vibration, each with its own gain and phase: the mode
          // reaches the listener as their sum, one component as before.
          const auto& M2 = second->modeLevels[j];
          float a0 = micA * dbToGain(ml), a1 = micA * dbToGain(mr);
          auto level2 = [&](int mic) { return second->partialEarly ? M2[layerNear][mic] : M2[l0][mic] + (M2[l0 + 1][mic] - M2[l0][mic]) * lf; };
          float b0 = micB * dbToGain(0.01f * level2(0) + wholeL2 + secondDb);
          float b1 = micB * dbToGain(0.01f * level2(1) + wholeR2 + secondDb);
          float q0 = second->modePhases[j][layerNear][0] * kPhaseStep, q1 = second->modePhases[j][layerNear][1] * kPhaseStep;
          float x0 = a0 * std::cos(ph0) + b0 * std::cos(q0), y0 = a0 * std::sin(ph0) + b0 * std::sin(q0);
          float x1 = a1 * std::cos(ph0 + sp) + b1 * std::cos(q1), y1 = a1 * std::sin(ph0 + sp) + b1 * std::sin(q1);
          ml = 10 * std::log10(x0 * x0 + y0 * y0 + 1e-20f);
          mr = 10 * std::log10(x1 * x1 + y1 * y1 + 1e-20f);
          ph0 = std::atan2(y0, x0);
          sp = std::atan2(y1, x1) - ph0;
        }
        if (std::max(ml, mr) < cut) continue;
        if (flip != 0) ph0 += flip;
        float g0 = dbToGain(ml), g1 = dbToGain(mr);
        float a = std::sqrt(0.5f * (g0 * g0 + g1 * g1));
        int at = count;
        tagNext = static_cast<short>(j + 1);
        add(a, D.modes[j].decay * decScale, rat, D.modes[j].off, ph0, dmp, g0 / a, g1 / a, sp, onset);
        tagNext = 0;
        if (keep > 0 && count > at) foldOld(j, at, old, fade);
      }
      centreNext = 0;
      continue;
    }
    float clHz[4], clPh[4];
    for (int j = 0; j < P.nc; ++j) {
      clHz[j] = pitchNow * rat * (std::exp2(P.cc[j] / 1200.f) - 1.f);
      clPh[j] = r.uniform(-0.6f, 0.6f);
    }
    auto part = [&](float a, float dec) {
      if (P.nc < 2) {
        withBeat(a, dec);
        return;
      }
      for (int j = 0; j < P.nc; ++j)
        if (P.cw[j] > 0) add(a * std::sqrt(P.cw[j]), dec, rat, clHz[j], phL, dmp, gl, gr, stereoPhase + clPh[j], onset);
    };
    if (prompt > amp * 1e-3f) part(prompt, s1);
    // the strike's first burst above the decay line, gone within a fraction of a second
    float x0 = wa * shape(A.x0) + wb * shape(Bp.x0), s0 = wa * shape(A.s0) + wb * shape(Bp.s0);
    if (x0 > -40.f) part(amp * dbToGain(x0), s0);
    // the measured decay lines run through the beating envelope in dB, and the mean in dB of
    // |a + b·e^{jθ}| is the level of the larger component alone: so the main components carry the
    // measured levels and the partners the beat on top
    part(after, s2);
  }
  // Restrike, for what the new strike had no place for (partials without modes, modes this
  // strike left out, the old strike's passing parts): the kept share goes on as a component of
  // its own, and the rest fades as the hammer lands. With no room left, it all fades.
  if (keep > 0)
    for (int i = 0; i < old; ++i) {
      if (mid[i] > 0) synth.modeSlot[mid[i] - 1] = -1;
      if (mid[i] >= 0) {
        float k = feltKeep[pnum[i]];
        if ((re[i] * re[i] + im[i] * im[i]) * k * k > 1e-8f && room(1)) {
          int c = count++;
          re[c] = re[i] * k; im[c] = im[i] * k; pr[c] = pr[i]; pi[c] = pi[i];
          wl[c] = wl[i]; wrr[c] = wrr[i]; wri[c] = wri[i];
          ratio[c] = ratio[i]; offset[c] = offset[i]; centre[c] = centre[i]; decay[c] = decay[i]; damp[c] = damp[i]; extra[c] = extra[i];
          pnum[c] = pnum[i]; gPrev[c] = gPrev[i]; mid[c] = mid[i]; freeStr[c] = freeStr[i];
          re[i] *= 1 - k;
          im[i] *= 1 - k;
        }
        mid[i] = -1;
      }
      extra[i] = std::max(extra[i], fade);
    }
  unaEarly = unaLate = 1;
  unaExtra = 0;
  for (int i = count; i < ((count + kLanes - 1) & ~(kLanes - 1)); ++i)
    re[i] = im[i] = pr[i] = pi[i] = wl[i] = wrr[i] = wri[i] = 0;

  float hg = ctx.get(synth.hammer) + gainDb;
  // the strike as recorded, where the nearer measured key has one: its response, at the level
  // measured for this layer, mic and window, blended between the two keys where both have one
  int kn = s.w < 0.5f ? s.a : s.b, ko = kn == s.a ? s.b : s.a;
  int si = D.strikeIndex[kn];
  // (from two microphone positions: both positions' recordings of the strike, one after the other here)
  auto recorded = [&](const pd::Instrument& D, float hg, int slots) {
    int so = D.strikeIndex[ko];
    float wo = kn == s.a ? s.w : 1.f - s.w;   // the other key's weight
    auto at = [&](const short (&L)[16][2][2], int mic, int win) {
      return 0.01f * (L[l0][mic][win] + (L[l0 + 1][mic][win] - L[l0][mic][win]) * lf);
    };
    int slot = 0;
    for (int i = 0; i < slots; ++i) {
      if (!plays[i].on) { slot = i; break; }
      if (plays[i].pos > plays[slot].pos) slot = i;   // all busy: the one furthest along
    }
    StrikePlay& p = plays[slot];
    p.on = true;
    p.damped = false;
    p.index = si;
    p.src = &D;
    p.step = static_cast<float>(D.strikeRate) / sr;
    p.pos = -static_cast<float>(D.strikeStart[si]);
    p.env = 1;
    p.envMul = 1;
    // brightness: the felt's, a first-order high shelf with its gain for this layer
    float shelfDb = 0.01f * (D.strikeShelf[si][l0] + (D.strikeShelf[si][l0 + 1] - D.strikeShelf[si][l0]) * lf);
    float g = dbToGain(shelfDb), K = std::tan(0.5f * kTwoPi * std::min(D.strikeFc[si], 0.45f * sr) / sr);
    p.b0 = (g + K) / (1 + K);
    p.b1 = (K - g) / (1 + K);
    p.a1 = (K - 1) / (1 + K);
    // Hardness: the strike is the body's answer to the hammer's force, so it changes as the
    // partials do (the same ratio of spectra)
    p.hard = hard != 0;
    if (p.hard) {
      float K1 = std::tan(0.5f * kTwoPi * std::min(hammerFc, 0.45f * sr) / sr);
      float K2 = std::tan(0.5f * kTwoPi * std::min(hammerFcNew, 0.45f * sr) / sr);
      p.hb0 = K2 / K1 * (K1 + 1) / (K2 + 1);
      p.hb1 = K2 / K1 * (K1 - 1) / (K2 + 1);
      p.ha1 = (K2 - 1) / (K2 + 1);
      for (auto& v : p.hx) v[0] = v[1] = 0;
      for (auto& v : p.hy) v[0] = v[1] = 0;
    }
    // The hammer's surface: the strike changes as the partials do, as near as a few sections come.
    // Edge and Core: two high shelves that together reach Edge × kSurfStrikeMaxDb (less than the
    // partials' most: the response holds its recording's floor too), centred where rigid − felt is
    // half that. Weight: its shelf exactly. And the gain that keeps the note's loudness.
    p.surf = 0;
    if (surfOn) {
      if (sEdge > 0) {
        float lo = std::log(100.f), hi = std::log(0.45f * sr);
        for (int it = 0; it < 24; ++it) {
          float mid = 0.5f * (lo + hi);
          (rigidOverFelt(std::exp(mid)) < 0.5f * kSurfStrikeMaxDb ? lo : hi) = mid;
        }
        float A = std::pow(10.f, sEdge * 0.5f * kSurfStrikeMaxDb / 40.f), w0 = kTwoPi * std::exp(0.5f * (lo + hi)) / sr;
        float cs = std::cos(w0), al = std::sin(w0) * 0.70710678f, sq = 2 * std::sqrt(A) * al;
        float a0 = (A + 1) - (A - 1) * cs + sq;
        for (int k = 0; k < 2; ++k) {
          float* c = p.sc[p.surf++];
          c[0] = A * ((A + 1) + (A - 1) * cs + sq) / a0;
          c[1] = -2 * A * ((A - 1) + (A + 1) * cs) / a0;
          c[2] = A * ((A + 1) + (A - 1) * cs - sq) / a0;
          c[3] = 2 * ((A - 1) - (A + 1) * cs) / a0;
          c[4] = ((A + 1) - (A - 1) * cs - sq) / a0;
        }
      }
      if (sMu != 1) {
        float K = std::tan(0.5f * kTwoPi * std::min(surfMassHz, 0.45f * sr) / sr);
        float* c = p.sc[p.surf++];
        c[0] = sMu * (K + 1) / (K + sMu);
        c[1] = sMu * (K - 1) / (K + sMu);
        c[2] = 0;
        c[3] = (K - sMu) / (K + sMu);
        c[4] = 0;
      }
      p.sg = dbToGain(surfComp);
      for (auto& sec : p.sz)
        for (auto& v : sec) v[0] = v[1] = 0;
    }
    for (int mic = 0; mic < 2; ++mic) {
      p.x1[mic] = p.y1[mic] = 0;
      float gw[2];
      for (int win = 0; win < 2; ++win) {
        float db = at(D.strikeGain[si], mic, win);
        if (so >= 0) {   // between two keys with a response: the level blended, the nearer key's response
          float own = at(D.strikeLevels[si], mic, win);
          db += (own + (at(D.strikeLevels[so], mic, win) - own) * wo) - own;
        }
        gw[win] = dbToGain(db + hg) * D.strikeScale[si];
      }
      p.g1[mic] = gw[0];
      p.g2[mic] = gw[1];
    }
    striking = true;
  };
  if (si >= 0) {
    recorded(D, hg + micADb, second ? 2 * kStrikeSlots : kStrikeSlots);
    if (second) recorded(*second, hg + micBDb, 2 * kStrikeSlots);
  }
  // otherwise the strike's noise, measured per key, layer, mic and band
  for (int bd = 0; si < 0 && bd < pd::kNoiseBands; ++bd) {
    if (synth.bands[bd].norm == 0) continue;
    for (int mic = 0; mic < 2; ++mic) {
      auto lvl = [&](const pd::Instrument& D, int k) {
        const auto& L = D.noiseLevels[k];
        return 0.01f * (L[l0][mic][bd] + (L[l0 + 1][mic][bd] - L[l0][mic][bd]) * lf);
      };
      float db = lvl(D, s.a) + (lvl(D, s.b) - lvl(D, s.a)) * s.w + hg;
      if (second)   // two positions: their powers add (the noise is random), fading as the first's
        db = powerSum(db + micADb, lvl(*second, s.a) + (lvl(*second, s.b) - lvl(*second, s.a)) * s.w + hg + micBDb);
      float drop = D.noiseDrop[s.a][bd] + (D.noiseDrop[s.b][bd] - D.noiseDrop[s.a][bd]) * s.w;
      float second = dbToGain(drop);
      if (db > -110) {
        nzEnv[mic][bd] += dbToGain(db) * synth.bands[bd].norm * (1 - second);
        nzEnv2[mic][bd] += dbToGain(db) * synth.bands[bd].norm * second;
      }
    }
    float dec = D.noiseDecay[s.a][bd] + (D.noiseDecay[s.b][bd] - D.noiseDecay[s.a][bd]) * s.w;
    float dec2 = D.noiseDecay2[s.a][bd] + (D.noiseDecay2[s.b][bd] - D.noiseDecay2[s.a][bd]) * s.w;
    nzMul[bd] = std::pow(10.f, dec * 0.05f / sr);
    nzMul2[bd] = std::pow(10.f, dec2 * 0.05f / sr);
    nzDec2[bd] = dec2;
  }
  if (si < 0) {
    knocking = true;
    nzDamped = false;
  }

  // the body's ring, measured per key, layer, mic and band; handed to the synth's bank
  {
    float pl[pd::kNoiseBands], pr[pd::kNoiseBands], dec[pd::kNoiseBands];
    float bg = ctx.get(synth.body) + gainDb;
    for (int bd = 0; bd < pd::kNoiseBands; ++bd) {
      float pw[2], pw2[2] = {0, 0};
      for (int mic = 0; mic < 2; ++mic) {
        auto lvl = [&](const pd::Instrument& D, int k) {
          const auto& L = D.bodyLevels[k];
          return 0.01f * (L[l0][mic][bd] + (L[l0 + 1][mic][bd] - L[l0][mic][bd]) * lf);
        };
        float db = lvl(D, s.a) + (lvl(D, s.b) - lvl(D, s.a)) * s.w + bg;
        pw[mic] = db > -120 ? std::pow(10.f, db * 0.1f) : 0.f;
        if (second) {
          float db2 = lvl(*second, s.a) + (lvl(*second, s.b) - lvl(*second, s.a)) * s.w + bg + micBDb;
          pw2[mic] = db2 > -120 ? std::pow(10.f, db2 * 0.1f) : 0.f;
          pw[mic] *= micA * micA;
        }
      }
      pl[bd] = pw[0];
      pr[bd] = pw[1];
      dec[bd] = D.bodyDecay[s.a][bd] + (D.bodyDecay[s.b][bd] - D.bodyDecay[s.a][bd]) * s.w;
      if (second) {   // two positions: the powers add, and the ring fades between the two by what each brings
        float d2 = second->bodyDecay[s.a][bd] + (second->bodyDecay[s.b][bd] - second->bodyDecay[s.a][bd]) * s.w;
        float one = pw[0] + pw[1], two = pw2[0] + pw2[1];
        if (one + two > 0) dec[bd] += (d2 - dec[bd]) * two / (one + two);
        pl[bd] += pw2[0];
        pr[bd] += pw2[1];
      }
    }
    if (vGain != 1.f)   // the body's ring is the synth's: it takes the note's level here
      for (int bd = 0; bd < pd::kNoiseBands; ++bd) { pl[bd] *= vGain * vGain; pr[bd] *= vGain * vGain; }
    synth.addBody(note, pl, pr, dec);
  }
}

// ---------------------------------------------------------------- the partial arpeggiator

namespace {
// Whether harmonic n's pitch class (relative to the note) is in the scale: within ±35 cents of one
// of its degrees. The 7th harmonic (31 cents flat of the minor seventh) counts; the 11th and 13th,
// halfway between semitones, don't.
bool inScale(int n, int scale) {
  if (scale == 3) return true;               // all harmonics
  if (scale == 4) return (n & 1) == 1;        // odd harmonics
  float c = 1200.f * std::log2(static_cast<float>(n));
  float semi = std::round(c / 100.f);
  if (std::fabs(c - 100.f * semi) > 35.f) return false;
  int pc = static_cast<int>(semi) % 12;
  static constexpr unsigned kSets[3] = {
      (1u << 0) | (1u << 2) | (1u << 4) | (1u << 7) | (1u << 9),    // major pentatonic
      (1u << 0) | (1u << 3) | (1u << 5) | (1u << 7) | (1u << 10),   // minor pentatonic
      (1u << 0) | (1u << 4) | (1u << 7)};                           // major triad
  return (kSets[scale] >> pc) & 1u;
}
}  // namespace

namespace {
int oddPart(int n) {
  while (n > 0 && (n & 1) == 0) n >>= 1;
  return n;
}
}  // namespace

// What the pattern walks through, ascending: the partials in the scale, between Lowest and
// Highest, that this voice is playing (a key's top partials can be missing or above Nyquist).
// Grouped by octaves, a step is a pitch class instead (named by its odd harmonic: 1 for the
// note's own, 3 for its fifth, 5 for its third…), in scale order, and features every partial of
// it in range: E is 5, 10 and 20 together.
void PianoVoice::arpSequence(int scale, int lo, int hi, bool octaves) {
  bool has[kMaxPartials + 1] = {};
  for (int i = 0; i < count; ++i) has[pnum[i]] = true;
  seqN = 0;
  for (int n = 0; n <= kMaxPartials; ++n) inSeq[n] = false;
  for (int n = std::max(lo, 1); n <= std::min(hi, kMaxPartials); ++n) {
    if (!has[n] || !inScale(n, scale)) continue;
    inSeq[n] = true;
    if (!octaves) {
      seq[seqN++] = n;
      continue;
    }
    int o = oddPart(n);
    bool seen = false;
    for (int i = 0; i < seqN; ++i) seen = seen || seq[i] == o;
    if (!seen) seq[seqN++] = o;
  }
  if (octaves) {   // scale order: by the pitch class's cents above the note
    auto pc = [](int o) { float c = 1200.f * std::log2(static_cast<float>(o)); return c - 1200.f * std::floor(c / 1200.f); };
    for (int i = 1; i < seqN; ++i)
      for (int j = i; j > 0 && pc(seq[j]) < pc(seq[j - 1]); --j) std::swap(seq[j], seq[j - 1]);
  }
}

// One control block: advance the pattern and set pnGain, every partial's gain at the block's end.
// Step k starts at k (in steps since the strike) and its partial swells and falls back as
// sin²(π x / W) over W = 1 + Overlap steps, so at 100 % one partial is rising while the last one
// falls (and the two sum to a steady level), at 0 % each has the step to itself, at 200 % three
// sound at once. A featured partial goes from Rest to Boost (dB, against its natural level); the
// sequence's other partials sit at Rest; partials outside the sequence are left alone.
void PianoVoice::arpBlock(VoiceContext& ctx, int frames, int pattern) {
  for (float& g : pnGain) g = 1;
  if (pattern == 0) return;
  int scale = ctx.choice(synth.arpScale);
  int lo = static_cast<int>(ctx.get(synth.arpLow) + 0.5f), hi = static_cast<int>(ctx.get(synth.arpHigh) + 0.5f);
  bool octaves = ctx.choice(synth.arpGroup) == 1;
  int key = (((scale * 128 + lo) * 128 + hi) * 8 + pattern) * 2 + (octaves ? 1 : 0);
  if (key != seqKey) {
    seqKey = key;
    arpSequence(scale, lo, hi, octaves);
  }
  float rate;   // steps per second
  if (ctx.on(synth.arpSync)) {
    static constexpr float kBeats[7] = {2.f, 1.f, 0.5f, 1.f / 3.f, 0.25f, 1.f / 6.f, 0.125f};
    float bpm = static_cast<float>(ctx.transport().bpm);
    rate = std::max(bpm, 1.f) / 60.f / kBeats[std::clamp(ctx.choice(synth.arpDivision), 0, 6)];
  } else {
    rate = ctx.get(synth.arpRate);
  }
  arpPh += static_cast<double>(frames) * rate / sr;
  float ph = static_cast<float>(arpPh);
  int now = static_cast<int>(std::floor(ph));
  while (arpNext <= now) {   // choose each new step's partial as it begins
    int k = arpNext++, n = seqN, pick = 0;
    if (n > 0) {
      int idx = 0;
      if (pattern == 1) {
        idx = k % n;
      } else if (pattern == 2) {
        idx = n - 1 - k % n;
      } else if (pattern == 3) {
        int per = std::max(2 * n - 2, 1);
        int i = k % per;
        idx = i < n ? i : per - i;
      } else {   // random, never the same partial twice running
        arpRng = arpRng * 1664525u + 1013904223u;
        idx = static_cast<int>((arpRng >> 8) % static_cast<unsigned>(n));
        if (n > 1 && seq[idx] == arpHist[(k - 1) & 3] && k > 0) idx = (idx + 1) % n;
      }
      pick = seq[std::min(idx, n - 1)];
    }
    arpHist[k & 3] = static_cast<unsigned char>(pick);
  }
  float W = 1.f + std::clamp(ctx.get(synth.arpOverlap), 0.f, 200.f) * 0.01f;
  float boost = ctx.get(synth.arpBoost), rest = ctx.get(synth.arpOthers);
  float width = std::clamp(ctx.get(synth.arpWidth), 0.f, 1.f);   // octaves either side
  // e: how far each partial is into its swell (0…1). A step features its partial, or (Octaves)
  // every partial of its pitch class in the pattern; Width spreads each featured partial to its
  // neighbours within ±Width octaves, falling as cos² of the distance.
  float e[kMaxPartials + 1] = {};
  for (int k = std::max(0, static_cast<int>(std::floor(ph - W)) + 1); k <= now; ++k) {
    int p = arpHist[k & 3];
    if (p == 0) continue;
    float sw = std::sin(3.14159265f * (ph - static_cast<float>(k)) / W);
    sw *= sw;
    for (int c = 1; c <= kMaxPartials; ++c) {
      if (octaves ? !(inSeq[c] && oddPart(c) == oddPart(p)) : c != p) continue;
      e[c] = std::max(e[c], sw);
      if (width <= 0) continue;
      float lo2 = static_cast<float>(c) * std::exp2(-width), hi2 = static_cast<float>(c) * std::exp2(width);
      for (int q = std::max(1, static_cast<int>(std::ceil(lo2))); q <= std::min(kMaxPartials, static_cast<int>(hi2)); ++q) {
        if (q == c) continue;
        float w = std::cos(1.5707963f * std::log2(static_cast<float>(q) / static_cast<float>(c)) / width);
        e[q] = std::max(e[q], sw * w * w);
      }
    }
  }
  // The pattern's partials go from Rest to Boost; a neighbour Width reaches outside the pattern
  // goes from its own level to Boost; the rest are left alone.
  for (int n = 1; n <= kMaxPartials; ++n) {
    if (inSeq[n])
      pnGain[n] = dbToGain(rest + (boost - rest) * e[n]);
    else if (e[n] > 0)
      pnGain[n] = dbToGain(boost * e[n]);
  }
}

void PianoVoice::release() {
  // the body's ring is damped by the synth, which follows keys and pedal in processEvents; damping
  // it here too could undo that (a release that comes before the strike knows no damper rate yet)
  damped = true;
}

void PianoVoice::updatePoles(float pitchHz, float sustainScale, float unisonScale, float dampMul, float gamma) {
  const pd::Instrument& D = *vd;
  float nyq = 0.47f * sr;
  // the residual ring after the damper's fall: a total rate, so each component gets what its own
  // decay lacks of it (none where it already fades faster)
  float ring = D.damperRing[std::clamp(str - 21, 0, 87)];
  for (int i = 0; i < count; ++i) {
    bool pp = prepared && !freeStr[i];
    float f = (pp ? pitchHz * ratio[i] * prepRatio[pnum[i]] : pitchHz * ratio[i]) + centre[i] +
              (offset[i] - centre[i]) * unisonScale;
    float own = overtoneDecayDb(decay[i], ratio[i], gamma) / sustainScale - extra[i];
    float added = dStage == 1 ? damp[i] : dStage == 2 ? std::max(ring + own, 0.f) : 0.f;
    float db = own - added * dampMul - touchDb[pnum[i]] - (pp ? prepDb[pnum[i]] : 0.f);
    float rad = f < nyq ? std::pow(10.f, db * 0.05f / sr) : 0.f;
    float w = kTwoPi * f / sr;
    pr[i] = rad * std::cos(w);
    pi[i] = rad * std::sin(w);
  }
}

// Touch Point, once per control block: the finger's damping per partial number, worked out again
// when Press, Point or Width has moved. True when it changed (the poles then follow). A partial's
// components (its modes, their onset twins, the soft pedal's copies) all take the same extra
// decay, so the partial keeps its shape and simply fades faster. Not scaled by Sustain: it is the
// finger's, not the string's.
bool PianoVoice::touchBlock(VoiceContext& ctx) {
  float press = ctx.get(synth.touchPress);
  if (press <= 0 && lastTouchPress <= 0) return false;   // no finger, now or last block
  float y = std::clamp(ctx.get(synth.touchPoint) * 0.01f, 0.02f, 0.5f);
  float w = std::clamp(ctx.get(synth.touchWidth) * 0.01f, 0.f, 0.3f);
  bool snap = ctx.on(synth.touchSnap);
  if (press == lastTouchPress && y == lastTouchPoint && w == lastTouchWidth && snap == lastTouchSnap) return false;
  lastTouchPress = press; lastTouchPoint = y; lastTouchWidth = w; lastTouchSnap = snap;
  // Snap: the nearest point that divides the string into whole parts (1/2, 1/3, 1/4…), where
  // a light finger leaves a harmonic
  if (snap) y = 1.f / std::clamp(std::round(1.f / y), 2.f, 50.f);
  for (int n = 1; n <= kMaxPartials; ++n) touchDb[n] = press > 0 ? press * touchShare(n, y, w) : 0.f;
  return true;
}

// Listening Point, once per control block: where along the string the sound is taken, as a
// pickup would take it. At the fraction y the string's partial n moves by sin(nπy), signed (it
// turns over past each of its nodes), and a pickup w of the string wide averages that to
// sin(nπy)·sinc(nw). Depth blends this with the piano's own sound, which is the bridge's: every
// partial at 1. The blend is scaled so the note's energy over its first half second stays what it
// was (by no more than 12 dB): the point changes colour, not level. It scales what each component
// sends to the mics (the Partial Arp's path), never the vibration, so it can move while notes
// ring and nothing is lost. False at Depth 0.
bool PianoVoice::listenBlock(VoiceContext& ctx) {
  float d = std::clamp(ctx.get(synth.listenDepth) * 0.01f, 0.f, 1.f);
  if (d <= 0) {
    lastListenDepth = 0;
    return false;
  }
  float y = std::clamp(ctx.get(synth.listenPoint) * 0.01f, 0.02f, 0.5f);
  float w = std::clamp(ctx.get(synth.listenWidth) * 0.01f, 0.f, 0.2f);
  if (d == lastListenDepth && y == lastListenPoint && w == lastListenWidth && !listenStruck) return true;
  lastListenDepth = d; lastListenPoint = y; lastListenWidth = w; listenStruck = false;
  double p0 = 0, p1 = 0;
  // sin(nθ) = 2 cos θ · sin((n−1)θ) − sin((n−2)θ), for the point and for the width: two cosines
  // and two sines a block while the point moves, not two sines a partial
  const float ty = 0.5f * kTwoPi * y, tw = 0.5f * kTwoPi * w;
  const float cy = 2 * std::cos(ty), cw = 2 * std::cos(tw);
  float sy0 = 0, sy1 = std::sin(ty), sw0 = 0, sw1 = std::sin(tw);
  for (int n = 1; n <= kMaxPartials; ++n) {
    float a = tw * n;
    float g = (1 - d) + d * sy1 * (a > 1e-4f ? sw1 / a : 1.f);
    float ny = cy * sy1 - sy0, nw = cw * sw1 - sw0;
    sy0 = sy1; sy1 = ny; sw0 = sw1; sw1 = nw;
    listenGain[n] = g;
    p0 += listenPow[n];
    p1 += static_cast<double>(listenPow[n]) * g * g;
  }
  float comp = p0 > 0 && p1 > 0 ? static_cast<float>(std::min(std::sqrt(p0 / p1), 4.0)) : 1.f;
  for (int n = 1; n <= kMaxPartials; ++n) listenGain[n] *= comp;
  return true;
}

void PianoVoice::bind(int at, int units) {
  ComponentPool& P = *synth.pool;
  unitAt = at;
  capacity = units * ComponentPool::kUnit;
  const int o = at * ComponentPool::kUnit;
  re = P.re + o; im = P.im + o; pr = P.pr + o; pi = P.pi + o; wl = P.wl + o; wrr = P.wrr + o; wri = P.wri + o;
  ratio = P.ratio + o; offset = P.offset + o; centre = P.centre + o; decay = P.decay + o; extra = P.extra + o;
  damp = P.damp + o; gPrev = P.gPrev + o; mid = P.mid + o; pnum = P.pnum + o; freeStr = P.freeStr + o;
}

void PianoVoice::giveBack() {
  if (capacity > 0) synth.pool->give(unitAt, capacity / ComponentPool::kUnit);
  capacity = 0;
}

bool PianoVoice::room(int more) {
  const int need = count + more;
  if (need <= capacity) return true;
  if (need > kCapacity) return false;
  ComponentPool& P = *synth.pool;
  int units = std::max(capacity / ComponentPool::kUnit, 1);
  while (units * ComponentPool::kUnit < need) units *= 2;
  int at = P.take(this, units);
  while (at < 0) {   // full: voices the kit ended while they still sounded keep theirs for a strike to come; the oldest goes
    PianoVoice* idle = nullptr;
    for (PianoVoice* v : P.owner)
      if (v && v != this && v->lastRender + ComponentPool::kIdle < P.clock && (!idle || v->lastRender < idle->lastRender)) idle = v;
    if (!idle) return false;
    idle->count = 0;
    idle->giveBack();
    at = P.take(this, units);
  }
  const float *re0 = re, *im0 = im, *pr0 = pr, *pi0 = pi, *wl0 = wl, *wrr0 = wrr, *wri0 = wri, *ratio0 = ratio, *offset0 = offset,
              *centre0 = centre, *decay0 = decay, *extra0 = extra, *damp0 = damp, *gPrev0 = gPrev;
  const short* mid0 = mid;
  const unsigned char* pnum0 = pnum;
  const bool* freeStr0 = freeStr;
  const int had = capacity, hadAt = unitAt;
  bind(at, units);
  if (count > 0) {
    std::copy_n(re0, count, re); std::copy_n(im0, count, im); std::copy_n(pr0, count, pr); std::copy_n(pi0, count, pi);
    std::copy_n(wl0, count, wl); std::copy_n(wrr0, count, wrr); std::copy_n(wri0, count, wri);
    std::copy_n(ratio0, count, ratio); std::copy_n(offset0, count, offset); std::copy_n(centre0, count, centre);
    std::copy_n(decay0, count, decay); std::copy_n(extra0, count, extra); std::copy_n(damp0, count, damp);
    std::copy_n(gPrev0, count, gPrev); std::copy_n(mid0, count, mid); std::copy_n(pnum0, count, pnum);
    std::copy_n(freeStr0, count, freeStr);
  }
  std::fill(gPrev + count, gPrev + capacity, 1.f);   // (the padding's gains: always finite)
  if (had > 0) P.give(hadAt, had / ComponentPool::kUnit);
  return true;
}

void PianoVoice::cull() {
  // Finished: the whole voice is below kVoiceEndDb (each component's gains to the two mics are
  // normalised around 1, so |z|² summed is close to the output power)
  float total = 0;
  for (int k = 0; k < count; ++k) total += re[k] * re[k] + im[k] * im[k];
  const float endDb = dStage == 2 ? kRingEndDb : kVoiceEndDb;
  if (count > 0 && total < dbToGain(endDb) * dbToGain(endDb)) {
    for (int k = 0; k < count; ++k) {
      re[k] = im[k] = pr[k] = pi[k] = wl[k] = wrr[k] = wri[k] = 0;
      gPrev[k] = 1;
    }
    count = 0;
    return;
  }
  const float thr = dbToGain(synth.floorDb) * dbToGain(synth.floorDb);
  int i = 0;
  while (i < count) {
    if (re[i] * re[i] + im[i] * im[i] < thr) {
      int j = --count;
      re[i] = re[j]; im[i] = im[j]; pr[i] = pr[j]; pi[i] = pi[j];
      wl[i] = wl[j]; wrr[i] = wrr[j]; wri[i] = wri[j];
      ratio[i] = ratio[j]; offset[i] = offset[j]; centre[i] = centre[j]; decay[i] = decay[j]; damp[i] = damp[j]; extra[i] = extra[j];
      pnum[i] = pnum[j]; gPrev[i] = gPrev[j]; mid[i] = mid[j]; freeStr[i] = freeStr[j];
      re[j] = im[j] = pr[j] = pi[j] = wl[j] = wrr[j] = wri[j] = 0;
      gPrev[j] = 1;
    } else {
      ++i;
    }
  }
}

void PianoVoice::render(VoiceContext& ctx, Buffer& out) {
  const pd::Instrument& D = *vd;
  lastRender = synth.pool->clock;
  if (arpVoice && !damped && note >= 0) synth.arpUp[note & 127] = true;   // holds its damper up
  struckFrom = -1;
  if (pending) {
    pending = false;
    struckFrom = count;
    strike(ctx, pendingVel);
  }
  float pitch = static_cast<float>(ctx.pitchHz());
  float sus = ctx.get(synth.sustain) * 0.01f;
  float uni = ctx.get(synth.unison) * 0.01f;
  {   // the key map's unison (Key maps): followed while the note rings, like the setting itself
    float u = synth.maps.unison[mapIndex(note)];
    if (u != 1.f) uni *= std::max(0.f, 1.f + (u - 1.f) * ctx.get(synth.keysDepth) * 0.01f);
  }
  float dmp = ctx.get(synth.damper) * 0.01f;
  {   // the key maps' sustain and damper time (Key maps): followed while the note rings
    int m = mapIndex(note);
    float s = synth.maps.sustain[m], d = synth.maps.damper[m];
    if (s != 1.f || d != 1.f) {
      float depth = ctx.get(synth.keysDepth) * 0.01f;
      sus *= mapPower(s, depth);
      dmp *= mapPower(d, depth);
    }
  }
  float gam = ctx.get(synth.overtoneDecay) * 0.01f;
  bool touched = touchBlock(ctx);
  if (lastTouchPress > 0) {   // Dry: half the finger's damping (a wide finger's share) at 100 %
    float dry = ctx.get(synth.touchDry) * 0.01f;
    if (dry > 0) synth.touchBody(note, 0.5f * lastTouchPress * dry);
  }
  // The dampers (docs/MODEL.md, Dampers): after key-up the strings ring on until the damper lands,
  // fall at its rate to the residual's depth, then ring on at the residual's rate. A half
  // pedal holds the damper partly off: every added rate × (1 − depth)², and the stages move on
  // only as fast as the strings actually fall.
  float dampMul = 0;
  if (damped) {
    float p = static_cast<float>(ctx.pedal());
    float h = (1 - p) * (1 - p);
    dampMul = h / dmp;
    int k = std::clamp(str - 21, 0, 87);
    float dt = static_cast<float>(out.frames) / sr;
    relS += dt;
    if (dStage == 0 && relS * 1000.f >= dampDelayMs) dStage = 1;
    else if (dStage == 1) {
      fallDb += dampRate * dampMul * dt;
      if (fallDb >= D.damperDepth[k]) dStage = 2;
    }
  }
  if (dStage == 0) dampMul = 0;
  if (pitch != lastPitch || sus != lastSustain || uni != lastUnison || dmp != lastDamper || damped != lastDamped ||
      gam != lastGamma || touched || dStage != lastStage || dampMul != lastDampMul) {
    updatePoles(pitch, sus, uni, dampMul, gam);
    lastPitch = pitch; lastSustain = sus; lastUnison = uni; lastDamper = dmp; lastDamped = damped; lastGamma = gam;
    lastStage = dStage; lastDampMul = dampMul;
  }

  const int frames = out.frames;
  const int padded = (count + kLanes - 1) & ~(kLanes - 1);
  int arpPattern = ctx.choice(synth.arpPattern);
  bool listening = listenBlock(ctx);
  if (arpPattern > 0 || listening || gainsLive) {
    arpBlock(ctx, frames, arpPattern);
    if (listening) {
      for (int n = 1; n <= kMaxPartials; ++n) pnGain[n] *= listenGain[n];
      // a strike's new components start at their gains (they were added at last block's, or at 1)
      if (struckFrom >= 0)
        for (int i = struckFrom; i < count; ++i) gPrev[i] = pnGain[pnum[i]];
    }
    gainsLive = arpPattern > 0 || listening;   // off: this block ramps every gain back to 1, then the plain path
    const float inv = 1.f / static_cast<float>(std::max(frames, 1));
    for (int c = 0; c < padded; c += kLanes) {
      alignas(16) float g0[kLanes], dg0[kLanes];
      for (int k = 0; k < kLanes; ++k) {
        float to = c + k < count ? pnGain[pnum[c + k]] : 1.f;
        g0[k] = gPrev[c + k];
        dg0[k] = (to - g0[k]) * inv;
        gPrev[c + k] = to;
      }
      // two groups of four lanes (Simd.h): the same operations, in the same order, as one lane at a time
      F4 r0 = load(re + c), r1 = load(re + c + 4), m0 = load(im + c), m1 = load(im + c + 4);
      const F4 a0 = load(pr + c), a1 = load(pr + c + 4), b0 = load(pi + c), b1 = load(pi + c + 4);
      const F4 gl0 = load(wl + c), gl1 = load(wl + c + 4), gr0 = load(wrr + c), gr1 = load(wrr + c + 4);
      const F4 gi0 = load(wri + c), gi1 = load(wri + c + 4);
      F4 g_0 = load(g0), g_1 = load(g0 + 4);
      const F4 dg_0 = load(dg0), dg_1 = load(dg0 + 4);
      auto step = [&] {
        F4 nr0 = r0 * a0 - m0 * b0, nr1 = r1 * a1 - m1 * b1;
        F4 ni0 = r0 * b0 + m0 * a0, ni1 = r1 * b1 + m1 * a1;
        r0 = nr0; r1 = nr1; m0 = ni0; m1 = ni1;
        g_0 = g_0 + dg_0; g_1 = g_1 + dg_1;
        return half8(nr0 * gl0 * g_0, nr1 * gl1 * g_1, (nr0 * gr0 + ni0 * gi0) * g_0, (nr1 * gr1 + ni1 * gi1) * g_1);
      };
      addTo(out, frames, step);
      store(re + c, r0); store(re + c + 4, r1); store(im + c, m0); store(im + c + 4, m1);
    }
  } else
  for (int c = 0; c < padded; c += kLanes) {
    // two groups of four lanes (Simd.h): the same operations, in the same order, as one lane at a time
    F4 r0 = load(re + c), r1 = load(re + c + 4), m0 = load(im + c), m1 = load(im + c + 4);
    const F4 a0 = load(pr + c), a1 = load(pr + c + 4), b0 = load(pi + c), b1 = load(pi + c + 4);
    const F4 gl0 = load(wl + c), gl1 = load(wl + c + 4), gr0 = load(wrr + c), gr1 = load(wrr + c + 4);
    const F4 gi0 = load(wri + c), gi1 = load(wri + c + 4);
    auto step = [&] {
      F4 nr0 = r0 * a0 - m0 * b0, nr1 = r1 * a1 - m1 * b1;
      F4 ni0 = r0 * b0 + m0 * a0, ni1 = r1 * b1 + m1 * a1;
      r0 = nr0; r1 = nr1; m0 = ni0; m1 = ni1;
      return half8(nr0 * gl0, nr1 * gl1, nr0 * gr0 + ni0 * gi0, nr1 * gr1 + ni1 * gi1);
    };
    addTo(out, frames, step);
    store(re + c, r0); store(re + c + 4, r1); store(im + c, m0); store(im + c + 4, m1);
  }
  cull();
  if (count == 0) giveBack();
  while (capacity > ComponentPool::kUnit && count <= capacity / 2) {   // the strike's passing parts are gone: half the block goes back, in place
    capacity /= 2;
    synth.pool->give(unitAt + capacity / ComponentPool::kUnit, capacity / ComponentPool::kUnit);
  }
  synth.compsNow += count;
  if (count > 0 && note >= 0 && note < 128) {
    synth.sounding[note] = true;
  }

  // the damper's rate as the strike set it where it blends by the strike (the Kawai), else the key's
  float dampNow = vd->damperFallLoud ? (str > synth.topDamper ? 0.f : dampRate) : damperRate(*vd, str, synth.topDamper);
  if (striking) renderStrikes(out, frames, dampNow / std::max(dmp, 0.25f) * dmp * dampMul);

  if (knocking) {
    if (dStage >= 1 && dampMul > 0 && !nzDamped) {   // the damper has landed: the knock's slower part stops with the strings
      nzDamped = true;
      float rate = dampNow / std::max(dmp, 0.25f) * dmp * dampMul;
      for (int bd = 0; bd < pd::kNoiseBands; ++bd) nzMul2[bd] = std::pow(10.f, (nzDec2[bd] - rate) * 0.05f / sr);
    }
    dsp::Rng& rnd = ctx.rng();
    // bands that have faded below −100 dB are skipped (and their filters cleared)
    bool live[pd::kNoiseBands];
    for (int bd = 0; bd < pd::kNoiseBands; ++bd) {
      float g = std::max(nzEnv[0][bd] + nzEnv2[0][bd], nzEnv[1][bd] + nzEnv2[1][bd]) /
                std::max(synth.bands[bd].norm, 1e-9f);
      live[bd] = g > 1e-5f;
      if (!live[bd] && g > 0) {
        nzEnv[0][bd] = nzEnv[1][bd] = nzEnv2[0][bd] = nzEnv2[1][bd] = 0;
        for (float& v : nzS[0][bd]) v = 0;
        for (float& v : nzS[1][bd]) v = 0;
      }
    }
    for (int i = 0; i < frames; ++i) {
      float xl = rnd.bipolar(), xr = rnd.bipolar(), l = 0, r = 0;
      float rise = 1 - nzRise;
      nzRise *= nzRiseMul;
      for (int bd = 0; bd < pd::kNoiseBands; ++bd) {
        if (!live[bd]) continue;
        const auto& band = synth.bands[bd];
        l += Piano::bandStep(band, xl, nzS[0][bd]) * (nzEnv[0][bd] + nzEnv2[0][bd]);
        r += Piano::bandStep(band, xr, nzS[1][bd]) * (nzEnv[1][bd] + nzEnv2[1][bd]);
        nzEnv[0][bd] *= nzMul[bd];
        nzEnv[1][bd] *= nzMul[bd];
        nzEnv2[0][bd] *= nzMul2[bd];
        nzEnv2[1][bd] *= nzMul2[bd];
      }
      out.add(i, l * rise, r * rise);
    }
    float peak = 0;
    for (int bd = 0; bd < pd::kNoiseBands; ++bd)
      peak = std::max(peak, std::max(nzEnv[0][bd] + nzEnv2[0][bd], nzEnv[1][bd] + nzEnv2[1][bd]));
    if (peak <= 0) {
      knocking = false;
      for (int bd = 0; bd < pd::kNoiseBands; ++bd) {
        nzEnv[0][bd] = nzEnv[1][bd] = nzEnv2[0][bd] = nzEnv2[1][bd] = 0;
        for (float& v : nzS[0][bd]) v = 0;
        for (float& v : nzS[1][bd]) v = 0;
      }
    }
  }
}

void PianoVoice::renderStrikes(Buffer& out, int frames, float damperDbPerS) {
  bool any = false;
  for (StrikePlay& p : plays) {
    if (!p.on) continue;
    const pd::Instrument& src = *p.src;   // the piano it was struck on
    const float kCross0 = 0.03f * src.strikeRate, kCross1 = 0.05f * src.strikeRate;
    if (dStage >= 1 && damperDbPerS > 0 && !p.damped) {   // the damper has landed: what's left of the strike stops with the strings
      p.damped = true;
      p.envMul = std::pow(10.f, -damperDbPerS * 0.05f / sr);
    }
    const bool packed = src.strikePacked != nullptr;
    const short* dl = packed ? nullptr : src.strikeDataOf(p.index, 0);
    const short* dr = packed ? nullptr : src.strikeDataOf(p.index, 1);
    for (int i = 0; i < frames; ++i) {
      float pos = p.pos;
      p.pos += p.step;
      if (pos < 0) continue;
      int j = static_cast<int>(pos);
      if (j + 1 >= src.strikeLen || p.env < 1e-5f) {
        p.on = false;
        break;
      }
      float fr = pos - static_cast<float>(j);
      float w = std::clamp((pos - kCross0) / (kCross1 - kCross0), 0.f, 1.f);
      float sl, sr1;
      if (packed) {
        float a = src.strikePackedAt(p.index, 0, j), b = src.strikePackedAt(p.index, 1, j);
        sl = a + (src.strikePackedAt(p.index, 0, j + 1) - a) * fr;
        sr1 = b + (src.strikePackedAt(p.index, 1, j + 1) - b) * fr;
      } else {
        sl = dl[j] + (dl[j + 1] - dl[j]) * fr;
        sr1 = dr[j] + (dr[j + 1] - dr[j]) * fr;
      }
      float xl = sl * (p.g1[0] + (p.g2[0] - p.g1[0]) * w) * p.env;
      float xr = sr1 * (p.g1[1] + (p.g2[1] - p.g1[1]) * w) * p.env;
      float l = p.b0 * xl + p.b1 * p.x1[0] - p.a1 * p.y1[0];
      float r = p.b0 * xr + p.b1 * p.x1[1] - p.a1 * p.y1[1];
      p.x1[0] = xl; p.y1[0] = l;
      p.x1[1] = xr; p.y1[1] = r;
      if (p.hard) {
        for (int st = 0; st < 2; ++st) {
          float nl = p.hb0 * l + p.hb1 * p.hx[st][0] - p.ha1 * p.hy[st][0];
          float nr = p.hb0 * r + p.hb1 * p.hx[st][1] - p.ha1 * p.hy[st][1];
          p.hx[st][0] = l; p.hy[st][0] = nl;
          p.hx[st][1] = r; p.hy[st][1] = nr;
          l = nl;
          r = nr;
        }
      }
      if (p.surf) {
        for (int st = 0; st < p.surf; ++st) {
          const float* c = p.sc[st];
          float nl = c[0] * l + p.sz[st][0][0], nr = c[0] * r + p.sz[st][1][0];
          p.sz[st][0][0] = c[1] * l - c[3] * nl + p.sz[st][0][1];
          p.sz[st][1][0] = c[1] * r - c[3] * nr + p.sz[st][1][1];
          p.sz[st][0][1] = c[2] * l - c[4] * nl;
          p.sz[st][1][1] = c[2] * r - c[4] * nr;
          l = nl;
          r = nr;
        }
        l *= p.sg;
        r *= p.sg;
      }
      p.env *= p.envMul;
      out.add(i, l, r);
    }
    any = any || p.on;
  }
  striking = any;
}

SK_SYNTH(Piano)
