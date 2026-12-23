// patches/dusklight/0106 (--vita-fast-mist): the game's own dKyr_evil_draw and dKyr_evil_draw2, with the switch
// off, on and in verify, on the same particles. The same quads must reach the GX worker in the same order: every
// corner and texture place to the bit, the same colours out of the TEV stages (worked out here for a few texels),
// under the same GX state; and the registers and the particles must be left the same. J3DSys::reinitGX and
// mDoLib_project are the game's own code as well.
#include <algorithm>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <vector>
#define private public
#define protected public
#include "d/d_kankyo_rain.cpp"
#undef private
#undef protected

namespace {
std::mt19937 rng(106);
int below(int n) {return int(rng() % unsigned(n));}
float real(float range) {return (float(rng()) / 4294967296.0f * 2 - 1) * range;}

// The GX state, one row of words per register and selector.
enum Reg {
  NumChans, NumTexGens, NumTevStages, NumIndStages, CullMode, CoPlanar, ChanCtrl, ChanAmb, ChanMat, CurrentMtx, TexGen,
  TexMap, TevOrder, TevColor, TevKColor, ColorIn, ColorOp, AlphaIn, AlphaOp, KColorSel, KAlphaSel, SwapMode, SwapTable,
  AlphaCompare, TevDirect, IndOrder, IndScale, IndMtx, BlendMode, ColorUpdate, AlphaUpdate, Dither, Fog, FogRange, ZMode,
  ZCompLoc, VtxDesc, VtxFmt, PosMtx, ClipMode, RegCount
};
constexpr int Keys = 32, Words = 13;
std::uint32_t sGx[RegCount][Keys][Words];
unsigned long sCalls = 0;

// What the second layer may set its own way while it draws: its colours come from the vertices.
bool ownWay(int reg, int key) {
  return reg == NumChans || reg == NumTevStages || (reg == TevColor && (key == GX_TEVREG0 || key == GX_TEVREG1)) ||
         ((reg == TevOrder || reg == ColorIn || reg == AlphaIn) && key <= 1) ||
         ((reg == VtxDesc || reg == VtxFmt) && (key == GX_VA_CLR0 || key == GX_VA_CLR1));
}
std::uint64_t sAround = 0; // the other registers' hash
bool sAroundOld = true;
std::uint64_t around() {
  if (sAroundOld) {
    sAround = 14695981039346656037u, sAroundOld = false;
    for (int r = 0; r < RegCount; ++r) for (int k = 0; k < Keys; ++k) if (!ownWay(r, k))
      for (std::uint32_t w : sGx[r][k]) sAround = (sAround ^ w) * 1099511628211u;
  }
  return sAround;
}
template <class T> std::uint32_t word(T v) {
  if constexpr (std::is_same_v<T, float>) return std::bit_cast<std::uint32_t>(v);
  else if constexpr (std::is_pointer_v<T>) return std::uint32_t(reinterpret_cast<std::uintptr_t>(v));
  else return std::uint32_t(v);
}
std::uint32_t word(GXColor c) {return c.r | c.g << 8 | c.b << 16 | std::uint32_t(c.a) << 24;}
bool sOpen = false;
template <class... V> void set(Reg reg, int key, V... values) {
  assert(!sOpen && key >= 0 && key < Keys);
  static_assert(sizeof...(values) <= Words);
  const std::uint32_t words[Words] = {word(values)...};
  ++sCalls;
  if (!std::memcmp(sGx[reg][key], words, sizeof words)) return;
  std::memcpy(sGx[reg][key], words, sizeof words);
  if (!ownWay(reg, key)) sAroundOld = true;
}

// The FIFO's vertex bytes, and the quads they make.
std::vector<unsigned char> sFifo(1 << 20);
std::size_t sAt = 0, sBegun = 0, sRoomEnd = 0;
GXPrimitive sPrim;
int sAnnounced = 0;
constexpr int Texels = 3;
constexpr float Texel[Texels][4] = {{0, 0, 0, 1}, {1, 1, 1, 200 / 255.0f}, {37 / 255.0f, 130 / 255.0f, 201 / 255.0f, 90 / 255.0f}};
struct Corner {
  std::uint32_t place[3];
  std::uint16_t texture[2];
  float colour[Texels][4];
};
struct Quad {
  Corner corner[4];
  std::uint64_t around;
};
std::vector<Quad> sQuads;
unsigned long sDraws = 0;

void put(const void* data, std::size_t n) {
  assert(sOpen && sAt + n + 8 <= sFifo.size());
  std::memcpy(&sFifo[sAt], data, n);
  sAt += n;
}
void big(float v) {const std::uint32_t b = __builtin_bswap32(std::bit_cast<std::uint32_t>(v)); put(&b, 4);}
void big(s16 v) {const std::uint16_t b = __builtin_bswap16(std::uint16_t(v)); put(&b, 2);}

// GX's TEV, the operations these layers use: d + mix(a, b, c), clamped.
void tev(const float (&texel)[4], const float (&vertex)[2][4], float (&out)[4]) {
  float reg[4][4] = {};
  for (int n = 1; n < 4; ++n) for (int c = 0; c < 4; ++c) reg[n][c] = float(sGx[TevColor][n][0] >> (8 * c) & 255) / 255.0f;
  const int stages = int(sGx[NumTevStages][0][0]);
  assert(stages >= 1 && stages <= 16);
  bool written = false;
  for (int s = 0; s < stages; ++s) {
    const auto& order = sGx[TevOrder][s];
    const auto raster = [&](int c) {
      const int channel = order[2] == GX_COLOR0A0 ? 0 : order[2] == GX_COLOR1A1 ? 1 : 9;
      assert(channel < int(sGx[NumChans][0][0]) && "a colour channel that is not sent");
      const auto& control = sGx[ChanCtrl][order[2]];
      assert(control[0] == GX_FALSE && control[2] == GX_SRC_VTX);
      assert(sGx[VtxDesc][GX_VA_CLR0 + channel][0] == GX_DIRECT);
      return vertex[channel][c];
    };
    const auto texture = [&](int c) {
      assert(order[0] == GX_TEXCOORD0 && order[1] == GX_TEXMAP0 && sGx[NumTexGens][0][0] == 1);
      return texel[c];
    };
    const auto previous = [&](int c) {assert(written); return reg[0][c];};
    const auto colour = [&](std::uint32_t arg, int c) {
      switch (arg) {
      case GX_CC_CPREV: return previous(c);
      case GX_CC_C0: return reg[1][c];
      case GX_CC_C1: return reg[2][c];
      case GX_CC_TEXC: return texture(c);
      case GX_CC_RASC: return raster(c);
      case GX_CC_ZERO: return 0.0f;
      }
      assert(false && "a colour input nobody uses here");
      return 0.0f;
    };
    const auto alpha = [&](std::uint32_t arg) {
      switch (arg) {
      case GX_CA_APREV: return previous(3);
      case GX_CA_A0: return reg[1][3];
      case GX_CA_TEXA: return texture(3);
      case GX_CA_RASA: return raster(3);
      case GX_CA_ZERO: return 0.0f;
      }
      assert(false && "an alpha input nobody uses here");
      return 0.0f;
    };
    const auto mix = [](float a, float b, float c, float d) {return std::clamp(d + (a * (1 - c) + b * c), 0.0f, 1.0f);};
    for (const Reg op : {ColorOp, AlphaOp}) {
      const auto& o = sGx[op][s];
      assert(o[0] == GX_TEV_ADD && o[1] == GX_TB_ZERO && o[2] == GX_CS_SCALE_1 && o[3] == GX_TRUE && o[4] == GX_TEVPREV);
    }
    const auto &ci = sGx[ColorIn][s], &ai = sGx[AlphaIn][s];
    float now[4];
    for (int c = 0; c < 3; ++c) now[c] = mix(colour(ci[0], c), colour(ci[1], c), colour(ci[2], c), colour(ci[3], c));
    now[3] = mix(alpha(ai[0]), alpha(ai[1]), alpha(ai[2]), alpha(ai[3]));
    std::memcpy(reg[0], now, sizeof now);
    written = true;
  }
  std::memcpy(out, reg[0], sizeof out);
}

void drawn() {
  const bool colours[2] = {sGx[VtxDesc][GX_VA_CLR0][0] == GX_DIRECT, sGx[VtxDesc][GX_VA_CLR1][0] == GX_DIRECT};
  for (int attr = 0; attr < Keys; ++attr) {
    const std::uint32_t type = sGx[VtxDesc][attr][0];
    assert(type == GX_NONE || (type == GX_DIRECT && (attr == GX_VA_POS || attr == GX_VA_CLR0 || attr == GX_VA_CLR1 || attr == GX_VA_TEX0)));
  }
  assert(sGx[VtxDesc][GX_VA_POS][0] == GX_DIRECT && sGx[VtxDesc][GX_VA_TEX0][0] == GX_DIRECT);
  assert(sGx[VtxFmt][GX_VA_POS][0] == GX_POS_XYZ && sGx[VtxFmt][GX_VA_POS][1] == GX_F32);
  assert(sGx[VtxFmt][GX_VA_TEX0][0] == GX_TEX_ST && sGx[VtxFmt][GX_VA_TEX0][1] == GX_S16 && sGx[VtxFmt][GX_VA_TEX0][2] == 8);
  for (int n = 0; n < 2; ++n)
    assert(!colours[n] || (sGx[VtxFmt][GX_VA_CLR0 + n][0] == GX_CLR_RGBA && sGx[VtxFmt][GX_VA_CLR0 + n][1] == GX_RGBA8));
  const std::size_t stride = 16 + 4 * (colours[0] + colours[1]), bytes = sAt - sBegun;
  assert(sPrim == GX_QUADS && bytes && bytes % (4 * stride) == 0);
  assert(sAnnounced == GX_AUTO || std::size_t(sAnnounced) * stride == bytes);
  assert(bytes / stride <= 0xFFFF);
  for (const unsigned char* p = &sFifo[sBegun]; p != &sFifo[sAt];) {
    Quad& q = sQuads.emplace_back();
    q.around = around();
    for (Corner& c : q.corner) {
      float vertex[2][4] = {};
      std::memcpy(c.place, p, 12), p += 12;
      for (int n = 0; n < 2; ++n) if (colours[n]) for (float& v : vertex[n]) v = float(*p++) / 255.0f;
      std::memcpy(c.texture, p, 4), p += 4;
      for (int t = 0; t < Texels; ++t) tev(Texel[t], vertex, c.colour[t]);
    }
  }
  ++sDraws;
}

// The game around it.
int sMode = 0, sNoRoomIn = 0, sStay = 0;
unsigned long sReserved = 0, sRefused = 0, sLies = 0;
bool sLie = false, sWolf = false, sLantern = false, sMoving = false;
float sTurn = 0, sFrames = 1;
const char* sStage = "D_MN08";
unsigned long sFirst = 0, sSecond = 0, sVerified = 0, sWrong = 0;
alignas(16) unsigned char sCamera[sizeof(camera_process_class)], sPlayer[sizeof(daPy_py_c)], sSettings[sizeof(dusk::UserSettings)];
view_port_class sPort;
view_class& view() {return reinterpret_cast<camera_class*>(sCamera)->view;}
cXyz sFlame;
cXyz* flame() {return sLantern ? &sFlame : nullptr;}
} // namespace

