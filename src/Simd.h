// Four floats at a time, for the partial banks' inner loops (PianoVoice::render, Piano::renderBank) and
// the reverb's feedback network (Reverb.h, Fdn::process) and the body's band noise (Piano::renderBody).
//
// The compilers vectorise those loops only in part (GCC not at all; clang for the browser spends most
// of its time taking lanes apart for the sums), so they are written with these explicitly. Every
// operation is the plain IEEE one the scalar code did, in the same order: no fused multiply-adds, and
// pairSum adds neighbouring lanes exactly as the scalar code's ((o0 + o1) + (o2 + o3)) did; a − b
// is written a + b · (−1) where lanes differ, which IEEE arithmetic makes the same number. So the
// output is bit for bit what it was (check with `cmp` on renders after touching this).
//
// SSE2 (every x86-64; MSVC, GCC, clang), WebAssembly SIMD (the browser build's -msimd128), NEON on
// 64-bit ARM, and plain scalar code anywhere else.
#pragma once

#if defined(PIANO_SIMD_SCALAR)   // (for testing the plain path)
#elif defined(__wasm_simd128__)
#include <wasm_simd128.h>
#define PIANO_SIMD_WASM 1
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define PIANO_SIMD_SSE 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#define PIANO_SIMD_NEON 1
#endif

