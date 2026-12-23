// patches/dusklight/0108 and 0109 (--vita-fast-particles): emitters of every kind, drawn by the game's own
// JPAEmitterManager::draw, JPAResource and JPABaseShape. First as the game does it, one draw per particle; then
// with Dusklight's batch, the switch off, on and in verify. Each draw is read back as the GPU would see it: where
// the corners are, the colour the TEV makes there of made-up texels (which depend on the texture and the place in
// it, for all the textures), and the state around. The same quads must come out: in the same order, but where they
// only add to the picture and each texture is drawn at once; there, in the same order within each texture.
#include <algorithm>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>
#define private public
#define protected public
#include "JSystem/JSystem.h"
#include "JParticle/JPAEmitterManager.cpp"
#include "JParticle/JPABaseShape.cpp"
#include "JParticle/JPAExTexShape.cpp"
#include "JParticle/JPAResource.cpp"
#undef private
#undef protected

namespace {
std::mt19937 rng(108);
int below(int n) {return int(rng() % unsigned(n));}
float real(float range) {return (float(rng()) / 4294967296.0f * 2 - 1) * range;}

// The GX state, one row of words per register and selector.
enum Reg {
  NumChans, NumTexGens, NumTevStages, NumIndStages, CullMode, CoPlanar, ChanCtrl, CurrentMtx, TexGen, TexOffsets, TexMap,
  TevOrder, TevColor, ColorIn, ColorOp, AlphaIn, AlphaOp, AlphaCompare, TevIndirect, IndOrder, IndScale, IndMtx, BlendMode,
  ZMode, ZCompLoc, VtxDesc, VtxFmt, PosMtx, TexMtx, ClipMode, Misc, PointSize, LineWidth, Array, RegCount
};
constexpr int Keys = 128, Words = 12;
std::uint32_t sGx[RegCount][Keys][Words];
std::uint64_t sStream = 0; // a hash of every call and what it was given
bool sOpen = false;
void mix(std::uint64_t& hash, std::uint32_t w) {hash = (hash ^ w) * 1099511628211u;}
template <class T> std::uint32_t word(T v) {
  if constexpr (std::is_same_v<T, float>) return std::bit_cast<std::uint32_t>(v);
  else if constexpr (std::is_pointer_v<T>) return std::uint32_t(reinterpret_cast<std::uintptr_t>(v));
  else return std::uint32_t(v);
}
std::uint32_t word(GXColor c) {return c.r | c.g << 8 | c.b << 16 | std::uint32_t(c.a) << 24;}
template <class... V> void set(Reg reg, int key, V... values) {
  assert(!sOpen && key >= 0 && key < Keys);
  static_assert(sizeof...(values) <= Words);
  const std::uint32_t words[Words] = {word(values)...};
  std::memcpy(sGx[reg][key], words, sizeof words);
  mix(sStream, reg << 8 | key);
  for (std::uint32_t w : words) mix(sStream, w);
}
// What the batch sets its own way, or what shows in the corners' places and colours.
bool ownWay(int reg) {
  switch (reg) {
  case NumChans: case NumTevStages: case TevOrder: case TevColor: case ColorIn: case AlphaIn: case ColorOp: case AlphaOp:
  case TevIndirect: case TexMap: case TexGen: case TexMtx: case PosMtx: case VtxDesc: case VtxFmt: case Array: return true;
  }
  return false;
}
std::uint64_t around() {
  std::uint64_t hash = 14695981039346656037u;
  for (int r = 0; r < RegCount; ++r) if (!ownWay(r)) for (const auto& row : sGx[r]) for (std::uint32_t w : row) mix(hash, w);
  return hash;
}

struct Raw { // a vertex as the FIFO has it
  float at[3] = {}, uv[2][2] = {}, colour[2][4] = {};
};
struct Corner {
  float at[3], colour[4];
};
struct Drawn { // a quad of a list, or a line, point or strip
  const JPABaseEmitter* emitter;
  int time, texture;
  std::uint64_t around;
  std::vector<Corner> corners;
};
std::vector<Drawn> sDrawn;
unsigned long sDraws = 0;
JPAEmitterWorkData sWork;

float number(std::uint32_t w) {return std::bit_cast<float>(w);}
void place(const Raw& v, int coordinate, float (&out)[2]) {
  assert(coordinate < int(sGx[NumTexGens][0][0]));
  const auto& gen = sGx[TexGen][coordinate];
  assert(gen[0] == GX_TG_MTX2x4 || gen[0] == GX_TG_MTX3x4);
  float in[3] = {v.at[0], v.at[1], v.at[2]};
  if (gen[1] != GX_TG_POS) {
    const int set = gen[1] == GX_TG_TEX0 ? 0 : gen[1] == GX_TG_TEX1 ? 1 : 9;
    assert(set < 2 && sGx[VtxDesc][GX_VA_TEX0 + set][0] != GX_NONE && "texture places that are not sent");
    in[0] = v.uv[set][0], in[1] = v.uv[set][1], in[2] = 1;
  }
  float to[3] = {in[0], in[1], in[2]};
  if (gen[2] != GX_IDENTITY) {
    const auto& m = sGx[TexMtx][gen[2]];
    for (int r = 0; r < 3; ++r) {
      to[r] = number(m[4 * r]) * in[0] + number(m[4 * r + 1]) * in[1];
      if (number(m[4 * r + 2]) != 0) to[r] += number(m[4 * r + 2]) * in[2];
      to[r] += number(m[4 * r + 3]);
    }
  }
  if (gen[0] == GX_TG_MTX3x4) to[0] /= to[2], to[1] /= to[2];
  out[0] = to[0] + 0.0f, out[1] = to[1] + 0.0f;
}
// A texel nobody could mistake for another: from the texture, the place, and what an indirect map does to it.
void texel(const Raw& v, int stage, float (&out)[4]) {
  const auto& order = sGx[TevOrder][stage];
  std::uint64_t hash = 88172645463325252u;
  float at[2];
  place(v, int(order[0]), at);
  for (float c : at) mix(hash, word(c));
  mix(hash, sGx[TexMap][order[1]][0]);
  const auto& bent = sGx[TevIndirect][stage];
  if (bent[0]) {
    assert(bent[1] < sGx[NumIndStages][0][0]);
    const auto& ind = sGx[IndOrder][bent[1]];
    place(v, int(ind[0]), at);
    for (float c : at) mix(hash, word(c));
    mix(hash, sGx[TexMap][ind[1]][0]);
    for (std::uint32_t w : bent) mix(hash, w);
  }
  for (float& c : out) {
    hash ^= hash >> 29, hash *= 0xBF58476D1CE4E5B9u, hash ^= hash >> 32;
    const int n = int(hash % 300);
    c = float(std::clamp(n - 20, 0, 255)) / 255.0f; // the ends as well
  }
}
// GX's TEV, the operations particles use: d + mix(a, b, c), clamped.
void tev(const Raw& v, float (&out)[4]) {
  float reg[4][4] = {};
  for (int n = 1; n < 4; ++n) for (int c = 0; c < 4; ++c) reg[n][c] = float(sGx[TevColor][n][0] >> (8 * c) & 255) / 255.0f;
  const int stages = int(sGx[NumTevStages][0][0]);
  assert(stages >= 1 && stages <= 16);
  for (int s = 0; s < stages; ++s) {
    const auto& order = sGx[TevOrder][s];
    float tex[4] = {};
    if (order[1] != GX_TEXMAP_NULL) texel(v, s, tex);
    const auto raster = [&](int c) {
      const int channel = order[2] == GX_COLOR0A0 ? 0 : order[2] == GX_COLOR1A1 ? 1 : 9;
      assert(channel < int(sGx[NumChans][0][0]) && "a colour channel that is not sent");
      assert(sGx[ChanCtrl][order[2]][0] == GX_FALSE && sGx[ChanCtrl][order[2]][2] == GX_SRC_VTX);
      assert(sGx[VtxDesc][GX_VA_CLR0 + channel][0] == GX_DIRECT);
      return v.colour[channel][c];
    };
    const auto previous = [&](int c) {assert(s); return reg[0][c];};
    const auto colour = [&](std::uint32_t arg, int c) {
      switch (arg) {
      case GX_CC_CPREV: return previous(c);
      case GX_CC_C0: return reg[1][c];
      case GX_CC_C1: return reg[2][c];
      case GX_CC_TEXC: return tex[c];
      case GX_CC_RASC: return raster(c);
      case GX_CC_ONE: return 1.0f;
      case GX_CC_ZERO: return 0.0f;
      }
      assert(false && "a colour input nobody uses here");
      return 0.0f;
    };
    const auto alpha = [&](std::uint32_t arg) {
      switch (arg) {
      case GX_CA_APREV: return previous(3);
      case GX_CA_A0: return reg[1][3];
      case GX_CA_TEXA: return tex[3];
      case GX_CA_RASA: return raster(3);
      case GX_CA_ZERO: return 0.0f;
      }
      assert(false && "an alpha input nobody uses here");
      return 0.0f;
    };
    const auto blend = [](float a, float b, float c, float d) {return std::clamp(d + (a * (1 - c) + b * c), 0.0f, 1.0f);};
    for (const Reg op : {ColorOp, AlphaOp}) {
      const auto& o = sGx[op][s];
      assert(o[0] == GX_TEV_ADD && o[1] == GX_TB_ZERO && o[2] == GX_CS_SCALE_1 && o[3] == GX_TRUE && o[4] == GX_TEVPREV);
    }
    const auto &ci = sGx[ColorIn][s], &ai = sGx[AlphaIn][s];
    float now[4];
    for (int c = 0; c < 3; ++c) now[c] = blend(colour(ci[0], c), colour(ci[1], c), colour(ci[2], c), colour(ci[3], c));
    now[3] = blend(alpha(ai[0]), alpha(ai[1]), alpha(ai[2]), alpha(ai[3]));
    std::memcpy(reg[0], now, sizeof now);
  }
  std::memcpy(out, reg[0], sizeof out);
}
void drawn(const std::vector<Raw>& vertices, int each) {
  ++sDraws;
  const std::uint64_t state = around();
  const auto& m = sGx[PosMtx][sGx[CurrentMtx][0][0]];
  for (std::size_t at = 0; at < vertices.size(); at += std::size_t(each)) {
    Drawn& d = sDrawn.emplace_back(Drawn{sWork.mpEmtr, sWork.mDrawCount, int(sGx[TexMap][GX_TEXMAP0][0]), state, {}});
    for (int i = 0; i < each; ++i) {
      const Raw& v = vertices.at(at + std::size_t(i));
      Corner& c = d.corners.emplace_back();
      for (int r = 0; r < 3; ++r) // C_MTXMultVec's order
        c.at[r] = number(m[4 * r + 3]) + ((number(m[4 * r + 2]) * v.at[2]) + ((number(m[4 * r]) * v.at[0]) +
                                                                          (number(m[4 * r + 1]) * v.at[1]))) + 0.0f;
      tev(v, c.colour);
    }
  }
}

// The FIFO.
std::vector<unsigned char> sFifo(1 << 20);
std::size_t sAt = 0, sBegun = 0, sRoomEnd = 0;
GXPrimitive sPrim;
int sAnnounced = 0, sNoRoomIn = 0;
unsigned long sReserved = 0, sRefused = 0, sLies = 0, sBlocks = 0;
bool sLie = false;
void put(const void* data, std::size_t n) {
  assert(sOpen && sAt + n + 8 <= sFifo.size());
  std::memcpy(&sFifo[sAt], data, n);
  sAt += n;
}
void big(float v) {const std::uint32_t b = __builtin_bswap32(word(v)); put(&b, 4);}
std::size_t stride() {
  std::size_t n = 0;
  for (int attr = 0; attr < Keys; ++attr) {
    const std::uint32_t type = sGx[VtxDesc][attr][0];
    if (type == GX_NONE) continue;
    const auto& f = sGx[VtxFmt][attr];
    const bool colour = attr == GX_VA_CLR0 || attr == GX_VA_CLR1, uv = attr == GX_VA_TEX0 || attr == GX_VA_TEX1;
    assert(type == GX_DIRECT && (attr == GX_VA_POS || colour || uv));
    assert(colour ? f[0] == GX_CLR_RGBA && f[1] == GX_RGBA8 : f[0] == std::uint32_t(uv ? GX_TEX_ST : GX_POS_XYZ) && f[1] == GX_F32);
    n += colour ? 4 : uv ? 8 : 12;
  }
  return n;
}
void ended() {
  const std::size_t each = stride(), bytes = sAt - sBegun;
  assert(bytes % each == 0 && (sAnnounced == GX_AUTO || std::size_t(sAnnounced) * each == bytes) && bytes / each <= 0xFFFF);
  std::vector<Raw> vertices;
  for (const unsigned char* p = &sFifo[sBegun]; p != &sFifo[sAt];) {
    Raw& v = vertices.emplace_back();
    const auto take = [&p](float* to, int n) {
      for (; n--; p += 4) {std::uint32_t b; std::memcpy(&b, p, 4); *to++ = number(__builtin_bswap32(b));}
    };
    take(v.at, 3);
    for (int n = 0; n < 2; ++n) if (sGx[VtxDesc][GX_VA_CLR0 + n][0]) for (float& c : v.colour[n]) c = float(*p++) / 255.0f;
    for (int n = 0; n < 2; ++n) if (sGx[VtxDesc][GX_VA_TEX0 + n][0]) take(v.uv[n], 2);
  }
  mix(sStream, sPrim);
  for (std::size_t at = sBegun; at < sAt; ++at) mix(sStream, sFifo[at]);
  assert(sPrim != GX_QUADS || vertices.size() % 4 == 0);
  drawn(vertices, sPrim == GX_QUADS ? 4 : int(vertices.size() ? vertices.size() : 1));
}

// The game around it.
int sMode = 0; // of the switch
bool sBetween = false; // a picture between two steps: the game draws copies of the particles
unsigned long sJoined = 0, sJoins = 0, sVerified = 0, sWrong = 0, sOutcomes[8] = {};
constexpr int Textures = 12;
alignas(16) unsigned char sTextures[Textures][sizeof(JPATexture)];
JPATexture* sTextureList[Textures];
} // namespace

