// The recorded strikes are packed without loss in their headers (tools/strike_code.py has the format and
// why); this unpacks them into the arrays the engine plays. Hand-written.
#pragma once

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <vector>

#include "Instruments.h"

namespace piano_data {

// `out` is short (16-bit samples, peaks null) or signed char (shares of their block's peak)
template <class T>
void unpackStrike(const unsigned int* code, int strikes, int length, const short* peaks, T* out) {
  constexpr int kOrder = 8, kShift = 12, kBlock = 1440, kPart = 144;
  std::uint64_t bits = 0;
  int have = 0;
  auto fill = [&] {   // at least 32 bits at hand
    if (have < 32) {
      bits |= static_cast<std::uint64_t>(*code++) << have;
      have += 32;
    }
  };
  auto take = [&](int n) {
    fill();
    const unsigned v = static_cast<unsigned>(bits) & ((1u << n) - 1);
    bits >>= n;
    have -= n;
    return v;
  };
  auto residual = [&](int k) {
    unsigned q = 0;
    fill();
    while (static_cast<unsigned>(bits) == 0) {   // a long run of zeros
      q += 32;
      bits >>= 32;
      have -= 32;
      fill();
    }
    const int z = std::countr_zero(static_cast<unsigned>(bits));
    bits >>= z + 1;
    have -= z + 1;
    const unsigned u = ((q + static_cast<unsigned>(z)) << k) | take(k);
    return static_cast<int>(u >> 1) ^ -static_cast<int>(u & 1);
  };
  // the signal predicted from: the samples themselves, or share × peak; kOrder zeros come before it
  std::vector<int> y(static_cast<std::size_t>(length + kOrder), 0);
  std::vector<short> x(static_cast<std::size_t>(length + kOrder), 0);
  for (int c = 0; c < 2 * strikes; ++c) {
    for (int at = 0; at < length; at += kBlock) {
      short co[kOrder];   // the earliest sample's first
      for (int j = kOrder - 1; j >= 0; --j) co[j] = static_cast<short>(take(16));
      const int end = at + kBlock < length ? at + kBlock : length;
      int k = 0;
      for (int i = at; i < end; ++i) {
        if ((i - at) % kPart == 0) k = static_cast<int>(take(5));
        const int r = residual(k);
        if (!peaks) {
          // 32 bits hold the sum (the coder checks), whatever its parts pass through on the way
          const short* h = x.data() + i;
          unsigned sum = 0;
          for (int j = 0; j < kOrder; ++j) sum += static_cast<unsigned>(co[j] * h[j]);
          const int v = r + ((static_cast<int>(sum + (1u << (kShift - 1)))) >> kShift);
          x[static_cast<std::size_t>(i + kOrder)] = static_cast<short>(v);
          out[i] = static_cast<T>(v);
        } else {
          const int* h = y.data() + i;
          std::int64_t sum = 0;
          for (int j = 0; j < kOrder; ++j) sum += static_cast<std::int64_t>(co[j]) * h[j];
          // the rounded quotient, exactly: both numbers are far under 2^53, and no quotient comes nearer
          // a whole number than 1 / den (2^-27)
          const double den = static_cast<double>(peaks[i / kStrikeBlock]) * (1 << kShift);
          int m = static_cast<int>(std::min((std::fabs(static_cast<double>(sum)) + 0.5 * den) / den, 127.0));
          const int v = r + (sum < 0 ? -m : m);
          y[static_cast<std::size_t>(i + kOrder)] = v * peaks[i / kStrikeBlock];
          out[i] = static_cast<T>(v);
        }
      }
    }
    out += length;
    if (peaks) peaks += length / kStrikeBlock;
  }
}

// Every piano's, once per process (static initialisation is thread-safe). In prepare, before anything plays.
inline void unpackStrikes() {
  static const bool done = [] {
#define PIANO_UNPACK(p) unpackStrike(p::strikeCode, p::kStrikes, p::kStrikeLen, nullptr, &p::strikeData[0][0][0])
#define PIANO_UNPACK_POSITION(p) unpackStrike(p::strikeCode, p::kStrikes, p::kStrikeLen, &p::strikePeak[0][0][0], &p::strikePacked[0][0][0])
    PIANO_UNPACK(salamander);
    PIANO_UNPACK(iowa);
    PIANO_UNPACK(kawai);
    PIANO_UNPACK(knight);
    PIANO_UNPACK(steinway);
    PIANO_UNPACK(steinwayd);
    PIANO_UNPACK_POSITION(steinwaydharp);
    PIANO_UNPACK_POSITION(steinwaydstage);
    PIANO_UNPACK_POSITION(steinwaydhouse);
#undef PIANO_UNPACK
#undef PIANO_UNPACK_POSITION
    return true;
  }();
  (void)done;
}

}  // namespace piano_data
