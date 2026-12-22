#ifndef TWV_FAST_MTX_H
#define TWV_FAST_MTX_H
/* --vita-fast-mtx (patches/aurora/0022): Aurora's C_MTXConcat (lib/dolphin/mtx/mtx.c), the 3x4
 * matrix product every game, J3D and matrix-stack concatenation goes through, with NEON and the
 * same result bit for bit.
 *
 * The C code evaluates, per row i and column j < 3,   (0 + a[i][2]*b[2][j]) + (a[i][0]*b[0][j] + a[i][1]*b[1][j])
 * and for column 3                       a[i][3] + (a[i][2]*b[2][3] + (a[i][0]*b[0][3] + a[i][1]*b[1][3]))
 * in single precision, one rounding per operation (the Cortex-A9 has no fused multiply-add, and
 * GCC does not contract across these statements). The kernel does the same operations per lane:
 *   s = a0*B0 + a1*B1           vmul, then vmla (ARMv7 NEON VMLA.F32 rounds the product, not fused)
 *   q = (+0,+0,+0,-0) + a2*B2   columns 0-2: the C code's "0 +" (it turns a -0 product into +0);
 *                               column 3: adding to -0 changes nothing, whatever the value
 *   r = (s + q) + (-0,-0,-0,a3) columns 0-1 are left alone, and adding -0 changes nothing for
 *                               column 2; column 3: a3 + (...)
 * Addition and multiplication are commutative in IEEE arithmetic, so operand order inside one
 * operation does not matter; the grouping above is the C code's.
 *
 * The one difference left is the FPU mode: NEON always flushes subnormal inputs and results to zero
 * and returns the default NaN, while VFP code follows FPSCR. Results differ only for subnormal
 * values (below 1.2e-38) or NaN payloads; the verify mode counts every difference, and the port
 * records FPSCR at start. All inputs are read before the first store, so ab may be a or b. */
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>

/* One row of the product: a is the first matrix's row, b0 to b2 are the second one's. No value goes
 * through an ARM register or the stack, where GCC 15 puts those of vmulq_n_f32, vgetq_lane_f32,
 * vsetq_lane_f32 and of loops over arrays of vectors. */
static inline float32x4_t twv_mtx_row_neon(float32x4_t a, float32x4_t b0, float32x4_t b1, float32x4_t b2) {
    const float32x4_t zero = vreinterpretq_f32_u32(vcombine_u32(vdup_n_u32(0), vcreate_u32(0x8000000000000000ull)));
    const float32x2_t low = vget_low_f32(a), high = vget_high_f32(a);
    const float32x4_t s = vmlaq_lane_f32(vmulq_lane_f32(b0, low, 0), b1, low, 1);
    const float32x4_t q = vmlaq_lane_f32(zero, b2, high, 0);
    const float32x4_t r = vaddq_f32(s, q);
    const float32x2_t last = vbsl_f32(vcreate_u32(0xFFFFFFFF00000000ull), high, vdup_n_f32(-0.0f));
    return vcombine_f32(vget_low_f32(r), vadd_f32(vget_high_f32(r), last));
}

/* The product's rows; b0 to b2 are the second matrix's. */
static inline void twv_mtx_rows_neon(const float a[3][4], float32x4_t b0, float32x4_t b1, float32x4_t b2,
                                     float32x4_t out[3]) {
    const float32x4_t a0 = vld1q_f32(a[0]);
    const float32x4_t a1 = vld1q_f32(a[1]);
    const float32x4_t a2 = vld1q_f32(a[2]);
    out[0] = twv_mtx_row_neon(a0, b0, b1, b2);
    out[1] = twv_mtx_row_neon(a1, b0, b1, b2);
    out[2] = twv_mtx_row_neon(a2, b0, b1, b2);
}

static inline void twv_mtx_concat_neon(const float a[3][4], const float b[3][4], float ab[3][4]) {
    float32x4_t out[3];
    twv_mtx_rows_neon(a, vld1q_f32(b[0]), vld1q_f32(b[1]), vld1q_f32(b[2]), out);
    vst1q_f32(ab[0], out[0]);
    vst1q_f32(ab[1], out[1]);
    vst1q_f32(ab[2], out[2]);
}
#endif

#endif
