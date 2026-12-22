#pragma once
// --vita-fast-shape-mtx (patches/dusklight/0088, patches/aurora/0034): the matrices of a model's shape
// go to the GX worker as one block of floats.
//
// Before each group of a shape's vertices, J3D loads up to ten matrix pairs: the view matrix times a
// joint's matrix, and the 3x3 that turns the normals. For each pair the game thread goes through nine
// functions and writes four commands: an array base and its stride, which nothing reads (the pair is
// sent as values, not by index), then two XF loads, 116 bytes byte-swapped here and swapped back by
// the worker. 3.2 ms of the game thread per frame in Ordon village, 2.0 in Kakariko (console, 15 Dec
// 2026), and the worker's part on top.
//
// Here one command carries all of a group's pairs, in the CPU's byte order. The matrices are the same
// bit for bit: the operations are those of C_MTXConcat and C_MTXInvXpose (aurora
// lib/dolphin/mtx/mtx.c), grouped the same way, one single-precision rounding each (runtime/fast_mtx.h
// says why NEON gives the same bits). Verify: the original calls load the matrices, and the worker
// compares what they left with the block.
//
// The command: GX_AURORA, u16 GX_AURORA_LOAD_PN_MTX, u8 what, u16 slots (bit i: slot i), then per slot,
// lowest first, the position and the normal matrix, 3 rows of 4 floats each. The fourth float of a
// normal row is not read.
//
// No game or Aurora header here; tests/fast_shape_mtx_test.cpp runs it against the original functions.
#include <cstdint>
#include <cstring>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

namespace twv::vita::shape_mtx {
constexpr unsigned MaxSlots = 10, HeaderBytes = 6, EntryBytes = 96;
enum : unsigned { Load = 0, Check = 1 };

inline void header(std::uint8_t* out, unsigned what, unsigned slots) {
    const std::uint8_t bytes[HeaderBytes] = {0x50, 0x00, 0x43, std::uint8_t(what), std::uint8_t(slots >> 8),
                                             std::uint8_t(slots)};
    std::memcpy(out, bytes, sizeof bytes);
}
inline unsigned slotCount(unsigned slots) { return unsigned(__builtin_popcount(slots)); }

// The game thread's side. The view matrix is kept in registers for one group.
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
struct View {
    float32x4_t row[3], last[3], zero; // last: (-0, -0, -0, the row's fourth element)
    explicit View(const float m[3][4]) : zero(vsetq_lane_f32(-0.0f, vdupq_n_f32(0.0f), 3)) {
        for (unsigned i = 0; i < 3; ++i) {
            row[i] = vld1q_f32(m[i]);
            last[i] = vsetq_lane_f32(m[i][3], vdupq_n_f32(-0.0f), 3);
        }
    }

