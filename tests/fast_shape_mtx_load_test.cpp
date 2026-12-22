// patches/dusklight/0088 (--vita-fast-shape-mtx): J3D's own matrix loading (the patched J3DShapeMtx.cpp,
// with its J3DGD.cpp and J3DTransform.cpp) on random groups, with the switch off, on and at verify. The
// commands go through the patched GX functions into a FIFO that this program decodes. Off and on have to
// leave the same matrices in every slot, the same texture matrices and the same array base; a group that
// the block does not cover has to give the very bytes of the original; verify gives the original's bytes
// followed by a check command that finds no difference.
#include "JSystem/JSystem.h"
#include "JSystem/J3DGraphBase/J3DShapeMtx.h"
#include "JSystem/J3DGraphAnimator/J3DModel.h"
#include "JSystem/J3DGraphAnimator/J3DModelData.h"
#include "JSystem/J3DGraphAnimator/J3DMtxBuffer.h"
#include "JSystem/J3DGraphBase/J3DMatBlock.h"
#include "JSystem/J3DGraphBase/J3DPacket.h"
#include "JSystem/J3DGraphBase/J3DSys.h"
#include "JSystem/J3DGraphBase/J3DTexture.h"
#include "dusk/interp/frame_interpolation.h"
#include "gx/fifo.hpp"
#include "runtime/fast_shape_mtx.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

namespace aurora::gx::fifo {
namespace detail {
uint8_t* sBufferData = nullptr;
uint32_t sBufferSize = 0, sBufferCapacity = 0;
bool sInDisplayList = false;
uint8_t* sDlBuffer = nullptr;
uint32_t sDlSize = 0, sDlWritePos = 0;
}
void write_data_grow(const void* data, uint32_t length) {
    using namespace detail;
    sBufferCapacity = sBufferSize + length + 5; // tight: it grows in the middle of a group
    sBufferData = static_cast<uint8_t*>(std::realloc(sBufferData, sBufferCapacity));
    std::memcpy(sBufferData + sBufferSize, data, length);
    sBufferSize += length;
}
void patch_u32(uint32_t, uint32_t) {std::abort();}
void finish_draw() noexcept {}
void drain() {}
void publish() noexcept {}
void note_draw_done() noexcept {}
DrawDoneCallback set_draw_done_callback(DrawDoneCallback callback) noexcept {return callback;}
bool in_display_list() {return detail::sInDisplayList;}
uint32_t get_buffer_size() {return detail::sInDisplayList ? detail::sDlWritePos : detail::sBufferSize;}
}

// What the program under test reads: the game's J3DSys object without its constructor, the frame
// interpolation (off on the Vita, on for some rounds here) and the switch.
alignas(16) unsigned char sys_storage[sizeof(J3DSys)] asm("j3dSys");
namespace {
bool interpolated = false;
int mode = 0;
unsigned long groups = 0, pairs = 0, originals = 0;
}
namespace dusk::interp {
bool is_enabled() {return interpolated;}
bool lookup_concat_replacement(const void*, const void*, Mtx) {return false;}
}
extern "C" int twv_vita_fast_shape_mtx(void) {return mode;}
extern "C" void twv_vita_fast_shape_mtx_note(unsigned n) {
    ++(n ? groups : originals);
    pairs += n;
}

namespace {
std::mt19937 rng(880);
int below(int n) {return int(rng() % unsigned(n));}
float real(float range) {return std::uniform_real_distribution<float>(-range, range)(rng);}
void matrix(Mtx m, bool flat) {
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j) m[i][j] = j == 3 ? real(3000) : real(2);
    if (flat) std::memcpy(m[2], m[1], sizeof m[1]);
}

// The texture generators of a material whose texture matrices follow the shape's matrices.
struct TexGens : J3DTexGenBlock {
    J3DTexCoord* coords[8];
    J3DTexMtx* matrices[8];
    void calc(f32 const (*)[4]) override {}
    void calcWithoutViewMtx(f32 const (*)[4]) override {}
    void calcPostTexMtx(f32 const (*)[4]) override {}
    void calcPostTexMtxWithoutViewMtx(f32 const (*)[4]) override {}
    void load() override {}
    void patch() override {}
    void diff(u32) override {}
    void diffTexMtx() override {}
    void diffTexGen() override {}
    u32 getType() override {return 0;}
    J3DTexCoord* getTexCoord(u32 i) override {return coords[i];}
    J3DTexMtx* getTexMtx(u32 i) override {return matrices[i];}
};