extern "C" {
int twv_vita_fast_mist(void) {return sMode;}
void twv_vita_fast_mist_note(int layer, std::uint32_t quads, std::uint32_t verified, std::uint32_t mismatches) {
  (layer ? sSecond : sFirst) += quads, sVerified += verified, sWrong += mismatches;
}
void GXPosition3f32(f32 x, f32 y, f32 z) {++sCalls, big(x), big(y), big(z);}
void GXColor4u8(u8 r, u8 g, u8 b, u8 a) {const u8 c[4] = {r, g, b, a}; ++sCalls, put(c, 4);}
void GXTexCoord2s16(s16 s, s16 t) {++sCalls, big(s), big(t);}
void GXParam1u32(u32 v) {++sCalls, v = __builtin_bswap32(v), put(&v, 4);}
u8* GXReserveVtxBlock(u32 n) {
  assert(sOpen && sAt + n + 8 <= sFifo.size());
  if (n == 0) { // verify, to read what was just written
    static unsigned char other[96 + 8];
    if (!sLie) return &sFifo[sAt];
    const std::size_t quad = sGx[VtxDesc][GX_VA_CLR0][0] == GX_DIRECT ? 80 : 64;
    std::memcpy(other, &sFifo[sAt - quad], quad);
    other[below(int(quad))] ^= 1 << below(8), ++sLies;
    return other + quad;
  }
  if (sNoRoomIn && ++sReserved % sNoRoomIn == 0) {++sRefused; return nullptr;}
  sRoomEnd = sAt + n;
  std::memset(&sFifo[sRoomEnd], 0xA5, 8);
  return &sFifo[sAt];
}
void GXCommitVtxBlock(u32 n) {
  assert(n && sAt + n <= sRoomEnd);
  for (int i = 0; i < 8; ++i) assert(sFifo[sRoomEnd + i] == 0xA5);
  sAt += n;
}
void GXBegin(GXPrimitive p, GXVtxFmt f, u16 n) {
  assert(!sOpen && f == GX_VTXFMT0);
  ++sCalls, sOpen = true, sBegun = sAt, sPrim = p, sAnnounced = n;
}
void GXEnd() {assert(sOpen); ++sCalls; drawn(); sOpen = false;}
void GXSetNumChans(u8 n) {set(NumChans, 0, n);}
void GXSetNumTexGens(u8 n) {set(NumTexGens, 0, n);}
void GXSetNumTevStages(u8 n) {set(NumTevStages, 0, n);}
void GXSetNumIndStages(u8 n) {set(NumIndStages, 0, n);}
void GXSetCullMode(GXCullMode m) {set(CullMode, 0, m);}
void GXSetCoPlanar(GXBool v) {set(CoPlanar, 0, v);}
void GXSetChanCtrl(GXChannelID c, bool e, GXColorSrc a, GXColorSrc m, u32 l, GXDiffuseFn d, GXAttnFn n) {set(ChanCtrl, c, e, a, m, l, d, n);}
void GXSetChanAmbColor(GXChannelID c, GXColor v) {set(ChanAmb, c, v);}
void GXSetChanMatColor(GXChannelID c, GXColor v) {set(ChanMat, c, v);}
void GXSetCurrentMtx(u32 id) {set(CurrentMtx, 0, id);}
void GXSetTexCoordGen2(GXTexCoordID d, GXTexGenType t, GXTexGenSrc s, u32 m, GXBool n, u32 p) {set(TexGen, d, t, s, m, n, p);}
void GXInitTexObj(GXTexObj*, const void*, u16, u16, GXTexFmt, GXTexWrapMode, GXTexWrapMode, GXBool) {}
void GXInitTexObjLOD(GXTexObj*, GXTexFilter, GXTexFilter, f32, f32, f32, GXBool, GXBool, GXAnisotropy) {}
void GXDestroyTexObj(GXTexObj*) {}
void GXLoadTexObj(GXTexObj* t, GXTexMapID m) {set(TexMap, m, t);}
void GXSetTevOrder(GXTevStageID s, GXTexCoordID c, GXTexMapID m, GXChannelID i) {set(TevOrder, s, c, m, i);}
void GXSetTevColor(GXTevRegID id, GXColor c) {set(TevColor, id, c);}
void GXSetTevKColor(GXTevKColorID id, GXColor c) {set(TevKColor, id, c);}
void GXSetTevColorIn(GXTevStageID s, GXTevColorArg a, GXTevColorArg b, GXTevColorArg c, GXTevColorArg d) {set(ColorIn, s, a, b, c, d);}
void GXSetTevAlphaIn(GXTevStageID s, GXTevAlphaArg a, GXTevAlphaArg b, GXTevAlphaArg c, GXTevAlphaArg d) {set(AlphaIn, s, a, b, c, d);}
void GXSetTevColorOp(GXTevStageID s, GXTevOp o, GXTevBias b, GXTevScale c, GXBool k, GXTevRegID r) {set(ColorOp, s, o, b, c, k, r);}
void GXSetTevAlphaOp(GXTevStageID s, GXTevOp o, GXTevBias b, GXTevScale c, GXBool k, GXTevRegID r) {set(AlphaOp, s, o, b, c, k, r);}
void GXSetTevKColorSel(GXTevStageID s, GXTevKColorSel v) {set(KColorSel, s, v);}
void GXSetTevKAlphaSel(GXTevStageID s, GXTevKAlphaSel v) {set(KAlphaSel, s, v);}
void GXSetTevSwapMode(GXTevStageID s, GXTevSwapSel r, GXTevSwapSel t) {set(SwapMode, s, r, t);}
void GXSetTevSwapModeTable(GXTevSwapSel t, GXTevColorChan r, GXTevColorChan g, GXTevColorChan b, GXTevColorChan a) {set(SwapTable, t, r, g, b, a);}
void GXSetAlphaCompare(GXCompare a, u8 x, GXAlphaOp o, GXCompare b, u8 y) {set(AlphaCompare, 0, a, x, o, b, y);}
void GXSetTevDirect(GXTevStageID s) {set(TevDirect, s, 1);}
void GXSetIndTexOrder(GXIndTexStageID s, GXTexCoordID c, GXTexMapID m) {set(IndOrder, s, c, m);}
void GXSetIndTexCoordScale(GXIndTexStageID s, GXIndTexScale a, GXIndTexScale b) {set(IndScale, s, a, b);}
void GXSetIndTexMtx(GXIndTexMtxID id, const void* m, s8 e) {
  const f32* v = static_cast<const f32*>(m);
  set(IndMtx, id, e, v[0], v[1], v[2], v[3], v[4], v[5]);
}
void GXSetBlendMode(GXBlendMode m, GXBlendFactor s, GXBlendFactor d, GXLogicOp o) {set(BlendMode, 0, m, s, d, o);}
void GXSetColorUpdate(GXBool v) {set(ColorUpdate, 0, v);}
void GXSetAlphaUpdate(GXBool v) {set(AlphaUpdate, 0, v);}
void GXSetDither(GXBool v) {set(Dither, 0, v);}
void GXSetFog(GXFogType t, f32 a, f32 b, f32 c, f32 d, GXColor e) {set(Fog, 0, t, a, b, c, d, e);}
void GXSetFogRangeAdj(GXBool e, u16 c, GXFogAdjTable*) {set(FogRange, 0, e, c);}
void GXSetZMode(GXBool a, GXCompare f, GXBool b) {set(ZMode, 0, a, f, b);}
void GXSetZCompLoc(GXBool v) {set(ZCompLoc, 0, v);}
void GXFlush() {}
void GXLoadPosMtxImm(const void* m, u32 id) {
  const f32* v = static_cast<const f32*>(m);
  set(PosMtx, int(id), v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11]);
}
void GXClearVtxDesc() {for (int attr = 0; attr < Keys; ++attr) set(VtxDesc, attr, 0);}
void GXSetVtxDesc(GXAttr a, GXAttrType t) {set(VtxDesc, a, t);}
void GXSetVtxAttrFmt(GXVtxFmt f, GXAttr a, GXCompCnt c, GXCompType t, u8 frac) {assert(f == GX_VTXFMT0); set(VtxFmt, a, c, t, frac);}
void GXGetVtxAttrFmt(GXVtxFmt f, GXAttr a, GXCompCnt* c, GXCompType* t, u8* frac) {
  assert(f == GX_VTXFMT0);
  *c = GXCompCnt(sGx[VtxFmt][a][0]), *t = GXCompType(sGx[VtxFmt][a][1]), *frac = u8(sGx[VtxFmt][a][2]);
}
void GXSetClipMode(GXClipMode m) {sMoving = false; set(ClipMode, 0, m);}
void GXPushDebugGroup(const char*) {}
void GXPopDebugGroup() {}
void twv_mtx_concat_neon() {assert(false);}
}

