// patches/dusklight/0093 (--vita-fast-hidden-weights): the game's own J3DModel::calcWeightEnvelopeMtx and
// J3DMtxBuffer (the patched files), off, on and in verify over the same made-up days. Models of random
// skeletons are calculated in ticks that another tick follows or not, once or twice, have their joints
// moved afterwards as the game does, are read in the middle of a tick or by the painter, skip ticks, and go
// away without a word while others are born in the same memory. Every value that a reader gets has to be
// the same. Then the two defects that verify is there for: matrices changed behind the copy, and a changed copy.
#include "JSystem/JSystem.h"
#include "JSystem/J3DGraphAnimator/J3DModel.h"
#include "JSystem/J3DGraphAnimator/J3DModelData.h"
#include "JSystem/J3DGraphAnimator/J3DMtxBuffer.h"
#include "JSystem/J3DGraphBase/J3DSys.h"
#include "dusk/game_clock.h"
#include "runtime/kept_places.hpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <random>
#include <vector>

alignas(16) unsigned char sys_storage[sizeof(J3DSys)] asm("j3dSys");
extern "C" {
extern int twv_fast_mtx_mode; // the patched mtx.c's
unsigned char twv_j3d_probe_mode = 0;
}
s16 twv_calc_last_joint = -1; // J3DJoint.cpp's (patches/dusklight/0097): every calc is a whole one
namespace {
int mode = 0, envelopes = 0;
bool successor = false;
unsigned long left = 0, late = 0, verified = 0, wrong = 0;
}
extern "C" int twv_vita_fast_actor_mode(int which) {return which == 19 ? mode : which == 8 ? envelopes : 0;}
extern "C" void twv_vita_fast_actor_count(int which, int fast, int mismatch) {
    if (which != 19) {assert(mismatch <= 0); return;} // the envelopes' own switches
    assert(mode != 0);
    left += fast == 1, late += fast == 2;
    if (mismatch >= 0) ++verified, wrong += unsigned(mismatch);
}
bool dusk::game_clock::vita_tick_has_successor() {return successor;}

namespace {
struct Skeleton {
    J3DModelData* data;
    std::vector<u8> mixes, drawFlags;
    std::vector<BE(u16)> index, drawIndex;
    std::vector<BE(f32)> weight;
    std::vector<BE(Mtx)> inverse;
    int joints, envelopes;
};
template <class T> T* blank() {return static_cast<T*>(std::calloc(1, sizeof(T)));}
std::mt19937 rng;
int below(int n) {return int(rng() % unsigned(n));}
float real(float range) {return std::uniform_real_distribution<float>(-range, range)(rng);}
void matrix(Mtx m) {
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 4; ++j) m[i][j] = j == 3 ? real(3000) : real(2);
}
void bigEndian(const void* from, void* to, std::size_t words) {
    for (std::size_t i = 0; i < words; ++i) {
        std::uint32_t v;
        std::memcpy(&v, static_cast<const char*>(from) + i * 4, 4);
        v = __builtin_bswap32(v);
        std::memcpy(static_cast<char*>(to) + i * 4, &v, 4);
    }
}
void build(Skeleton& s, int joints, int number) {
    s.joints = joints, s.envelopes = number;
    s.data = blank<J3DModelData>();
    s.data->mFlags = 0x10;
    s.inverse.resize(joints);
    for (auto& m : s.inverse) {
        Mtx host;
        matrix(host);
        bigEndian(host, static_cast<void*>(&m), 12);
    }
    for (int e = 0; e < number; ++e) {
        s.mixes.push_back(u8(1 + below(4)));
        for (int k = 0; k < s.mixes.back(); ++k) {
            BE(u16) joint;
            BE(f32) weight;
            joint = u16(below(joints)), weight = std::fabs(real(1));
            s.index.push_back(joint), s.weight.push_back(weight);
        }
    }
    for (int i = 0; i < joints + number; ++i) {
        BE(u16) at;
        at = u16(i < joints ? i : i - joints);
        s.drawFlags.push_back(i >= joints), s.drawIndex.push_back(at);
    }
    J3DJointTree& tree = s.data->mJointTree;
    tree.mJointNum = u16(joints), tree.mWEvlpMtxNum = u16(number);
    tree.mWEvlpMixMtxNum = s.mixes.data(), tree.mWEvlpMixMtxIndex = s.index.data();
    tree.mWEvlpMixWeight = s.weight.data(), tree.mInvJointMtx = s.inverse.data();
    tree.mDrawMtxData.mEntryNum = u16(joints + number), tree.mDrawMtxData.mDrawFullWgtMtxNum = u16(joints);
    tree.mDrawMtxData.mDrawMtxFlag = s.drawFlags.data(), tree.mDrawMtxData.mDrawMtxIndex = s.drawIndex.data();
}