    // One pair, EntryBytes at out (any alignment): the view matrix times the model's, and that
    // product's 3x3 (rotation: true) or its inverse transpose. False when there is no inverse: the
    // original then sends what its stack held, so it has to run itself.
    bool pair(std::uint8_t* out, const float model[3][4], bool rotation) const {
        const float32x4_t b0 = vld1q_f32(model[0]), b1 = vld1q_f32(model[1]), b2 = vld1q_f32(model[2]);
        const auto product = [&](unsigned i) { // twv_mtx_concat_neon, runtime/fast_mtx.h
            const float32x4_t a = row[i];
            const float32x4_t s = vmlaq_lane_f32(vmulq_lane_f32(b0, vget_low_f32(a), 0), b1, vget_low_f32(a), 1);
            const float32x4_t q = vaddq_f32(vmulq_lane_f32(b2, vget_high_f32(a), 0), zero);
            return vaddq_f32(vaddq_f32(s, q), last[i]);
        };
        const float32x4_t r0 = product(0), r1 = product(1), r2 = product(2);
        store(out, r0);
        store(out + 16, r1);
        store(out + 32, r2);
        if (rotation) {
            store(out + 48, r0);
            store(out + 64, r1);
            store(out + 80, r2);
            return true;
        }
        // C_MTXInvXpose: its element (i, j) is det * +-(p - q), p and q products of two elements of the
        // two other rows, the minus sign on every other one.
        const Factors f0(r0), f1(r1), f2(r2);
        const float32x4_t p0 = vmulq_f32(f1.a, f2.b), q0 = vmulq_f32(f2.a, f1.b);
        const float32x4_t p1 = vmulq_f32(f0.a, f2.b), q1 = vmulq_f32(f2.a, f0.b);
        const float32x4_t p2 = vmulq_f32(f0.a, f1.b), q2 = vmulq_f32(f1.a, f0.b);
        const float m20 = vgetq_lane_f32(r2, 0), m21 = vgetq_lane_f32(r2, 1), m22 = vgetq_lane_f32(r2, 2);
        const float a = m21 * vgetq_lane_f32(q2, 1);                    // m21 * (m02 * m10)
        const float b = m22 * vgetq_lane_f32(p2, 2);                    // m22 * (m00 * m11)
        const float c = m20 * vgetq_lane_f32(p2, 0);                    // m20 * (m01 * m12)
        const float d = vgetq_lane_f32(r0, 2) * vgetq_lane_f32(q0, 2);  // m02 * (m20 * m11)
        const float e = m22 * vgetq_lane_f32(q2, 2);                    // m22 * (m10 * m01)
        const float f = vgetq_lane_f32(r1, 2) * vgetq_lane_f32(p1, 2);  // m12 * (m00 * m21)
        float det = (((a + (b + c)) - d) - e) - f;
        if (det == 0.0f) return false;
        det = 1.0f / det;
        // det * -(p - q) and -det * (p - q) are the same bits, signed zeros included.
        const float32x4_t even = vsetq_lane_f32(-det, vdupq_n_f32(det), 1);
        const float32x4_t odd = vsetq_lane_f32(det, vdupq_n_f32(-det), 1);
        store(out + 48, vmulq_f32(even, vsubq_f32(p0, q0)));
        store(out + 64, vmulq_f32(odd, vsubq_f32(p1, q1)));
        store(out + 80, vmulq_f32(even, vsubq_f32(p2, q2)));
        return true;
    }

private:
    static void store(std::uint8_t* out, float32x4_t v) { vst1q_u8(out, vreinterpretq_u8_f32(v)); }
    // (y, x, x, -) and (z, z, y, -) of a row: the factors of a 3x3's minors.
    struct Factors {
        float32x4_t a, b;
        explicit Factors(float32x4_t row) {
            const float32x2_t xy = vget_low_f32(row), yx = vrev64_f32(xy);
            a = vcombine_f32(yx, vdup_lane_f32(xy, 0));
            b = vcombine_f32(vdup_lane_f32(vget_high_f32(row), 0), yx);
        }
    };
};
#else
struct View {
    const float (*m)[4];
    explicit View(const float matrix[3][4]) : m(matrix) {}
    bool pair(std::uint8_t* out, const float model[3][4], bool rotation) const {
        float r[3][4], n[3][4] = {};
        for (unsigned i = 0; i < 3; ++i) {
            for (unsigned j = 0; j < 3; ++j)
                r[i][j] = 0 + m[i][2] * model[2][j] + ((m[i][0] * model[0][j]) + (m[i][1] * model[1][j]));
            r[i][3] = m[i][3] + (m[i][2] * model[2][3] + (m[i][0] * model[0][3] + (m[i][1] * model[1][3])));
        }
        if (rotation) {
            std::memcpy(n, r, sizeof n);
        } else {
            float det = ((((r[2][1] * (r[0][2] * r[1][0])) +
                           ((r[2][2] * (r[0][0] * r[1][1])) + (r[2][0] * (r[0][1] * r[1][2])))) -
                          (r[0][2] * (r[2][0] * r[1][1]))) -
                         (r[2][2] * (r[1][0] * r[0][1]))) -
                        (r[1][2] * (r[0][0] * r[2][1]));
            if (det == 0.0f) return false;
            det = 1 / det;
            n[0][0] = det * +((r[1][1] * r[2][2]) - (r[2][1] * r[1][2]));
            n[0][1] = det * -((r[1][0] * r[2][2]) - (r[2][0] * r[1][2]));
            n[0][2] = det * +((r[1][0] * r[2][1]) - (r[2][0] * r[1][1]));
            n[1][0] = det * -((r[0][1] * r[2][2]) - (r[2][1] * r[0][2]));
            n[1][1] = det * +((r[0][0] * r[2][2]) - (r[2][0] * r[0][2]));
            n[1][2] = det * -((r[0][0] * r[2][1]) - (r[2][0] * r[0][1]));
            n[2][0] = det * +((r[0][1] * r[1][2]) - (r[1][1] * r[0][2]));
            n[2][1] = det * -((r[0][0] * r[1][2]) - (r[1][0] * r[0][2]));
            n[2][2] = det * +((r[0][0] * r[1][1]) - (r[1][0] * r[0][1]));
        }
        std::memcpy(out, r, sizeof r);
        std::memcpy(out + sizeof r, n, sizeof n);
        return true;
    }
};
#endif

// The GX worker's side. state: the matrix pairs of all the slots, laid out as an entry. Each entry's
// values go to its slot (the fourth column of a normal matrix stays); true when a value changed.
inline bool load(std::uint8_t* state, const std::uint8_t* entries, unsigned slots) {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    const uint32x4_t rows = vsetq_lane_u32(0, vdupq_n_u32(~0u), 3);
    uint32x4_t changed = vdupq_n_u32(0);
    for (; slots; slots &= slots - 1, entries += EntryBytes) {
        std::uint8_t* const to = state + unsigned(__builtin_ctz(slots)) * EntryBytes;
        for (unsigned at = 0; at < EntryBytes; at += 16) {
            const uint32x4_t old = vreinterpretq_u32_u8(vld1q_u8(to + at));
            uint32x4_t difference = veorq_u32(old, vreinterpretq_u32_u8(vld1q_u8(entries + at)));
            if (at >= EntryBytes / 2) difference = vandq_u32(difference, rows);
            changed = vorrq_u32(changed, difference);
            vst1q_u8(to + at, vreinterpretq_u8_u32(veorq_u32(old, difference)));
        }
    }
    const uint32x2_t any = vorr_u32(vget_low_u32(changed), vget_high_u32(changed));
    return (vget_lane_u32(any, 0) | vget_lane_u32(any, 1)) != 0;
#else
    bool changed = false;
    for (; slots; slots &= slots - 1, entries += EntryBytes) {
        std::uint8_t* const to = state + unsigned(__builtin_ctz(slots)) * EntryBytes;
        for (unsigned row = 0; row < 6; ++row) {
            const unsigned bytes = row < 3 ? 16 : 12;
            if (std::memcmp(to + row * 16, entries + row * 16, bytes) == 0) continue;
            std::memcpy(to + row * 16, entries + row * 16, bytes);
            changed = true;
        }
    }
    return changed;
#endif
}

// Verify: how many of the block's pairs are not what the slots hold.
inline unsigned differences(const std::uint8_t* state, const std::uint8_t* entries, unsigned slots) {
    unsigned count = 0;
    for (; slots; slots &= slots - 1, entries += EntryBytes) {
        const std::uint8_t* const held = state + unsigned(__builtin_ctz(slots)) * EntryBytes;
        bool same = std::memcmp(held, entries, 48) == 0;
        for (unsigned row = 3; row < 6; ++row) same = same && std::memcmp(held + row * 16, entries + row * 16, 12) == 0;
        count += !same;
    }
    return count;
}
} // namespace twv::vita::shape_mtx

extern "C" {
// patches/dusklight/0088 (J3DShapeMtx.cpp): the shape-mtx mode, and one group's outcome: the matrix
// pairs written as a block, 0 when the original calls were kept.
int twv_vita_fast_shape_mtx(void);
void twv_vita_fast_shape_mtx_note(unsigned pairs);
}
