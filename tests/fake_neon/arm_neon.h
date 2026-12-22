#pragma once
// The few NEON intrinsics the fast paths under test use, on GCC vector types, so that the host tests
// run the console's NEON code as written. IEEE single precision with one rounding per operation, as
// on the Cortex-A9, but subnormals are kept (NEON flushes them): the tests feed normal values.
#include <cstdint>
#include <cstring>
typedef float float32x4_t __attribute__((vector_size(16)));
typedef float float32x2_t __attribute__((vector_size(8)));
typedef std::uint32_t uint32x4_t __attribute__((vector_size(16)));
typedef std::uint8_t uint8x16_t __attribute__((vector_size(16)));
inline float32x4_t vld1q_f32(const float* p) {float32x4_t v; std::memcpy(&v, p, 16); return v;}
inline void vst1q_f32(float* p, float32x4_t v) {std::memcpy(p, &v, 16);}
inline void vst1q_u32(std::uint32_t* p, uint32x4_t v) {std::memcpy(p, &v, 16);}
inline float32x4_t vdupq_n_f32(float x) {return float32x4_t{x, x, x, x};}
inline float32x2_t vget_low_f32(float32x4_t v) {return float32x2_t{v[0], v[1]};}
inline float32x2_t vget_high_f32(float32x4_t v) {return float32x2_t{v[2], v[3]};}
inline float32x4_t vaddq_f32(float32x4_t a, float32x4_t b) {return a + b;}
inline float32x4_t vmulq_f32(float32x4_t a, float32x4_t b) {return a * b;}
inline float32x4_t vmulq_lane_f32(float32x4_t a, float32x2_t b, int lane) {return a * vdupq_n_f32(b[lane]);}
// VMLA.F32: the product is rounded, then the sum (compiled with -ffp-contract=off).
inline float32x4_t vmlaq_lane_f32(float32x4_t s, float32x4_t a, float32x2_t b, int lane) {
    const float32x4_t product = a * vdupq_n_f32(b[lane]);
    return s + product;
}
inline uint8x16_t vreinterpretq_u8_f32(float32x4_t v) {uint8x16_t r; std::memcpy(&r, &v, 16); return r;}
inline uint32x4_t vreinterpretq_u32_u8(uint8x16_t v) {uint32x4_t r; std::memcpy(&r, &v, 16); return r;}
inline uint8x16_t vrev32q_u8(uint8x16_t v) {
    uint8x16_t r;
    for (int i = 0; i < 16; ++i) r[i] = v[(i & ~3) + 3 - (i & 3)];
    return r;
}
