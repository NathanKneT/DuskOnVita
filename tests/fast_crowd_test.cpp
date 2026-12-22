// patches/dusklight/0097 (--vita-fast-crowd): the game's own animated models (the patched m_Do_ext.cpp, J3DModel.cpp,
// J3DJoint.cpp and J3DJointTree.cpp), off, on and in verify over the same made-up days in a street. People of a few
// shared skeletons walk, stand, change animation with a fade or without, wait without a calc, are drawn now and then,
// and are calculated once or twice in a tick, as the passers and the townspeople are. Every matrix the game reads
// has to be the same: the first joints at every tick, all of them, their scale flags and the weighted matrices at a
// draw. Some models cannot leave anything for later, and with pictures made between two ticks nobody does. Then the
// defects verify is there for: it counts them, and the game goes on with the original's joints.
#include "JSystem/JSystem.h"
#include "JSystem/J3DGraphAnimator/J3DAnimation.h"
#include "JSystem/J3DGraphAnimator/J3DJointTree.h"
#include "JSystem/J3DGraphAnimator/J3DModel.h"
#include "JSystem/J3DGraphAnimator/J3DModelData.h"
#include "JSystem/J3DGraphAnimator/J3DMtxBuffer.h"
#include "JSystem/JMath/JMATrigonometric.h"
#include "JSystem/JMath/JMath.h"
#include "dusk/game_clock.h"
#include "dusk/interp/frame_interpolation.h"
#include "dusk/interp/vertex.h"
#include "m_Do/m_Do_ext.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <random>
#include <vector>

// What the rest of the game's libraries would bring.
alignas(16) unsigned char sys_storage[sizeof(J3DSys)] asm("j3dSys");
DUSK_GAME_DATA Mtx J3DSys::mCurrentMtx;
DUSK_GAME_DATA Vec J3DSys::mCurrentS;
DUSK_GAME_DATA Vec J3DSys::mParentS;
DUSK_GAME_DATA Mtx mDoMtx_stack_c::now;
J3DAnmBase::J3DAnmBase(s16 frames) {mFrame = 0.0f, mFrameMax = frames, mAttribute = 2;}
J3DAnmBase::~J3DAnmBase() {}
J3DAnmTransform::J3DAnmTransform(s16 frames, f32*, s16*, f32*) : J3DAnmBase(frames) {}
void J3DFrameCtrl::init(s16 end) {
    mAttribute = 2, mState = 0, mStart = 0, mEnd = end, mLoop = 0, mRate = 1.0f, mFrame = 0.0f;
}
void J3DFrameCtrl::update() {
    mFrame += mRate;
    if (mFrame >= float(mEnd)) mFrame = float(mStart);
}
J3DFrameCtrl::~J3DFrameCtrl() {}
void J3DFrameCtrl::setFrame(f32 frame) {mFrame = frame;}
void J3DFrameCtrl::setStart(s16 start) {mStart = start;}
void J3DFrameCtrl::setLoop(s16 loop) {mLoop = loop;}
void J3DFrameCtrl::setAttribute(u8 attribute) {mAttribute = attribute;}
void J3DAnmBase::setFrame(f32 frame) {mFrame = frame;}
void J3DVertexBuffer::init() {}
J3DVertexBuffer::~J3DVertexBuffer() {}
void J3DModelData::syncJ3DSysFlags() const {}
J3DDrawMtxData::J3DDrawMtxData() {}
J3DDrawMtxData::~J3DDrawMtxData() {}
int cLib_chaseF(f32* value, f32 target, f32 step) {
    *value = std::min(target, *value + step);
    return *value == target;
}
bool dusk::game_clock::is_sim_frame() {return false;} // entryDL: calcMaterial(), which reads here, and no more
static bool blending = false; // pictures between two ticks: every calc records its joints
bool dusk::interp::is_enabled() {return blending;}
void record(Mtx matrix);
void dusk::interp::record_final_mtx(Mtx matrix) {record(matrix);}
void dusk::interp::vertex::capture(J3DVertexBuffer*, const J3DDeformData*) {}