camera_process_class* dComIfGp_getCamera(int) {return reinterpret_cast<camera_process_class*>(sCamera);}
view_class* dComIfGd_getView() {return &view();}
Mtx44* dComIfGd_getProjViewMtx() {return &view().projViewMtx;}
view_port_class* dComIfGd_getViewport() {return &sPort;}
fopAc_ac_c* dComIfGp_getPlayer(int) {return reinterpret_cast<daPy_py_c*>(sPlayer);}
int dComIfGp_roomControl_getStayNo() {return sStay;}
const char* dComIfGp_getStartStageName() {return sStage;}
int daPy_py_c::checkNowWolfEyeUp() {return sWolf;}
dCcS* dComIfG_Ccsp() {alignas(16) static unsigned char ccs[sizeof(dCcS)]; return reinterpret_cast<dCcS*>(ccs);}
void dCcMassS_Mng::Prepare() {sMoving = true;} // the loop comes next
f32 dusk::game_clock::original_frames() {return sMoving ? sFrames : sTurn;} // before it: the layer's own turn
dusk::UserSettings& dusk::getSettings() {return *reinterpret_cast<dusk::UserSettings*>(sSettings);}
void makeTexCoordTable() {}
void makeAlphaCmpTable() {}
void makeZModeTable() {}
void makeTevSwapTable() {}
void J3DUClipper::init() {}
bool dusk::config::ConfigVarBase::has_subscribers() const {return false;}
void dusk::config::ConfigVarBase::notify_changed(const void*) {}
void dusk::interp::record_final_mtx(f32 (*)[4], const void*) {}
bool dusk::interp::lookup_replacement(const void*, f32 (*)[4]) {return false;}
void* J3DShape::sOldVcdVatCmd;
counter_class g_Counter;
f32 mDoGph_gInf_c::m_minXF, mDoGph_gInf_c::m_widthF, mDoGph_gInf_c::m_safeMinXF, mDoGph_gInf_c::m_safeWidthF;
alignas(16) unsigned char sLight[sizeof(dScnKy_env_light_c)] asm("g_env_light");

