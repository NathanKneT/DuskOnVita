#pragma once
// --vita-fast-leaves (patches/dusklight/0082, patches/aurora/0031): the grass and the flowers write
// each blade's vertices into the GX FIFO as one block.
//
// Dusklight joins the blades of a room into one draw: every blade's positions are multiplied by its
// matrix on the CPU, then each vertex goes out through four GX calls (position, normal index, colour,
// texture index), ten FIFO writes that each reload and move the write position. On the PS Vita that is
// most of the "opa_packet" list, 6.4 ms per frame in Ordon village centre (console, 15 Dec 2026).
//
// Here a leaf template is prepared once per draw (its positions gathered, the bytes that are the same
// for every blade put together), a blade's positions are multiplied and byte-swapped once each, and
// its vertices are written straight into the FIFO buffer. The bytes are the same ones in the same
// order; verify writes each blade both ways and compares them.
//
// The matrix product is C_MTXMultVec's (aurora lib/dolphin/mtx/mtxvec.c):
//   m[r][3] + ((m[r][2] * z) + ((m[r][0] * x) + (m[r][1] * y)))
// one single-precision rounding per operation. The NEON form does the same operations per lane
// (VMLA.F32 rounds the product; the Cortex-A9 has no fused multiply-add). NEON flushes subnormals to
// zero, as the VFP does with FPSCR.FZ set (runtime/fast_mtx.h has the details).
//
// No game or Aurora header here: the callers pass batch::LeafTemplate and Vec, and the host test
// (tests/fast_leaves_test.cpp) its own.
#include <cstdint>
#include <cstring>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

namespace twv::vita::leaves {
constexpr unsigned MaxVertices = 192, MaxPositions = 64; // batch::LeafTemplate's limits
constexpr unsigned GrassStride = 18;  // position f32 x3, normal index, colour rgba, texture index
constexpr unsigned FlowerStride = 19; // position f32 x3, normal index, colour index, colour rgba, texture index
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the FIFO is big-endian, the CPU is not");

// Stores at any alignment (one instruction each on the Cortex-A9).
inline void put32(std::uint8_t* out, std::uint32_t value) {std::memcpy(out, &value, sizeof value);}
inline void put16(std::uint8_t* out, std::uint16_t value) {std::memcpy(out, &value, sizeof value);}

struct Shape {
    unsigned vertices = 0, positions = 0;
    struct Vertex {
        std::uint16_t position; // index into the blade's multiplied positions
        std::uint8_t normal, color, alpha, texture;
    };
    Vertex vertex[MaxVertices];
    alignas(16) float source[MaxPositions][4]; // x, y, z, 0
    alignas(16) std::uint32_t moved[MaxPositions][4]; // the last blade's positions, big-endian

    // positions: the template's position array; colors: the colour array whose alpha a grass vertex
    // carries (nullptr for the flowers, which send the index). False when the template does not fit.
    template<class Template, class Position, class Color>
    bool prepare(const Template& leaf, const Position* positionArray, const Color* colors) {
        vertices = positions = 0;
        if (leaf.vtxCount > MaxVertices || leaf.posRefCount > MaxPositions) return false;
        std::uint8_t place[256] = {};
        for (unsigned i = 0; i < leaf.posRefCount; ++i) {
            const Position& p = positionArray[leaf.posRefs[i]];
            source[i][0] = p.x;
            source[i][1] = p.y;
            source[i][2] = p.z;
            source[i][3] = 0.0f;
            place[leaf.posRefs[i]] = std::uint8_t(i);
        }
        for (unsigned i = 0; i < leaf.vtxCount; ++i) {
            const auto& v = leaf.vtx[i];
            vertex[i] = {place[v.pos], v.nrm, v.clr, colors ? colors[v.clr].a : std::uint8_t(0), v.tex};
        }
        vertices = leaf.vtxCount;
        positions = leaf.posRefCount;
        return true;
    }

    void move(const float m[3][4]) {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const float columns[4][4] = {{m[0][0], m[1][0], m[2][0], 0.0f}, {m[0][1], m[1][1], m[2][1], 0.0f},
                                     {m[0][2], m[1][2], m[2][2], 0.0f}, {m[0][3], m[1][3], m[2][3], 0.0f}};
        const float32x4_t c0 = vld1q_f32(columns[0]), c1 = vld1q_f32(columns[1]);
        const float32x4_t c2 = vld1q_f32(columns[2]), c3 = vld1q_f32(columns[3]);
        for (unsigned i = 0; i < positions; ++i) {
            const float32x4_t p = vld1q_f32(source[i]);
            float32x4_t r = vmulq_lane_f32(c0, vget_low_f32(p), 0);
            r = vmlaq_lane_f32(r, c1, vget_low_f32(p), 1);
            r = vaddq_f32(vmulq_lane_f32(c2, vget_high_f32(p), 0), r);
            r = vaddq_f32(c3, r);
            vst1q_u32(moved[i], vreinterpretq_u32_u8(vrev32q_u8(vreinterpretq_u8_f32(r))));
        }
#else
        for (unsigned i = 0; i < positions; ++i) {
            const float x = source[i][0], y = source[i][1], z = source[i][2];
            for (unsigned r = 0; r < 3; ++r) {
                const float value = m[r][3] + ((m[r][2] * z) + ((m[r][0] * x) + (m[r][1] * y)));
                std::uint32_t bits;
                std::memcpy(&bits, &value, sizeof bits);
                moved[i][r] = __builtin_bswap32(bits);
            }
        }
#endif
    }