extern "C" {
int twv_vita_fast_particles(void) {return sMode;}
void twv_vita_fast_particles_note(u32 draws, u32 particles, u32 verified, u32 mismatches) {
  sJoins += draws, sJoined += particles, sVerified += verified, sWrong += mismatches;
}
void twv_vita_particle_batch_note(int outcome, int) {++sOutcomes[outcome];}
int twv_vita_fast_particle_palette(void) {return 0;}
void GXPosition3f32(f32 x, f32 y, f32 z) {big(x), big(y), big(z);}
void GXColor4u8(u8 r, u8 g, u8 b, u8 a) {const u8 c[4] = {r, g, b, a}; put(c, 4);}
void GXTexCoord2f32(f32 s, f32 t) {big(s), big(t);}
u8* GXReserveVtxBlock(u32 n) {
  assert(sOpen && sAt + n + 8 <= sFifo.size());
  if (n == 0) { // verify, to read what was just written
    static unsigned char other[8 * 36];
    if (!sLie) return &sFifo[sAt];
    const std::size_t back = std::min(sAt - sBegun, sizeof other), quad = std::min(back, 4 * stride());
    std::memcpy(other, &sFifo[sAt - back], back);
    other[back - 1 - std::size_t(below(int(quad)))] ^= 1 << below(8), ++sLies;
    return other + back;
  }
  if (sNoRoomIn && ++sReserved % sNoRoomIn == 0) {++sRefused; return nullptr;}
  sRoomEnd = sAt + n, ++sBlocks;
  std::memset(&sFifo[sRoomEnd], 0xA5, 8);
  return &sFifo[sAt];
}
void GXCommitVtxBlock(u32 n) {
  assert(n && sAt + n <= sRoomEnd);
  for (int i = 0; i < 8; ++i) assert(sFifo[sRoomEnd + i] == 0xA5);
  sAt += n;
}
void GXBegin(GXPrimitive p, GXVtxFmt f, u16 n) {
  assert(!sOpen && f == GX_VTXFMT1);
  sOpen = true, sBegun = sAt = 0, sPrim = p, sAnnounced = n;
}
void GXEnd() {assert(sOpen); ended(); sOpen = false;}
void GXCallDisplayList(const void* list, u32 bytes) {
  const u8* p = static_cast<const u8*>(list);
  assert(!sOpen && bytes == 32 && p[0] == (GX_QUADS | GX_VTXFMT0));
  const std::size_t count = std::size_t(p[1] << 8 | p[2]);
  for (int attr = 0; attr < Keys; ++attr)
    assert(sGx[VtxDesc][attr][0] == std::uint32_t(attr == GX_VA_POS || attr == GX_VA_TEX0 ? GX_INDEX8 : GX_NONE));
  std::vector<Raw> vertices(count);
  p += 3;
  for (Raw& v : vertices) {
    const auto entry = [&](int attr, int numbers, float* to) {
      const auto& a = sGx[Array][attr];
      std::uint64_t base = a[0] | std::uint64_t(a[1]) << 32;
      const std::uint32_t at = *p++ * a[3];
      assert(at + std::uint32_t(numbers) <= a[2]);
      for (int n = 0; n < numbers; ++n) to[n] = float(reinterpret_cast<const s8*>(base)[at + n]);
    };
    entry(GX_VA_POS, 3, v.at), entry(GX_VA_TEX0, 2, v.uv[0]);
  }
  mix(sStream, 0xD1);
  for (u32 n = 0; n < bytes; ++n) mix(sStream, static_cast<const u8*>(list)[n]);
  drawn(vertices, 4);
}
void GXSetArray(GXAttr attr, const void* data, u32 size, u8 stride, bool) {
  const auto at = reinterpret_cast<std::uintptr_t>(data);
  set(Array, attr, std::uint32_t(at), std::uint32_t(std::uint64_t(at) >> 32), size, stride);
}
void GXSetNumChans(u8 n) {set(NumChans, 0, n);}
void GXSetNumTexGens(u8 n) {set(NumTexGens, 0, n);}
void GXSetNumTevStages(u8 n) {set(NumTevStages, 0, n);}
void GXSetNumIndStages(u8 n) {set(NumIndStages, 0, n);}
void GXSetCullMode(GXCullMode m) {set(CullMode, 0, m);}
void GXSetCoPlanar(GXBool v) {set(CoPlanar, 0, v);}
void GXSetChanCtrl(GXChannelID c, bool e, GXColorSrc a, GXColorSrc m, u32 l, GXDiffuseFn d, GXAttnFn n) {set(ChanCtrl, c, e, a, m, l, d, n);}
void GXSetCurrentMtx(u32 id) {set(CurrentMtx, 0, id);}
void GXSetTexCoordGen2(GXTexCoordID d, GXTexGenType t, GXTexGenSrc s, u32 m, GXBool n, u32 p) {set(TexGen, d, t, s, m, n, p);}
void GXEnableTexOffsets(GXTexCoordID c, GXBool l, GXBool p) {set(TexOffsets, c, l, p);}
void GXSetTevOrder(GXTevStageID s, GXTexCoordID c, GXTexMapID m, GXChannelID i) {set(TevOrder, s, c, m, i);}
void GXSetTevColor(GXTevRegID id, GXColor c) {set(TevColor, id, c);}
void GXSetTevColorIn(GXTevStageID s, GXTevColorArg a, GXTevColorArg b, GXTevColorArg c, GXTevColorArg d) {set(ColorIn, s, a, b, c, d);}
void GXSetTevAlphaIn(GXTevStageID s, GXTevAlphaArg a, GXTevAlphaArg b, GXTevAlphaArg c, GXTevAlphaArg d) {set(AlphaIn, s, a, b, c, d);}
void GXSetTevColorOp(GXTevStageID s, GXTevOp o, GXTevBias b, GXTevScale c, GXBool k, GXTevRegID r) {set(ColorOp, s, o, b, c, k, r);}
void GXSetTevAlphaOp(GXTevStageID s, GXTevOp o, GXTevBias b, GXTevScale c, GXBool k, GXTevRegID r) {set(AlphaOp, s, o, b, c, k, r);}
void GXSetAlphaCompare(GXCompare a, u8 x, GXAlphaOp o, GXCompare b, u8 y) {set(AlphaCompare, 0, a, x, o, b, y);}
void GXSetTevDirect(GXTevStageID s) {set(TevIndirect, s, 0);}
void GXSetTevIndirect(GXTevStageID s, GXIndTexStageID i, GXIndTexFormat f, GXIndTexBiasSel b, GXIndTexMtxID m, GXIndTexWrap u,
                      GXIndTexWrap v, GXBool a, GXBool l, GXIndTexAlphaSel t) {set(TevIndirect, s, 1, i, f, b, m, u, v, a, l, t);}
void GXSetIndTexOrder(GXIndTexStageID s, GXTexCoordID c, GXTexMapID m) {set(IndOrder, s, c, m);}
void GXSetIndTexCoordScale(GXIndTexStageID s, GXIndTexScale a, GXIndTexScale b) {set(IndScale, s, a, b);}
void GXSetIndTexMtx(GXIndTexMtxID id, const void* m, s8 e) {
  const f32* v = static_cast<const f32*>(m);
  set(IndMtx, id, e, v[0], v[1], v[2], v[3], v[4], v[5]);
}
void GXSetBlendMode(GXBlendMode m, GXBlendFactor s, GXBlendFactor d, GXLogicOp o) {set(BlendMode, 0, m, s, d, o);}
void GXSetZMode(GXBool a, GXCompare f, GXBool b) {set(ZMode, 0, a, f, b);}
void GXSetZCompLoc(GXBool v) {set(ZCompLoc, 0, v);}
void GXSetPointSize(u8 w, GXTexOffset o) {set(PointSize, 0, w, o);}
void GXSetLineWidth(u8 w, GXTexOffset o) {set(LineWidth, 0, w, o);}
void GXSetClipMode(GXClipMode m) {set(ClipMode, 0, m);}
void GXSetMisc(GXMiscToken t, u32 v) {set(Misc, t, v);}
void GXLoadPosMtxImm(const void* m, u32 id) {
  const f32* v = static_cast<const f32*>(m);
  set(PosMtx, int(id), v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11]);
}
void GXLoadTexMtxImm(const void* m, u32 id, GXTexMtxType t) {
  const f32* v = static_cast<const f32*>(m);
  const bool three = t == GX_MTX3x4;
  set(TexMtx, int(id), v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], three ? v[8] : 0.0f, three ? v[9] : 0.0f,
      three ? v[10] : 0.0f, three ? v[11] : 1.0f);
}
void GXClearVtxDesc() {for (int attr = 0; attr < Keys; ++attr) sGx[VtxDesc][attr][0] = GX_NONE; mix(sStream, 0xC1);}
void GXSetVtxDesc(GXAttr a, GXAttrType t) {set(VtxDesc, a, t);}
void GXSetVtxAttrFmt(GXVtxFmt f, GXAttr a, GXCompCnt c, GXCompType t, u8 frac) {
  if (f == GX_VTXFMT1) return set(VtxFmt, a, c, t, frac); // the lists' format is bytes, as entry() reads them
  assert(f == GX_VTXFMT0 && t == GX_S8 && frac == 0);
}
}
void JUTTexture::load(GXTexMapID id) {
  const auto at = reinterpret_cast<unsigned char*>(this) - &sTextures[0][0];
  set(TexMap, id, int(at / std::ptrdiff_t(sizeof sTextures[0])) + 1);
}
// Dusklight's pictures between two steps, made simple: what is drawn is a copy, some way along.
namespace dusk::interp::particle {
JPABaseParticle* present(JPABaseParticle* p, JPABaseParticle& scratch, float& age) {
  age = p->mAge;
  if (!sBetween) return p;
  scratch = *p;
  scratch.mPosition.x += p->mVelocity.x * 0.4f, scratch.mPosition.y += p->mVelocity.y * 0.4f;
  scratch.mRotateAngle += 700, age += 0.4f;
  return &scratch;
}
JGeometry::TVec3<f32> position(const JPABaseParticle* p) {return p->mPosition;}
JGeometry::TVec3<f32> emitter_position(const JPABaseEmitter*, const JGeometry::TVec3<f32>& v) {return v;}
JGeometry::TVec3<f32> emitter_direction(const JPABaseEmitter*, const JGeometry::TVec3<f32>& v) {return v;}
float emitter_age(const JPABaseEmitter* e) {return e->mTick;}
EmitterVisualState::EmitterVisualState(const JPABaseEmitter*) {}
EmitterDraw::EmitterDraw(JPABaseEmitter* e) : m_emitter(e), m_saved(e) {}
EmitterDraw::~EmitterDraw() {}
} // namespace dusk::interp::particle
std::vector<std::unique_ptr<std::max_align_t[]>> sHeap; // of a round
void* JKRHeap::alloc(u32 size, int, JKRHeap*) {
  return sHeap.emplace_back(std::make_unique<std::max_align_t[]>(size / sizeof(std::max_align_t) + 1)).get();
}
JPAEmitterCallBack::~JPAEmitterCallBack() {}
JPAParticleCallBack::~JPAParticleCallBack() {}
void JPABaseEmitter::calcEmitterGlobalPosition(JGeometry::TVec3<f32>* to) const {to->set(mGlobalTrs);}

