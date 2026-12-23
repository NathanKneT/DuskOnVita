#pragma once
// --vita-fast-mist (patches/dusklight/0106): the dark mist of the Palace of Twilight, as two draws.
//
// The mist is up to 2,000 particles (EF_EVIL_EFF; the KYTAG12 actor moves them), and each is one or two quads
// turned to the camera: dKyr_evil_draw draws them all, then dKyr_evil_draw2 every other one again, smaller and
// in colours of its own. Both work out a particle's place, project it to leave out what is off the screen,
// measure its distance, multiply four corners by the camera's matrix and send the quad through some twenty GX
// calls. On the console (23 Dec 2026, the entrance hall) the list they are in took 14.8 ms of the game
// thread's 45 per frame, and the second layer alone made some 550 of the GX worker's 815 draws: its two TEV
// register colours change with every particle, which ends every run of quads (patches/aurora/0026).
//
// Here one walk of the particles does what both layers ask of a particle, the four corners are the four lanes
// of one computation, and the quads go into the FIFO in blocks. The first layer sends the bytes the game sends.
// The second has its two register colours in its vertices, so that all of it is one draw; Dusklight did the
// same with one of the first layer's. What the TEV computes from them is the same expression: the picture can
// differ by the rounding of an interpolated colour, never by more. The GX registers the game's own code leaves
// behind are put back.
//
// Every operation is the original's, in its order (mDoLib_project, cMtx_multVec, the fades), one single-precision
// rounding each; the NEON form does them per lane (runtime/fast_leaves.hpp has the details). Verify draws the
// original way and compares every quad, colour and particle.
//
// No game or Aurora header here: patches/dusklight/0106 passes its types, tests/fast_mist_test.cpp too.
#include <cmath>
#include <cstdint>
#include <cstring>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

namespace twv::vita::mist {
constexpr int MaxParticles = 2000;       // dKankyo_evil_Packet::mEffect
constexpr unsigned FirstBytes = 4 * 20;  // a quad of the first layer: position f32 x3, colour, s16 texture place x2
constexpr unsigned SecondBytes = 4 * 24; // the second's: two colours
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the FIFO is big-endian, the CPU is not");

// A colour as its four bytes go into the FIFO, red first. The floats are cut like the game's (u8 = f32).
constexpr std::uint32_t colour(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
    return std::uint32_t(r) | std::uint32_t(g) << 8 | std::uint32_t(b) << 16 | std::uint32_t(a) << 24;
}

// mDoLib_project and the test the mist makes of its answer: what is the same for every particle, worked out once.
struct Screen {
    bool cull = false;                   // the game only looks when the view is wider than 40 degrees
    float across[4], down[4], depth[4];  // rows 0, 1 and 3 of the projection-view matrix; mirror mode: row 0 negated
    float xSize, xOffset, ySize, yOffset;
    float xMin, xMax;                    // 80 pixels past each side, like the -80 and 458 + 80 below

    bool seen(float x, float y, float z) const {
        const float w = ((x * depth[0]) + (y * depth[1])) + (z * depth[2]) + depth[3];
        const float scale = w <= 0.0f ? 500000.0f : 0.5f / w;
        const float h = across[3] + ((across[2] * z) + ((across[0] * x) + (across[1] * y)));
        const float v = down[3] + ((down[2] * z) + ((down[0] * x) + (down[1] * y)));
        const float sx = ((0.5f + (h * scale)) * xSize) + xOffset;
        const float sy = ((0.5f + (v * -scale)) * ySize) + yOffset;
        return sx > xMin && sx < xMax && sy > -80.0f && sy < 538.0f;
    }
};

// A layer's quads: the corners (-s, s), (s, s), (s, -s) and (-s, -s) multiplied by its camera matrix and moved to
// the particle, C_MTXMultVec's operations with z = 0.
struct Corners {
    alignas(16) float right[3][4], up[3][4], ahead[3][4], moved[3][4];

    explicit Corners(const float (*m)[4]) {
        for (unsigned r = 0; r < 3; ++r) {
            for (unsigned c = 0; c < 4; ++c) {
                right[r][c] = c == 1 || c == 2 ? m[r][0] : -m[r][0]; // m * -s is -m * s
                up[r][c] = c < 2 ? m[r][1] : -m[r][1];
                ahead[r][c] = m[r][2] * 0.0f;
                moved[r][c] = m[r][3];
            }
        }
    }

