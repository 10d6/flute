// Four floats at a time, the same on every compiler (after
// 10d6/horn's and 10d6/string-model's): SSE2 on x86, NEON on 64-bit Arm, simd128 in the
// browser, plain numbers elsewhere. Every lane does what the scalar code would,
// so the results are the same everywhere.
#pragma once

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#define FLUTE_SSE 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#define FLUTE_NEON 1
#elif defined(__wasm_simd128__)
#include <wasm_simd128.h>
#define FLUTE_WASM 1
#endif

namespace flute {

struct F4 {
#if defined(FLUTE_SSE)
  __m128 v;
  static F4 load(const float* p) { return {_mm_loadu_ps(p)}; }
  void store(float* p) const { _mm_storeu_ps(p, v); }
  static F4 all(float x) { return {_mm_set1_ps(x)}; }
  friend F4 operator+(F4 a, F4 b) { return {_mm_add_ps(a.v, b.v)}; }
  friend F4 operator-(F4 a, F4 b) { return {_mm_sub_ps(a.v, b.v)}; }
  friend F4 operator*(F4 a, F4 b) { return {_mm_mul_ps(a.v, b.v)}; }
#elif defined(FLUTE_NEON)
  float32x4_t v;
  static F4 load(const float* p) { return {vld1q_f32(p)}; }
  void store(float* p) const { vst1q_f32(p, v); }
  static F4 all(float x) { return {vdupq_n_f32(x)}; }
  friend F4 operator+(F4 a, F4 b) { return {vaddq_f32(a.v, b.v)}; }
  friend F4 operator-(F4 a, F4 b) { return {vsubq_f32(a.v, b.v)}; }
  friend F4 operator*(F4 a, F4 b) { return {vmulq_f32(a.v, b.v)}; }
#elif defined(FLUTE_WASM)
  v128_t v;
  static F4 load(const float* p) { return {wasm_v128_load(p)}; }
  void store(float* p) const { wasm_v128_store(p, v); }
  static F4 all(float x) { return {wasm_f32x4_splat(x)}; }
  friend F4 operator+(F4 a, F4 b) { return {wasm_f32x4_add(a.v, b.v)}; }
  friend F4 operator-(F4 a, F4 b) { return {wasm_f32x4_sub(a.v, b.v)}; }
  friend F4 operator*(F4 a, F4 b) { return {wasm_f32x4_mul(a.v, b.v)}; }
#else
  float v[4];
  template <class Op>
  static F4 each(Op op) { return {{op(0), op(1), op(2), op(3)}}; }
  static F4 load(const float* p) { return each([&](int i) { return p[i]; }); }
  void store(float* p) const { for (int i = 0; i < 4; ++i) p[i] = v[i]; }
  static F4 all(float x) { return {{x, x, x, x}}; }
  friend F4 operator+(F4 a, F4 b) { return each([&](int i) { return a.v[i] + b.v[i]; }); }
  friend F4 operator-(F4 a, F4 b) { return each([&](int i) { return a.v[i] - b.v[i]; }); }
  friend F4 operator*(F4 a, F4 b) { return each([&](int i) { return a.v[i] * b.v[i]; }); }
#endif
};

inline double sum(F4 x) {
  float v[4];
  x.store(v);
  return (static_cast<double>(v[0]) + v[1]) + (static_cast<double>(v[2]) + v[3]);
}

// The products of two rows, added up; both may start anywhere.
inline double dot(const float* a, const float* b, int n) {
  F4 s = F4::all(0);
  int i = 0;
  for (; i + 4 <= n; i += 4) s = s + F4::load(a + i) * F4::load(b + i);
  float rest = 0;
  for (; i < n; ++i) rest += a[i] * b[i];
  return sum(s) + rest;
}

// The same for three rows against one.
inline void dot3(const float* a, const float* b, const float* c, const float* d, int n, double* out) {
  F4 x = F4::all(0), y = x, z = x;
  int i = 0;
  for (; i + 4 <= n; i += 4) {
    const F4 t = F4::load(a + i);
    x = x + t * F4::load(b + i);
    y = y + t * F4::load(c + i);
    z = z + t * F4::load(d + i);
  }
  float u = 0, v = 0, w = 0;
  for (; i < n; ++i) u += a[i] * b[i], v += a[i] * c[i], w += a[i] * d[i];
  out[0] = sum(x) + u;
  out[1] = sum(y) + v;
  out[2] = sum(z) + w;
}

}  // namespace flute