    // One blade's vertices, vertices * GrassStride bytes at out (any alignment).
    void grass(std::uint8_t* out, const float m[3][4], std::uint8_t r, std::uint8_t g, std::uint8_t b) {
        move(m);
        const std::uint32_t rgb = std::uint32_t(r) << 8 | std::uint32_t(g) << 16 | std::uint32_t(b) << 24;
        for (const Vertex *v = vertex, *end = vertex + vertices; v != end; ++v, out += GrassStride) {
            const std::uint32_t* p = moved[v->position];
            put32(out, p[0]);
            put32(out + 4, p[1]);
            put32(out + 8, p[2]);
            put32(out + 12, rgb | v->normal);
            put16(out + 16, std::uint16_t(v->alpha | v->texture << 8));
        }
    }

    // One flower's vertices, vertices * FlowerStride bytes at out.
    void flower(std::uint8_t* out, const float m[3][4], std::uint8_t r, std::uint8_t g, std::uint8_t b,
                std::uint8_t a) {
        move(m);
        const std::uint32_t rg = std::uint32_t(r) << 16 | std::uint32_t(g) << 24;
        const std::uint16_t ba = std::uint16_t(b | a << 8);
        for (const Vertex *v = vertex, *end = vertex + vertices; v != end; ++v, out += FlowerStride) {
            const std::uint32_t* p = moved[v->position];
            put32(out, p[0]);
            put32(out + 4, p[1]);
            put32(out + 8, p[2]);
            put32(out + 12, rg | std::uint32_t(v->color) << 8 | v->normal);
            put16(out + 16, ba);
            out[18] = v->texture;
        }
    }
};

// --vita-gxm-leaf-instances (patches/dusklight/0107, patches/aurora/0041): the GPU draws one leaf as
// many times as a bucket has leaves. The leaf is sent once, its positions as they are in the game's
// array: its distinct vertices, in the bytes that the original calls give a vertex (the colour that comes
// with the leaf left at zero), and the list of its triangles, in their order. Then one entry of
// InstanceBytes per leaf, in the CPU's byte order: its matrix, three rows of four floats, and its colour.
// The vertex shader multiplies and puts the colour in (gfx_vgl/gpu_vertex_shader.cpp). A blade of grass is
// 52 bytes instead of 972.
constexpr unsigned InstanceBytes = 52;

struct Model {
    unsigned vertices = 0, indices = 0;
    std::uint16_t index[MaxVertices];
    std::uint8_t distinct[MaxVertices]; // each vertex of the model, as its place in the template
    std::uint8_t made[MaxVertices][4];  // the template the lists were made of

    // The lists, made again when the template is another one. False when it does not fit.
    template<class Template>
    bool prepare(const Template& leaf) {
        static_assert(sizeof leaf.vtx[0] == 4);
        if (!leaf.vtxCount || leaf.vtxCount > MaxVertices) return false;
        if (indices == leaf.vtxCount && std::memcmp(made, leaf.vtx, indices * 4) == 0) return true;
        indices = leaf.vtxCount;
        std::memcpy(made, leaf.vtx, indices * 4);
        vertices = 0;
        for (unsigned i = 0; i < indices; ++i) {
            unsigned same = 0;
            while (same < vertices && std::memcmp(made[distinct[same]], made[i], 4) != 0) ++same;
            if (same == vertices) distinct[vertices++] = std::uint8_t(i);
            index[i] = std::uint16_t(same);
        }
        return true;
    }

    // The vertices at out (any alignment); returns their end. colors as for Shape::prepare: a grass vertex
    // carries the colour's alpha, a flower's its number.
    template<class Position, class Color>
    std::uint8_t* write(std::uint8_t* out, const Position* positions, const Color* colors) const {
        for (unsigned i = 0; i < vertices; ++i) {
            const std::uint8_t* v = made[distinct[i]]; // position, normal, colour, texture coordinate
            const Position& p = positions[v[0]];
            const float at[3] = {p.x, p.y, p.z};
            for (unsigned k = 0; k < 3; ++k, out += 4) {
                std::uint32_t bits;
                std::memcpy(&bits, at + k, sizeof bits);
                put32(out, __builtin_bswap32(bits));
            }
            if (colors) {
                put32(out, v[1]); // the normal's number; red, green and blue are the leaf's
                put16(out + 4, std::uint16_t(colors[v[2]].a | v[3] << 8));
                out += GrassStride - 12;
            } else {
                put32(out, std::uint32_t(v[1] | v[2] << 8)); // then red and green, blue and alpha: the leaf's
                put16(out + 4, 0);
                out[6] = v[3];
                out += FlowerStride - 12;
            }
        }
        return out;
    }
};

inline void instance(std::uint8_t* out, const float m[3][4], std::uint8_t r, std::uint8_t g, std::uint8_t b,
                     std::uint8_t a) {
    std::memcpy(out, m, 48);
    put32(out + 48, std::uint32_t(r) | std::uint32_t(g) << 8 | std::uint32_t(b) << 16 | std::uint32_t(a) << 24);
}

// What one packet's draw did (added to fast_painter.cpp's receipts once per draw).
struct Tally {
    std::uint32_t blades = 0;     // written as a block, or drawn by the GPU as an instance
    std::uint32_t original = 0;   // no room for the block: written by the original calls
    std::uint32_t verified = 0, mismatches = 0;
};
} // namespace twv::vita::leaves

extern "C" {
// fast_painter.cpp: the leaves switch (0 off, 1 on, 2 verify), and one packet's tally.
int twv_vita_fast_leaves(void);
void twv_vita_fast_leaves_note(std::uint32_t blades, std::uint32_t original, std::uint32_t verified,
                               std::uint32_t mismatches);
// gfx_vgl/gpu_dispatch.cpp: whether the backend draws instances (--vita-gxm-leaf-instances).
int twv_gpu_leaf_instances(void) __attribute__((weak));
}
