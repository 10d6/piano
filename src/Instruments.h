// The measured pianos the engine can play (the Piano choice, tone.piano). Each one's tables are
// generated into src/<Name>Data.h and src/<Name>Strike.h by tools/make_header.py, the strike
// header ending with its Instrument. Hand-written: a new piano is a line here and a choice in
// Synth.cpp's defineParams (append only: patches store the choice's index).
#pragma once

#include "PianoStrike.h"
#include "IowaStrike.h"
#include "KawaiStrike.h"
#include "KnightStrike.h"
#include "SteinwayStrike.h"
#include "SteinwaydStrike.h"
#include "SteinwaydharpStrike.h"
#include "SteinwaydstageStrike.h"
#include "SteinwaydhouseStrike.h"

namespace piano_data {

constexpr const Instrument* kInstruments[] = {&salamander::instrument, &iowa::instrument, &kawai::instrument,
                                                    &knight::instrument, &steinway::instrument, &steinwayd::instrument};
constexpr int kInstrumentCount = sizeof(kInstruments) / sizeof(kInstruments[0]);
// The microphone positions (Mic Position, mic.position; append only: patches store the index). Each is an
// Instrument of its own over the same strings: it shares the piano's keys, partials and modes and has its own
// levels, phases, strike and body. The Steinway D's were recorded at once (tools/analyze_position.py); the
// other grands' are modelled on them (src/Modelled.h), but for the Harp, where they were recorded; the
// upright has only its own.
enum MicPosition { kAsRecorded, kHarp, kStageLid, kHouse, kLip, kMicPositions };
constexpr const Instrument* kSteinwayDPositions[kMicPositions] = {&steinwayd::instrument, &steinwaydharp::instrument,
                                                                  &steinwaydstage::instrument, &steinwaydhouse::instrument,
                                                                  &steinwayd::instrument};
// the most modes any piano has (Restrike's slots, Piano::modeSlot)
constexpr int maxOf(int a, int b) { return a > b ? a : b; }
constexpr int kMaxModes = maxOf(salamander::kModes, maxOf(iowa::kModes, maxOf(kawai::kModes, maxOf(knight::kModes, maxOf(steinway::kModes, steinwayd::kModes)))));

}  // namespace piano_data
