// patches/dusklight/0083 (--vita-fast-gd-blocks): the material diff's lights and fog through the kept
// blocks (runtime/fast_gd_blocks.hpp; twvDiffLights taken from the patch) against the game's own
// encoders (J3DGD.cpp), over models whose materials share their lights or not, change them between
// models, leave some out, and use -0 and NaN values: the same bytes in every list.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using s16 = std::int16_t;
using f32 = float;
struct GDLObj {
    u8* start;
    u32 length;
    u8* ptr;
    u8* top;
};
GDLObj* __GDCurrentDL;
inline static void __GDWrite(u8 data) {*__GDCurrentDL->ptr++ = data;}
#define GDOverflowCheck(size) assert(__GDCurrentDL->ptr + (size) <= __GDCurrentDL->top)
#define ASSERTMSGLINE(line, condition, text) ((void)0)
enum {GX_LOAD_BP_REG = 0x61, GX_LOAD_XF_REG = 0x10, GX_BP_REG_FOGRANGE = 0xE8};
enum {XF_LIGHT_ATTN_ID = 0x0604, XF_LIGHT_COLOR_ID = 0x0603, XF_LIGHT_POS_ID = 0x060A, XF_LIGHT_DIR_ID = 0x060D};
enum GXLightID : u32 {};
enum GXFogType : u32 {};
using GXBool = u8;
struct GXColor {u8 r, g, b, a;};
struct GXFogAdjTable {u16 r[10];};
struct Vec {f32 x, y, z;};
struct J3DLightInfo {
    Vec mLightPosition, mLightDirection;
    GXColor mColor;
    Vec mCosAtten, mDistAtten;
};
struct J3DFogInfo {
    u8 mType, mAdjEnable;
    u16 mCenter;
    f32 mStartZ, mEndZ, mNearZ, mFarZ;
    GXColor mColor;
    GXFogAdjTable mFogAdjTable;
};
// Only that each light has its own XF addresses matters here.
static u16 __GDLightID2Offset(GXLightID id) {return u16(__builtin_ctz(id) * 0x10);}
extern "C" {
unsigned char twv_fast_gd_write = 0, twv_fast_gd_blocks = 0;
u32 twv_gd_model_serial = 0;
}
#include "fast_gd_write.inc"
#include "gd_encoders.inc"
struct J3DLightObj {
    J3DLightInfo mInfo;
    J3DLightInfo* getLightInfo() {return &mInfo;}
    void load(u32 lightIdx) const;
};
#include "gd_light_load.inc"
#include "gd_blocks.inc"

namespace {
std::mt19937 rng(83);
f32 value() {
    switch (rng() % 12) {
    case 0: return 0.0f;
    case 1: return -0.0f;
    case 2: return std::numeric_limits<f32>::quiet_NaN();
    default: return std::uniform_real_distribution<f32>(-3000.0f, 3000.0f)(rng);
    }
}
GXColor color() {return {u8(rng()), u8(rng()), u8(rng()), u8(rng())};}
void fill(J3DLightInfo& l) {
    for (Vec* v : {&l.mLightPosition, &l.mLightDirection, &l.mCosAtten, &l.mDistAtten})
        *v = {value(), value(), value()};
    l.mColor = color();
}
void fill(J3DFogInfo& f) {
    f.mType = u8(rng() % 8);
    f.mAdjEnable = u8(rng() % 2);
    f.mCenter = u16(rng() % 700);
    f.mNearZ = 1.0f + f32(rng() % 10);
    f.mFarZ = rng() % 9 ? 10000.0f + f32(rng() % 90000) : f.mNearZ;
    f.mStartZ = f32(rng() % 5000);
    f.mEndZ = rng() % 9 ? f.mStartZ + 1.0f + f32(rng() % 20000) : f.mStartZ;
    f.mColor = color();
    for (u16& r : f.mFogAdjTable.r) r = u16(rng() % 4096);
}
void originalFog(const J3DFogInfo& f) {
    J3DGDSetFog(GXFogType(f.mType), f.mStartZ, f.mEndZ, f.mNearZ, f.mFarZ, f.mColor);
    J3DGDSetFogRangeAdj(f.mAdjEnable, f.mCenter, const_cast<GXFogAdjTable*>(&f.mFogAdjTable));
}
}

int main() {
    static J3DLightObj lights[24];
    for (J3DLightObj& l : lights) fill(l.mInfo);
    J3DFogInfo fogs[3];
    for (J3DFogInfo& f : fogs) fill(f);
    unsigned long lists = 0, bytes = 0, copied = 0;
    for (int model = 0; model < 20000; ++model) {
        // Between two models a light or a fog may change, at the same address.
        if (rng() % 2) fill(lights[rng() % 24].mInfo);
        if (rng() % 8 == 0) lights[rng() % 24].mInfo.mColor.a ^= 1;
        if (rng() % 3 == 0) fill(fogs[rng() % 3]);
        ++twv_gd_model_serial;
        J3DLightObj* shared[8];
        for (J3DLightObj*& l : shared) l = rng() % 5 ? &lights[rng() % 24] : nullptr;
        const u32 count = 1 + rng() % 8;
        for (unsigned material = 0, n = 1 + rng() % 8; material < n; ++material) {
            J3DLightObj* list[8];
            std::memcpy(list, shared, sizeof list);
            if (rng() % 6 == 0) list[rng() % 8] = rng() % 2 ? &lights[rng() % 24] : nullptr;
            const u32 used = rng() % 9 ? count : 1 + rng() % 8;
            const J3DFogInfo& fog = fogs[rng() % 5 ? 0 : rng() % 3];
            const std::size_t offset = rng() % 8;
            std::vector<u8> made[2];
            std::size_t size[2];
            for (int fast = 0; fast < 2; ++fast) {
                made[fast].assign(offset + 8 * 72 + 55 + 32, 0xA5);
                std::vector<u8>& out = made[fast];
                GDLObj dl{out.data(), u32(out.size()), out.data() + offset, out.data() + out.size()};
                __GDCurrentDL = &dl;
                twv_fast_gd_write = u8(rng() % 2); // either writer
                if (fast) {
                    u8* const start = dl.ptr;
                    dl.ptr += sTwvFog.put(&fog, start);
                    if (dl.ptr == start) {
                        originalFog(fog);
                        sTwvFog.keep(&fog, start, std::size_t(dl.ptr - start));
                    } else ++copied;
                    twvDiffLights(list, used);
                } else {
                    originalFog(fog);
                    for (u32 i = 0; i < used; ++i)
                        if (list[i] != nullptr) list[i]->load(i);
                }
                twv_fast_gd_write = 0;
                __GDCurrentDL = nullptr;
                size[fast] = std::size_t(dl.ptr - out.data()) - offset;
            }
            assert(size[0] == size[1] && made[0] == made[1]);
            ++lists;
            bytes += size[0];
        }
    }
    assert(copied > lists / 2);
    std::printf("fast_gd_blocks_test ok (%lu lists, %lu bytes, %lu fogs copied)\n", lists, bytes, copied);
    return 0;
}