namespace {
alignas(16) unsigned char sPacket[sizeof(dKankyo_evil_Packet)], sStart[sizeof(dKankyo_evil_Packet)];
dKankyo_evil_Packet& packet() {return *reinterpret_cast<dKankyo_evil_Packet*>(sPacket);}

void turnTo(Mtx m, float yaw, float pitch) {
  const float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
  const float rows[3][3] = {{cy, 0, -sy}, {sy * sp, cp, cy * sp}, {sy * cp, -sp, cy * cp}};
  for (int r = 0; r < 3; ++r) for (int c = 0; c < 4; ++c) m[r][c] = c < 3 ? rows[r][c] : 0.0f;
}

// A place, a view and its particles.
void scene() {
  auto& light = g_env_light;
  std::memset(sLight, 0, sizeof sLight);
  light.mpEvilPacket = &packet();
  const int counts[] = {2000, 2000, 1000, 500, 37, 1, 0};
  light.field_0x1054 = counts[below(7)];
  sStage = below(5) ? "D_MN08" : "D_MN08A";
  const int stays[] = {0, 0, 1, 1, 11, 51};
  sStay = stays[below(6)];
  sWolf = below(6) == 0, sLantern = below(2);
  sFrames = below(3) ? 1.0f : float(below(9)) / 4;
  g_Counter.mCounter0 = int(rng());

  view_class& v = view();
  cXyz& eye = v.lookat.eye;
  eye.set(below(9) ? real(8000) : -5000.0f, real(3000), real(8000));
  v.fovy = below(8) ? 40.5f + float(below(40)) : 30.0f + float(below(11));
  turnTo(v.viewMtxNoTrans, real(3.2f), real(1.2f));
  float whole[4][4] = {};
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) whole[r][c] = v.viewMtxNoTrans[r][c];
    whole[r][3] = -(whole[r][0] * eye.x + whole[r][1] * eye.y + whole[r][2] * eye.z);
  }
  whole[3][3] = 1;
  const float cot = 1 / std::tan(v.fovy * 0.0087266463f), nearZ = 1, farZ = 100000;
  const float proj[4][4] = {{cot / 1.76f, 0, 0, 0}, {0, cot, 0, 0},
                            {0, 0, -nearZ / (farZ - nearZ), -(farZ * nearZ) / (farZ - nearZ)}, {0, 0, -1, 0}};
  for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) {
    v.projViewMtx[r][c] = 0;
    for (int k = 0; k < 4; ++k) v.projViewMtx[r][c] += proj[r][k] * whole[k][c];
  }
  sPort = {};
  sPort.x_orig = below(4) ? 0.0f : real(60), sPort.y_orig = below(4) ? 0.0f : real(60);
  sPort.width = 608, sPort.height = 448;
  mDoGph_gInf_c::m_minXF = below(2) ? 0.0f : -93.5f, mDoGph_gInf_c::m_widthF = below(2) ? 608.0f : 795.0f;
  mDoGph_gInf_c::m_safeMinXF = below(2) ? 0.0f : -91.0f, mDoGph_gInf_c::m_safeWidthF = below(2) ? 608.0f : 790.0f;
  auto& mirror = dusk::getSettings().game.enableMirrorMode;
  mirror.registered = true, mirror.setValue(below(4) == 0);

  // Boss lights: usually none.
  const bool bosses = below(4) == 0;
  for (int i = 0; i < 8; ++i) {
    light.field_0x0c18[i].field_0x26 = bosses ? u8(below(3)) : i < 6 ? u8(2 * below(2)) : u8(1); // the last two are never asked
    light.field_0x0c18[i].mPos.set(eye.x + real(4000), eye.y + real(4000), eye.z + real(4000));
  }

  std::memset(sStart, 0, sizeof sStart);
  auto& p = *reinterpret_cast<dKankyo_evil_Packet*>(sStart);
  const float spread = below(3) ? 2500.0f : 300.0f;
  const bool glowing = bosses || below(5) == 0;
  for (EF_EVIL_EFF& e : p.mEffect) {
    const int kind = below(40);
    e.mStatus = s8(kind == 0 ? 0 : kind < 5 ? 2 : kind == 5 ? 3 : 1);
    e.mBasePos.set(eye.x + real(spread), below(9) ? eye.y + real(spread) : -float(below(4000)), eye.z + real(spread));
    e.mPosition.set(real(20), real(20), real(20));
    if (below(300) == 0) e.mBasePos = eye, e.mPosition.set(0, 0, 0);
    e.field_0x24 = below(4) ? 1.0f : below(9) ? float(rng()) / 4294967296.0f : 1e-7f * float(below(20));
    e.field_0x2c = glowing && below(3) ? float(rng()) / 4294967296.0f : 0.0f;
    e.field_0x38 = below(30) ? 60.0f + float(below(1000)) / 7 : 8999.0f + float(below(3));
    e.field_0x3c = u16(rng()), e.field_0x3e = u16(rng());
  }
}