// What the commands leave: XF memory as the values' bits, array bases, strides, and the check commands.
struct State {
    std::uint32_t xf[0x600] = {};
    std::uint8_t array[16][13] = {}, stride[16][4] = {};
    unsigned checks = 0, blocks = 0, other = 0;
};
unsigned be(const std::uint8_t* p, int bytes) {
    unsigned v = 0;
    for (int i = 0; i < bytes; ++i) v = v << 8 | p[i];
    return v;
}
void decode(const std::vector<std::uint8_t>& bytes, State& s) {
    using namespace twv::vita::shape_mtx;
    for (std::size_t i = 0; i < bytes.size();) {
        const std::uint8_t* const p = bytes.data() + i;
        if (p[0] == 0x10) {
            const unsigned count = be(p + 1, 2) + 1, address = be(p + 3, 2);
            assert(address + count <= 0x600 && i + 5 + count * 4 <= bytes.size());
            for (unsigned w = 0; w < count; ++w) s.xf[address + w] = be(p + 5 + w * 4, 4);
            i += 5 + count * 4;
        } else if (p[0] == 0x08) {
            assert((p[1] & 0xf0) == 0xb0);
            std::memcpy(s.stride[p[1] & 15], p + 2, 4);
            i += 6;
        } else {
            assert(p[0] == 0x50);
            const unsigned sub = be(p + 1, 2);
            if (sub == 0x43) {
                const unsigned slots = be(p + 4, 2);
                assert(slots && slots < 0x400 && i + HeaderBytes + slotCount(slots) * EntryBytes <= bytes.size());
                const std::uint8_t* entry = p + HeaderBytes;
                for (unsigned slot = 0; slot < MaxSlots; ++slot) {
                    if (!(slots >> slot & 1)) continue;
                    std::uint32_t values[24];
                    std::memcpy(values, entry, sizeof values);
                    entry += EntryBytes;
                    for (unsigned w = 0; w < 21; ++w) {
                        const unsigned from = w < 12 ? w : 12 + (w - 12) / 3 * 4 + (w - 12) % 3;
                        std::uint32_t& held = s.xf[w < 12 ? slot * 12 + w : 0x400 + slot * 9 + w - 12];
                        if (p[3] == Check) assert(held == values[from]);
                        else held = values[from];
                    }
                }
                ++(p[3] == Check ? s.checks : s.blocks);
                i += HeaderBytes + slotCount(slots) * EntryBytes;
            } else {
                assert((sub & 0xfff0) == 0x10);
                std::memcpy(s.array[sub & 15], p + 3, 13);
                i += 16;
            }
        }
    }
}
// The original leaves a matrix without an inverse the normals that were on its stack: not compared.
std::vector<std::uint8_t> without_normals(std::vector<std::uint8_t> bytes) {
    for (std::size_t i = 0; i < bytes.size();) {
        const std::uint8_t* const p = bytes.data() + i;
        const std::size_t length = p[0] == 0x10 ? 5 + (be(p + 1, 2) + 1) * 4 : p[0] == 0x08 ? 6 : 16;
        assert(p[0] != 0x50 || be(p + 1, 2) != 0x43);
        if (p[0] == 0x10 && be(p + 3, 2) >= 0x400) std::fill_n(bytes.begin() + long(i) + 5, length - 5, 0);
        i += length;
    }
    return bytes;
}
template <class T> T* blank() {return static_cast<T*>(std::calloc(1, sizeof(T)));}
}