extern "C" {
extern int twv_fast_mtx_mode, twv_fast_joints_mode;
unsigned char twv_j3d_probe_mode = 0, twv_j3d_prof_on = 0, twv_actsub_on = 0;
int twv_offscreen_calc_skip(void*, void (*)(void*)) {return 0;}
}
namespace {
int mode = 0, weightsMode = 0;
bool successor = false;
unsigned long kept = 0, finished = 0, verified = 0, wrong = 0;
std::mt19937 rng;
int below(int n) {return int(rng() % unsigned(n));}
float real(float range) {return std::uniform_real_distribution<float>(-range, range)(rng);}
}
extern "C" int twv_vita_fast_actor_mode(int which) {return which == 22 ? mode : which == 19 ? weightsMode : 0;}
extern "C" void twv_vita_fast_actor_count(int which, int fast, int mismatch) {
    if (which != 22) {assert(mismatch <= 0); return;}
    kept += fast == 1, finished += fast == 2;
    if (mismatch >= 0) ++verified, wrong += unsigned(mismatch);
}
bool dusk::game_clock::vita_tick_has_successor() {return successor;}

namespace {
struct Hash {
    std::uint64_t value = 14695981039346656037ull;
    void add(const void* data, std::size_t bytes) {
        for (std::size_t i = 0; i < bytes; ++i) value = (value ^ static_cast<const unsigned char*>(data)[i]) * 1099511628211ull;
    }
} seen;
}
void record(Mtx matrix) {if (blending) seen.add(matrix, sizeof(Mtx));}
namespace {

// Numbers that are the same for the same questions, whatever was asked before.
std::uint32_t mixed(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
    std::uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^ (c + 1u) * 0xC2B2AE3Du;
    h = (h ^ h >> 15) * 0x2C1B3C6Du;
    h = (h ^ h >> 12) * 0x297A2D39u;
    return h ^ h >> 15;
}
void transform(std::uint32_t animation, float frame, std::uint32_t joint, J3DTransformInfo* out) {
    std::uint32_t bits;
    std::memcpy(&bits, &frame, 4);
    const auto number = [&](std::uint32_t at) {return mixed(animation * 64 + at, bits, joint);};
    const auto scale = [&](std::uint32_t at) {return number(20) % 9 ? 1.0f : 0.25f + float(number(at) % 1000) / 500.0f;};
    out->mScale.x = scale(0), out->mScale.y = scale(1), out->mScale.z = scale(2);
    out->mRotation.x = s16(number(6)), out->mRotation.y = s16(number(7)), out->mRotation.z = s16(number(8));
    out->mTranslate.x = float(number(12) % 20001) / 100.0f - 100.0f;
    out->mTranslate.y = float(number(13) % 20001) / 100.0f - 100.0f;
    out->mTranslate.z = float(number(14) % 20001) / 100.0f - 100.0f;
}
int defectAfter = -1; // the joints still read right; from then on they are not
struct Animation : J3DAnmTransform { // shared by everybody who plays it, as in the game
    std::uint32_t number;
    explicit Animation(std::uint32_t n) : J3DAnmTransform(s16(5 + n % 40), nullptr, nullptr, nullptr), number(n) {}
    s32 getKind() const override {return 0;}
    void getTransform(u16 joint, J3DTransformInfo* out) const override {
        transform(number, mFrame, joint, out);
        if (defectAfter == 0) out->mTranslate.y += 1.0f;
        if (defectAfter > 0) --defectAfter;
    }
};

template <class T> T* blank() {return static_cast<T*>(std::calloc(1, sizeof(T)));}
void bigEndian(const void* from, void* to, std::size_t words) {
    for (std::size_t i = 0; i < words; ++i) {
        std::uint32_t v;
        std::memcpy(&v, static_cast<const char*>(from) + i * 4, 4);
        v = __builtin_bswap32(v);
        std::memcpy(static_cast<char*>(to) + i * 4, &v, 4);
    }
}

constexpr int MostJoints = 24, Envelopes = 12;
struct Person;
struct Skeleton {
    J3DModelData* data;
    J3DJoint* joint[MostJoints];
    int joints;
    bool chain; // joints 0 to 3 follow each other
    std::vector<u8> mixes;
    std::vector<BE(u16)> index;
    std::vector<BE(f32)> weight;
    std::vector<BE(Mtx)> inverse;
};
struct Model : J3DModel {
    Person* owner = nullptr;
    void calcMaterial() override; // the draw
};
struct Person {
    Skeleton* skeleton;
    Model model;
    J3DMtxBuffer buffer;
    Mtx matrix[MostJoints], weights[Envelopes];
    u8 scale[MostJoints], weightScale[Envelopes];
    J3DTransformInfo info[MostJoints];
    Quaternion quat[MostJoints];
    alignas(16) unsigned char morf[sizeof(mDoExt_McaMorfSO)];
    int kind;    // 0 a passer, 1 one of the townspeople
    float turn;  // what its joints' callback adds: a constant of the person, as in the game's tables
    mDoExt_McaMorfSO* own() {return reinterpret_cast<mDoExt_McaMorfSO*>(morf);}
};
void Model::calcMaterial() {
    seen.add(owner->matrix, owner->skeleton->joints * sizeof(Mtx));
    seen.add(owner->scale, owner->skeleton->joints);
    seen.add(getWeightAnmMtx(0), Envelopes * sizeof(Mtx));
}
int callback(J3DJoint* joint, int after) {
    if (after) return 1;
    J3DModel* const model = j3dSys.getModel();
    const Person* const p = reinterpret_cast<const Person*>(model->getUserArea());
    if (p == nullptr) return 1;
    MtxP const m = mDoMtx_stack_c::now;
    MTXCopy(model->getAnmMtx(joint->getJntNo()), m);
    m[0][3] += p->turn, m[1][1] *= 1.0f + p->turn / 64.0f;
    model->setAnmMtx(joint->getJntNo(), m);
    MTXCopy(m, J3DSys::mCurrentMtx);
    return 1;
}
void readsAll(J3DModel* model, u32) {
    seen.add(model->getAnmMtx(0), MostJoints / 2 * sizeof(Mtx));
}

typedef J3DMtxCalcNoAnm<J3DMtxCalcCalcTransformMaya, J3DMtxCalcJ3DSysInitMaya> Still;
void build(Skeleton& s, int number) {
    s.data = blank<J3DModelData>(), s.data->mFlags = 0x10;
    s.joints = number % 4 == 3 ? 4 + below(3) : 19 + below(3);
    s.chain = number % 5 != 4;
    for (int i = 0; i < s.joints; ++i) {
        J3DJoint* const j = s.joint[i] = blank<J3DJoint>();
        j->mJntNo = u16(i), j->mScaleCompensate = u8(below(5) ? 1 : 0), j->mCallBack = callback;
        transform(1000 + number, 0, u32(i), &j->mTransformInfo);
        if (i == 0) continue;
        const int parent = i <= 3 ? (s.chain ? i - 1 : 0) : below(3) ? i - 1 : below(i);
        J3DJoint** at = &s.joint[parent]->mChild;
        while (*at) at = &(*at)->mYounger;
        *at = j;
    }
    for (int i = 0; i < s.joints; ++i) {
        Mtx host;
        for (auto& row : host) for (float& x : row) x = real(2);
        s.inverse.emplace_back();
        bigEndian(host, static_cast<void*>(&s.inverse.back()), 12);
    }
    for (int e = 0; e < Envelopes; ++e) {
        s.mixes.push_back(u8(1 + below(4)));
        for (int k = 0; k < s.mixes.back(); ++k) {
            BE(u16) joint;
            BE(f32) weight;
            joint = u16(below(s.joints)), weight = std::fabs(real(1));
            s.index.push_back(joint), s.weight.push_back(weight);
        }
    }
    J3DJointTree& tree = *new (&s.data->mJointTree) J3DJointTree;
    tree.mRootNode = s.joint[0], tree.mJointNodePointer = s.joint, tree.mJointNum = u16(s.joints);
    tree.mBasicMtxCalc = new Still;
    tree.mWEvlpMtxNum = Envelopes, tree.mWEvlpMixMtxNum = s.mixes.data(), tree.mWEvlpMixMtxIndex = s.index.data();
    tree.mWEvlpMixWeight = s.weight.data(), tree.mInvJointMtx = s.inverse.data();
}
std::vector<Skeleton>& skeletons = *new std::vector<Skeleton>;
std::vector<Animation*> animations;

void birth(Person& p) {
    p.skeleton = &skeletons[below(int(skeletons.size()))];
    p.kind = below(2), p.turn = real(4);
    p.model.owner = &p, p.model.mModelData = p.skeleton->data, p.model.mMtxBuffer = &p.buffer;
    p.model.mBaseScale = Vec{1, 1, 1}, p.model.setUserArea(uintptr_t(&p));
    if (below(12) == 0) p.model.mCalcCallBack = readsAll; // a model whose calc does more
    p.buffer.mJointTree = &p.skeleton->data->mJointTree;
    p.buffer.mpAnmMtx = p.matrix, p.buffer.mpScaleFlagArr = p.scale;
    p.buffer.mpWeightEvlpMtx = p.weights, p.buffer.mpEvlpScaleFlagArr = p.weightScale;
    std::memset(p.matrix, 0, sizeof p.matrix), std::memset(p.scale, 0, sizeof p.scale);
    std::memset(p.morf, 0xA5, sizeof p.morf); // whatever the heap held
    mDoExt_McaMorfSO* const morf = new (p.morf) mDoExt_McaMorfSO(nullptr, nullptr, nullptr, nullptr, 0, 0, 0, 0, nullptr, 0, 0);
    // What create() does with a model.
    morf->mpModel = &p.model, morf->mpCallback1 = nullptr, morf->mpCallback2 = nullptr, morf->mpSound = nullptr;
    morf->mpTransformInfo = p.info, morf->mpQuat = p.quat;
    morf->offTranslate();
    cXyz scale(1.0f, 0.9f, 1.1f);
    morf->setTranslateScale(scale);
    morf->setAnm(animations[below(int(animations.size()))], -1, 0.0f, 1.0f, 0.0f, -1.0f);
    for (int i = 0; i < p.skeleton->joints; ++i) {
        p.info[i] = p.skeleton->joint[i]->mTransformInfo;
        std::memset(reinterpret_cast<char*>(&p.info[i]) + 0x12, 0, 2);
        JMAEulerToQuat(p.info[i].mRotation.x, p.info[i].mRotation.y, p.info[i].mRotation.z, &p.quat[i]);
    }
}
void look(Person& p, int first) { // setAttention reads the head, lookat the joints before it too
    for (int i = first; i <= 3; ++i) seen.add(p.model.getAnmMtx(i), sizeof(Mtx));
    MTXCopy(p.model.getAnmMtx(3), mDoMtx_stack_c::now);
}
void execute(Person& p) {
    mDoExt_McaMorfSO* const morf = p.own();
    const int event = below(40);
    if (event < 5) { // another animation, most of the time after a fade
        const float fade = event ? float(1 + below(12)) : 0.0f;
        const float speed = below(4) ? 1.0f : 0.5f;
        morf->setAnm(animations[below(int(animations.size()))], -1, fade, speed, float(below(3)), -1.0f);
    } else if (event == 5) morf->setPlaySpeed(below(3) ? real(1) + 1.0f : 0.0f);
    else if (event == 6) morf->setMorf(float(below(8))); // a fade with the same animation
    if (below(50) == 0) seen.add(morf->getOldQuaternion(), p.skeleton->joints * sizeof(Quaternion));
    if (below(9) == 0) { // it waits: no calc in this tick, and what it left stays
        if (below(2)) morf->play(0, 0);
        return;
    }
    morf->play(0, 0);
    Mtx base;
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 4; ++j) base[i][j] = real(j == 3 ? 2000 : 2);
    if (below(3)) p.model.setBaseTRMtx(base);
    morf->modelCalcHead(3);
    look(p, 3);
    if (p.kind == 1) {
        look(p, 1);
        morf->modelCalcHead(3, true);
        look(p, 3);
    }
}

