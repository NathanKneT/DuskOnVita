#pragma once
#include "../internal.hpp"
#include <dolphin/gx.h>
#include <cmath>
#define M_PIF 3.14159265358979323846f
#include "light_object.inc" // GXLightObj_ and GX_LARGE_NUMBER, cut out of the real header
namespace aurora {
template <typename T> struct Vec4 {T x, y, z, w;};
template <typename T> struct Mat4x4 {
  T m[4][4];
  const T* operator[](int i) const {return m[i];}
};
namespace gx {struct GXState {}; inline GXState g_gxState;}
}