namespace {
// The game's emitter callbacks load a texture of their own choice, or change the tint for what comes after.
struct OtherTexture : JPAEmitterCallBack {
  void draw(JPABaseEmitter*) override {sTextureList[7]->load(GX_TEXMAP0);}
  void drawAfter(JPABaseEmitter*) override {GXSetTevColor(GX_TEVREG2, GXColor{1, 2, 3, 4});}
} sOtherTexture;
struct OtherTint : JPAParticleCallBack {
  void draw(JPABaseEmitter*, JPABaseParticle* p) override {GXSetTevColor(GX_TEVREG0, GXColor{u8(p->mAnmRandom), 9, 8, 7});}
} sOtherTint;

GXColor colour() {return GXColor{u8(below(256)), u8(below(256)), u8(below(256)), u8(below(4) ? below(256) : 255)};}
JGeometry::TVec3<f32> vector(float range) {return {real(range), real(range), real(range)};}
int bit(int chances) {return below(chances) == 0;}

struct Emitter {
  // The resource's blocks, as the disc has them.
  struct Shape {
    JPABaseShapeData data;
    BE(f32) move[10];
    u8 keys[8];
    JPAClrAnmKeyData colours[2];
  } shape = {};
  JPAExtraShapeData extra = {};
  JPAExTexShapeData more = {};
  BE(u16) textures[Textures];
  alignas(16) unsigned char extraShape[sizeof(JPAExtraShape)], moreShape[sizeof(JPAExTexShape)];
  std::unique_ptr<JPABaseShape> base;
  JPAResource resource;
  JPABaseEmitter emitter;
  std::vector<JPANode<JPABaseParticle>> particles;
  std::vector<JPABaseParticle> before; // drawing turns some particles' axes
  bool adds = false, own = false;
  int type = 0;

