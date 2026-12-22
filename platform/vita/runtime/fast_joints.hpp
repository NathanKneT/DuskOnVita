#pragma once
// --vita-fast-joints (patches/dusklight/0095): what J3D does for each joint of a model at every calc, in
// fewer steps and with the same result bit for bit.
//
// A Maya skeleton's joint makes a matrix from its rotation and its translation (J3DGetTranslateRotateMtx),
// divides it by its parent's scale, multiplies it by the parent's matrix (C_MTXConcat) and copies the
// product (C_MTXCopy). jointProduct does the first and the third in registers and stores the product in
// both places; it is for a joint whose scale is 1, and whose parent's is 1 where it is divided by, since
// dividing by 1 changes nothing. The game's own code does the others.
//
// The operations are the C code's, one rounding each: a - b is a + (-b), and the order of the two terms of
// a sum or a product does not matter. Values below 1.2e-38 become zero, as on the VFP with FPSCR.FZ set
// (runtime/fast_mtx.h has the details).
#include "runtime/fast_mtx.h"
#include <cstdint>
#include <cstring>

namespace twv::vita {
inline bool jointScaleIsOne(const float* scale) {
    std::uint32_t x, y, z;
    std::memcpy(&x, scale, 4), std::memcpy(&y, scale + 1, 4), std::memcpy(&z, scale + 2, 4);
    return ((x ^ 0x3F800000u) | (y ^ 0x3F800000u) | (z ^ 0x3F800000u)) == 0;
}

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
// x, y, z: the sine and the cosine of the rotation around each axis; t: the translation. parent is read
// before the first store, so out may be the parent.
inline void jointProduct(const float parent[3][4], const float* x, const float* y, const float* z,
                         const float* t, float out[3][4], float copy[3][4]) {
    const float32x2_t sx = vld1_f32(x), sy = vld1_f32(y), sz = vld1_f32(z);
    const float32x2_t txy = vld1_f32(t), tz = vld1_dup_f32(t + 2);
    const uint32x2_t signs = vcreate_u32(0x0000000080000000ull); // of the first lane
    const auto flip = [](float32x2_t v, uint32x2_t which) {
        return vreinterpret_f32_u32(veor_u32(vreinterpret_u32_f32(v), which));
    };
    const float32x2_t p = vmul_lane_f32(sx, sz, 0); // sx sz, cx sz
    const float32x2_t q = vmul_lane_f32(sx, sz, 1); // sx cz, cx cz
    const float32x2_t c = vmul_lane_f32(sz, sy, 1); // sz cy, cz cy
    // Columns 1 and 2 of each row.
    const float32x2_t r0 = vmla_lane_f32(flip(vrev64_f32(p), signs), q, sy, 0); // sx cz sy - cx sz, cx cz sy + sx sz
    const float32x2_t r1 = vmla_lane_f32(flip(vrev64_f32(q), vrev64_u32(signs)), p, sy, 0); // sx sz sy + cx cz, cx sz sy - sx cz
    const float32x2_t r2 = vmul_lane_f32(sx, sy, 1); // sx cy, cx cy
    const auto row = [](float32x2_t first, float32x2_t middle, float32x2_t last) {
        return vcombine_f32(vext_f32(first, middle, 1), vext_f32(middle, last, 1));
    };
    float32x4_t made[3];
    twv_mtx_rows_neon(parent, row(c, r0, txy), row(vrev64_f32(c), r1, vrev64_f32(txy)),
                      row(vneg_f32(vdup_lane_f32(sy, 0)), r2, tz), made);
    vst1q_f32(out[0], made[0]), vst1q_f32(out[1], made[1]), vst1q_f32(out[2], made[2]);
    vst1q_f32(copy[0], made[0]), vst1q_f32(copy[1], made[1]), vst1q_f32(copy[2], made[2]);
}

inline void jointCopy(const float from[3][4], float to[3][4]) {
    const float32x4_t a = vld1q_f32(from[0]), b = vld1q_f32(from[1]), c = vld1q_f32(from[2]);
    vst1q_f32(to[0], a);
    vst1q_f32(to[1], b);
    vst1q_f32(to[2], c);
}
#endif
}
