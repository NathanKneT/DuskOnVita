#pragma once
// --vita-fast-bg-boxes (patches/dusklight/0091): which registered grounds a terrain query can touch.
//
// Every terrain query (ground, roof, water, wall, line) visits every registered ground: the room's, and
// each door, bridge, crate or boat with a collision of its own, a few dozen in a village. For all but the
// room's, the query's first act is to compare itself with the box around the whole ground, and nearly all
// of them end there; but getting there takes a virtual "ready?", an actor comparison, a virtual query and
// two pointers, five cache lines for each. An actor makes seven to nine such rounds per game tick.
//
// Here the boxes are kept side by side, in the order the queries visit them, and compared with the
// query's own box eight at a time. The grounds left are visited as before, in the same order, by the
// original code, which tests everything again: a ground is only left out when the original's own first
// comparison would have sent it away, so the kept boxes may let too many through, never too few.
//
// No game header here; tests/fast_bg_boxes_test.cpp runs it alone and tests/fast_bg_queries_test.cpp
// under the game's own queries.
#include <cstdint>
#include <cstring>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

namespace twv::vita::bg_boxes {
constexpr unsigned Max = 256;

// The places to visit, one bit each.
struct Near {
    alignas(4) std::uint8_t bits[Max / 8];
    unsigned count;
    bool has(int place) const { return bits[place >> 3] >> (place & 7) & 1; }
    // The first place from this one on, or -1.
    int from(int place) const {
        if (place >= int(count)) return -1;
        unsigned word = unsigned(place) >> 5;
        std::uint32_t left = load(word) & (~std::uint32_t(0) << (place & 31));
        for (;;) {
            if (left) return int(word << 5) + __builtin_ctz(left);
            if (++word << 5 >= count) return -1;
            left = load(word);
        }
    }

private:
    std::uint32_t load(unsigned word) const {
        std::uint32_t v;
        std::memcpy(&v, bits + word * 4, 4);
        return v;
    }
};

class Table {
public:
    void clear() {
        mCount = 0;
        std::memset(mPlace, 0xFF, sizeof mPlace);
    }
    // The registered grounds, added in the order they are visited. A ground without a box, or with one
    // that is not a box (an empty ground's is inside out), is always visited.
    void add(unsigned ground, const float* min, const float* max) {
        if (mCount == Max) return;
        mGround[mCount] = std::uint8_t(ground);
        mPlace[ground] = std::int16_t(mCount);
        put(mCount++, min, max);
    }
    // The ground's box moved.
    void move(unsigned ground, const float* min, const float* max) {
        if (mPlace[ground] >= 0) put(unsigned(mPlace[ground]), min, max);
    }
    unsigned count() const { return mCount; }
    unsigned ground(int place) const { return mGround[place]; }
    int place(unsigned ground) const { return mPlace[ground]; }
    // For verify: what is kept for this place is what put() would keep.
    bool same(unsigned place, const float* min, const float* max) const {
        const bool box = isBox(min, max);
        if (mAlways[place] != (box ? 0u : ~0u)) return false;
        for (int k = 0; box && k < 3; ++k)
            if (std::memcmp(&mMin[k][place], &min[k], 4) || std::memcmp(&mMax[k][place], &max[k], 4)) return false;
        return true;
    }

    // The grounds that a query covering [low, high] cannot leave out: the box tests of the original
    // queries are of the form "box min > high" and "box max < low", both false for a NaN.
    void near(const float* low, const float* high, Near& out) const {
        out.count = mCount;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const float32x4_t loX = vdupq_n_f32(low[0]), loY = vdupq_n_f32(low[1]), loZ = vdupq_n_f32(low[2]);
        const float32x4_t hiX = vdupq_n_f32(high[0]), hiY = vdupq_n_f32(high[1]), hiZ = vdupq_n_f32(high[2]);
        const uint8x8_t weights = vcreate_u8(0x8040201008040201ull);
        const auto away = [&](unsigned at) {
            uint32x4_t out4 = above(vld1q_f32(mMin[0] + at), hiX);
            out4 = vorrq_u32(out4, above(loX, vld1q_f32(mMax[0] + at)));
            out4 = vorrq_u32(out4, above(vld1q_f32(mMin[2] + at), hiZ));
            out4 = vorrq_u32(out4, above(loZ, vld1q_f32(mMax[2] + at)));
            out4 = vorrq_u32(out4, above(vld1q_f32(mMin[1] + at), hiY));
            out4 = vorrq_u32(out4, above(loY, vld1q_f32(mMax[1] + at)));
            return vbicq_u32(out4, vld1q_u32(mAlways + at));
        };
        for (unsigned at = 0; at < mCount; at += 8) {
            const uint16x8_t both = vcombine_u16(vmovn_u32(away(at)), vmovn_u32(away(at + 4)));
            uint8x8_t kept = vbic_u8(weights, vmovn_u16(both));
            kept = vpadd_u8(kept, kept);
            kept = vpadd_u8(kept, kept);
            kept = vpadd_u8(kept, kept);
            vst1_lane_u8(out.bits + (at >> 3), kept, 0);
        }
#else
        for (unsigned at = 0; at < mCount; at += 8) {
            unsigned kept = 0;
            for (unsigned k = at; k < at + 8; ++k) {
                const bool away = mMin[0][k] > high[0] || mMax[0][k] < low[0] || mMin[2][k] > high[2] ||
                                  mMax[2][k] < low[2] || mMin[1][k] > high[1] || mMax[1][k] < low[1];
                kept |= unsigned(!away || mAlways[k]) << (k - at);
            }
            out.bits[at >> 3] = std::uint8_t(kept);
        }
#endif
        // Past the last ground of its group of 32: nothing.
        if (mCount & 7) out.bits[mCount >> 3] &= std::uint8_t((1u << (mCount & 7)) - 1);
        for (unsigned byte = (mCount + 7) >> 3; byte & 3; ++byte) out.bits[byte] = 0;
    }

private:
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    static uint32x4_t above(float32x4_t a, float32x4_t b) {
#ifdef __arm__
        // vcgtq_f32 is this instruction, but GCC makes four comparisons in ARM registers of it, to be exact
        // about NaN; "false for a NaN" is what the instruction does too.
        uint32x4_t result;
        asm("vcgt.f32 %q0, %q1, %q2" : "=w"(result) : "w"(a), "w"(b));
        return result;
#else
        return vcgtq_f32(a, b);
#endif
    }
#endif
    static bool isBox(const float* min, const float* max) {
        return min && min[0] <= max[0] && min[1] <= max[1] && min[2] <= max[2];
    }
    void put(unsigned place, const float* min, const float* max) {
        const bool box = isBox(min, max);
        mAlways[place] = box ? 0u : ~0u;
        for (int k = 0; k < 3; ++k) {
            mMin[k][place] = box ? min[k] : 0.0f;
            mMax[k][place] = box ? max[k] : 0.0f;
        }
    }

    alignas(16) float mMin[3][Max];
    alignas(16) float mMax[3][Max];
    alignas(16) std::uint32_t mAlways[Max];
    std::int16_t mPlace[Max];   // by ground: its place, -1 when it is not here
    std::uint8_t mGround[Max];  // by place
    unsigned mCount = 0;
};
}  // namespace twv::vita::bg_boxes
