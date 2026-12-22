// patches/dusklight/0095 (--vita-fast-joints): the game's own joint walk and animated models (the patched
// J3DJoint.cpp and m_Do_ext.cpp), off, on and in verify over the same made-up days. Random skeletons are
// played as the game plays them: joints with a scale or without, divided by their parent's or not, some with a
// calculator of their own, callbacks that read or change the current matrix, animations that begin with a fade
// or without, stop and come back, and quaternions turned in place as Midna's are. Every matrix, every value
// that a callback sees and every quaternion that is read has to be the same. Before that, the matrix product
// and the copy that all of it uses (runtime/fast_mtx.h, patches/aurora/0035) against the C code's.
#include "JSystem/JSystem.h"
#include "JSystem/J3DGraphAnimator/J3DAnimation.h"
#include "JSystem/J3DGraphAnimator/J3DJointTree.h"
#include "JSystem/J3DGraphAnimator/J3DModel.h"
#include "JSystem/J3DGraphAnimator/J3DModelData.h"
#include "JSystem/J3DGraphAnimator/J3DMtxBuffer.h"
#include "JSystem/JMath/JMATrigonometric.h"
#include "JSystem/JMath/JMath.h"
#include "dusk/interp/frame_interpolation.h"
#include "m_Do/m_Do_ext.h"
#include "runtime/fast_joints.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <random>
#include <vector>
#if defined(__SSE2__)
#include <xmmintrin.h>
#endif

// What the rest of the game's libraries would bring.
alignas(16) unsigned char sys_storage[sizeof(J3DSys)] asm("j3dSys");
DUSK_GAME_DATA Mtx J3DSys::mCurrentMtx;
DUSK_GAME_DATA Vec J3DSys::mCurrentS;
DUSK_GAME_DATA Vec J3DSys::mParentS;
J3DAnmBase::J3DAnmBase(s16) {}
J3DAnmBase::~J3DAnmBase() {}
J3DAnmTransform::J3DAnmTransform(s16 frames, f32*, s16*, f32*) : J3DAnmBase(frames) {}
void J3DFrameCtrl::init(s16) {}
J3DFrameCtrl::~J3DFrameCtrl() {}
void J3DModel::setAnmMtx(int joint, Mtx m) {mMtxBuffer->setAnmMtx(joint, m);}

extern "C" {
extern int twv_fast_mtx_mode, twv_fast_joints_mode;
unsigned char twv_j3d_probe_mode = 0;
}
namespace {
unsigned long models = 0, quaternions = 0, verified = 0, wrong = 0;
std::mt19937 rng;
int below(int n) {return int(rng() % unsigned(n));}
float real(float range) {return std::uniform_real_distribution<float>(-range, range)(rng);}
}
extern "C" int twv_vita_fast_actor_mode(int) {return 0;}
extern "C" void twv_vita_fast_actor_count(int which, int fast, int mismatch) {
    if (which != 21) {assert(which == 4 && mismatch == 0); return;}
    models += fast == 1, quaternions += fast == 2;
    if (mismatch >= 0) ++verified, wrong += unsigned(mismatch);
}