// What everybody shares: whose calculator the first joint has, the animation's frame, the matrix stack.
void shared(const std::vector<std::unique_ptr<Person>>& street) {
    for (const Skeleton& s : skeletons) for (std::size_t i = 0; i < street.size(); ++i)
        if (s.joint[0]->getMtxCalc() == street[i]->own()) seen.add(&i, sizeof i);
    for (const Animation* a : animations) seen.add(&a->mFrame, 4);
    seen.add(mDoMtx_stack_c::now, sizeof(Mtx));
}
std::vector<std::unique_ptr<Person>>& dead = *new std::vector<std::unique_ptr<Person>>; // their heap stays, as in the game
std::uint64_t play(unsigned seed, int which, int days) {
    mode = which, kept = finished = verified = wrong = 0;
    rng.seed(seed);
    seen = Hash();
    for (Skeleton& s : skeletons) s.joint[0]->setMtxCalc(nullptr);
    for (Animation* a : animations) a->mFrame = 0.0f;
    std::memset(mDoMtx_stack_c::now, 0, sizeof(Mtx));
    std::vector<std::unique_ptr<Person>> street;
    for (int day = 0; day < days; ++day) {
        if (street.size() < 40 && below(3) == 0) street.emplace_back(new Person), birth(*street.back());
        if (below(60) == 0) { // another place
            for (auto& each : street) dead.push_back(std::move(each));
            street.clear();
            for (Skeleton& s : skeletons) s.joint[0]->setMtxCalc(nullptr);
        }
        const int ticks = 1 + below(2);
        for (int tick = 0; tick < ticks; ++tick) {
            successor = tick + 1 < ticks;
            for (auto& each : street) execute(*each);
            for (auto& each : street) if (below(5) == 0) {
                each->own()->entryDL();
                if (below(6) == 0) each->own()->entryDL(); // twice changes nothing
                shared(street);
            }
        }
    }
    for (auto& each : street) dead.push_back(std::move(each));
    return seen.value;
}
std::unique_ptr<Person> somebody() {
    auto p = std::make_unique<Person>();
    do {
        if (p->skeleton) dead.push_back(std::move(p)), p = std::make_unique<Person>();
        birth(*p);
    } while (!p->skeleton->chain || p->skeleton->joints < 5 || p->model.mCalcCallBack);
    p->own()->play(0, 0);
    return p;
}
struct Pose { // all that the game reads of somebody
    std::vector<unsigned char> bytes;
    explicit Pose(Person& p) {
        const auto add = [&](const void* data, std::size_t n) {
            bytes.insert(bytes.end(), static_cast<const unsigned char*>(data), static_cast<const unsigned char*>(data) + n);
        };
        for (int i = 0; i < p.skeleton->joints; ++i) {
            add(p.matrix[i], sizeof(Mtx)), add(&p.scale[i], 1), add(&p.info[i].mScale, 12), add(&p.info[i].mRotation, 6);
            add(&p.info[i].mTranslate, 12), add(&p.quat[i], 16);
        }
        add(p.model.getWeightAnmMtx(0), Envelopes * sizeof(Mtx));
    }
    bool operator==(const Pose& other) const {return bytes == other.bytes;}
};
}

