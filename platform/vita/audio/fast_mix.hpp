#pragma once
// The inner loops of the sound mixer (patches/dusklight/0099, --vita-fast-sound-mix): every float operation of
// Dusklight's DuskDsp.cpp and of its reverb (libs/freeverb), in the same order, four at a time where the samples or
// the voices do not depend on each other. The results are the same bits: the sound thread's FPSCR flushes subnormals
// and gives the default NaN (receipt audio_fpscr), as NEON always does, and VMLA rounds its product before the sum.
// Plain types only; tests/fast_sound_mix_test.cpp runs the game's mixer both ways.
#include <arm_neon.h>

#include <cstdint>
#include <cstring>

namespace twv::vita::audio::mix {

constexpr int Samples = 80; // DSP_SUBFRAME_SIZE

// ---- ADPCM: whole frames of 9 bytes, 16 samples each (Adpcm.cpp has the same two tables).
inline constexpr std::int16_t NewerWeight[16] = {0,      0x0800, 0,      0x0400, 0x1000, 0x0e00,  0x0c00,  0x1200,
                                                 0x1068, 0x12c0, 0x1400, 0x0800, 0x0400, -0x0400, -0x0400, -0x0800};
inline constexpr std::int16_t OlderWeight[16] = {0,       0,       0x0800,  0x0400,  -0x0800, -0x0600, -0x0400, -0x0a00,
                                                 -0x08c8, -0x08fc, -0x0c00, -0x0800, -0x0400, 0x0400,  0,       0};

inline std::int32_t sample16(std::int32_t sum) { // sum >> 11, held in 16 bits
#if defined(__arm__)
    std::int32_t sample;
    asm("ssat %0, #16, %1, asr #11" : "=r"(sample) : "r"(sum));
    return sample;
#else
    sum >>= 11;
    return sum > 32767 ? 32767 : sum < -32768 ? -32768 : sum;
#endif
}

inline void decode(const std::uint8_t* in, int frames, std::int16_t* out, std::int16_t& olderSample, std::int16_t& newerSample) {
    std::int32_t older = olderSample, newer = newerSample;
    for (; frames > 0; --frames, in += 9) {
        const int shift = (in[0] >> 4) + 11;
        const std::int32_t a = NewerWeight[in[0] & 15], b = OlderWeight[in[0] & 15];
        for (int half = 1; half <= 5; half += 4) {
            std::uint32_t nibbles;
            std::memcpy(&nibbles, in + half, 4);
            nibbles = __builtin_bswap32(nibbles);
            for (int i = 0; i < 4; ++i, out += 2) {
                older = sample16((((std::int32_t)nibbles >> 28 << shift) + b * older) + a * newer);
                out[0] = (std::int16_t)older;
                newer = sample16((((std::int32_t)(nibbles << 4) >> 28 << shift) + b * newer) + a * older);
                out[1] = (std::int16_t)newer;
                nibbles <<= 8;
            }
        }
    }
    olderSample = (std::int16_t)older, newerSample = (std::int16_t)newer;
}

// ---- Resampling: (from + where * (to - from)) / 32768 between two neighbours. before: the last sample of the
// subframe before, then the samples of this one, as many as asked for. The position is in 1/4096 of a sample; as a
// float it is the same number at every step (12 bits after the point). The division is in the conversions: a power of
// two changes no rounding.
inline void resample(const std::int16_t* before, std::uint32_t position, std::uint32_t pitch, float* out) {
    const std::uint32_t start[4] = {position, position + pitch, position + 2 * pitch, position + 3 * pitch};
    uint32x4_t at = vld1q_u32(start);
    const uint32x4_t step = vdupq_n_u32(4 * pitch), part = vdupq_n_u32(4095);
    const auto pair = [&] { // the two samples around the position
        std::uint32_t two;
        std::memcpy(&two, before + (position >> 12), 4);
        position += pitch;
        return two;
    };
    const auto pairs = [&] {
        const std::uint32_t first = pair(), second = pair();
        return vcreate_s16(first | (std::uint64_t)second << 32);
    };
    for (int i = 0; i < Samples; i += 4) {
        const int16x4_t first = pairs(), second = pairs();
        const int16x4x2_t split = vuzp_s16(first, second);
        const float32x4_t from = vcvtq_n_f32_s32(vmovl_s16(split.val[0]), 15);
        const float32x4_t change = vcvtq_n_f32_s32(vsubl_s16(split.val[1], split.val[0]), 15);
        const float32x4_t where = vcvtq_n_f32_u32(vandq_u32(at, part), 12);
        vst1q_f32(out + i, vmlaq_f32(from, where, change));
        at = vaddq_u32(at, step);
    }
}

inline void turn(float32x4_t& a, float32x4_t& b, float32x4_t& c, float32x4_t& d) { // rows to columns
    const float32x4x2_t ab = vtrnq_f32(a, b), cd = vtrnq_f32(c, d);
    a = vcombine_f32(vget_low_f32(ab.val[0]), vget_low_f32(cd.val[0]));
    b = vcombine_f32(vget_low_f32(ab.val[1]), vget_low_f32(cd.val[1]));
    c = vcombine_f32(vget_high_f32(ab.val[0]), vget_high_f32(cd.val[0]));
    d = vcombine_f32(vget_high_f32(ab.val[1]), vget_high_f32(cd.val[1]));
}

// ---- The biquad filter of four voices, in place. weights: b1, b2, a1, a2; memory: in[n-1], in[n-2], out[n-1], out[n-2].
struct Filter {
    float* samples;
    const float* weights;
    float* memory;
};
inline void filter(const Filter (&voice)[4]) {
    float32x4_t b1 = vld1q_f32(voice[0].weights), b2 = vld1q_f32(voice[1].weights), a1 = vld1q_f32(voice[2].weights),
                a2 = vld1q_f32(voice[3].weights);
    turn(b1, b2, a1, a2);
    float32x4_t in1 = vld1q_f32(voice[0].memory), in2 = vld1q_f32(voice[1].memory), out1 = vld1q_f32(voice[2].memory),
                out2 = vld1q_f32(voice[3].memory);
    turn(in1, in2, out1, out2);
    const float32x4_t low = vdupq_n_f32(-1.0f), high = vdupq_n_f32(1.0f);
    const auto next = [&](float32x4_t i1, float32x4_t i2, float32x4_t o1, float32x4_t o2) {
        const float32x4_t input = vaddq_f32(vmulq_f32(b1, i1), vmulq_f32(b2, i2));
        const float32x4_t sum = vaddq_f32(vaddq_f32(input, vmulq_f32(a1, o1)), vmulq_f32(a2, o2));
        return vminq_f32(vmaxq_f32(sum, low), high);
    };
    for (int i = 0; i < Samples; i += 4) {
        float32x4_t x0 = vld1q_f32(voice[0].samples + i), x1 = vld1q_f32(voice[1].samples + i),
                    x2 = vld1q_f32(voice[2].samples + i), x3 = vld1q_f32(voice[3].samples + i);
        turn(x0, x1, x2, x3);
        float32x4_t y0 = next(in1, in2, out1, out2), y1 = next(x0, in1, y0, out1), y2 = next(x1, x0, y1, y0),
                    y3 = next(x2, x1, y2, y1);
        in1 = x3, in2 = x2, out1 = y3, out2 = y2;
        turn(y0, y1, y2, y3);
        vst1q_f32(voice[0].samples + i, y0), vst1q_f32(voice[1].samples + i, y1);
        vst1q_f32(voice[2].samples + i, y2), vst1q_f32(voice[3].samples + i, y3);
    }
    turn(in1, in2, out1, out2);
    vst1q_f32(voice[0].memory, in1), vst1q_f32(voice[1].memory, in2);
    vst1q_f32(voice[2].memory, out1), vst1q_f32(voice[3].memory, out2);
}

// ---- Four voices into one side (out) and into the reverb's input (send), in their order. A voice's volume goes from
// "from" by "step" at each sample, "gain" is its share of the reverb; a place without a voice has all three 0.
struct Fades {
    alignas(16) float from[4], step[4], gain[4];
    const float* samples[4];
};
inline void add(const Fades& voices, float* out, float* send) {
    static constexpr float First[4] = {0, 1, 2, 3};
    const float32x4_t four = vdupq_n_f32(4.0f);
    float32x4_t index = vld1q_f32(First);
    const float32x4_t from = vld1q_f32(voices.from), step = vld1q_f32(voices.step), gain = vld1q_f32(voices.gain);
    const float32x2_t from01 = vget_low_f32(from), from23 = vget_high_f32(from);
    const float32x2_t step01 = vget_low_f32(step), step23 = vget_high_f32(step);
    const float32x2_t gain01 = vget_low_f32(gain), gain23 = vget_high_f32(gain);
    const float* const samples0 = voices.samples[0], *const samples1 = voices.samples[1];
    const float* const samples2 = voices.samples[2], *const samples3 = voices.samples[3];
    for (int i = 0; i < Samples; i += 4) {
        const float32x4_t v0 = vmulq_f32(vld1q_f32(samples0 + i), vmlaq_lane_f32(vdupq_lane_f32(from01, 0), index, step01, 0));
        const float32x4_t v1 = vmulq_f32(vld1q_f32(samples1 + i), vmlaq_lane_f32(vdupq_lane_f32(from01, 1), index, step01, 1));
        const float32x4_t v2 = vmulq_f32(vld1q_f32(samples2 + i), vmlaq_lane_f32(vdupq_lane_f32(from23, 0), index, step23, 0));
        const float32x4_t v3 = vmulq_f32(vld1q_f32(samples3 + i), vmlaq_lane_f32(vdupq_lane_f32(from23, 1), index, step23, 1));
        vst1q_f32(out + i, vaddq_f32(vaddq_f32(vaddq_f32(vaddq_f32(vld1q_f32(out + i), v0), v1), v2), v3));
        float32x4_t sent = vmlaq_lane_f32(vld1q_f32(send + i), v0, gain01, 0);
        sent = vmlaq_lane_f32(sent, v1, gain01, 1);
        sent = vmlaq_lane_f32(sent, v2, gain23, 0);
        vst1q_f32(send + i, vmlaq_lane_f32(sent, v3, gain23, 1));
        index = vaddq_f32(index, four);
    }
}

// The master volume, in place.
inline void scale(float* samples, float start, float end) {
    const float32x4_t from = vdupq_n_f32(start);
    if (start == end) {
        for (int i = 0; i < Samples; i += 4) vst1q_f32(samples + i, vmulq_f32(vld1q_f32(samples + i), from));
        return;
    }
    static constexpr float First[4] = {0, 1, 2, 3};
    const float32x4_t step = vdupq_n_f32((end - start) / (float)Samples), four = vdupq_n_f32(4.0f);
    float32x4_t index = vld1q_f32(First);
    for (int i = 0; i < Samples; i += 4) {
        vst1q_f32(samples + i, vmulq_f32(vld1q_f32(samples + i), vmlaq_f32(from, index, step)));
        index = vaddq_f32(index, four);
    }
}

// ---- The reverb (freeverb): eight combs side by side, then four allpasses one after the other, for each side.
// Every delay line is longer than a subframe (337 samples at least), so the samples a line gives out were all there
// before it, and a line's 80 samples are read and replaced in place: line[side][0..7] the combs, [8..11] the allpasses.
struct Reverb {
    float* line[2][12];
    float store[2][8]; // the combs' low-pass memories
    float damp1, damp2, combFeedback, passFeedback, gain, wet1, wet2, dry;
};
// Adds the reverb of in to out; returns what it added squared and summed, as the original does.
inline float reverb(Reverb& r, const float* inL, const float* inR, float* outL, float* outR) {
    alignas(16) float input[Samples], sum[2][Samples];
    const float32x4_t gain = vdupq_n_f32(r.gain);
    for (int i = 0; i < Samples; i += 4) {
        vst1q_f32(input + i, vmulq_f32(vaddq_f32(vld1q_f32(inL + i), vld1q_f32(inR + i)), gain));
    }
    const float32x2_t damp = {r.damp1, r.damp2}, feedback = vdup_n_f32(r.combFeedback);
    for (int side = 0; side < 2; ++side) {
        for (int first = 0; first < 8; first += 4) {
            float* const l0 = r.line[side][first], *const l1 = r.line[side][first + 1];
            float* const l2 = r.line[side][first + 2], *const l3 = r.line[side][first + 3];
            float32x4_t store = vld1q_f32(&r.store[side][first]);
            for (int i = 0; i < Samples; i += 4) {
                if ((i & 4) == 0) { // once a cache line
                    __builtin_prefetch(l0 + i + 16), __builtin_prefetch(l1 + i + 16);
                    __builtin_prefetch(l2 + i + 16), __builtin_prefetch(l3 + i + 16);
                }
                float32x4_t t0 = vld1q_f32(l0 + i), t1 = vld1q_f32(l1 + i), t2 = vld1q_f32(l2 + i), t3 = vld1q_f32(l3 + i);
                float32x4_t all = first == 0 ? vdupq_n_f32(0.0f) : vld1q_f32(&sum[side][i]);
                all = vaddq_f32(vaddq_f32(vaddq_f32(vaddq_f32(all, t0), t1), t2), t3);
                vst1q_f32(&sum[side][i], all);
                turn(t0, t1, t2, t3); // now one vector a sample
                const auto next = [&](float32x4_t output, float in) {
                    store = vmlaq_lane_f32(vmulq_lane_f32(output, damp, 1), store, damp, 0);
                    return vmlaq_lane_f32(vdupq_n_f32(in), store, feedback, 0);
                };
                t0 = next(t0, input[i]), t1 = next(t1, input[i + 1]);
                t2 = next(t2, input[i + 2]), t3 = next(t3, input[i + 3]);
                turn(t0, t1, t2, t3);
                vst1q_f32(l0 + i, t0), vst1q_f32(l1 + i, t1), vst1q_f32(l2 + i, t2), vst1q_f32(l3 + i, t3);
            }
            vst1q_f32(&r.store[side][first], store);
        }
        const float32x4_t half = vdupq_n_f32(r.passFeedback);
        for (int pass = 8; pass < 12; ++pass) {
            float* const line = r.line[side][pass];
            for (int i = 0; i < Samples; i += 4) {
                if ((i & 4) == 0) __builtin_prefetch(line + i + 16);
                const float32x4_t in = vld1q_f32(&sum[side][i]), late = vld1q_f32(line + i);
                vst1q_f32(line + i, vmlaq_f32(in, late, half));
                vst1q_f32(&sum[side][i], vsubq_f32(late, in));
            }
        }
    }
    const float32x4_t wet1 = vdupq_n_f32(r.wet1), wet2 = vdupq_n_f32(r.wet2), dry = vdupq_n_f32(r.dry);
    float32x2_t energy = vdup_n_f32(0.0f); // left, right: each the sum in the samples' order
    for (int i = 0; i < Samples; i += 4) {
        const float32x4_t left = vld1q_f32(&sum[0][i]), right = vld1q_f32(&sum[1][i]);
        const float32x4_t wetL = vmlaq_f32(vmulq_f32(left, wet1), right, wet2);
        const float32x4_t wetR = vmlaq_f32(vmulq_f32(right, wet1), left, wet2);
        const float32x4x2_t squares = vzipq_f32(vmulq_f32(wetL, wetL), vmulq_f32(wetR, wetR));
        energy = vadd_f32(energy, vget_low_f32(squares.val[0])), energy = vadd_f32(energy, vget_high_f32(squares.val[0]));
        energy = vadd_f32(energy, vget_low_f32(squares.val[1])), energy = vadd_f32(energy, vget_high_f32(squares.val[1]));
        vst1q_f32(outL + i, vaddq_f32(vld1q_f32(outL + i), vmlaq_f32(wetL, vld1q_f32(inL + i), dry)));
        vst1q_f32(outR + i, vaddq_f32(vld1q_f32(outR + i), vmlaq_f32(wetR, vld1q_f32(inR + i), dry)));
    }
    return vget_lane_f32(energy, 0) + vget_lane_f32(energy, 1);
}

// ---- For the device: std::lrintf(clamp(v, -1, 1) * 32767), 0 for a NaN; count: a multiple of 8.
inline void toDevice(const float* in, std::int16_t* out, int count) {
    // 1.5 * 2^23: the sum's last bit is worth 1, so the addition rounds to the nearest whole number, even at a half.
    const float32x4_t low = vdupq_n_f32(-1.0f), high = vdupq_n_f32(1.0f), full = vdupq_n_f32(32767.0f), whole = vdupq_n_f32(12582912.0f);
    const auto four = [&](const float* p) {
        const float32x4_t held = vminq_f32(vmaxq_f32(vld1q_f32(p), low), high); // a NaN stays one: its low half is 0
        return vmovn_u32(vreinterpretq_u32_f32(vaddq_f32(vmulq_f32(held, full), whole)));
    };
    for (int i = 0; i < count; i += 8) {
        const uint16x8_t both = vcombine_u16(four(in + i), four(in + i + 4));
        vst1q_u16(reinterpret_cast<std::uint16_t*>(out + i), both);
    }
}

}  // namespace twv::vita::audio::mix