int main() {
    using namespace aurora::gx::fifo;
    constexpr int Draw = 40;
    J3DModel* const model = blank<J3DModel>();
    J3DModelData* const data = blank<J3DModelData>();
    J3DMtxBuffer* const buffer = blank<J3DMtxBuffer>();
    J3DShapePacket* const packet = blank<J3DShapePacket>();
    static Mtx view, joints[Draw], weights[Draw];
    static Mtx44 effects[8];
    static Mtx texture[8];
    static u8 flags[Draw], scales[Draw];
    static BE(u16) index[Draw];
    static BE(Vec) bump;
    J3DTexMtxObj textures{};
    static TexGens gens;
    for (int i = 0; i < 8; ++i) gens.coords[i] = blank<J3DTexCoord>(), gens.matrices[i] = blank<J3DTexMtx>();
    model->mModelData = data;
    model->mMtxBuffer = buffer;
    buffer->mpUserAnmMtx = joints;
    buffer->mpWeightEvlpMtx = weights;
    data->mJointTree.mDrawMtxData.mDrawMtxFlag = flags;
    data->mJointTree.mDrawMtxData.mDrawMtxIndex = index;
    static u16 important[Draw];
    data->mJointTree.mWEvlpImportantMtxIdx = important;
    static BE(Mtx) inverse[Draw]; // only the original's distant form reads them
    static_assert(sizeof inverse[0] == sizeof(Mtx));
    for (auto& m : inverse) {
        std::uint32_t bits[12];
        Mtx host;
        matrix(host, false);
        std::memcpy(bits, host, sizeof bits);
        for (std::uint32_t& v : bits) v = __builtin_bswap32(v);
        std::memcpy(static_cast<void*>(&m), bits, sizeof bits);
    }
    data->mJointTree.mInvJointMtx = inverse;
    packet->mpBaseMtxPtr = &view;
    textures.mpTexMtx = texture;
    textures.mpEffectMtx = effects;
    j3dSys.mModel = model;
    j3dSys.mShapePacket = packet;
    j3dSys.mNBTScale = &bump;
    bump.x = 1.5f, bump.y = 0.5f, bump.z = 2.0f;
    J3DShapeMtx::sCurrentScaleFlag = scales;

    unsigned long covered = 0, kept = 0, holes = 0, textured = 0;
    for (int round = 0; round < 20000; ++round) {
        // The states that keep the original calls, one of them now and then.
        const int odd = below(24);
        const bool flat = odd != 2 && below(12) == 0; // 2 copies the normals into texture matrices
        matrix(view, false);
        matrix(j3dSys.mViewMtx, false);
        for (int i = 0; i < Draw; ++i) {
            matrix(joints[i], flat && below(4) == 0), matrix(weights[i], flat && below(4) == 0);
            flags[i] = u8(below(2)), scales[i] = u8(below(3)), index[i] = u16(below(Draw)), important[i] = u16(below(Draw));
        }
        // One group: a single matrix, or a table with slots to keep.
        const int count = below(3) ? 1 + below(10) : 0;
        BE(u16) table[10];
        int used = 0;
        for (int i = 0; i < count; ++i) {
            const bool hole = below(6) == 0;
            table[i] = u16(hole ? 0xffff : below(Draw));
            used += !hole, holes += hole;
        }
        J3DShapeMtxConcatView one(u16(below(Draw)));
        J3DShapeMtxMultiConcatView several(0, u16(count), table);
        const J3DShapeMtx& group = count ? static_cast<const J3DShapeMtx&>(several) : one;
        J3DShapeMtx::sCurrentPipeline = odd == 0 ? 1 + below(3) : 0;
        J3DShapeMtx::sNBTFlag = odd == 1;
        J3DShapeMtx::sTexMtxLoadType = odd == 2 ? 0x2000 : below(2) ? 0x1000 : 0;
        interpolated = odd == 3;
        J3DShapeMtx::sLODFlag = odd == 4;
        detail::sInDisplayList = odd == 5;
        // A material whose texture matrices are made from the shape's.
        J3DDifferedTexMtx::sTexGenBlock = below(3) ? nullptr : &gens;
        J3DDifferedTexMtx::sTexMtxObj = &textures;
        textures.mTexMtxNum = u16(below(5));
        j3dSys.mFlags = below(6) ? 0 : J3DSysFlag_PostTexMtx;
        for (int i = 0; i < 8; ++i) {
            static const int kinds[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
            J3DTexMtxInfo& info = gens.matrices[i]->getTexMtxInfo();
            info.mInfo = u8(kinds[below(12)] | below(2) << 7);
            info.mProjection = u8(below(2));
            gens.coords[i]->mTexGenType = u8(below(4) ? below(2) : 10);
            info.mSRT.mScaleX = real(2), info.mSRT.mScaleY = real(2);
            info.mSRT.mRotation = s16(rng());
            info.mSRT.mTranslationX = real(2), info.mSRT.mTranslationY = real(2);
            info.mCenter.x = real(1), info.mCenter.y = real(1), info.mCenter.z = real(1);
            matrix(texture[i], false);
            for (auto& row : effects[i]) for (float& v : row) v = real(2);
        }
        const auto run = [&](int which) {
            mode = which;
            static std::uint8_t list[4096];
            // Room for any group, or (6) none: a full buffer grows in the original calls only.
            if (odd != 6 && detail::sBufferCapacity < 4096)
                detail::sBufferData = static_cast<std::uint8_t*>(std::realloc(detail::sBufferData, detail::sBufferCapacity = 4096));
            if (odd == 6) detail::sBufferCapacity = std::uint32_t(below(90));
            // Or (7) room for the block, not for the array base after it: the buffer moves in between.
            if (odd == 7) {
                using namespace twv::vita::shape_mtx;
                detail::sBufferCapacity = std::uint32_t(HeaderBytes + (count ? count : 1) * EntryBytes) + std::uint32_t(below(22));
                detail::sBufferData = static_cast<std::uint8_t*>(std::realloc(detail::sBufferData, detail::sBufferCapacity));
            }
            detail::sBufferSize = 0, detail::sDlBuffer = list, detail::sDlSize = sizeof list, detail::sDlWritePos = 0;
            j3dSys.mModelDrawMtx = round & 1 ? joints : weights;
            for (u16& cached : J3DShapeMtx::sMtxLoadCache) cached = 0xffff;
            group.load();
            return detail::sInDisplayList ? std::vector<std::uint8_t>(list, list + detail::sDlWritePos)
                                          : std::vector<std::uint8_t>(detail::sBufferData, detail::sBufferData + detail::sBufferSize);
        };
        auto original = run(0);
        assert(!groups && !originals && !pairs);
        Mtx* const base = j3dSys.mModelDrawMtx;
        auto fast = run(1);
        assert(j3dSys.mModelDrawMtx == base);
        const bool singular = flat && !groups; // odd groups besides: they lose nothing by it
        if (singular) original = without_normals(original), fast = without_normals(fast);
        // The slots' earlier values.
        State a, b, c;
        for (auto& v : a.xf) v = rng();
        std::memcpy(b.xf, a.xf, sizeof a.xf), std::memcpy(c.xf, a.xf, sizeof a.xf);
        decode(original, a), decode(fast, b);
        const auto same = [&](const State& other, const char* name) {
            for (int at = 0; at < 0x600; ++at) {
                if (a.xf[at] == other.xf[at]) continue;
                std::fprintf(stderr, "round %d: XF %03x is %08x, %08x with the switch %s (case %d, %d slots, %u block)\n",
                             round, unsigned(at), a.xf[at], other.xf[at], name, odd, count, b.blocks);
                std::abort();
            }
        };
        same(b, "on");
        const int needed = count ? used : 1;
        if (b.blocks) {
            assert(b.blocks == 1 && groups == 1 && int(pairs) == needed && !originals);
            // A single matrix takes no distant form: sLODFlag (4) does not count for it.
            assert(odd > 6 || (odd == 4 && !count));
            // The array base: sent when it is not the one already set, and then as the original's last.
            const bool moved = base != (round & 1 ? joints : weights);
            assert(moved || fast.size() < original.size());
            if (moved) assert(std::memcmp(a.array, b.array, sizeof a.array) == 0 && std::memcmp(a.stride, b.stride, sizeof a.stride) == 0);
            else for (const auto& array : b.array) for (std::uint8_t byte : array) assert(byte == 0);
            ++covered;
            textured += J3DDifferedTexMtx::sTexGenBlock != nullptr && textures.mTexMtxNum;
        } else {
            assert(fast == original && !groups && !pairs);
            assert(originals == (odd == 4 && count ? 0 : 1) || needed == 0);
            assert(odd <= 6 || flat || needed == 0);
            ++kept;
        }
        groups = pairs = originals = 0;
        auto checked = run(2);
        if (singular) checked = without_normals(checked);
        decode(checked, c);
        same(c, "at verify");
        assert(c.blocks == 0);
        assert(checked.size() >= original.size() && std::equal(original.begin(), original.end(), checked.begin()));
        assert(c.checks == b.blocks && int(pairs) == (b.blocks ? needed : 0));
        assert(c.checks || checked.size() == original.size());
        groups = pairs = originals = 0;
    }
    assert(covered > 12000 && kept > 3000 && holes > 1000 && textured > 2000);
    std::printf("fast_shape_mtx_load_test ok: %lu groups in one command (%lu with texture matrices), %lu left to the original\n",
                covered, textured, kept);
}