    // One quad at out (any alignment): FirstBytes with one colour, SecondBytes with two.
    template <unsigned Colours>
    void quad(std::uint8_t* out, float x, float y, float z, float size, std::uint32_t colour0,
              [[maybe_unused]] std::uint32_t colour1 = 0) const {
        static constexpr std::uint32_t Texture[4] = {0x00000000, 0x0000FF00, 0xFF00FF00, 0xFF000000}; // s16 0 or 255
        constexpr unsigned Stride = 16 + 4 * Colours;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const float32x2_t s = vdup_n_f32(size);
        const auto row = [&](unsigned r, float at) {
            float32x4_t v = vmulq_lane_f32(vld1q_f32(right[r]), s, 0);
            v = vmlaq_lane_f32(v, vld1q_f32(up[r]), s, 0);
            v = vaddq_f32(vld1q_f32(ahead[r]), v);
            v = vaddq_f32(vld1q_f32(moved[r]), v);
            v = vaddq_f32(vdupq_n_f32(at), v);
            return vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_f32(v)));
        };
        const float32x4x2_t xy = vtrnq_f32(row(0, x), row(1, y));
        const float32x4x2_t zc = vtrnq_f32(row(2, z), vreinterpretq_f32_u32(vdupq_n_u32(colour0)));
        const auto vertex = [&](unsigned i, float32x2_t place, float32x2_t rest) {
            std::uint8_t* const at = out + i * Stride;
            vst1q_u8(at, vreinterpretq_u8_f32(vcombine_f32(place, rest)));
            if constexpr (Colours == 2) std::memcpy(at + 16, &colour1, 4);
            std::memcpy(at + Stride - 4, &Texture[i], 4);
        };
        vertex(0, vget_low_f32(xy.val[0]), vget_low_f32(zc.val[0]));
        vertex(1, vget_low_f32(xy.val[1]), vget_low_f32(zc.val[1]));
        vertex(2, vget_high_f32(xy.val[0]), vget_high_f32(zc.val[0]));
        vertex(3, vget_high_f32(xy.val[1]), vget_high_f32(zc.val[1]));
#else
        const float at[3] = {x, y, z};
        for (unsigned i = 0; i < 4; ++i, out += Stride) {
            for (unsigned r = 0; r < 3; ++r) {
                const float v = at[r] + (moved[r][i] + (ahead[r][i] + ((right[r][i] * size) + (up[r][i] * size))));
                std::uint32_t bits;
                std::memcpy(&bits, &v, 4);
                bits = __builtin_bswap32(bits);
                std::memcpy(out + 4 * r, &bits, 4);
            }
            std::memcpy(out + 12, &colour0, 4);
            if constexpr (Colours == 2) std::memcpy(out + 16, &colour1, 4);
            std::memcpy(out + Stride - 4, &Texture[i], 4);
        }
#endif
    }
};

// Where a distance is between two others, 0 to 1. The game also clamps the quotient, which cannot leave 0 to 1.
inline float between(float distance, float near, float far) {
    if (!(distance < far)) return 1.0f;
    return distance < near ? 0.0f : (distance - near) / (far - near);
}

// What the second layer needs of the particles the first one looked at and did not leave out.
struct Kept {
    struct Particle {
        float x, y, z, distance, alpha, size;
        std::uint16_t angle, index;
    };
    Particle particle[MaxParticles / 2];
    int count = 0;
};

// What the first layer reads once.
struct First {
    Screen screen;
    float eye[3];
    float wave;            // |sin| of the game's counter, which every particle's shade follows
    bool entrance;         // the player is in room 0: the particles below 0 fade with their height
    bool wolf;             // the wolf's senses are on: colours of their own, and no second layer
    bool bossLights;       // one of the lights that make particles glow is lit
    float glow[3];         // the glow's colour
};