  Emitter() {
    type = below(9) ? (below(3) ? 2 + below(3) : 7 + below(4)) : below(11);
    u32 flags = u32(type) | u32(below(5)) << 4 | u32(below(5)) << 7 | u32(below(2)) << 10 | u32(below(6)) << 15 | u32(below(2)) << 18;
    if (bit(4)) flags |= 0x1000;   // the colours of the whole emitter
    if (bit(8)) flags |= 0x4000;   // and its texture
    if (type == 5 || type == 6) flags |= 0x5000; // strips: always, on the disc
    if (bit(12)) flags |= 0x100000; // projected
    if (bit(2)) flags |= 0x200000;
    if (bit(3)) flags |= 0x800000;
    if (bit(2)) flags |= 0x1000000; // a moving texture
    flags |= u32(below(4)) << 25;
    if (bit(40)) flags |= 0x8000000; // not drawn itself
    auto& d = shape.data;
    const bool moves = flags & 0x1000000;
    d.mFlags = flags;
    d.mBaseSizeX = 1 + real(0.9f), d.mBaseSizeY = 1 + real(0.9f);
    // Mostly the two ways the game has, then anything: nothing, blend or logic; ten factors.
    const int way = below(8);
    const u32 blend = way < 4 ? 1u | 6u << 2 | 1u << 6 : way < 6 ? 1u | 6u << 2 | 7u << 6
                                                                 : u32(below(3)) | u32(below(10)) << 2 | u32(below(10)) << 6;
    d.mBlendModeCfg = u16(blend | u32(below(16)) << 10);
    d.mZModeCfg = u8(below(5) ? 0x25 : below(64));
    d.mAlphaCompareCfg = u8(below(256)), d.mAlphaRef0 = u8(below(256)), d.mAlphaRef1 = u8(below(256));
    d.mTexFlg = u8((below(4) ? 1 : 0) | below(5) << 2), d.texAnmKeyNum = 4, d.mTexIdx = u8(below(Textures));
    d.mClrFlg = u8((bit(2) ? 2 : 0) | (bit(3) ? 8 : 0) | below(5) << 4);
    d.prmAnmKeyNum = d.envAnmKeyNum = 1, d.mClrAnmFrmMax = 3;
    d.mClrPrmAnmOffset = d.mClrEnvAnmOffset = s16(offsetof(Shape, colours));
    for (BE(f32)& f : shape.move) f = real(1.5f);
    shape.move[4] = real(32768), shape.move[9] = bit(2) ? 0.0f : real(3000);
    if (!moves) std::memmove(shape.move, shape.keys, sizeof shape.keys);
    int mixed[Textures];
    for (int n = 0; n < Textures; ++n) mixed[n] = n;
    std::shuffle(mixed, mixed + Textures, rng);
    for (int n = 0; n < Textures; ++n) textures[n] = u16(mixed[n]);
    base = std::make_unique<JPABaseShape>(reinterpret_cast<const u8*>(&shape), nullptr);
    resource.pBsp = base.get(), resource.pEsp = nullptr, resource.pCsp = nullptr, resource.pEts = nullptr;
    if (below(5)) {
      extra.mFlags = u32(rng()) & 0x103F003; // scale, its centre, alpha, flicker, turning
      while (((extra.mFlags >> 12) & 3) == 3) extra.mFlags = extra.mFlags & ~0x3000u;
      while (((extra.mFlags >> 14) & 3) == 3) extra.mFlags = extra.mFlags & ~0xC000u;
      resource.pEsp = reinterpret_cast<JPAExtraShape*>(extraShape), resource.pEsp->mpData = &extra;
    }
    if (bit(3)) {
      more.mFlags = u32((bit(2) ? 1 : 0) | (below(4) ? 0x100 : 0));
      for (auto& row : more.mIndTexMtx) for (BE(f32)& f : row) f = real(0.5f);
      more.mExpScale = s8(below(3)), more.mIndTexIdx = s8(below(Textures)), more.mSecTexIdx = s8(below(Textures));
      resource.pEts = reinterpret_cast<JPAExTexShape*>(moreShape), resource.pEts->mpData = &more;
    }
    resource.mpTDB1 = textures, resource.mUsrIdx = 0x1234;
    resource.mpCalcEmitterFuncListNum = resource.mpDrawEmitterFuncListNum = resource.mpDrawEmitterChildFuncListNum = 0;
    resource.mpCalcParticleFuncListNum = resource.mpDrawParticleFuncListNum = resource.mpCalcParticleChildFuncListNum = 0;
    resource.mpDrawParticleChildFuncListNum = 0;
    resource.init(nullptr);
    own = d.mTexFlg & 1 && !(flags & 0x4000);
    adds = (blend & 3) == 1 && (blend >> 6 & 15) == 1 && ((blend >> 2 & 15) == 6 || (blend >> 2 & 15) == 1) && !(d.mZModeCfg & 16);

    emitter.pRes = &resource, emitter.mResMgrID = 0, emitter.mStatus = 0, emitter.mDrawTimes = u8(bit(6) ? 2 : 1);
    emitter.mpEmtrCallBack = bit(5) ? &sOtherTexture : nullptr, emitter.mpPtclCallBack = bit(12) ? &sOtherTint : nullptr;
    emitter.mLocalRot.set(s16(below(360)), s16(below(360)), s16(below(360))), emitter.mLocalDir.set(vector(1));
    MTXIdentity(emitter.mGlobalRot);
    emitter.mGlobalTrs.set(vector(500)), emitter.mGlobalPScl.set(1 + real(0.5f), 1 + real(0.5f));
    emitter.mPrmClr = colour(), emitter.mEnvClr = colour(), emitter.mGlobalPrmClr = colour(), emitter.mGlobalEnvClr = colour();
    emitter.mTick = u32(below(500)), emitter.mTexAnmIdx = u8(below(4));
    const int kinds = 1 + below(5), count = bit(12) ? 0 : 1 + below(bit(6) ? 200 : 20), still = below(4);
    particles.resize(std::size_t(count));
    for (JPANode<JPABaseParticle>& node : particles) {
      JPABaseParticle& p = node.mData;
      p.mPosition.set(vector(1000)), p.mLocalPosition.set(vector(100)), p.mVelocity.set(vector(20)), p.mBaseAxis.set(vector(1));
      if (bit(15)) p.mVelocity.zero(), p.mLocalPosition.zero(); // no direction to turn to
      p.mParticleScaleX = 1 + real(1), p.mParticleScaleY = 1 + real(1), p.mStatus = bit(8) ? 8 : 0;
      p.mAge = s16(below(100)), p.mLifeTime = 100, p.mTime = p.mAge / 100.0f, p.mRotateAngle = u16(rng());
      p.mPrmClr = colour(), p.mEnvClr = colour(), p.mPrmColorAlphaAnm = u8(below(256)), p.mAnmRandom = u8(rng());
      p.mTexAnmIdx = u8(still == 0 ? 3 : below(kinds) * 2);
      emitter.mAlivePtclBase.push_back(&node), before.push_back(p);
    }
  }
  // What the switch may join.
  bool batched() const {
    const JPAResource::BatchInfo& info = resource.mBatchInfo;
    return (info.supported || info.twvMore) && !emitter.mpPtclCallBack && !(shape.data.mFlags & 0x100000);
  }
};

struct Result {
  std::vector<Drawn> drawn;
  std::vector<std::uint32_t> left;
  unsigned long draws;
  std::uint64_t stream;
};
Result draw(std::vector<std::unique_ptr<Emitter>>& emitters, JPAEmitterManager& manager, const JPADrawInfo& info, int mode, bool batch) {
  for (auto& e : emitters) for (std::size_t n = 0; n < e->particles.size(); ++n) e->particles[n].mData = e->before[n];
  std::vector<JPAResource::BatchInfo> kept;
  for (auto& e : emitters) {
    kept.push_back(e->resource.mBatchInfo);
    if (!batch) e->resource.mBatchInfo.supported = e->resource.mBatchInfo.twvMore = false;
  }
  std::memset(sGx, 0, sizeof sGx);
  for (auto& row : sGx[TevOrder]) row[1] = GX_TEXMAP_NULL;
  sDrawn.clear(), sDraws = 0, sStream = 0, sMode = mode;
  manager.draw(&info, 0);
  for (std::size_t n = 0; n < emitters.size(); ++n) emitters[n]->resource.mBatchInfo = kept[n];
  Result r{std::move(sDrawn), {}, sDraws, sStream};
  // What the next one finds, less what is not in use: the TEV stages past the last, the formats of what is not sent.
  // Particles leave their last matrices, texture and tint behind: everything here sets its own.
  for (int reg = 0; reg < RegCount; ++reg) if (reg != PosMtx && reg != TexMtx && reg != TexMap && reg != TevColor)
    for (int key = 0; key < Keys; ++key) {
      const bool stage = reg == TevOrder || reg == ColorIn || reg == AlphaIn || reg == ColorOp || reg == AlphaOp || reg == TevIndirect;
      const bool unused = stage ? key >= int(sGx[NumTevStages][0][0]) : reg == VtxFmt && sGx[VtxDesc][key][0] == GX_NONE;
      for (std::uint32_t w : sGx[reg][key]) r.left.push_back(unused ? 0 : w);
    }
  return r;
}
void same(const Drawn& a, const Drawn& b, const char* what) {
  bool ok = a.emitter == b.emitter && a.time == b.time && a.texture == b.texture && a.around == b.around && a.corners.size() == b.corners.size();
  for (std::size_t n = 0; ok && n < a.corners.size(); ++n) {
    ok = !std::memcmp(a.corners[n].at, b.corners[n].at, sizeof a.corners[n].at) ||
         (std::isnan(a.corners[n].at[0]) && std::isnan(b.corners[n].at[0]));
    for (int c = 0; ok && c < 4; ++c) ok = std::abs(a.corners[n].colour[c] - b.corners[n].colour[c]) < 2e-6f;
  }
  if (ok) return;
  std::fprintf(stderr, "%s: texture %d %d, around %d, corners %zu %zu\n", what, a.texture, b.texture, a.around == b.around,
               a.corners.size(), b.corners.size());
  for (std::size_t n = 0; n < std::min(a.corners.size(), b.corners.size()); ++n)
    std::fprintf(stderr, "  %g %g %g / %g %g %g / %g %g %g\n", a.corners[n].at[0], b.corners[n].at[0], a.corners[n].at[1],
                 b.corners[n].at[1], a.corners[n].colour[0], b.corners[n].colour[0], a.corners[n].colour[3], b.corners[n].colour[3]);
  assert(false && "a quad that differs");
}
} // namespace