namespace {
struct Hash {
    std::uint64_t value = 14695981039346656037ull;
    void add(const void* data, std::size_t bytes) {
        for (std::size_t i = 0; i < bytes; ++i) value = (value ^ static_cast<const unsigned char*>(data)[i]) * 1099511628211ull;
    }
} seen;

// Numbers that are the same for the same questions, whatever was asked before.
std::uint32_t mixed(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
    std::uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^ (c + 1u) * 0xC2B2AE3Du;
    h = (h ^ h >> 15) * 0x2C1B3C6Du;
    h = (h ^ h >> 12) * 0x297A2D39u;
    return h ^ h >> 15;
}
void transform(std::uint32_t animation, std::uint32_t frame, std::uint32_t joint, J3DTransformInfo* out) {
    const auto number = [&](std::uint32_t at) {return mixed(animation * 64 + at, frame, joint);};
    const auto scale = [&](std::uint32_t at) {return number(20) % 9 ? 1.0f : 0.25f + float(number(at) % 1000) / 500.0f;};
    out->mScale.x = scale(0), out->mScale.y = scale(1), out->mScale.z = scale(2);
    s16* const angles[3] = {&out->mRotation.x, &out->mRotation.y, &out->mRotation.z};
    for (int i = 0; i < 3; ++i) *angles[i] = s16(number(3 + i) % 5 ? number(6 + i) : number(6 + i) % 5 * 0x4000);
    f32* const move[3] = {&out->mTranslate.x, &out->mTranslate.y, &out->mTranslate.z};
    for (int i = 0; i < 3; ++i) *move[i] = number(9 + i) % 6 ? float(number(12 + i) % 200001) / 100.0f - 1000.0f : 0.0f;
}

struct Animation : J3DAnmTransform {
    std::uint32_t number, frame = 0;
    explicit Animation(std::uint32_t n) : J3DAnmTransform(0, nullptr, nullptr, nullptr), number(n) {}
    s32 getKind() const override {return 0;}
    void getTransform(u16 joint, J3DTransformInfo* out) const override {transform(number, frame, joint, out);}
};
struct Turn : mDoExt_McaMorfCallBack1_c { // as an actor that turns its head
    int execute(u16 joint, J3DTransformInfo* info) override {
        if (joint % 4 == 1) info->mRotation.y = s16(info->mRotation.y + 0x1234);
        if (joint % 7 == 2) info->mTranslate.x += 3.0f;
        return 1;
    }
};
struct Look : mDoExt_McaMorfCallBack2_c {
    void execute(u16 joint) override {seen.add(&joint, sizeof joint), seen.add(J3DSys::mCurrentMtx, sizeof(Mtx));}
};
typedef J3DMtxCalcNoAnm<J3DMtxCalcCalcTransformMaya, J3DMtxCalcJ3DSysInitMaya> Still;

void walkState() {
    seen.add(J3DSys::mCurrentMtx, sizeof(Mtx));
    seen.add(&J3DSys::mCurrentS, sizeof(Vec)), seen.add(&J3DSys::mParentS, sizeof(Vec));
}
int looks(J3DJoint*, int) {
    walkState();
    return 1;
}
int turns(J3DJoint* joint, int after) { // as an actor that turns its neck
    walkState();
    if (!after) {
        J3DSys::mCurrentMtx[0][1] += 0.25f, J3DSys::mCurrentMtx[1][3] -= 2.0f;
        J3DMtxCalc::getMtxBuffer()->setAnmMtx(joint->getJntNo(), J3DSys::mCurrentMtx);
    }
    return 1;
}
int leaves(J3DJoint* joint, int after) { // the next brother starts from another matrix
    walkState();
    if (after && joint->getJntNo() % 2) J3DSys::mCurrentMtx[2][3] += 1.0f, J3DSys::mParentS.y = 0.5f;
    return 1;
}

template <class T> T* blank() {return static_cast<T*>(std::calloc(1, sizeof(T)));}
constexpr int MostJoints = 48;
struct Model {
    J3DModelData* data;
    J3DModel* model;
    J3DMtxBuffer* buffer;
    int joints, side;
    J3DJoint* joint[MostJoints];
    Mtx matrix[MostJoints];
    u8 scale[MostJoints];
    J3DTransformInfo info[MostJoints];
    Quaternion quat[MostJoints];
    alignas(16) unsigned char morf[sizeof(mDoExt_McaMorf) + sizeof(mDoExt_McaMorfSO)];
    bool so;
    mDoExt_morf_c* base() {return reinterpret_cast<mDoExt_morf_c*>(morf);}
    mDoExt_McaMorfSO* own() {return reinterpret_cast<mDoExt_McaMorfSO*>(morf);}
};

void birth(Model& m) {
    m.data = blank<J3DModelData>(), m.model = blank<J3DModel>(), m.buffer = blank<J3DMtxBuffer>();
    m.joints = 1 + below(MostJoints), m.side = 0;
    J3DJointTree& tree = m.data->mJointTree;
    for (int i = 0; i < m.joints; ++i) {
        J3DJoint* const j = m.joint[i] = blank<J3DJoint>();
        j->mJntNo = u16(i), j->mScaleCompensate = u8(below(5) ? 1 : 0);
        std::memset(&j->mTransformInfo, 0xFF, sizeof j->mTransformInfo); // the padding too, as in the files
        transform(1000, 0, u32(i), &j->mTransformInfo);
        if (i) {
            J3DJoint* const parent = m.joint[below(3) ? i - 1 : below(i)];
            J3DJoint** at = &parent->mChild;
            while (*at) at = &(*at)->mYounger;
            *at = j;
        }
        const int kind = below(8);
        j->mCallBack = kind == 0 ? looks : kind == 1 ? turns : kind == 2 ? leaves : nullptr;
        if (i && below(12) == 0) j->mMtxCalc = new Still;
    }
    tree.mRootNode = m.joint[0], tree.mJointNodePointer = m.joint, tree.mJointNum = u16(m.joints);
    tree.mBasicMtxCalc = new Still;
    m.model->mModelData = m.data, m.model->mMtxBuffer = m.buffer;
    m.buffer->mJointTree = &tree, m.buffer->mpAnmMtx = m.matrix, m.buffer->mpScaleFlagArr = m.scale;
    m.so = below(2);
    if (m.so) new (m.morf) mDoExt_McaMorfSO(nullptr, nullptr, nullptr, nullptr, 0, 0, 0, 0, nullptr, 0, 0);
    else new (m.morf) mDoExt_McaMorf(nullptr, nullptr, nullptr, nullptr, 0, 0, 0, 0, 0, nullptr, 0, 0);
    // What create() does with a model.
    mDoExt_morf_c* const morf = m.base();
    static Turn turn;
    static Look look;
    mDoExt_McaMorfCallBack1_c* const first = below(3) ? nullptr : &turn;
    mDoExt_McaMorfCallBack2_c* const second = below(3) ? nullptr : &look;
    if (m.so) m.own()->mpCallback1 = first, m.own()->mpCallback2 = second, m.own()->mpSound = nullptr;
    else {
        auto* const other = reinterpret_cast<mDoExt_McaMorf*>(m.morf);
        other->mpCallback1 = first, other->mpCallback2 = second;
    }
    morf->mpModel = m.model, morf->mpAnm = new Animation(rng() % 1000);
    morf->mCurMorf = 1.0f, morf->mPrevMorf = 1.0f;
    const bool room = below(12) != 0; // the game's heap had some for it
    morf->mpTransformInfo = room ? m.info : nullptr, morf->mpQuat = room ? m.quat : nullptr;
    for (int i = 0; i < m.joints; ++i) {
        m.info[i] = m.joint[i]->mTransformInfo;
        const u16 left = u16(below(3)); // whatever the memory held
        std::memcpy(reinterpret_cast<char*>(&m.info[i]) + 0x12, &left, 2);
        JMAEulerToQuat(m.info[i].mRotation.x, m.info[i].mRotation.y, m.info[i].mRotation.z, &m.quat[i]);
    }
}

void calc(Model& m) {
    Mtx base;
    transform(2000, rng() % 1000, 0, reinterpret_cast<J3DTransformInfo*>(&base)); // any numbers
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 4; ++j) base[i][j] = real(j == 3 ? 2000 : 2);
    const Vec scale = below(4) ? Vec{1, 1, 1} : Vec{1.5f, 0.75f, 2.0f};
    j3dSys.mModel = m.model;
    m.joint[0]->setMtxCalc(m.base());
    m.data->mJointTree.calc(m.buffer, scale, base);
    walkState();
    seen.add(m.matrix, m.joints * sizeof(Mtx)), seen.add(m.scale, m.joints);
    if (m.base()->mpTransformInfo)
        for (int i = 0; i < m.joints; ++i) {
            seen.add(&m.info[i].mScale, sizeof(Vec)), seen.add(&m.info[i].mTranslate, sizeof(Vec));
            seen.add(&m.info[i].mRotation, sizeof(S16Vec));
        }
}

