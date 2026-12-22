// patches/dusklight/0089 (--vita-fast-hidden-shadow): the game's own realPolygonCheck and
// dDlst_shadowReal_c::draw (cut from the patched d_drawlist.cpp), off, on and in verify over the same
// ticks: up to eight shadows per tick on a ground that moves every tick, and the painter after the last
// tick of each frame. What it paints has to be the same triangles, and nothing it paints may be missing.
// Then frames whose painter comes without the tick that was announced: on, the triangles are made there.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#define private public
#define protected public
#include "SSystem/SComponent/c_bg_s_shdw_draw.h"
#include "d/d_com_inf_game.h"
#include "d/d_drawlist.h"
#include "d/d_vita_shadow_fast.h"
#include "dusk/game_clock.h"
#include "dusk/interp/frame_interpolation.h"
#include "m_Do/m_Do_lib.h"
#undef private
#undef protected
#include "SSystem/SComponent/c_bg_s_shdw_draw.cpp"

static int sMode = 0;
static bool sSuccessor = false, sCapture = false;
static unsigned long sLeft = 0, sVerified = 0, sMissing = 0, sWalks = 0;
extern "C" int twv_vita_fast_actor_mode(int which) {assert(which == 16); return sMode;}
extern "C" void twv_vita_fast_actor_count(int which, int fast, int mismatch) {
  assert(which == 16 && (sMode != 0) && (fast == 0 || sMode == 1));
  sLeft += fast != 0;
  if (mismatch >= 0) ++sVerified, sMissing += mismatch;
}
bool dusk::game_clock::vita_tick_has_successor() {return sSuccessor;}
bool dMw_isCapturePending() {return sCapture;}
extern "C" int twv_vita_fast_shadow_collect_mode() {return 0;}
extern "C" void twv_vita_fast_shadow_collect_report(uint32_t, int, int) {}
dVitaShadowFast_c* g_dVitaShadowFast = nullptr;
bool dusk::interp::lookup_replacement(const void*, f32 (*)[4]) {return false;}
static const void* getInterpKey(const void* key, int) {return key;}

#define EMPTY(type) type::type() {} type::~type() {}
EMPTY(cBgS_PolyInfo) EMPTY(cBgS_Chk) EMPTY(dBgS_PolyPassChk) EMPTY(dBgS_GrpPassChk) EMPTY(dBgS_Chk)

// The ground: triangles that move with every tick, given to the callback until it wants no more.
static std::vector<cBgD_Vtx_t> sGround;
static std::vector<cM3dGPla> sPlanes;
static int sTick = 0;
dBgS& dComIfG_Bgsp() {alignas(16) static unsigned char bgs[16]; return *reinterpret_cast<dBgS*>(bgs);}
void cBgS::ShdwDraw(cBgS_ShdwDraw* walk) {
  ++sWalks;
  std::vector<cBgD_Vtx_t> now = sGround;
  for (auto& v : now) v.y += float(sTick % 1000) * 0.125f;
  const cXyz* lo = walk->GetBndP()->GetMinP(); const cXyz* hi = walk->GetBndP()->GetMaxP();
  for (std::size_t i = 0; i < sPlanes.size(); ++i) {
    if (now[i * 3].x < lo->x - 400 || now[i * 3].x > hi->x + 400) continue;
    if (!walk->mCallbackFun(walk, now.data(), int(i * 3), int(i * 3 + 1), int(i * 3 + 2), &sPlanes[i])) return;
  }
}
static int sHidden = 0; // shadows out of the view, one in this many
f32 mDoLib_clipper::mSystemFar, mDoLib_clipper::mFovyRate;
J3DUClipper mDoLib_clipper::mClipper;
void J3DUClipper::init() {}
void J3DUClipper::calcViewFrustum() {}
int J3DUClipper::clip(f32 const (*)[4], Vec* a, Vec*) const {return sHidden && int(std::fabs(a->x)) % sHidden == 0;}
void cM3dGAab::Set(const cXyz* lo, const cXyz* hi) {mMin = *lo, mMax = *hi;}
alignas(16) static unsigned char sSys[sizeof(J3DSys)] asm("j3dSys");

// The painter's vertices.
static std::vector<float> sPainted;
extern "C" {
void PSVECAdd(const Vec* a, const Vec* b, Vec* c) {c->x = a->x + b->x, c->y = a->y + b->y, c->z = a->z + b->z;}
void C_VECScale(const Vec* a, Vec* b, f32 by) {b->x = a->x * by, b->y = a->y * by, b->z = a->z * by;}
f32 C_VECDotProduct(const Vec* a, const Vec* b) {return a->x * b->x + a->y * b->y + a->z * b->z;}
void GXSetTevColor(GXTevRegID, GXColor) {}
void GXCallDisplayList(const void*, u32) {}
void GXSetTevOrder(GXTevStageID, GXTexCoordID, GXTexMapID, GXChannelID) {}
void GXClearVtxDesc() {}
void GXSetVtxDesc(GXAttr, GXAttrType) {}
void GXSetVtxAttrFmt(GXVtxFmt, GXAttr, GXCompCnt, GXCompType, u8) {}
void GXSetCurrentMtx(u32) {}
void GXLoadTexMtxImm(const void*, u32, GXTexMtxType) {}
void GXBegin(GXPrimitive, GXVtxFmt, u16 n) {sPainted.push_back(float(n));}
void GXPosition3f32(f32 x, f32 y, f32 z) {sPainted.insert(sPainted.end(), {x, y, z});}
void GXEnd() {}
}
static u8 l_shadowProjMat[0x40];