// One place of the game's heap: a model and its arrays. It is never destroyed, only written over.
constexpr int MostJoints = 40, MostEnvelopes = 60, Places = 400;
struct Place {
    alignas(16) unsigned char model[sizeof(J3DModel)], buffer[sizeof(J3DMtxBuffer)];
    Mtx joints[MostJoints], weights[MostEnvelopes], draw[2][MostJoints + MostEnvelopes];
    Mtx33 normal[2][MostJoints + MostEnvelopes];
    Mtx* drawViews[2][1];
    Mtx33* normalViews[2][1];
    u8 scales[MostJoints], envelopeScales[MostEnvelopes];
    const Skeleton* skeleton;
    bool alive, calculated;
    J3DModel* j3d() {return reinterpret_cast<J3DModel*>(model);}
    J3DMtxBuffer* mtx() {return reinterpret_cast<J3DMtxBuffer*>(buffer);}
};
std::vector<Place> heap;
std::vector<Skeleton>& skeletons = *new std::vector<Skeleton>; // as the game's: until the end

void birth(Place& p) {
    p.skeleton = &skeletons[below(int(skeletons.size()))];
    std::memset(p.model, 0, sizeof p.model);
    J3DMtxBuffer* const buffer = new (p.buffer) J3DMtxBuffer(); // the constructor the game runs
    buffer->mJointTree = &p.skeleton->data->mJointTree;
    buffer->mpAnmMtx = p.joints, buffer->mpScaleFlagArr = p.scales;
    buffer->mpWeightEvlpMtx = p.weights, buffer->mpEvlpScaleFlagArr = p.envelopeScales;
    for (int i = 0; i < 2; ++i) {
        p.drawViews[i][0] = p.draw[i], p.normalViews[i][0] = p.normal[i];
        buffer->mpDrawMtxArr[i] = p.drawViews[i], buffer->mpNrmMtxArr[i] = p.normalViews[i];
    }
    p.j3d()->mModelData = p.skeleton->data;
    p.j3d()->mMtxBuffer = buffer;
    p.alive = true, p.calculated = false;
}

struct Hash {
    std::uint64_t value = 14695981039346656037ull;
    void add(const void* data, std::size_t bytes) {
        for (std::size_t i = 0; i < bytes; ++i) value = (value ^ static_cast<const unsigned char*>(data)[i]) * 1099511628211ull;
    }
};
void joints(Place& p, int every) {
    for (int i = 0; i < p.skeleton->joints; ++i)
        if (below(every) == 0) matrix(p.joints[i]), p.scales[i] = u8(below(4) != 0);
}
// Everything a reader can ask for, in the ways the game has.
void read(Place& p, int way, Hash& hash) {
    J3DMtxBuffer* const buffer = p.mtx();
    const int number = p.skeleton->envelopes;
    if (way == 0) { // the painter: the first matrix's address, then the array
        const MtxP all = p.j3d()->getWeightAnmMtx(0);
        hash.add(all, number * sizeof(Mtx));
    } else if (way == 1) {
        for (int i = number - 1; i >= 0; --i) {
            const u8 scale = buffer->getEnvScaleFlag(i);
            hash.add(&scale, 1), hash.add(buffer->getWeightAnmMtx(i), sizeof(Mtx));
        }
    } else { // a model with draw matrices of its own
        Mtx base;
        matrix(base);
        const Vec scale = {1.5f, 0.5f, 2.0f};
        buffer->calcDrawMtx(way == 2 ? 0 : 2, scale, base);
        buffer->calcNrmMtx();
        hash.add(p.draw[1], (p.skeleton->joints + number) * sizeof(Mtx));
        hash.add(p.normal[1], (p.skeleton->joints + number) * sizeof(Mtx33));
    }
}

