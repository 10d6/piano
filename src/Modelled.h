// The modelled microphone positions (docs/MODEL.md, Modelled positions): each an Instrument over the piano's own
// strings, as the Steinway D's recorded ones are, its tables the piano's own moved by a Move. Built once per
// process, in prepare (never on the audio thread). Hand-written.
#pragma once

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>
#ifndef __wasi__
#include <mutex>
#endif

#include "Instruments.h"
#include "ModelledMics.h"

namespace piano_data {

class ModelledPositions {
 public:
  // the position of a piano, or null where it has none modelled
  const Instrument* of(const Instrument* piano, int position) const {
    for (const Made& m : made)
      if (m.piano == piano && m.position == position) return &m.inst;
    return nullptr;
  }
  static const ModelledPositions& shared() {
    static std::unique_ptr<ModelledPositions> all;
#ifndef __wasi__   // (the browser's build has one thread)
    static std::mutex m;
    std::lock_guard<std::mutex> lock(m);
#endif
    if (!all) all.reset(new ModelledPositions());
    return *all;
  }

 private:
  struct Made {
    const Instrument* piano = nullptr;
    int position = 0;
    Instrument inst{};
    std::vector<short> levels, modeLevels, early, noise, body, strikeGain, strikeLevels;
    std::vector<signed char> phases, modePhases;
    std::vector<float> bodyDecay;
  };
  std::vector<Made> made;

  static short add(int a, int b) { return static_cast<short>(std::clamp(a + b, -32000, 32000)); }
  static signed char turned(int a, int b) {   // pi/127 a step: a whole turn is 254
    int v = a + b;
    if (v > 127) v -= 254;
    if (v < -127) v += 254;
    return static_cast<signed char>(v);
  }

  ModelledPositions() {
    struct Item { const Instrument* piano; int position; const Move* move; };
    const Item items[] = {
        {&salamander::instrument, kStageLid, &modelled::salamander_stage}, {&salamander::instrument, kHouse, &modelled::salamander_house},
        {&salamander::instrument, kLip, &modelled::salamander_lip},        {&iowa::instrument, kStageLid, &modelled::iowa_stage},
        {&iowa::instrument, kHouse, &modelled::iowa_house},                {&iowa::instrument, kLip, &modelled::iowa_lip},
        {&kawai::instrument, kStageLid, &modelled::kawai_stage},           {&kawai::instrument, kHouse, &modelled::kawai_house},
        {&kawai::instrument, kLip, &modelled::kawai_lip},                  {&steinway::instrument, kStageLid, &modelled::steinway_stage},
        {&steinway::instrument, kHouse, &modelled::steinway_house},        {&steinway::instrument, kLip, &modelled::steinway_lip}};
    static_assert(modelled::salamander_lip.nPartials == salamander::kPartials && modelled::iowa_lip.nPartials == iowa::kPartials &&
                      modelled::kawai_lip.nPartials == kawai::kPartials && modelled::steinway_lip.nPartials == steinway::kPartials &&
                      modelled::salamander_lip.nStrikes == salamander::kStrikes && modelled::iowa_lip.nStrikes == iowa::kStrikes &&
                      modelled::kawai_lip.nStrikes == kawai::kStrikes && modelled::steinway_lip.nStrikes == steinway::kStrikes,
                  "a piano's tables changed: run tools/model_positions.py");
    made.reserve(sizeof(items) / sizeof(items[0]));   // the Instruments point into their own vectors: never moved after
    for (const Item& it : items) {
      made.emplace_back();
      build(made.back(), *it.piano, it.position, *it.move);
    }
  }

