// patches/dusklight/0082 (--vita-fast-leaves): the grass and flower blocks of runtime/fast_leaves.hpp
// against Dusklight's own transform_positions, blade_emit and flower_emit, cut from d_grass.inc and
// d_flower.inc (tools/host_tests.sh) and run on GX calls that write a big-endian FIFO: the same bytes
// for random templates, matrices, positions and colours, and nothing written past the block.
// Built with the scalar product and with the console's NEON one (tests/fake_neon).
#include <dolphin/mtx.h>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#include "helpers/batch.hpp"
#include "runtime/fast_leaves.hpp"

struct GXColor {u8 r, g, b, a;};
namespace {
std::vector<u8> fifo;
void put(const void* data, std::size_t n) {
    const u8* p = static_cast<const u8*>(data);
    fifo.insert(fifo.end(), p, p + n);
}
void GXPosition3f32(f32 x, f32 y, f32 z) {
    for (f32 v : {x, y, z}) {
        u32 bits;
        std::memcpy(&bits, &v, 4);
        const u8 be[] = {u8(bits >> 24), u8(bits >> 16), u8(bits >> 8), u8(bits)};
        put(be, 4);
    }
}
void GXNormal1x8(u8 i) {put(&i, 1);}
void GXColor1x8(u8 i) {put(&i, 1);}
void GXTexCoord1x8(u8 i) {put(&i, 1);}
void GXColor4u8(u8 r, u8 g, u8 b, u8 a) {
    const u8 c[] = {r, g, b, a};
    put(c, 4);
}
#include "leaves_original.inc"

std::mt19937 rng(82);
f32 real(f32 range) {return std::uniform_real_distribution<f32>(-range, range)(rng);}
}

int main() {
    static twv::vita::leaves::Shape shape;
    static Vec moved[256];
    unsigned long blades = 0, bytes = 0;
    for (int round = 0; round < 3000; ++round) {
        // A template as decode_leaf_template makes one: positions listed at their first use.
        batch::LeafTemplate leaf;
        const unsigned refs = 1 + rng() % (round % 7 ? 40 : batch::LeafTemplate::kMaxPosRefs);
        const unsigned count = 3 * (1 + rng() % (round % 7 ? 20 : batch::LeafTemplate::kMaxVtx / 3));
        std::vector<u8> choice(refs);
        bool used[256] = {};
        for (u8& c : choice) {
            do c = u8(rng()); while (used[c]);
            used[c] = true;
        }
        bool seen[256] = {};
        for (unsigned i = 0; i < count; ++i) {
            batch::LeafTemplate::Vtx& v = leaf.vtx[leaf.vtxCount++];
            v = {choice[rng() % refs], u8(rng()), u8(rng()), u8(rng())};
            if (!seen[v.pos]) {
                seen[v.pos] = true;
                leaf.posRefs[leaf.posRefCount++] = v.pos;
            }
        }
        Vec positions[256];
        for (Vec& p : positions) p = {real(120.0f), real(250.0f), real(120.0f)};
        if (round % 5 == 0) positions[leaf.posRefs[0]] = {0.0f, -0.0f, 0.0f};
        GXColor colors[256];
        for (GXColor& c : colors) c = {u8(rng()), u8(rng()), u8(rng()), u8(rng())};
        for (int kind = 0; kind < 2; ++kind) {
            const bool grass = kind == 0;
            assert(shape.prepare(leaf, positions, grass ? colors : nullptr));
            for (int blade = 0; blade < 4; ++blade) {
                Mtx m;
                for (auto& row : m) {
                    for (int c = 0; c < 3; ++c) row[c] = rng() % 9 ? real(2.0f) : 0.0f;
                    row[3] = real(20000.0f);
                }
                const GXColor amb = {u8(rng()), u8(rng()), u8(rng()), u8(rng())};
                fifo.clear();
                transform_positions(leaf, positions, m, moved);
                if (grass) blade_emit(leaf, moved, colors, amb);
                else flower_emit(leaf, moved, amb);
                const unsigned stride = grass ? twv::vita::leaves::GrassStride : twv::vita::leaves::FlowerStride;
                assert(fifo.size() == std::size_t(count) * stride && shape.vertices == count);
                const std::size_t offset = rng() % 8;
                std::vector<u8> block(offset + fifo.size() + 16, 0xA5);
                if (grass) shape.grass(block.data() + offset, m, amb.r, amb.g, amb.b);
                else shape.flower(block.data() + offset, m, amb.r, amb.g, amb.b, amb.a);
                assert(std::memcmp(block.data() + offset, fifo.data(), fifo.size()) == 0);
                for (std::size_t i = 0; i < offset; ++i) assert(block[i] == 0xA5);
                for (std::size_t i = offset + fifo.size(); i < block.size(); ++i) assert(block[i] == 0xA5);
                ++blades;
                bytes += fifo.size();
            }
        }
    }
    // A template past the limits is refused, not cut.
    struct {
        batch::LeafTemplate::Vtx vtx[200];
        u16 vtxCount = 193;
        u8 posRefs[64];
        u8 posRefCount = 1;
    } large = {};
    large.vtxCount = 193;
    Vec one[1] = {};
    assert(!shape.prepare(large, one, static_cast<const GXColor*>(nullptr)));
    std::printf("fast_leaves_test ok (%lu blades, %lu bytes%s)\n", blades, bytes,
#if defined(__ARM_NEON)
                ", NEON form"
#else
                ", scalar form"
#endif
    );
    return 0;
}