// The first layer. Out: add(index, glow, register colour) says which quad comes next and gives the place its
// FirstBytes go to; keep(effect, glow) stores the particle's glow. glowOf(index, x, y, z, glow) is the game's own
// next value of it, only asked when it can be anything but 0.
template <class Effect, class Out, class Glow>
void first(const First& f, const Corners& corners, Effect* effects, int count, Kept& kept, Out& out, Glow glowOf) {
    std::uint8_t shade[16];
    for (int k = 0; k < 16; ++k) {
        const float apart = std::fabs((k / 15.0f) - f.wave);
        shade[k] = f.wolf ? std::uint8_t(int(127.0f * apart) + 0x80) : std::uint8_t(15.0f * apart);
    }
    kept.count = 0;
    for (int i = 0; i < count; ++i) {
        Effect& e = effects[i];
        const char* const ahead = reinterpret_cast<const char*>(&e) + 5 * sizeof(Effect);
        __builtin_prefetch(ahead); // the particles are 68 bytes, the cache's lines 32
        __builtin_prefetch(ahead + 32);
        float size = e.field_0x38;
        if (e.mStatus == 0 || size > 9000.0f) continue;
        const float x = e.mBasePos.x + e.mPosition.x, y = e.mBasePos.y + e.mPosition.y,
                    z = e.mBasePos.z + e.mPosition.z;
        if (f.screen.cull && !f.screen.seen(x, y, z)) continue;
        const float dx = f.eye[0] - x, dy = f.eye[1] - y, dz = f.eye[2] - z;
        const float distance = std::sqrt((dx * dx + dy * dy) + dz * dz);
        if ((i & 1) != 0 && !f.wolf) {
            kept.particle[kept.count++] = {x, y, z, distance, e.field_0x24, size, e.field_0x3c, std::uint16_t(i)};
        }

        float fade = 1.0f - between(distance, 50.0f, 800.0f);
        fade = 1.0f - fade * fade;
        const float alpha = e.field_0x24 * fade;
        if (alpha <= 0.000001f) continue;
        size = 1.8f * (size * fade);

        float glow = e.field_0x2c;
        if (f.bossLights || glow != 0.0f) glow = glowOf(i, x, y, z, glow);
        const std::uint32_t lit = colour(std::uint8_t(f.glow[0] * glow), std::uint8_t(f.glow[1] * glow),
                                         std::uint8_t(f.glow[2] * glow), 0xFF);
        std::uint32_t own;
        if (f.wolf) {
            own = colour(shade[i & 15], 0x80, shade[i & 15], 0x23);
        } else {
            std::uint8_t a = std::uint8_t(255.0f * alpha);
            if (f.entrance && e.mBasePos.y < 0.0f) {
                const float height = 1.0f - e.mBasePos.y / -3000.0f; // below 1: the particle is below 0
                a = std::uint8_t(255.0f * (height < 0.0f ? 0.0f : height));
            }
            if (e.mStatus == 2) { // blown away
                const float gone = 1.0f - e.field_0x24, apart = 15.0f * std::fabs(((i & 15) / 15.0f) - f.wave);
                own = colour(std::uint8_t((50.0f * gone) + apart), std::uint8_t(100.0f * gone),
                             std::uint8_t((115.0f * gone) + apart), a);
            } else {
                own = colour(shade[i & 15], 0, shade[i & 15], a);
            }
        }
        corners.quad<1>(out.add(i, glow, lit), x, y, z, size, own);
        out.keep(e.field_0x2c, glow);
    }
}

// The second layer: the odd particles the first one kept, those before `end`. Out: add(index, second colour,
// first colour) as above, SecondBytes each. A quad's first colour is TEV register 0's in the game, the second 1's.
template <class Out, class Sine>
void second(const Kept& kept, int end, bool entrance, const Corners& corners, Out& out, Sine sine) {
    for (int k = 0; k < kept.count; ++k) {
        const Kept::Particle& p = kept.particle[k];
        if (p.index >= end) break;
        __builtin_prefetch(&kept.particle[k + 4]);
        const float fade = between(p.distance, 150.0f, 250.0f);
        if (p.alpha * fade <= 0.000001f) continue;
        const float t = 0.2f + (0.8f * std::fabs(sine(p.angle)));
        float size = p.size * (0.5f + (0.5f * fade));
        size *= 0.2f + (0.4f * t);
        if (entrance) size = 100.0f;
        const std::uint8_t red = std::uint8_t(255.0f * t);
        const std::uint32_t reg0 = colour(red, std::uint8_t(159.0f * (t * t)), std::uint8_t(135.0f * (t * t)), 0xFF);
        const std::uint32_t reg1 = colour(red, std::uint8_t(120.0f * (t * t)), std::uint8_t(20.0f * (t * t * t)), 0xFF);
        corners.quad<2>(out.add(p.index, reg1, reg0), p.x, p.y, p.z, size, reg0, reg1);
    }
}
} // namespace twv::vita::mist

extern "C" {
// fast_painter.cpp: the mist switch (0 off, 1 on, 2 verify), and one layer's outcome.
int twv_vita_fast_mist(void);
void twv_vita_fast_mist_note(int layer, std::uint32_t quads, std::uint32_t verified, std::uint32_t mismatches);
}