#include "hidden_shadow.inc"

struct Shadow {cXyz center, light; f32 radius, height;};
struct Tick {bool successor, capture, painted; std::vector<Shadow> shadows;};

int main() {
  std::mt19937 rng(89);
  const auto below = [&](int n) {return int(rng() % unsigned(n));};
  const auto real = [&](float r) {return std::uniform_real_distribution<float>(-r, r)(rng);};
  for (int i = 0; i < 900; ++i) {
    const float x = real(1000), z = real(1000), y = real(40);
    for (int k = 0; k < 3; ++k) {
      cBgD_Vtx_t v;
      v.x = x + real(200), v.y = y + real(20), v.z = z + real(200);
      sGround.push_back(v);
    }
    cM3dGPla plane;
    cXyz up(real(0.4f), 1.0f, real(0.4f));
    const float n = std::sqrt(up.x * up.x + up.y * up.y + up.z * up.z);
    plane.mNormal = cXyz(up.x / n, up.y / n, up.z / n);
    plane.mD = -(plane.mNormal.x * x + plane.mNormal.y * y + plane.mNormal.z * z);
    sPlanes.push_back(plane);
  }
  const auto day = [&](bool broken) {
    std::vector<Tick> ticks;
    while (ticks.size() < 4000) {
      const int inFrame = 1 + below(2);
      const std::size_t shadows = below(9);
      for (int t = 0; t < inFrame; ++t) {
        Tick tick{t + 1 < inFrame, below(20) == 0, t + 1 == inFrame, {}};
        if (tick.capture) tick.painted = true; // a menu's picture of the screen, painted after this tick
        if (broken && tick.successor && below(3) == 0) tick.painted = true; // the announced tick never comes
        for (std::size_t s = 0; s < shadows + below(2) && s < 8; ++s) {
          Shadow w{cXyz(real(900), real(60), real(900)), cXyz(real(0.5f), -1, real(0.5f)), 60 + real(50), 100};
          tick.shadows.push_back(w);
        }
        const bool stop = tick.painted;
        ticks.push_back(tick);
        if (stop) break;
      }
    }
    return ticks;
  };
  const auto run = [&](const std::vector<Tick>& ticks, int mode) {
    std::vector<unsigned char> storage(sizeof(dDlst_shadowReal_c) * 8 + 16);
    auto* reals = reinterpret_cast<dDlst_shadowReal_c*>((reinterpret_cast<std::uintptr_t>(storage.data()) + 15) & ~std::uintptr_t(15));
    for (int i = 0; i < 8; ++i) new (&reals[i].mShadowRealPoly) dDlst_shadowRealPoly_c;
    for (auto& entry : s_missingGround) entry.poly = nullptr; // the game's eight shadows never move
    sMode = mode, sTick = 0, sLeft = sVerified = sMissing = sWalks = 0;
    std::vector<std::vector<float>> frames;
    for (const Tick& tick : ticks) {
      ++sTick;
      sSuccessor = tick.successor, sCapture = tick.capture;
      std::vector<int> used;
      for (std::size_t s = 0; s < tick.shadows.size(); ++s) {
        Shadow shadow = tick.shadows[s];
        reals[s].mShadowRealPoly.reset();
        if (realPolygonCheck(&shadow.center, shadow.radius, shadow.height, &shadow.light, &reals[s].mShadowRealPoly)) used.push_back(int(s));
        shadow.center = shadow.light = cXyz(0, 0, 0); // the caller's vectors are gone by the painter
      }
      if (!tick.painted) continue;
      sPainted.clear();
      for (int s : used) reals[s].draw();
      frames.push_back(sPainted);
    }
    return frames;
  };
  for (int round = 0; round < 3; ++round) {
    sHidden = round ? 5 : 0;
    const auto ticks = day(false);
    const auto expected = run(ticks, 0);
    const unsigned long walks = sWalks;
    std::size_t values = 0;
    for (const auto& frame : expected) values += frame.size();
    assert(values > 100000 && !sLeft && !sVerified);
    assert(run(ticks, 1) == expected);
    assert(sLeft > 2000 && sWalks == walks - sLeft && !sMissing);
    const unsigned long left = sLeft;
    assert(run(ticks, 2) == expected);
    assert(sVerified == left && sWalks == walks && !sMissing && !sLeft);
    const auto broken = day(true);
    const auto wanted = run(broken, 0);
    const unsigned long all = sWalks;
    assert(run(broken, 1) == wanted);
    assert(sMissing > 200 && sWalks == all - sLeft + sMissing);
    const unsigned long missing = sMissing;
    assert(run(broken, 2) == wanted && sMissing == missing && sWalks == all);
    if (round == 2) std::printf("fast_hidden_shadow_test ok: %lu of %lu collections left out, %zu values painted the same; "
                                "%lu made by the painter when the next tick did not come\n", left, walks, values, missing);
  }
}