std::uint64_t play(unsigned seed, int which, int days) {
    twv_fast_joints_mode = which, models = quaternions = verified = wrong = 0;
    rng.seed(seed);
    seen = Hash();
    std::vector<std::unique_ptr<Model>> crowd;
    for (int day = 0; day < days; ++day) {
        if (crowd.size() < 30 && below(3) == 0) crowd.emplace_back(new Model), birth(*crowd.back());
        for (auto& each : crowd) {
            Model& m = *each;
            mDoExt_morf_c* const morf = m.base();
            const int event = below(30);
            if (event < 3) { // setAnm: another animation, most of the time after a fade
                morf->mpAnm = new Animation(rng() % 1000);
                const float fade = event ? float(1 + below(8)) : 0.0f;
                if (morf->mPrevMorf < 0.0f || fade == 0.0f) morf->mCurMorf = 1.0f;
                else morf->mCurMorf = 0.0f, morf->field_0x34 = 1.0f / fade;
                morf->mPrevMorf = morf->mCurMorf;
            } else if (event == 3) morf->mpAnm = nullptr;
            else if (event == 4 && m.so) m.own()->mMorfNone = !m.own()->mMorfNone;
            else if (event == 5 && m.so && morf->mpQuat) { // Midna turns back
                Quaternion turned, before;
                JMAEulerToQuat(0, -0x8000, 0, &turned);
                Quaternion* const at = &m.own()->getOldQuaternion()[below(m.joints)];
                before = *at;
                C_QUATMultiply(&turned, &before, at);
                seen.add(m.own()->getOldQuaternion(), m.joints * sizeof(Quaternion));
            } else if (event == 6 && m.so && morf->mpQuat)
                m.own()->getOldTransInfo()[below(m.joints)].mTranslate.z += 90.0f;
            if (morf->mCurMorf < 1.0f) { // frameUpdate
                morf->mPrevMorf = morf->mCurMorf;
                morf->mCurMorf = std::min(1.0f, morf->mCurMorf + morf->field_0x34);
            }
            if (morf->mpAnm) static_cast<Animation*>(morf->mpAnm)->frame += u32(below(4));
            if (below(10)) calc(m);
        }
    }
    return seen.value;
}