struct Outcome {
  std::vector<Quad> quads;
  std::vector<unsigned char> state, particles;
  unsigned long draws, calls;
};
Outcome run(int mode, float turn) {
  std::memcpy(sPacket, sStart, sizeof sPacket);
  std::memset(sGx, 0, sizeof sGx);
  // Whatever was drawn before: a format of its own for the colour the second layer borrows.
  sGx[VtxFmt][GX_VA_CLR1][0] = GX_CLR_RGB, sGx[VtxFmt][GX_VA_CLR1][1] = GX_RGB565, sAroundOld = true;
  sQuads.clear(), sAt = 0, sMode = mode, sTurn = turn, sMoving = false;
  const unsigned long draws = sDraws, calls = sCalls;
  static Mtx place = {{1, 0, 0, 3}, {0, 1, 0, 4}, {0, 0, 1, 5}};
  alignas(16) static unsigned char pictures[2][64];
  u8* textures[2] = {pictures[0], pictures[1]};
  dKyr_evil_draw(place, textures);
  assert(!sOpen && !sMoving);
  const auto* gx = reinterpret_cast<const unsigned char*>(sGx);
  return {sQuads, {gx, gx + sizeof sGx}, {sPacket, sPacket + sizeof sPacket}, sDraws - draws, sCalls - calls};
}