int main() {
    rng.seed(97);
    skeletons.resize(10);
    for (int i = 0; i < 10; ++i) build(skeletons[i], i);
    for (int i = 0; i < 25; ++i) animations.push_back(new Animation(std::uint32_t(i)));
    unsigned long allKept = 0, allFinished = 0, allVerified = 0;
    static const int others[][3] = {{0, 0, 0}, {1, 1, 0}, {0, 0, 1}, {1, 1, 1}, {1, 2, 2}, {0, 2, 1}}; // the other switches
    for (const auto& other : others) for (unsigned seed = 1; seed <= 3; ++seed) {
        twv_fast_mtx_mode = other[0], twv_fast_joints_mode = other[1], weightsMode = other[2];
        const std::uint64_t off = play(seed, 0, 220);
        assert(!kept && !finished && !verified);
        const std::uint64_t on = play(seed, 1, 220);
        assert(on == off);
        assert(kept > 400 && finished > 100 && finished < kept && !verified);
        allKept += kept, allFinished += finished;
        const std::uint64_t checked = play(seed, 2, 220);
        assert(checked == off && !kept && !finished && verified > 800);
        assert(!wrong);
        allVerified += verified;
    }
    twv_fast_mtx_mode = twv_fast_joints_mode = weightsMode = 0;
    // With pictures between two ticks every calc records every joint: the same ones, so nothing is left for later.
    blending = true;
    for (unsigned seed = 1; seed <= 2; ++seed) {
        const std::uint64_t off = play(seed, 0, 120);
        for (const int which : {1, 2}) {
            assert(play(seed, which, 120) == off);
            assert(!kept && !finished && !verified);
        }
    }
    blending = false;
    // Verify finds a base matrix that somebody changed between the calc and the draw, and a joint that comes out
    // otherwise in the calc of the first joints, in the second calc of a tick, or at the draw.
    enum {None, Base, Head, Again, Draw};
    for (const int defect : {None, Base, Head, Again, Draw}) for (const int joints : {0, 1}) {
        play(3, 2, 0);
        twv_fast_joints_mode = joints;
        const auto p = somebody();
        const int all = p->skeleton->joints;
        if (defect == Head) defectAfter = all;
        p->own()->modelCalcHead(3);
        defectAfter = -1;
        assert(verified == 1 && wrong == unsigned(defect == Head));
        if (defect == Again) defectAfter = 0;
        p->own()->modelCalcHead(3, true);
        defectAfter = -1;
        assert(verified == 2 && wrong == unsigned(defect == Head || defect == Again));
        const Pose original(*p);
        if (defect == Base) p->model.getBaseTRMtx()[0][3] += 1.0f;
        if (defect == Draw) defectAfter = 0;
        p->own()->entryDL();
        defectAfter = -1;
        assert(verified == 3);
        // The second calc's defect is in what the game reads, so the draw's comparison finds it as well.
        assert(wrong == unsigned(defect != None) + unsigned(defect == Again));
        assert(joints || Pose(*p) == original);
        dead.push_back(std::move(const_cast<std::unique_ptr<Person>&>(p)));
    }
    twv_fast_joints_mode = 0;
    // The first joints' defect: what the game reads after it is the original's.
    {
        play(4, 0, 0);
        const auto p = somebody();
        p->own()->modelCalcHead(3);
        const Pose original(*p);
        mode = 2, defectAfter = p->skeleton->joints;
        p->own()->modelCalcHead(3);
        defectAfter = -1;
        assert(verified == 1 && wrong == 1 && Pose(*p) == original);
        mode = 1; // another animation than the one of the calc, and the pose by itself: both make first what was left
        p->own()->modelCalcHead(3);
        assert(kept == 1 && finished == 0 && !(Pose(*p) == original));
        J3DAnmTransform* const now = p->own()->getAnm();
        p->own()->changeAnm(animations[(static_cast<Animation*>(now)->number + 1) % 25]);
        assert(finished == 1 && Pose(*p) == original);
        p->own()->changeAnm(now);
        p->own()->modelCalcHead(3);
        assert(p->own()->getOldTransInfo() == p->info && finished == 2 && Pose(*p) == original);
        dead.push_back(std::move(const_cast<std::unique_ptr<Person>&>(p)));
    }
    // A hundred people at once: each of them is compared at its calc and at its draw.
    play(5, 2, 0);
    std::vector<std::unique_ptr<Person>> crowd;
    for (int i = 0; i < 100; ++i) crowd.push_back(somebody());
    for (auto& each : crowd) each->own()->modelCalcHead(3);
    for (auto& each : crowd) each->own()->entryDL();
    assert(verified == 200 && wrong == 0);
    std::printf("fast_crowd_test ok: %lu calcs stopped at the head, %lu finished for a draw or a fade, the same matrices; "
                "%lu verified, 0 wrong\n", allKept, allFinished, allVerified);
    std::fflush(stdout);
    std::_Exit(0); // the game files' own destructors are not for this
}