// The products and the copy, with zeros of both signs and results written over an input.
unsigned long products(float unit, int rounds) {
    unsigned long count = 0;
    const auto number = [unit] {
        const int kind = below(12);
        return kind == 0 ? 0.0f : kind == 1 ? -0.0f : unit * (kind == 2 ? float(below(5) - 2) : real(kind < 8 ? 2.0f : 5000.0f));
    };
    for (int round = 0; round < rounds; ++round) {
        Mtx m[3], expected[3], result[3];
        for (auto& each : m) for (auto& row : each) for (float& x : row) x = number();
        const int over = below(3); // 0 and 1: the result goes over that input
        std::memcpy(expected, m, sizeof m), std::memcpy(result, m, sizeof m);
        twv_fast_mtx_mode = 0;
        C_MTXConcat(expected[0], expected[1], expected[over]);
        twv_fast_mtx_mode = 1;
        C_MTXConcat(result[0], result[1], result[over]);
        assert(std::memcmp(expected, result, sizeof m) == 0);
        C_MTXCopy(m[0], result[2]);
        assert(std::memcmp(m[0], result[2], sizeof(Mtx)) == 0);
        // A joint's: its translation and rotation, then the product, and the same thing in one step.
        J3DTransformInfo info;
        s16* const angles = &info.mRotation.x;
        for (int i = 0; i < 3; ++i) angles[i] = s16(below(3) ? rng() : rng() % 8 * 0x2000);
        info.mTranslate.x = number(), info.mTranslate.y = number(), info.mTranslate.z = number();
        Mtx local, joint, copy;
        J3DGetTranslateRotateMtx(info, local);
        twv_fast_mtx_mode = 0;
        C_MTXConcat(m[0], local, expected[0]);
        const auto sinCos = [](s16 angle) {return &JMath::sincosTable_.table[u16(angle) >> 3].first;};
        std::memcpy(joint, m[0], sizeof joint);
        twv::vita::jointProduct(joint, sinCos(angles[0]), sinCos(angles[1]), sinCos(angles[2]), &info.mTranslate.x, joint, copy);
        assert(std::memcmp(expected[0], joint, sizeof joint) == 0 && std::memcmp(joint, copy, sizeof copy) == 0);
        ++count;
    }
    return count;
}
}

int main() {
    unsigned long made = products(1.0f, 200000);
#if defined(__SSE2__)
    // Numbers so small that their products and sums fall below 1.2e-38, which the console makes zero.
    const unsigned state = _mm_getcsr();
    _mm_setcsr(state | 0x8040);
    made += products(1e-19f, 200000);
    _mm_setcsr(state);
#endif
    unsigned long allModels = 0, allQuaternions = 0, allVerified = 0;
    for (const int fastProducts : {0, 1}) for (unsigned seed = 1; seed <= 12; ++seed) {
        twv_fast_mtx_mode = fastProducts;
        const std::uint64_t off = play(seed, 0, 160);
        assert(!models && !quaternions && !verified);
        const std::uint64_t on = play(seed, 1, 160);
        assert(on == off && models > 1000 && quaternions > 500 && !verified);
        allModels += models, allQuaternions += quaternions;
        const std::uint64_t checked = play(seed, 2, 160);
        assert(checked == off && !models && !quaternions && verified > 5000 && !wrong);
        allVerified += verified;
    }
    // Verify finds a rotation that somebody changed after the calc whose quaternion was left out.
    for (const bool defect : {false, true}) {
        play(5, 2, 0);
        Model m;
        do birth(m); while (!m.base()->mpTransformInfo || !m.base()->mpAnm);
        for (int i = 0; i < m.joints; ++i) m.joint[i]->mMtxCalc = nullptr;
        calc(m);
        if (defect) m.info[0].mRotation.x = s16(m.info[0].mRotation.x + 0x2000);
        m.base()->mCurMorf = 0.5f, m.base()->mPrevMorf = 0.0f;
        const unsigned long before = wrong;
        calc(m);
        assert(wrong == before + defect);
    }
    std::printf("fast_joints_test ok: %lu products, %lu models, %lu quaternions made for a fade, the same values; "
                "%lu joints verified, 0 wrong\n", made, allModels, allQuaternions, allVerified);
    std::fflush(stdout);
    std::_Exit(0); // the game files' own destructors are not for this
}