namespace piano_simd {

#if defined(PIANO_SIMD_WASM)
struct F4 { v128_t v; };
inline F4 load(const float* p) { return {wasm_v128_load(p)}; }
inline void store(float* p, F4 a) { wasm_v128_store(p, a.v); }
inline F4 splat(float x) { return {wasm_f32x4_splat(x)}; }
inline F4 operator+(F4 a, F4 b) { return {wasm_f32x4_add(a.v, b.v)}; }
inline F4 operator-(F4 a, F4 b) { return {wasm_f32x4_sub(a.v, b.v)}; }
inline F4 operator*(F4 a, F4 b) { return {wasm_f32x4_mul(a.v, b.v)}; }
// {a0 + a1, a2 + a3, b0 + b1, b2 + b3}
inline F4 set4(float a, float b, float c, float d) { return {wasm_f32x4_make(a, b, c, d)}; }
// truncated towards zero, as static_cast<int> (the values here are in int's range)
inline void truncInts(F4 a, int* out) { wasm_v128_store(out, wasm_i32x4_trunc_sat_f32x4(a.v)); }
inline F4 fromInts(const int* p) { return {wasm_f32x4_convert_i32x4(wasm_v128_load(p))}; }
// lanes from a where mask's lane is set (all bits), else from b
inline F4 laneMask(bool a, bool b, bool c, bool d) { return {wasm_i32x4_make(-int(a), -int(b), -int(c), -int(d))}; }
inline F4 blend(F4 mask, F4 a, F4 b) { return {wasm_v128_bitselect(a.v, b.v, mask.v)}; }
inline F4 dupEven(F4 a) { return {wasm_i32x4_shuffle(a.v, a.v, 0, 0, 2, 2)}; }   // {a0, a0, a2, a2}
inline F4 dupOdd(F4 a) { return {wasm_i32x4_shuffle(a.v, a.v, 1, 1, 3, 3)}; }    // {a1, a1, a3, a3}
inline F4 dupLow(F4 a) { return {wasm_i32x4_shuffle(a.v, a.v, 0, 1, 0, 1)}; }    // {a0, a1, a0, a1}
inline F4 dupHigh(F4 a) { return {wasm_i32x4_shuffle(a.v, a.v, 2, 3, 2, 3)}; }   // {a2, a3, a2, a3}
inline F4 evens(F4 a, F4 b) { return {wasm_i32x4_shuffle(a.v, b.v, 0, 2, 4, 6)}; }   // {a0, a2, b0, b2}
inline F4 odds(F4 a, F4 b) { return {wasm_i32x4_shuffle(a.v, b.v, 1, 3, 5, 7)}; }    // {a1, a3, b1, b3}
inline F4 pairSum(F4 a, F4 b) { return evens(a, b) + odds(a, b); }
inline float lane0(F4 a) { return wasm_f32x4_extract_lane(a.v, 0); }
inline float lane1(F4 a) { return wasm_f32x4_extract_lane(a.v, 1); }
inline float lane2(F4 a) { return wasm_f32x4_extract_lane(a.v, 2); }
inline float lane3(F4 a) { return wasm_f32x4_extract_lane(a.v, 3); }
#elif defined(PIANO_SIMD_SSE)
struct F4 { __m128 v; };
inline F4 load(const float* p) { return {_mm_loadu_ps(p)}; }
inline void store(float* p, F4 a) { _mm_storeu_ps(p, a.v); }
inline F4 splat(float x) { return {_mm_set1_ps(x)}; }
inline F4 operator+(F4 a, F4 b) { return {_mm_add_ps(a.v, b.v)}; }
inline F4 operator-(F4 a, F4 b) { return {_mm_sub_ps(a.v, b.v)}; }
inline F4 operator*(F4 a, F4 b) { return {_mm_mul_ps(a.v, b.v)}; }
inline F4 set4(float a, float b, float c, float d) { return {_mm_setr_ps(a, b, c, d)}; }
inline void truncInts(F4 a, int* out) { _mm_storeu_si128(reinterpret_cast<__m128i*>(out), _mm_cvttps_epi32(a.v)); }
inline F4 fromInts(const int* p) { return {_mm_cvtepi32_ps(_mm_loadu_si128(reinterpret_cast<const __m128i*>(p)))}; }
inline F4 laneMask(bool a, bool b, bool c, bool d) { return {_mm_castsi128_ps(_mm_setr_epi32(-int(a), -int(b), -int(c), -int(d)))}; }
inline F4 blend(F4 mask, F4 a, F4 b) { return {_mm_or_ps(_mm_and_ps(mask.v, a.v), _mm_andnot_ps(mask.v, b.v))}; }
inline F4 dupEven(F4 a) { return {_mm_shuffle_ps(a.v, a.v, _MM_SHUFFLE(2, 2, 0, 0))}; }
inline F4 dupOdd(F4 a) { return {_mm_shuffle_ps(a.v, a.v, _MM_SHUFFLE(3, 3, 1, 1))}; }
inline F4 dupLow(F4 a) { return {_mm_movelh_ps(a.v, a.v)}; }
inline F4 dupHigh(F4 a) { return {_mm_movehl_ps(a.v, a.v)}; }
inline F4 evens(F4 a, F4 b) { return {_mm_shuffle_ps(a.v, b.v, _MM_SHUFFLE(2, 0, 2, 0))}; }
inline F4 odds(F4 a, F4 b) { return {_mm_shuffle_ps(a.v, b.v, _MM_SHUFFLE(3, 1, 3, 1))}; }
inline F4 pairSum(F4 a, F4 b) { return evens(a, b) + odds(a, b); }
inline float lane0(F4 a) { return _mm_cvtss_f32(a.v); }
inline float lane1(F4 a) { return _mm_cvtss_f32(_mm_shuffle_ps(a.v, a.v, _MM_SHUFFLE(1, 1, 1, 1))); }
inline float lane2(F4 a) { return _mm_cvtss_f32(_mm_movehl_ps(a.v, a.v)); }
inline float lane3(F4 a) { return _mm_cvtss_f32(_mm_shuffle_ps(a.v, a.v, _MM_SHUFFLE(3, 3, 3, 3))); }
#elif defined(PIANO_SIMD_NEON)
struct F4 { float32x4_t v; };
inline F4 load(const float* p) { return {vld1q_f32(p)}; }
inline void store(float* p, F4 a) { vst1q_f32(p, a.v); }
inline F4 splat(float x) { return {vdupq_n_f32(x)}; }
inline F4 operator+(F4 a, F4 b) { return {vaddq_f32(a.v, b.v)}; }
inline F4 operator-(F4 a, F4 b) { return {vsubq_f32(a.v, b.v)}; }
inline F4 operator*(F4 a, F4 b) { return {vmulq_f32(a.v, b.v)}; }
inline F4 set4(float a, float b, float c, float d) { const float t[4] = {a, b, c, d}; return {vld1q_f32(t)}; }
inline void truncInts(F4 a, int* out) { vst1q_s32(out, vcvtq_s32_f32(a.v)); }
inline F4 fromInts(const int* p) { return {vcvtq_f32_s32(vld1q_s32(p))}; }
inline F4 laneMask(bool a, bool b, bool c, bool d) {
  const int32_t t[4] = {-int32_t(a), -int32_t(b), -int32_t(c), -int32_t(d)};
  return {vreinterpretq_f32_s32(vld1q_s32(t))};
}
inline F4 blend(F4 mask, F4 a, F4 b) { return {vbslq_f32(vreinterpretq_u32_f32(mask.v), a.v, b.v)}; }
inline F4 dupEven(F4 a) { return {vtrn1q_f32(a.v, a.v)}; }
inline F4 dupOdd(F4 a) { return {vtrn2q_f32(a.v, a.v)}; }
inline F4 dupLow(F4 a) { return {vcombine_f32(vget_low_f32(a.v), vget_low_f32(a.v))}; }
inline F4 dupHigh(F4 a) { return {vcombine_f32(vget_high_f32(a.v), vget_high_f32(a.v))}; }
inline F4 evens(F4 a, F4 b) { return {vuzp1q_f32(a.v, b.v)}; }
inline F4 odds(F4 a, F4 b) { return {vuzp2q_f32(a.v, b.v)}; }
inline F4 pairSum(F4 a, F4 b) { return {vpaddq_f32(a.v, b.v)}; }
inline float lane0(F4 a) { return vgetq_lane_f32(a.v, 0); }
inline float lane1(F4 a) { return vgetq_lane_f32(a.v, 1); }
inline float lane2(F4 a) { return vgetq_lane_f32(a.v, 2); }
inline float lane3(F4 a) { return vgetq_lane_f32(a.v, 3); }
#else
struct F4 { float v[4]; };
inline F4 load(const float* p) { return {{p[0], p[1], p[2], p[3]}}; }
inline void store(float* p, F4 a) { for (int k = 0; k < 4; ++k) p[k] = a.v[k]; }
inline F4 splat(float x) { return {{x, x, x, x}}; }
inline F4 operator+(F4 a, F4 b) { for (int k = 0; k < 4; ++k) a.v[k] = a.v[k] + b.v[k]; return a; }
inline F4 operator-(F4 a, F4 b) { for (int k = 0; k < 4; ++k) a.v[k] = a.v[k] - b.v[k]; return a; }
inline F4 operator*(F4 a, F4 b) { for (int k = 0; k < 4; ++k) a.v[k] = a.v[k] * b.v[k]; return a; }
inline F4 set4(float a, float b, float c, float d) { return {{a, b, c, d}}; }
inline void truncInts(F4 a, int* out) { for (int k = 0; k < 4; ++k) out[k] = static_cast<int>(a.v[k]); }
inline F4 fromInts(const int* p) { return {{static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2]), static_cast<float>(p[3])}}; }
inline F4 laneMask(bool a, bool b, bool c, bool d) { return {{a ? 1.f : 0.f, b ? 1.f : 0.f, c ? 1.f : 0.f, d ? 1.f : 0.f}}; }
inline F4 blend(F4 mask, F4 a, F4 b) { for (int k = 0; k < 4; ++k) a.v[k] = mask.v[k] != 0 ? a.v[k] : b.v[k]; return a; }
inline F4 dupEven(F4 a) { return {{a.v[0], a.v[0], a.v[2], a.v[2]}}; }
inline F4 dupOdd(F4 a) { return {{a.v[1], a.v[1], a.v[3], a.v[3]}}; }
inline F4 dupLow(F4 a) { return {{a.v[0], a.v[1], a.v[0], a.v[1]}}; }
inline F4 dupHigh(F4 a) { return {{a.v[2], a.v[3], a.v[2], a.v[3]}}; }
inline F4 evens(F4 a, F4 b) { return {{a.v[0], a.v[2], b.v[0], b.v[2]}}; }
inline F4 odds(F4 a, F4 b) { return {{a.v[1], a.v[3], b.v[1], b.v[3]}}; }
inline F4 pairSum(F4 a, F4 b) { return {{a.v[0] + a.v[1], a.v[2] + a.v[3], b.v[0] + b.v[1], b.v[2] + b.v[3]}}; }
inline float lane0(F4 a) { return a.v[0]; }
inline float lane1(F4 a) { return a.v[1]; }
inline float lane2(F4 a) { return a.v[2]; }
inline float lane3(F4 a) { return a.v[3]; }
#endif