int main() {
  for (int n = 0; n < Textures; ++n) sTextureList[n] = reinterpret_cast<JPATexture*>(sTextures[n]);
  alignas(16) static unsigned char managerRoom[sizeof(JPAEmitterManager)], resourcesRoom[sizeof(JPAResourceManager)];
  JPAEmitterManager& manager = *reinterpret_cast<JPAEmitterManager*>(managerRoom);
  JPAResourceManager& resources = *reinterpret_cast<JPAResourceManager*>(resourcesRoom);
  JPAResourceManager* resourceList[1] = {&resources};
  JSUList<JPABaseEmitter> used;
  resources.pTexAry = sTextureList;
  manager.pEmtrUseList = &used, manager.pResMgrAry = resourceList, manager.pWd = &sWork, manager.gidMax = manager.ridMax = 1;
  std::map<std::string, unsigned long> seen;
  unsigned long gameDraws = 0, offDraws = 0, onDraws = 0, quads = 0;
  for (int round = 0; round < 6000; ++round) {
    std::vector<std::unique_ptr<Emitter>> emitters;
    for (int n = 1 + below(3); n--;) emitters.push_back(std::make_unique<Emitter>()), used.append(&emitters.back()->emitter.mLink);
    Mtx camera;
    const float yaw = real(3), pitch = real(1.4f), cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    const float rows[3][4] = {{cy, 0, -sy, real(500)}, {sy * sp, cp, cy * sp, real(500)}, {sy * cp, -sp, cy * cp, real(500)}};
    std::memcpy(camera, rows, sizeof camera);
    const JPADrawInfo info(camera, 60, 1.6f);
    sBetween = round & 1, sNoRoomIn = round % 3 ? 0 : 1 + below(9), sLie = false;

    const Result game = draw(emitters, manager, info, 0, false), off = draw(emitters, manager, info, 0, true);
    const unsigned long joins = sJoins, joined = sJoined;
    assert(joins == sJoins);
    const Result on = draw(emitters, manager, info, 1, true);
    const unsigned long newJoins = sJoins - joins, newJoined = sJoined - joined, verified = sVerified;
    assert(sWrong == 0);
    const Result check = draw(emitters, manager, info, 2, true);
    assert(sWrong == 0 && sJoins == joins + newJoins && check.stream == off.stream && check.draws == off.draws);

    // Off and on, each emitter's quads against the game's.
    unsigned long wantDraws = 0, wantJoins = 0, wantJoined = 0, wantVerified = 0;
    std::size_t at = 0;
    assert(game.drawn.size() == off.drawn.size() && game.drawn.size() == on.drawn.size());
    for (auto& e : emitters) for (int time = 1; time <= e->emitter.mDrawTimes; ++time) {
      const auto mine = [&](const Drawn& d) {return d.emitter == &e->emitter && d.time == time;};
      const std::size_t begin = at;
      while (at < game.drawn.size() && mine(game.drawn[at])) ++at;
      const bool grouped = e->batched() && e->own, sorted = grouped && e->adds;
      std::map<int, std::vector<std::size_t>> places;
      for (std::size_t n = begin; n < at; ++n) {
        same(game.drawn[n], off.drawn[n], "off");
        assert(mine(on.drawn[n]));
        if (sorted) places[on.drawn[n].texture].push_back(n);
        else same(game.drawn[n], on.drawn[n], "on");
      }
      std::map<int, std::size_t> next;
      if (sorted) for (std::size_t n = begin; n < at; ++n) {
        auto& list = places[game.drawn[n].texture];
        std::size_t& which = next[game.drawn[n].texture];
        assert(which < list.size() && "a texture's quads are missing");
        same(game.drawn[n], on.drawn[list[which++]], "on, by texture");
      }
      quads += at - begin;
      // The draws there should be.
      std::set<int> keys;
      std::vector<int> order;
      const auto visit = [&](const JPABaseParticle& p) {if (!(p.mStatus & 8)) order.push_back(p.mTexAnmIdx), keys.insert(p.mTexAnmIdx);};
      if (e->shape.data.mFlags & 0x200000) std::for_each(e->before.rbegin(), e->before.rend(), visit);
      else std::for_each(e->before.begin(), e->before.end(), visit);
      unsigned long runs = 0;
      for (std::size_t n = 0; n < order.size(); ++n) runs += n == 0 || order[n] != order[n - 1];
      if (e->batched()) {
        const unsigned long draws = !e->own ? 1 : e->adds ? keys.size() : runs;
        wantDraws += draws, wantVerified += (at - begin) / (e->resource.mBatchInfo.vtxCount / 4); // a cross is one particle
        if (e->own) wantJoins += draws, wantJoined += order.size();
      } else {
        // One each. A callback, a strip, or a kind neither batch takes.
        wantDraws += at - begin;
        if (e->emitter.mpPtclCallBack) ++seen["a particle callback"];
      }
      const JPAResource::BatchInfo& batch = e->resource.mBatchInfo;
      if (e->batched()) {
        ++seen[sorted ? "by texture" : grouped ? "by run" : batch.twvMore ? "turned along the way" : "dusklight's own"];
        if (batch.twoUvs) ++seen[e->own ? "own texture and a second one" : "a second texture"];
        if (batch.vtxCount == 8) ++seen["crossed"];
        if (batch.hasPtclColor) ++seen["own colours"];
        if (sorted && keys.size() > 2 && runs > keys.size()) ++seen["three textures, mixed"];
      }
    }
    assert(at == game.drawn.size());
    // Strips and what has nothing to draw count apart: only emitters whose draws are known are held to it.
    const bool known = std::all_of(emitters.begin(), emitters.end(), [](auto& e) {
      return e->type != 5 && e->type != 6 && (e->batched() || e->resource.mBatchInfo.vtxCount != 8);
    });
    if (known) assert(on.draws == wantDraws), ++seen["known draws"];
    assert(newJoins == wantJoins && newJoined == wantJoined && sVerified - verified == wantVerified);
    // The state after it is the game's.
    for (const Result* other : {&off, &on, &check}) if (other->left != game.left) {
      for (std::size_t n = 0; n < game.left.size(); ++n) if (other->left[n] != game.left[n])
        std::fprintf(stderr, "register %zu, %zu, word %zu: %x, the game's %x\n", n / Words / Keys, n / Words % Keys, n % Words,
                     other->left[n], game.left[n]);
      assert(false && "another state left behind");
    }
    gameDraws += game.draws, offDraws += off.draws, onDraws += on.draws;

    // Verify must see a byte that differs.
    if (round % 4 == 0) {
      sLie = true;
      const unsigned long lies = sLies;
      draw(emitters, manager, info, 2, true);
      assert(sWrong == sLies - lies);
      seen["lies"] += sWrong, sWrong = 0;
    }
    for (auto& e : emitters) used.remove(&e->emitter.mLink);
    sHeap.clear();
  }
  std::string text;
  for (const auto& [what, n] : seen) text += (text.empty() ? "" : ", ") + std::to_string(n) + " " + what;
  std::fprintf(stderr, "fast_particles_test: %lu quads, %lu draws one by one, %lu off, %lu on; %lu blocks, %lu without room; %s\n",
               quads, gameDraws, offDraws, onDraws, sBlocks, sRefused, text.c_str());
  for (const char* what : {"by texture", "by run", "turned along the way", "dusklight's own", "own texture and a second one",
                           "a second texture", "crossed", "own colours", "three textures, mixed", "known draws", "lies",
                           "a particle callback"})
    if (seen[what] < 60) std::fprintf(stderr, "too few: %s\n", what), std::abort();
  assert(sRefused > 1000 && sBlocks > 10000);
  std::fprintf(stderr, "fast_particles_test: ok\n");
}