void same(const Outcome& a, const Outcome& b) {
  assert(a.quads.size() == b.quads.size());
  for (std::size_t i = 0; i < a.quads.size(); ++i) {
    const Quad &x = a.quads[i], &y = b.quads[i];
    assert(x.around == y.around);
    for (int c = 0; c < 4; ++c) {
      assert(!std::memcmp(x.corner[c].place, y.corner[c].place, 12) && !std::memcmp(x.corner[c].texture, y.corner[c].texture, 4));
      for (int t = 0; t < Texels; ++t) for (int k = 0; k < 4; ++k) assert(x.corner[c].colour[t][k] == y.corner[c].colour[t][k]);
    }
  }
  assert(a.state == b.state && a.particles == b.particles);
}
} // namespace

int main() {
  // Every virtual function of the player answers for getKandelaarFlamePos, the only one that is called.
  static void* table[1024];
  for (void*& entry : table) entry = reinterpret_cast<void*>(+flame);
  *reinterpret_cast<void***>(sPlayer) = table;
  unsigned long quads = 0, plain = 0, before = 0, after = 0, originals = 0;
  for (int round = 0; round < 400; ++round) {
    scene();
    sNoRoomIn = round % 3 == 0 ? 1 + below(5) : 0;
    const Outcome off = run(0, float(below(900)) / 7);
    const unsigned long first = sFirst, second = sSecond, verified = sVerified;
    const Outcome on = run(1, 0);
    assert(sFirst - first + sSecond - second == off.quads.size() && sVerified == verified);
    same(off, on);
    const Outcome verify = run(2, 0);
    same(off, verify);
    assert(sWrong == 0 && sVerified - verified == off.quads.size() && verify.draws == off.draws);
    quads += off.quads.size(), before += off.calls, after += on.calls, originals += off.draws;
    bool glows = false;
    for (int i = 0; i < 6; ++i) glows |= g_env_light.field_0x0c18[i].field_0x26 == 1;
    for (const EF_EVIL_EFF& e : reinterpret_cast<const dKankyo_evil_Packet*>(sStart)->mEffect) glows |= e.field_0x2c != 0;
    if (!glows) assert(on.draws <= 2), ++plain; // one draw per layer
  }
  assert(quads > 100000 && plain > 100 && sRefused > 100 && sFirst > sSecond && sSecond > 10000);
  std::printf("fast_mist_test ok: %lu quads the same, %lu draws of one before; %lu GX calls instead of %lu\n", quads, originals, after, before);

  // Verify notices any bit of any quad.
  sNoRoomIn = 0;
  for (int round = 0; round < 40; ++round) {
    scene();
    sLie = true;
    const unsigned long wrong = sWrong, lies = sLies;
    run(2, 0);
    sLie = false;
    assert(sWrong - wrong == sLies - lies);
  }
  assert(sLies > 1000);
  std::printf("verify noticed %lu of %lu changed bits\n", sWrong, sLies);
}