// The sums of one sample's lanes, half done: for eight components (l0/l1 the left's lanes 0-3 and 4-7,
// r0/r1 the right's) {L01+L23, L45+L67, R01+R23, R45+R67}, where Lab is oa + ob; for four,
// {L01, L23, R01, R23}. Either way the sample's left is lane 0 + lane 1 and its right lane 2 + lane 3,
// as the scalar code's ((o0 + o1) + (o2 + o3)) + ((o4 + o5) + (o6 + o7)) and (o0 + o1) + (o2 + o3).
inline F4 half8(F4 l0, F4 l1, F4 r0, F4 r1) { return pairSum(pairSum(l0, l1), pairSum(r0, r1)); }
inline F4 half4(F4 l, F4 r) { return pairSum(l, r); }
// Four samples' half sums finished: their lefts in `left`, their rights in `right`, in sample order.
inline void finish4(F4 h0, F4 h1, F4 h2, F4 h3, F4& left, F4& right) {
  F4 a = pairSum(h0, h1), b = pairSum(h2, h3);   // {L0, R0, L1, R1}, {L2, R2, L3, R3}
  left = evens(a, b);
  right = odds(a, b);
}
// One sample's half sum finished: lane 0 the left, lane 1 the right.
inline F4 finish1(F4 h) { return pairSum(h, h); }

}  // namespace piano_simd