  static void build(Made& m, const Instrument& P, int position, const Move& v) {
    m.piano = &P;
    m.position = position;
    m.inst = P;
    m.inst.levelDb = P.levelDb + v.levelDb;
    const std::size_t per = kLayers * 2;
    auto layered = [&](std::vector<short>& out, const short (*own)[kLayers][2], int i, const short (&g)[2]) {
      for (int l = 0; l < kLayers; ++l)
        for (int c = 0; c < 2; ++c) out.push_back(add(own[i][l][c], g[c]));
    };
    auto turns = [&](std::vector<signed char>& out, const signed char (*own)[kLayers][2], int i, const signed char (&t)[2]) {
      for (int l = 0; l < kLayers; ++l)
        for (int c = 0; c < 2; ++c) out.push_back(turned(own[i][l][c], t[c]));
    };
    // all sized first: growing them step by step left the browser's heap, which never shrinks, full of holes
    const std::size_t np = per * static_cast<std::size_t>(P.nPartials), nk = per * static_cast<std::size_t>(kKeys * kNoiseBands),
                      ns = 2 * per * static_cast<std::size_t>(P.nStrikes);
    m.levels.reserve(np);
    m.phases.reserve(np);
    if (P.partialEarly) m.early.reserve(np);
    m.noise.reserve(nk);
    m.body.reserve(nk);
    m.bodyDecay.reserve(static_cast<std::size_t>(kKeys * kNoiseBands));
    m.strikeGain.reserve(ns);
    m.strikeLevels.reserve(ns);
    m.modeLevels.assign(per * static_cast<std::size_t>(P.nModes), 0);
    m.modePhases.assign(per * static_cast<std::size_t>(P.nModes), 0);
    for (int i = 0; i < P.nPartials; ++i) {
      layered(m.levels, P.levels, i, v.gain[i]);
      turns(m.phases, P.phases, i, v.turn[i]);
      if (P.partialEarly) layered(m.early, P.partialEarly, i, v.gain[i]);
      // a partial's modes move together: they were fitted to add up
      for (int j = P.partials[i].fm; j < P.partials[i].fm + P.partials[i].nm; ++j)
        for (int l = 0; l < kLayers; ++l)
          for (int c = 0; c < 2; ++c) {
            const std::size_t at = per * static_cast<std::size_t>(j) + static_cast<std::size_t>(2 * l + c);
            m.modeLevels[at] = add(P.modeLevels[j][l][c], v.gain[i][c]);
            m.modePhases[at] = turned(P.modePhases[j][l][c], v.turn[i][c]);
          }
    }
    for (int k = 0; k < kKeys; ++k) {
      for (int l = 0; l < kLayers; ++l)
        for (int c = 0; c < 2; ++c)
          for (int b = 0; b < kNoiseBands; ++b) {
            m.noise.push_back(add(P.noiseLevels[k][l][c][b], v.noise[k][c][b]));
            m.body.push_back(add(P.bodyLevels[k][l][c][b], v.body[k][c][b]));
          }
      for (int b = 0; b < kNoiseBands; ++b) m.bodyDecay.push_back(P.bodyDecay[k][b] * 0.001f * static_cast<float>(v.decay[k][b]));
    }
    for (int i = 0; i < P.nStrikes; ++i)
      for (int l = 0; l < kLayers; ++l)
        for (int c = 0; c < 2; ++c)
          for (int w = 0; w < 2; ++w) {
            m.strikeGain.push_back(add(P.strikeGain[i][l][c][w], v.strike[i][c][w]));
            m.strikeLevels.push_back(add(P.strikeLevels[i][l][c][w], v.strike[i][c][w]));
          }
    m.inst.levels = reinterpret_cast<const short (*)[kLayers][2]>(m.levels.data());
    m.inst.phases = reinterpret_cast<const signed char (*)[kLayers][2]>(m.phases.data());
    m.inst.modeLevels = reinterpret_cast<const short (*)[kLayers][2]>(m.modeLevels.data());
    m.inst.modePhases = reinterpret_cast<const signed char (*)[kLayers][2]>(m.modePhases.data());
    if (P.partialEarly) m.inst.partialEarly = reinterpret_cast<const short (*)[kLayers][2]>(m.early.data());
    m.inst.noiseLevels = reinterpret_cast<const short (*)[kLayers][2][kNoiseBands]>(m.noise.data());
    m.inst.bodyLevels = reinterpret_cast<const short (*)[kLayers][2][kNoiseBands]>(m.body.data());
    m.inst.bodyDecay = reinterpret_cast<const float (*)[kNoiseBands]>(m.bodyDecay.data());
    m.inst.strikeGain = reinterpret_cast<const short (*)[kLayers][2][2]>(m.strikeGain.data());
    m.inst.strikeLevels = reinterpret_cast<const short (*)[kLayers][2][2]>(m.strikeLevels.data());
  }
};

}  // namespace piano_data