std::uint64_t play(unsigned seed, int which, int days, int crowd) {
    mode = which, left = late = verified = wrong = 0;
    rng.seed(seed);
    heap.assign(Places, Place{});
    Hash hash;
    for (int frame = 0; frame < days; ++frame) {
        const int ticks = 1 + below(3);
        for (int tick = 0; tick < ticks; ++tick) {
            successor = tick + 1 < ticks;
            if (below(40) == 0) // a change of place: everything goes, half of it written over
                for (Place& p : heap) {
                    p.alive = false;
                    if (below(2)) for (unsigned char& c : p.buffer) c = u8(rng());
                }
            for (int n = 0; n < crowd; ++n) {
                Place& p = heap[below(Places)];
                if (!p.alive || below(30) == 0) birth(p);
            }
            for (Place& p : heap) {
                if (!p.alive || below(12) == 0) continue;
                joints(p, 1);
                p.j3d()->calcWeightEnvelopeMtx(), p.calculated = true;
                if (below(3) == 0) joints(p, 3); // moved after the calc: the matrices are not made again
                if (below(8) == 0) p.j3d()->calcWeightEnvelopeMtx(); // or they are
                if (below(6) == 0) joints(p, 2);
                if (below(25) == 0) read(p, below(4), hash);
            }
        }
        successor = false;
        for (Place& p : heap) if (p.alive && p.calculated && below(3)) read(p, below(4), hash);
    }
    return hash.value;
}
}

int main() {
    rng.seed(93);
    skeletons.resize(24);
    for (Skeleton& s : skeletons) build(s, 1 + below(MostJoints), 1 + below(MostEnvelopes));
    matrix(j3dSys.mViewMtx);
    unsigned long allLeft = 0, allLate = 0, allVerified = 0;
    // A village's models, and more than there is room for: the rest is made at once.
    for (const int crowd : {6, 60}) {
        const unsigned seed = 1000u + unsigned(crowd);
        twv_fast_mtx_mode = 0, envelopes = 0;
        const std::uint64_t original = play(seed, 0, 20, crowd); // the game's own loop
        for (const int products : {0, 1, 2}) for (const int kept : {0, 1, 2}) {
            twv_fast_mtx_mode = products, envelopes = kept;
            const std::uint64_t off = play(seed, 0, 20, crowd);
            assert(off == original); // patches/dusklight/0037, 0053 and 0096: the same sums
            assert(!left && !late && !verified);
            const std::uint64_t on = play(seed, 1, 20, crowd);
            assert(on == off && left > 200 && late > 20 && late < left / 2 && !verified);
            allLeft += left, allLate += late;
            const std::uint64_t checked = play(seed, 2, 20, crowd);
            assert(checked == off && !left && !late && verified > 200 && !wrong);
            allVerified += verified;
        }
    }
    // Verify finds matrices that somebody wrote without a calc, and a copy that was written over.
    twv_fast_mtx_mode = 1, envelopes = 1, mode = 2;
    heap.assign(Places, Place{});
    for (const int defect : {0, 1, 2}) {
        verified = wrong = 0;
        birth(heap[0]);
        joints(heap[0], 1);
        successor = true;
        heap[0].j3d()->calcWeightEnvelopeMtx();
        if (defect == 1) heap[0].weights[0][1][2] += 0.5f;
        if (defect == 2) heap[0].envelopeScales[0] ^= 1;
        successor = false;
        heap[0].j3d()->calcWeightEnvelopeMtx();
        assert(verified == 1 && wrong == (defect != 0));
    }
    // A place answers to the owner that holds its number, and to nobody else.
    struct Kept {const int* owner;};
    twv::vita::KeptPlaces<Kept, 3> places;
    int owners[4] = {};
    for (int& owner : owners) {
        owner = int(places.take([](const int* o) {return unsigned(*o);}));
        if (owner) places[unsigned(owner)].owner = &owner;
    }
    assert(owners[0] && owners[1] && owners[2] && !owners[3]); // all of them in use
    for (int& a : owners) for (int& b : owners) assert((places.of(unsigned(a), &b) != nullptr) == (&a == &b && a));
    std::printf("fast_hidden_weights_test ok: %lu calcs left out, %lu of them made for a reader, the same values; "
                "%lu verified, 0 wrong\n", allLeft, allLate, allVerified);
}
