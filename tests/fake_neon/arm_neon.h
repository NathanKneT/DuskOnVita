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
typedef std::uint8_t uint8x8_t __attribute__((vector_size(8)));
typedef std::uint32_t uint32x2_t __attribute__((vector_size(8)));
inline float32x2_t vrev64_f32(float32x2_t v) {return float32x2_t{v[1], v[0]};}
inline float32x2_t vdup_lane_f32(float32x2_t v, int lane) {return float32x2_t{v[lane], v[lane]};}
inline float32x4_t vcombine_f32(float32x2_t low, float32x2_t high) {return float32x4_t{low[0], low[1], high[0], high[1]};}
inline float vgetq_lane_f32(float32x4_t v, int lane) {return v[lane];}
inline float32x4_t vsetq_lane_f32(float x, float32x4_t v, int lane) {v[lane] = x; return v;}
inline float32x4_t vsubq_f32(float32x4_t a, float32x4_t b) {return a - b;}
inline uint8x16_t vld1q_u8(const std::uint8_t* p) {uint8x16_t v; std::memcpy(&v, p, 16); return v;}
inline void vst1q_u8(std::uint8_t* p, uint8x16_t v) {std::memcpy(p, &v, 16);}
inline uint8x8_t vld1_u8(const std::uint8_t* p) {uint8x8_t v; std::memcpy(&v, p, 8); return v;}
inline void vst1_u8(std::uint8_t* p, uint8x8_t v) {std::memcpy(p, &v, 8);}
inline uint8x16_t vreinterpretq_u8_u32(uint32x4_t v) {uint8x16_t r; std::memcpy(&r, &v, 16); return r;}
inline uint32x4_t vdupq_n_u32(std::uint32_t x) {return uint32x4_t{x, x, x, x};}
inline uint32x4_t vsetq_lane_u32(std::uint32_t x, uint32x4_t v, int lane) {v[lane] = x; return v;}
inline uint32x4_t veorq_u32(uint32x4_t a, uint32x4_t b) {return a ^ b;}
inline uint32x4_t vandq_u32(uint32x4_t a, uint32x4_t b) {return a & b;}
inline uint32x4_t vorrq_u32(uint32x4_t a, uint32x4_t b) {return a | b;}
inline uint32x2_t vget_low_u32(uint32x4_t v) {return uint32x2_t{v[0], v[1]};}
inline uint32x2_t vget_high_u32(uint32x4_t v) {return uint32x2_t{v[2], v[3]};}
inline uint32x2_t vorr_u32(uint32x2_t a, uint32x2_t b) {return a | b;}
inline std::uint32_t vget_lane_u32(uint32x2_t v, int lane) {return v[lane];}
typedef std::uint16_t uint16x8_t __attribute__((vector_size(16)));
typedef std::uint16_t uint16x4_t __attribute__((vector_size(8)));
inline uint32x4_t vld1q_u32(const std::uint32_t* p) {uint32x4_t v; std::memcpy(&v, p, 16); return v;}
inline uint32x4_t vcgtq_f32(float32x4_t a, float32x4_t b) {
    uint32x4_t r;
    for (int i = 0; i < 4; ++i) r[i] = a[i] > b[i] ? ~0u : 0u;
    return r;
}
inline uint32x4_t vbicq_u32(uint32x4_t a, uint32x4_t b) {return a & ~b;}
inline uint8x8_t vbic_u8(uint8x8_t a, uint8x8_t b) {return a & ~b;}
inline uint8x8_t vcreate_u8(std::uint64_t x) {uint8x8_t v; std::memcpy(&v, &x, 8); return v;}
inline uint16x4_t vmovn_u32(uint32x4_t v) {uint16x4_t r; for (int i = 0; i < 4; ++i) r[i] = std::uint16_t(v[i]); return r;}
inline uint8x8_t vmovn_u16(uint16x8_t v) {uint8x8_t r; for (int i = 0; i < 8; ++i) r[i] = std::uint8_t(v[i]); return r;}
inline uint16x8_t vcombine_u16(uint16x4_t low, uint16x4_t high) {
    uint16x8_t r;
    for (int i = 0; i < 4; ++i) r[i] = low[i], r[i + 4] = high[i];
    return r;
}
inline uint8x8_t vpadd_u8(uint8x8_t a, uint8x8_t b) {
    uint8x8_t r;
    for (int i = 0; i < 4; ++i) r[i] = std::uint8_t(a[2 * i] + a[2 * i + 1]), r[i + 4] = std::uint8_t(b[2 * i] + b[2 * i + 1]);
    return r;
}
inline void vst1_lane_u8(std::uint8_t* p, uint8x8_t v, int lane) {*p = v[lane];}
inline float32x2_t vld1_f32(const float* p) {float32x2_t v; std::memcpy(&v, p, 8); return v;}
inline float32x2_t vdup_n_f32(float x) {return float32x2_t{x, x};}
inline float32x2_t vld1_dup_f32(const float* p) {return vdup_n_f32(*p);}
inline float32x2_t vadd_f32(float32x2_t a, float32x2_t b) {return a + b;}
inline float32x2_t vneg_f32(float32x2_t v) {return -v;}
inline float32x2_t vmul_lane_f32(float32x2_t a, float32x2_t b, int lane) {return a * vdup_n_f32(b[lane]);}
inline float32x2_t vmla_lane_f32(float32x2_t s, float32x2_t a, float32x2_t b, int lane) {
    const float32x2_t product = a * vdup_n_f32(b[lane]);
    return s + product;
}
inline float32x2_t vext_f32(float32x2_t a, float32x2_t b, int first) {return first ? float32x2_t{a[1], b[0]} : a;}
inline uint32x2_t vdup_n_u32(std::uint32_t x) {return uint32x2_t{x, x};}
inline uint32x2_t vcreate_u32(std::uint64_t x) {uint32x2_t v; std::memcpy(&v, &x, 8); return v;}
inline uint32x4_t vcombine_u32(uint32x2_t low, uint32x2_t high) {return uint32x4_t{low[0], low[1], high[0], high[1]};}
inline uint32x2_t veor_u32(uint32x2_t a, uint32x2_t b) {return a ^ b;}
inline uint32x2_t vrev64_u32(uint32x2_t v) {return uint32x2_t{v[1], v[0]};}
inline uint32x2_t vreinterpret_u32_f32(float32x2_t v) {uint32x2_t r; std::memcpy(&r, &v, 8); return r;}
inline float32x2_t vreinterpret_f32_u32(uint32x2_t v) {float32x2_t r; std::memcpy(&r, &v, 8); return r;}
inline float32x4_t vreinterpretq_f32_u32(uint32x4_t v) {float32x4_t r; std::memcpy(&r, &v, 16); return r;}
inline float32x4_t vreinterpretq_f32_u8(uint8x16_t v) {float32x4_t r; std::memcpy(&r, &v, 16); return r;}
inline float32x2_t vbsl_f32(uint32x2_t which, float32x2_t a, float32x2_t b) {
    return vreinterpret_f32_u32((which & vreinterpret_u32_f32(a)) | (~which & vreinterpret_u32_f32(b)));
}
typedef std::int32_t int32x4_t __attribute__((vector_size(16)));
typedef std::int16_t int16x4_t __attribute__((vector_size(8)));
struct int16x4x2_t {int16x4_t val[2];};
struct float32x4x2_t {float32x4_t val[2];};
inline int16x4_t vcreate_s16(std::uint64_t x) {int16x4_t v; std::memcpy(&v, &x, 8); return v;}
inline int16x4x2_t vuzp_s16(int16x4_t a, int16x4_t b) {
    int16x4x2_t r;
    r.val[0] = int16x4_t{a[0], a[2], b[0], b[2]}, r.val[1] = int16x4_t{a[1], a[3], b[1], b[3]};
    return r;
}
inline int32x4_t vmovl_s16(int16x4_t v) {return int32x4_t{v[0], v[1], v[2], v[3]};}
inline int32x4_t vsubl_s16(int16x4_t a, int16x4_t b) {return vmovl_s16(a) - vmovl_s16(b);}
// The fixed-point conversions: one rounding, then a power of two.
inline float32x4_t vcvtq_n_f32_s32(int32x4_t v, int bits) {return __builtin_convertvector(v, float32x4_t) / vdupq_n_f32(float(1u << bits));}
inline float32x4_t vcvtq_n_f32_u32(uint32x4_t v, int bits) {return __builtin_convertvector(v, float32x4_t) / vdupq_n_f32(float(1u << bits));}
inline uint32x4_t vaddq_u32(uint32x4_t a, uint32x4_t b) {return a + b;}
inline uint32x4_t vreinterpretq_u32_f32(float32x4_t v) {uint32x4_t r; std::memcpy(&r, &v, 16); return r;}
inline float32x4_t vmlaq_f32(float32x4_t s, float32x4_t a, float32x4_t b) {const float32x4_t product = a * b; return s + product;}
inline float32x4_t vdupq_lane_f32(float32x2_t v, int lane) {return vdupq_n_f32(v[lane]);}
inline float vget_lane_f32(float32x2_t v, int lane) {return v[lane];}
inline float32x4x2_t vtrnq_f32(float32x4_t a, float32x4_t b) {
    float32x4x2_t r;
    r.val[0] = float32x4_t{a[0], b[0], a[2], b[2]}, r.val[1] = float32x4_t{a[1], b[1], a[3], b[3]};
    return r;
}
inline float32x4x2_t vzipq_f32(float32x4_t a, float32x4_t b) {
    float32x4x2_t r;
    r.val[0] = float32x4_t{a[0], b[0], a[1], b[1]}, r.val[1] = float32x4_t{a[2], b[2], a[3], b[3]};
    return r;
}
// VMAX and VMIN: a NaN on either side gives a NaN; +0 is above -0.
inline float32x4_t vmaxq_f32(float32x4_t a, float32x4_t b) {
    for (int i = 0; i < 4; ++i) {
        if (a[i] != a[i] || b[i] != b[i]) a[i] = __builtin_nanf("");
        else if (a[i] < b[i] || (a[i] == b[i] && __builtin_signbit(a[i]))) a[i] = b[i];
    }
    return a;
}
inline float32x4_t vminq_f32(float32x4_t a, float32x4_t b) {
    for (int i = 0; i < 4; ++i) {
        if (a[i] != a[i] || b[i] != b[i]) a[i] = __builtin_nanf("");
        else if (b[i] < a[i] || (a[i] == b[i] && __builtin_signbit(b[i]))) a[i] = b[i];
    }
    return a;
}
inline void vst1q_u16(std::uint16_t* p, uint16x8_t v) {std::memcpy(p, &v, 16);}
