// patches/dusklight/0087 (--vita-fast-anim-keys): Dusklight's own J3DAnmTransformKey::calcTransform with
// random curves of both key layouts, against the integer key search: the same transform, bit for bit.
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <vector>
#include "JSystem/JSystem.h"
#include "JSystem/J3DGraphAnimator/J3DAnimation.h"
#include "JSystem/J3DGraphBase/J3DTransform.h"

// Frame interpolation's bookkeeping, which the constructor and the destructor call.
class J3DAnmBase;
namespace dusk::interp::material {void reset(const J3DAnmBase*) {}}

static int sMode = 0;
static unsigned long sFast = 0, sVerified = 0, sDifferent = 0;
extern "C" int twv_vita_fast_actor_mode(int which) {assert(which == 15); return sMode;}
extern "C" void twv_vita_fast_actor_count(int which, int fast, int mismatch) {
  assert(which == 15);
  if (fast) ++sFast;
  if (mismatch >= 0) ++sVerified, sDifferent += mismatch;
}

namespace {
std::mt19937 rng(87);
int below(int n) {return int(rng() % unsigned(n));}
float real(float range) {return (float(rng()) / 4294967296.0f * 2 - 1) * range;}

template <class T> struct Values {
  std::vector<T> data;
  // A curve of n keys; the times rise, now and then two are the same. Its place in the table.
  u16 curve(int n, int type, std::vector<float>& times) {
    const std::size_t at = data.size();
    if (n == 1) data.push_back(T(real(300)));
    if (n < 2) return u16(at);
    float time = below(4) == 0 ? real(20) : 0.0f;
    for (int key = 0; key < n; ++key) {
      data.push_back(T(time));
      times.push_back(float(data.back()));
      for (int i = 0; i < (type ? 3 : 2); ++i) data.push_back(T(real(300)));
      const bool whole = sizeof(T) == 2 || below(2);
      if (below(40)) time += whole ? float(1 + below(9)) : 0.01f + std::fabs(real(9));
    }
    return u16(at);
  }
};
bool same(const J3DTransformInfo& a, const J3DTransformInfo& b) {
  return !std::memcmp(&a.mScale, &b.mScale, 12) && !std::memcmp(&a.mRotation, &b.mRotation, 6) &&
         !std::memcmp(&a.mTranslate, &b.mTranslate, 12);
}
}

int main() {
  unsigned long transforms = 0, original = 0;
  for (int round = 0; round < 3000; ++round) {
    const int joints = 1 + below(5);
    Values<f32> scales, translates;
    Values<s16> rotations;
    std::vector<float> times;
    std::vector<J3DAnmTransformKeyTable> tables(std::size_t(joints * 3));
    const auto keys = [] {const int k = below(5); return k == 0 ? 0 : k == 1 ? 1 : 2 + below(k == 2 ? 3 : 60);};
    for (J3DAnmTransformKeyTable& t : tables) {
      const auto info = [&](J3DAnmKeyTableBase& base, auto& values) {
        const int n = keys(), type = below(2);
        base.mMaxFrame = u16(n);
        base.mType = u16(type);
        base.mOffset = values.curve(n, type, times);
      };
      info(t.mScaleInfo, scales);
      info(t.mRotationInfo, rotations);
      info(t.mTranslateInfo, translates);
    }
    scales.data.push_back(0), rotations.data.push_back(0), translates.data.push_back(0);
    J3DAnmTransformKey anm;
    anm.mScaleData = scales.data.data();
    anm.mRotData = rotations.data.data();
    anm.mTransData = translates.data.data();
    anm.mAnmTable = tables.data();
    anm.mDecShift = below(3);
    for (int n = 0; n < 60; ++n) {
      // On a key, just beside one, between two, past the ends, and what a frame should never be.
      float frame = n < 20 && !times.empty() ? times[std::size_t(below(int(times.size())))] : std::fabs(real(350));
      if (n < 10) frame = std::nextafterf(frame, n & 1 ? 1e9f : -1e9f);
      if (n == 20) frame = -0.0f;
      if (n == 21) frame = 0.0f;
      if (n == 22) frame = -real(30);
      if (n == 23) frame = 8388608.0f;
      if (n == 24) frame = std::numeric_limits<float>::infinity();
      if (n == 25) frame = std::numeric_limits<float>::quiet_NaN();
      if (n == 26) frame = 1e-40f;
      const u16 joint = u16(below(joints));
      J3DTransformInfo out[3];
      std::memset(out, 0xA5, sizeof out);
      const unsigned long fast = sFast;
      for (sMode = 0; sMode < 3; ++sMode) anm.calcTransform(frame, joint, &out[sMode]);
      if (sFast == fast) ++original;
      assert(same(out[0], out[1]) && same(out[0], out[2]) && sDifferent == 0);
      ++transforms;
    }
  }
  assert(sFast + original == transforms && sVerified == sFast && original < transforms / 5);
  std::printf("fast_anim_keys_test ok: %lu transforms, %lu left to the original\n", transforms, original);
}
