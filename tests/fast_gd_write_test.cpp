// patches/dusklight/0081 (--vita-fast-gd-write): J3DGD.h's write helpers, taken from the patched
// header (tools/host_tests.sh), write the same bytes at the same addresses with the fast flag on as
// with it off, for every helper the material diff uses, at every alignment, and nothing past the end.
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using f32 = float;

struct GDLObj {
    u8* start;
    u32 length;
    u8* ptr;
    u8* top;
};
GDLObj* __GDCurrentDL;
inline static void __GDWrite(u8 data) { *__GDCurrentDL->ptr++ = data; }
enum { GX_LOAD_BP_REG = 0x61, GX_LOAD_XF_REG = 0x10 };
extern "C" {
unsigned char twv_fast_gd_write = 0;
}

#include "fast_gd_write.inc"

namespace {
enum Op { OpU8, OpU16, OpU32, OpF32, OpBP, OpXF, OpXFHdr, OpCount };
struct Step {
    Op op;
    u32 a, b;
    f32 f;
};

// The steps from one start offset; returns the bytes written (the cursor's move).
std::size_t run(const std::vector<Step>& steps, std::vector<u8>& buffer, std::size_t offset, bool fast) {
    GDLObj dl{buffer.data(), u32(buffer.size()), buffer.data() + offset, buffer.data() + buffer.size()};
    __GDCurrentDL = &dl;
    twv_fast_gd_write = fast ? 1 : 0;
    for (const Step& s : steps) {
        switch (s.op) {
        case OpU8: J3DGDWrite_u8(u8(s.a)); break;
        case OpU16: J3DGDWrite_u16(u16(s.a)); break;
        case OpU32: J3DGDWrite_u32(s.a); break;
        case OpF32: J3DGDWrite_f32(s.f); break;
        case OpBP: J3DGDWriteBPCmd(s.a); break;
        case OpXF: J3DGDWriteXFCmd(u16(s.b), s.a); break;
        case OpXFHdr: J3DGDWriteXFCmdHdr(u16(s.b), u8(s.a)); break;
        default: assert(false);
        }
    }
    twv_fast_gd_write = 0;
    __GDCurrentDL = nullptr;
    return std::size_t(dl.ptr - buffer.data()) - offset;
}

f32 bits(u32 v) {
    f32 f;
    std::memcpy(&f, &v, sizeof f);
    return f;
}
}

int main() {
    std::mt19937 rng(81);
    const u32 edges[] = {0u, 1u, 0x80u, 0xFFu, 0x100u, 0x7FFFu, 0x8000u, 0xFFFFu, 0x10000u, 0x12345678u,
                         0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu, 0xDEADBEEFu};
    const f32 floats[] = {0.0f, -0.0f, 1.0f, -1.5f, std::numeric_limits<f32>::infinity(),
                          -std::numeric_limits<f32>::infinity(), std::numeric_limits<f32>::denorm_min(),
                          bits(0x7FC00001u), bits(0xFFA00000u), bits(0x00000001u), 3.14159274f};
    std::size_t total = 0, lists = 0;
    for (int round = 0; round < 4000; ++round) {
        std::vector<Step> steps(1 + rng() % 96);
        for (Step& s : steps) {
            s.op = Op(rng() % OpCount);
            s.a = rng() % 4 ? u32(rng()) : edges[rng() % (sizeof edges / sizeof edges[0])];
            s.b = rng();
            s.f = rng() % 3 ? bits(u32(rng())) : floats[rng() % (sizeof floats / sizeof floats[0])];
        }
        for (std::size_t offset = 0; offset < 8; ++offset) {
            // Guard bytes after the largest list (96 steps, 9 bytes at most each).
            std::vector<u8> slow(offset + 96 * 9 + 64, 0xA5), quick(slow.size(), 0xA5);
            const std::size_t a = run(steps, slow, offset, false);
            const std::size_t b = run(steps, quick, offset, true);
            assert(a == b);
            assert(slow == quick); // the same bytes, the guard bytes untouched on both sides
            for (std::size_t i = 0; i < offset; ++i) assert(quick[i] == 0xA5);
            for (std::size_t i = offset + b; i < quick.size(); ++i) assert(quick[i] == 0xA5);
            total += a;
            ++lists;
        }
    }
    // The big-endian layout itself, as the GameCube wrote it.
    std::vector<u8> one(16, 0);
    std::vector<Step> bp{{OpBP, 0x28123456u, 0, 0.0f}};
    assert(run(bp, one, 3, true) == 5);
    const u8 expected[] = {0x61, 0x28, 0x12, 0x34, 0x56};
    assert(std::memcmp(one.data() + 3, expected, sizeof expected) == 0);
    assert(twv_fast_gd_write == 0);
    std::printf("fast_gd_write_test ok (%zu lists, %zu bytes)\n", lists, total);
    return 0;
}
