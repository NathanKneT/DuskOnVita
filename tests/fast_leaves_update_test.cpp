// patches/dusklight/0085 (--vita-fast-leaves-update): the game's own dGrass_packet_c::update and
// dFlower_packet_c::update, off, on and in verify from the same start: the same leaves, spins, sway
// states and matrix stack, and the same matrix for every leaf in view of a shown tick.
// Then patches/dusklight/0082 (--vita-fast-leaves) in their draw(): the same GX calls with the same
// arguments, and the same vertex bytes, in the same order. With patches/dusklight/0107 (--vita-gxm-leaf-instances)
// too, once each instanced draw is written out as the vertices the GPU makes of it.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <vector>
#define private public
#define protected public
#include "d/actor/d_a_grass.cpp"
#undef private
#undef protected

static int sMode = 0;
static bool sUnseen = false, sCapture = false;
static unsigned long sOn = 0, sOnUnseen = 0, sVerified = 0, sDifferent = 0, sEntered = 0;
static float sWind = 0;
static const char* sStage = "F_SP103";
static std::uint32_t sCalls = 0; // the clip and ground queries of an update, in order

extern "C" int twv_vita_fast_actor_mode(int which) {assert(which == 14); return sMode;}
extern "C" void twv_vita_fast_actor_count(int which, int fast, int mismatch) {
  assert(which == 14);
  sOn += fast != 0, sOnUnseen += fast == 2;
  if (mismatch >= 0) ++sVerified, sDifferent += mismatch;
}
// The game around it. The answers depend on the place asked about only.
static std::uint32_t mixed(float x, float z) {
  std::uint32_t a, b;
  std::memcpy(&a, &x, 4), std::memcpy(&b, &z, 4);
  a = (a ^ (b * 2654435761u)) * 2246822519u;
  return a ^ (a >> 15);
}
static int sSeenIn16 = 8;
bool dusk::game_clock::vita_tick_has_successor() {return sUnseen;}
bool dMw_isCapturePending() {return sCapture;}
f32 dKyw_get_wind_pow() {return sWind;}
const char* dComIfGp_getStartStageName() {return sStage;}
int J3DUClipper::clip(f32 const (*)[4], Vec at, f32) const {
  sCalls = sCalls * 31 + mixed(at.x, at.z);
  return int(mixed(at.x, at.z) >> 7 & 15) >= sSeenIn16;
}
void J3DUClipper::calcViewFrustum() {std::memcpy(&_34[0], &mFar, 4); sCalls = sCalls * 31 + _34[2];}
#define EMPTY(type) type::type() {} type::~type() {}
EMPTY(cBgS_PolyInfo) EMPTY(cBgS_Chk) EMPTY(dBgS_PolyPassChk) EMPTY(dBgS_GrpPassChk) EMPTY(dBgS_Chk) EMPTY(cBgS_GndChk)
dBgS& dComIfG_Bgsp() {alignas(16) static unsigned char bgs[16]; return *reinterpret_cast<dBgS*>(bgs);}
EMPTY(dBgS_GndChk)
static cXyz sAsked;
void cBgS_GndChk::SetPos(cXyz const* at) {sAsked = *at;}
static f32 ground(const cXyz& at) {
  sCalls = sCalls * 31 + mixed(at.x, at.z) + 1;
  return mixed(at.x, at.z) & 3 ? at.y - float(mixed(at.x, at.z) >> 9 & 63) : -G_CM3D_F_INF;
}
f32 cBgS::GroundCross(cBgS_GndChk*) {return ground(sAsked);}
f32 fopAcM_gc_c::mGroundY;
bool fopAcM_gc_c::gndCheck(cXyz const* at) {mGroundY = ground(*at); return mGroundY != -G_CM3D_F_INF;}
int J3DDrawBuffer::entryImm(J3DPacket*, u16 at) {assert(at == 0); ++sEntered; return 1;}
J3DDrawBuffer* dComIfGd_getListPacket() {return nullptr;}

// Frame interpolation is off: nothing to record. The C matrix product is the one used.
void dusk::interp::record_final_mtx(f32 (*)[4], const void*) {}
bool dusk::interp::lookup_replacement(const void*, f32 (*)[4]) {return false;}
extern "C" void twv_mtx_concat_neon() {assert(false);}

// The tables the game reads from the disc: any bytes do here.
bool dusk::LoadArchivedRelAsset(void* to, u32, const char*, std::initializer_list<OffsetVersion>, s32 size) {
  for (int i = 0; i < size; ++i) static_cast<unsigned char*>(to)[i] = (unsigned char)(i * 37 >> 2);
  return true;
}

// What the draws send: each GX call's name and arguments, and the vertices as the FIFO holds them.
static std::vector<unsigned char> sSent(std::size_t(1) << 24);
static std::size_t sAt = 0; // the write position
static void put(const void* data, std::size_t n) {
  assert(sAt + n + 8 <= sSent.size());
  std::memcpy(&sSent[sAt], data, n);
  sAt += n;
}
template <class... Args> static void call(const char* name, const Args&... args) {
  put(name, std::strlen(name));
  (put(&args, sizeof args), ...);
}
static void big(f32 v) {
  std::uint32_t b;
  std::memcpy(&b, &v, 4);
  b = __builtin_bswap32(b);
  put(&b, 4);
}
static int sNoRoomIn = 0; // GXReserveVtxBlock: one call in this many finds no room (0: none)
static unsigned long sReserved = 0, sRefused = 0;
static int sLeavesMode = 0;
static unsigned long sBlocks = 0, sByCalls = 0, sChecked = 0, sWrong = 0;
// GXBeginInstanced: what the draw was begun with, the block given for its vertices and entries, and the draw
// written out at GXEnd as the original calls would have sent it.
static int sInstances = 0, sInstancedNoRoomIn = 0;
static unsigned long sInstancedAsked = 0, sInstancedRefused = 0, sInstancedDraws = 0, sInstancesDrawn = 0, sInstancedBytes = 0;
static struct {
  bool open = false, committed = false;
  GXVtxFmt fmt;
  u8 color;
  u32 vertices, instances, bytes;
  std::vector<u16> indices;
  std::vector<unsigned char> block;
} sDraw;
static void writeOut() {
  const u32 stride = sDraw.color == GX_INSTANCE_RGB0 ? 18 : 19;
  assert(sDraw.committed && sDraw.bytes == sDraw.vertices * stride + sDraw.instances * GX_INSTANCE_BYTES);
  assert(sDraw.instances != 0 && sDraw.indices.size() % 3 == 0 && sDraw.color <= GX_INSTANCE_COLOR1);
  u32 emitted = 0;
  call("Begin", GX_TRIANGLES, sDraw.fmt, u16(GX_AUTO));
  for (u32 n = 0; n < sDraw.instances; ++n) {
    const unsigned char* entry = sDraw.block.data() + sDraw.vertices * stride + n * GX_INSTANCE_BYTES;
    Mtx m;
    std::memcpy(m, entry, sizeof m);
    if (emitted + sDraw.indices.size() > 0xFFFF) { // the game's split_batch
      call("End"), call("Begin", GX_TRIANGLES, sDraw.fmt, u16(GX_AUTO));
      emitted = 0;
    }
    emitted += u32(sDraw.indices.size());
    for (const u16 index : sDraw.indices) {
      assert(index < sDraw.vertices);
      const unsigned char* v = sDraw.block.data() + index * stride;
      Vec at, to;
      for (int k = 0; k < 3; ++k) {
        std::uint32_t bits;
        std::memcpy(&bits, v + k * 4, 4);
        bits = __builtin_bswap32(bits);
        std::memcpy(&at.x + k, &bits, 4);
      }
      MTXMultVec(m, &at, &to);
      big(to.x), big(to.y), big(to.z);
      if (sDraw.color == GX_INSTANCE_RGB0) put(v + 12, 1), put(entry + 48, 3), put(v + 16, 2);
      else put(v + 12, 2), put(entry + 48, 4), put(v + 18, 1);
    }
  }
  call("End");
  ++sInstancedDraws, sInstancesDrawn += sDraw.instances, sInstancedBytes += sDraw.bytes;
  sDraw.open = false;
}
extern "C" {
int twv_gpu_leaf_instances() {return sInstances;}
u8* GXBeginInstanced(GXVtxFmt fmt, u16 vertices, const u16* indices, u32 count, u32 instances, u8 color, u32 bytes) {
  assert(!sDraw.open);
  if (sInstancedNoRoomIn && ++sInstancedAsked % sInstancedNoRoomIn == 0) {++sInstancedRefused; return nullptr;}
  sDraw = {true, false, fmt, color, vertices, instances, bytes, {indices, indices + count}, {}};
  sDraw.block.assign(bytes + 8, 0xA5);
  return sDraw.block.data();
}
int twv_vita_fast_leaves() {return sLeavesMode;}
void twv_vita_fast_leaves_note(std::uint32_t blades, std::uint32_t original, std::uint32_t verified, std::uint32_t wrong) {
  sBlocks += blades, sByCalls += original, sChecked += verified, sWrong += wrong;
}
void GXPosition3f32(f32 x, f32 y, f32 z) {big(x), big(y), big(z);}
void GXNormal1x8(u8 i) {put(&i, 1);}
void GXColor1x8(u8 i) {put(&i, 1);}
void GXTexCoord1x8(u8 i) {put(&i, 1);}
void GXColor4u8(u8 r, u8 g, u8 b, u8 a) {put(&r, 1), put(&g, 1), put(&b, 1), put(&a, 1);}
u8* GXReserveVtxBlock(u32 n) {
  assert(sAt + n + 8 <= sSent.size());
  if (n == 0) return &sSent[sAt]; // verify, to read what was just written
  if (sNoRoomIn && ++sReserved % sNoRoomIn == 0) {++sRefused; return nullptr;}
  std::memset(&sSent[sAt + n], 0xA5, 8);
  return &sSent[sAt];
}
void GXCommitVtxBlock(u32 n) {
  if (sDraw.open) {
    assert(n == sDraw.bytes && !sDraw.committed);
    for (int i = 0; i < 8; ++i) assert(sDraw.block[n + i] == 0xA5);
    sDraw.committed = true;
    return;
  }
  for (int i = 0; i < 8; ++i) assert(sSent[sAt + n + i] == 0xA5);
  sAt += n;
}
void GXBegin(GXPrimitive p, GXVtxFmt f, u16 n) {assert(!sDraw.open); call("Begin", p, f, n);}
void GXEnd() {if (sDraw.open) writeOut(); else call("End");}
void GXSetNumIndStages(u8 n) {call("NumInd", n);}
void GXSetNumChans(u8 n) {call("NumChans", n);}
void GXSetNumTevStages(u8 n) {call("NumTev", n);}
void GXClearVtxDesc() {call("ClearVtxDesc");}
void GXSetVtxDesc(GXAttr a, GXAttrType t) {call("VtxDesc", a, t);}
void GXSetVtxDescv(GXVtxDescList* list) {
  for (; list->attr != GX_VA_NULL; ++list) call("VtxDescv", list->attr, list->type);
}
void GXSetVtxAttrFmt(GXVtxFmt f, GXAttr a, GXCompCnt c, GXCompType t, u8 frac) {call("VtxAttrFmt", f, a, c, t, frac);}
void GXSetArray(GXAttr a, const void* data, u32 size, u8 stride, bool le) {call("Array", a, data, size, stride, le);}
void GXCallDisplayList(const void* list, u32 n) {call("CallDL", list, n);}
void GXLoadTexObj(GXTexObj* t, GXTexMapID m) {call("Tex", t, m);}
void GXLoadPosMtxImm(const void* m, u32 id) {call("PosMtx", *static_cast<const Mtx*>(m), id);}
void GXLoadNrmMtxImm(const void* m, u32 id) {call("NrmMtx", *static_cast<const Mtx*>(m), id);}
void GXSetChanCtrl(GXChannelID c, bool e, GXColorSrc a, GXColorSrc m, u32 l, GXDiffuseFn d, GXAttnFn n) {
  call("ChanCtrl", c, e, a, m, l, d, n);
}
void GXSetChanAmbColor(GXChannelID c, GXColor v) {call("Amb", c, v);}
void GXSetTevColorS10(GXTevRegID id, GXColorS10 c) {call("TevColor", id, c);}
void GXSetTevOrder(GXTevStageID s, GXTexCoordID c, GXTexMapID m, GXChannelID i) {call("TevOrder", s, c, m, i);}
void GXSetTevColorIn(GXTevStageID s, GXTevColorArg a, GXTevColorArg b, GXTevColorArg c, GXTevColorArg d) {
  call("ColorIn", s, a, b, c, d);
}
void GXSetTevAlphaIn(GXTevStageID s, GXTevAlphaArg a, GXTevAlphaArg b, GXTevAlphaArg c, GXTevAlphaArg d) {
  call("AlphaIn", s, a, b, c, d);
}
void GXSetTevColorOp(GXTevStageID s, GXTevOp o, GXTevBias b, GXTevScale c, GXBool k, GXTevRegID r) {
  call("ColorOp", s, o, b, c, k, r);
}
void GXSetTevAlphaOp(GXTevStageID s, GXTevOp o, GXTevBias b, GXTevScale c, GXBool k, GXTevRegID r) {
  call("AlphaOp", s, o, b, c, k, r);
}
void GXSetCullMode(GXCullMode m) {call("Cull", m);}
}
void GFSetTevColorS10(GXTevRegID id, GXColorS10 c) {call("GFTevColor", id, c);}
void J3DSys::reinitGX() {call("reinitGX");}
void dKy_setLight_again() {call("light_again");}
void dKy_Global_amb_set(dKy_tevstr_c* t) {call("global_amb", t);}
void dKy_GfFog_tevstr_set(dKy_tevstr_c* t) {call("gf_fog", t);}
void dKy_GxFog_tevstr_set(dKy_tevstr_c* t) {call("gx_fog", t);}
void dKy_setLight_nowroom_grass(char room, f32 v) {call("light_room", room, v);}
static bool sWolf = false;
static f32 sTime = 0;
BOOL dKy_SunMoon_Light_Check() {return TRUE;}
f32 dScnKy_env_light_c::getDaytime() {return sTime;}
int daPy_py_c::checkNowWolfEyeUp() {return sWolf;}
alignas(16) static unsigned char sTevStr[64][sizeof(dKy_tevstr_c)];
dKy_tevstr_c* dComIfGp_roomControl_getTevStr(int room) {return reinterpret_cast<dKy_tevstr_c*>(sTevStr[room]);}
dStage_roomDt_c* dComIfGp_roomControl_getStatusRoomDt(int) {return nullptr;}
u8 dComIfGp_roomControl_checkStatusFlag(int room, u8 flag) {assert(flag == 0x10); return room % 5 != 4;}
void* J3DShape::sOldVcdVatCmd;

// The game's objects the updates read: storage only, no constructor runs.
#define STORAGE(type, name, symbol) alignas(16) unsigned char name[sizeof(type)] asm(symbol)
STORAGE(dusk::game_clock::FrameTiming, sTiming, "_ZN4dusk10game_clock13g_frameTimingE");
STORAGE(dScnKy_env_light_c, sLight, "g_env_light");
STORAGE(J3DSys, sSys, "j3dSys");
STORAGE(J3DUClipper, sClipper, "_ZN14mDoLib_clipper8mClipperE");
f32 mDoLib_clipper::mSystemFar;
dFlower_packet_c* daGrass_c::m_flower;

namespace {
std::mt19937 rng(85);
int below(int n) {return int(rng() % unsigned(n));}
float real(float range) {return (float(rng()) / 4294967296.0f * 2 - 1) * range;}

template <class Packet> struct State {
  alignas(16) unsigned char packet[sizeof(Packet)];
  s16 spins[1500];
  Mtx stack;
  std::uint32_t calls;
};
template <class Packet> void random(State<Packet>& s);
template <> void random(State<dGrass_packet_c>& s) {
  auto& p = *reinterpret_cast<dGrass_packet_c*>(s.packet);
  const int filled = below(6) ? 8 : 0;
  for (dGrass_data_c& leaf : p.m_data) {
    leaf.m_state = below(16) < filled ? (below(30) ? 2 : 1) : 0;
    leaf.field_0x01 = u8(below(4));
    const int kind = below(3);
    leaf.field_0x02 = s8(kind == 0 ? -1 - below(40) : kind == 1 ? below(8) : below(112));
    leaf.field_0x05 = u8(below(14));
    leaf.m_pos.set(real(30000), real(2000), real(30000));
    leaf.mp_next = &p.m_data[below(1500)];
  }
  for (dGrass_anm_c& a : p.m_anm) a.m_state = u8(below(3)), a.m_angY = s16(rng()), a.m_angX = s16(rng());
  for (s16& spin : s.spins) spin = s16(rng());
}
template <> void random(State<dFlower_packet_c>& s) {
  auto& p = *reinterpret_cast<dFlower_packet_c*>(s.packet);
  const int filled = below(6) ? 8 : 0;
  for (dFlower_data_c& leaf : p.m_data) {
    leaf.m_state = u8((below(16) < filled ? 2 : 0) | (below(30) ? 0 : 0x20) | (below(2) ? 4 : 0) | (rng() & 0x51));
    leaf.field_0x01 = s8(below(72));
    leaf.field_0x03 = u8(below(5));
    leaf.m_pos.set(real(30000), real(2000), real(30000));
    leaf.mp_next = &p.m_data[below(1000)];
  }
  for (dFlower_anm_c& a : p.m_anm) a.m_state = u8(below(3)), a.m_angY = s16(rng()), a.m_angX = s16(rng());
}
bool inView(const dGrass_data_c& leaf) {return leaf.m_state != 0 && !(leaf.field_0x01 & 2);}
bool inView(const dFlower_data_c& leaf) {return (leaf.m_state & 2) && !(leaf.m_state & 4);}

unsigned long sLeaves = 0;
// The packets hold pointers to their own leaves, so every run is in the same place.
template <class Packet> void run(State<Packet>& place, const State<Packet>& start, int mode, State<Packet>& out) {
  std::memcpy(&place, &start, sizeof start);
  std::memcpy(sTwvGrassSpin, start.spins, sizeof start.spins);
  std::memcpy(mDoMtx_stack_c::get(), start.stack, sizeof(Mtx));
  sMode = mode, sCalls = 0;
  const unsigned long entered = sEntered;
  reinterpret_cast<Packet*>(place.packet)->update();
  assert(sEntered == entered + 1);
  std::memcpy(&out, &place, sizeof place);
  std::memcpy(out.spins, sTwvGrassSpin, sizeof out.spins);
  std::memcpy(out.stack, mDoMtx_stack_c::get(), sizeof(Mtx));
  out.calls = sCalls;
}
template <class Packet> void compare(const State<Packet>& a, const State<Packet>& b, bool matrices, bool sameSways) {
  const auto& p = *reinterpret_cast<const Packet*>(a.packet);
  const auto& q = *reinterpret_cast<const Packet*>(b.packet);
  assert(!std::memcmp(a.spins, b.spins, sizeof a.spins) && !std::memcmp(a.stack, b.stack, sizeof a.stack));
  const std::size_t n = std::size(p.m_data);
  for (std::size_t i = 0; i < n; ++i) {
    const auto &x = p.m_data[i], &y = q.m_data[i];
    assert(!std::memcmp((const void*)&x, (const void*)&y, offsetof(std::remove_cvref_t<decltype(x)>, m_modelMtx)));
    assert(x.mp_next == y.mp_next);
    if (matrices && inView(x)) assert(!std::memcmp(x.m_modelMtx, y.m_modelMtx, sizeof(Mtx))), ++sLeaves;
  }
  for (std::size_t i = 0; i < std::size(p.m_anm); ++i) {
    const auto &x = p.m_anm[i], &y = q.m_anm[i];
    assert(x.m_state == y.m_state && x.m_angY == y.m_angY && x.m_angX == y.m_angX);
    if (sameSways) assert(!std::memcmp(x.m_animMtx, y.m_animMtx, sizeof(Mtx)));
  }
  const char *from = (const char*)&p.m_anm[std::size(p.m_anm)] - (const char*)&p + (const char*)&p;
  assert(!std::memcmp(from, (const char*)&q + (from - (const char*)&p), std::size_t((const char*)&p + sizeof p - from)));
}
template <class Packet> void rounds(int count) {
  auto place = std::make_unique<State<Packet>>(), start = std::make_unique<State<Packet>>();
  std::unique_ptr<State<Packet>> out[3];
  for (auto& o : out) o = std::make_unique<State<Packet>>();
  if constexpr (std::is_same_v<Packet, dFlower_packet_c>)
    daGrass_c::m_flower = reinterpret_cast<dFlower_packet_c*>(place->packet);
  for (int round = 0; round < count; ++round) {
    // The matrices start as noise: one that is read before it is built shows.
    for (unsigned char& byte : start->packet) byte = (unsigned char)rng();
    random(*start);
    // Leaves point into the packet the updates run on.
    auto& s = *reinterpret_cast<Packet*>(start->packet);
    auto& at = *reinterpret_cast<Packet*>(place->packet);
    for (auto& leaf : s.m_data) leaf.mp_next = &at.m_data[leaf.mp_next - s.m_data];
    for (auto& row : start->stack) for (f32& v : row) v = real(9);
    sUnseen = below(2), sCapture = below(4) == 0;
    sWind = float(below(100)) / 100.0f;
    sStage = below(5) ? "F_SP103" : "D_MN54A";
    sSeenIn16 = below(8) == 0 ? 0 : 1 + below(16);
    g_env_light.light_init_timer = u8(below(4));
    const unsigned long on = sOn, unseen = sOnUnseen, verified = sVerified;
    for (int mode = 0; mode < 3; ++mode) run(*place, *start, mode, *out[mode]);
    const bool hidden = sUnseen && !sCapture;
    assert(sOn == on + 1 && sOnUnseen == unseen + hidden && sVerified == verified + 1 && sDifferent == 0);
    compare(*out[0], *out[1], !hidden, false);
    compare(*out[0], *out[2], true, true); // verify leaves the original's result, sway matrices included
    assert(out[0]->calls == out[1]->calls);
  }
}
}

// A leaf's template as decode_leaf_template makes one: positions listed at their first use.
static void leafTemplate(batch::LeafTemplate& leaf, int positions, int normals, int colors, int coords) {
  leaf.vtxCount = leaf.posRefCount = 0;
  bool seen[256] = {};
  int refs = 1 + below(positions < 30 ? positions : 30);
  u8 pick[30];
  for (int i = 0; i < refs; ++i) pick[i] = u8(below(positions));
  const int count = 3 * (1 + below(below(6) ? 12 : 64));
  for (int i = 0; i < count; ++i) {
    batch::LeafTemplate::Vtx& v = leaf.vtx[leaf.vtxCount++];
    v = {pick[below(refs)], u8(below(normals)), u8(below(colors)), u8(below(coords))};
    if (i && below(5) < 2) v = leaf.vtx[below(i)]; // triangles share vertices
    if (!seen[v.pos]) seen[v.pos] = true, leaf.posRefs[leaf.posRefCount++] = v.pos;
  }
}
static Vec sPos[256], sNrm[256], sTex[256];
static GXColor sCol[256];
static void templates(dGrass_packet_c& p) {
  p.mp_pos = sPos, p.mp_normal = sNrm, p.mp_colors = sCol, p.mp_texCoords = sTex;
  for (auto* t : {&p.mTplKusa9q, &p.mTplKusa9qCut, &p.mTplTengusa}) leafTemplate(*t, 256, 256, 256, 256);
}
static void templates(dFlower_packet_c& p) {
  p.mp_pos = sPos, p.mp_colors = sCol, p.mp_texCoords = sTex;
  const int own = int(sizeof l_flowerPos / sizeof(Vec));
  for (auto* t : {&p.mTplHana00, &p.mTplHana00Cut}) leafTemplate(*t, own, 256, 256, 256);
  for (auto* t : {&p.mTplHana01, &p.mTplHana01Cut00, &p.mTplHana01Cut}) leafTemplate(*t, 256, 256, 256, 256);
}
static unsigned long sBytes = 0;
template <class Packet> static void draws(int count) {
  auto place = std::make_unique<State<Packet>>();
  auto& p = *reinterpret_cast<Packet*>(place->packet);
  for (int round = 0; round < count; ++round) {
    for (unsigned char& byte : place->packet) byte = (unsigned char)rng();
    random(*place);
    templates(p);
    for (auto& leaf : p.m_data) {
      for (auto& row : leaf.m_modelMtx) for (f32& v : row) v = below(9) ? real(300) : 0.0f;
    }
    // The leaves of a few rooms, in any order; each is in one room at most.
    for (auto& room : p.m_room) room.mp_data = nullptr;
    std::vector<int> order(std::size(p.m_data));
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = int(i);
    std::shuffle(order.begin(), order.end(), rng);
    const int rooms = 1 + below(5), placed = below(5) ? below(int(order.size()) / 3) : int(order.size());
    for (int i = 0; i < placed; ++i) {
      auto& room = p.m_room[below(rooms)];
      p.m_data[order[std::size_t(i)]].mp_next = room.mp_data;
      room.mp_data = &p.m_data[order[std::size_t(i)]];
    }
    for (Vec& v : sPos) v = {real(120), real(250), real(120)};
    for (GXColor& c : sCol) c = {u8(rng()), u8(rng()), u8(rng()), u8(rng())};
    for (auto& t : sTevStr) for (unsigned char& byte : t) byte = (unsigned char)rng();
    auto& light = *reinterpret_cast<dScnKy_env_light_c*>(sLight);
    std::memset(sLight, 0, sizeof sLight);
    light.grass_light_inf_rate = float(below(100)) / 100, light.bg_light_influence = float(below(100)) / 100;
    for (auto& c : light.bg_amb_col) c.r = u8(below(64)), c.g = u8(below(64)), c.b = u8(below(64));
    sWolf = below(4) == 0, sTime = float(below(360)), sStage = below(5) ? "F_SP103" : "D_MN01A";
    std::vector<unsigned char> sent[3];
    const unsigned long blocks = sBlocks, calls = sByCalls, checked = sChecked, instanced = sInstancedDraws;
    for (sLeavesMode = 0; sLeavesMode < 3; ++sLeavesMode) {
      sNoRoomIn = round % 3 == 0 ? 1 + below(9) : 0;
      sAt = 0;
      p.Packet::draw(); // no constructor ran: no virtual table
      sent[sLeavesMode].assign(sSent.begin(), sSent.begin() + std::ptrdiff_t(sAt));
    }
    assert(sent[0] == sent[1] && sent[0] == sent[2]);
    assert(sWrong == 0 && sBlocks - blocks + sByCalls - calls == sChecked - checked);
    // The same with the GPU's instances: on, some draws finding no room, then in verify, which does not use them.
    const unsigned long leaves = sBlocks - blocks + sByCalls - calls, inBlocks = sBlocks, byCalls = sByCalls;
    assert(sInstancedDraws == instanced);
    sInstances = 1;
    for (sLeavesMode = 1; sLeavesMode < 3; ++sLeavesMode) {
      sNoRoomIn = 0, sInstancedNoRoomIn = round % 2 ? 1 + below(4) : 0;
      sAt = 0, sBlocks = 0;
      const unsigned long draws = sInstancedDraws, refused = sInstancedRefused;
      p.Packet::draw();
      assert(!sDraw.open && std::equal(sent[0].begin(), sent[0].end(), sSent.begin(), sSent.begin() + std::ptrdiff_t(sAt)));
      if (sLeavesMode == 1) assert(sBlocks == leaves && sByCalls == byCalls); // every leaf counted once
      else assert(sInstancedDraws == draws && sInstancedRefused == refused && sWrong == 0);
    }
    sInstances = 0, sBlocks = inBlocks;
    sBytes += sent[0].size();
  }
}

// Verify notices a leaf, a spin, a sway, a matrix or a stack that differs.
template <class Check, class Packet> static void notices(Check& check, Packet& p, s16* spins) {
  assert(check.ready());
  for (auto& leaf : p.m_data) leaf.m_state = 2, leaf.mp_next = nullptr;
  const auto all = [](const auto&) {return true;};
  check.take(check.fast, p.m_data, p.m_anm, spins);
  const auto same = [&](bool unseen) {return !check.differs(p.m_data, p.m_anm, spins, unseen, all);};
  assert(same(false) && same(true));
  p.m_data[700].m_pos.y += 1; assert(!same(true)); p.m_data[700].m_pos.y -= 1;
  p.m_data[3].mp_next = &p.m_data[1]; assert(!same(true)); p.m_data[3].mp_next = nullptr;
  p.m_anm[9].m_angX ^= 1; assert(!same(true)); p.m_anm[9].m_angX ^= 1;
  if (spins) {spins[1499] ^= 1; assert(!same(true)); spins[1499] ^= 1;}
  f32& stack = mDoMtx_stack_c::get()[2][3];
  const f32 kept = stack; stack = kept + 1; assert(!same(true)); stack = kept;
  p.m_data[42].m_modelMtx[1][2] += 1; assert(same(true) && !same(false));
}

int main() {
  mDoLib_clipper::mSystemFar = 100000.0f;
  dusk::game_clock::g_frameTiming.interpolating = false;
  rounds<dGrass_packet_c>(700);
  rounds<dFlower_packet_c>(700);
  auto grass = std::make_unique<State<dGrass_packet_c>>();
  auto flowers = std::make_unique<State<dFlower_packet_c>>();
  std::memset(grass->packet, 0, sizeof grass->packet), std::memset(flowers->packet, 0, sizeof flowers->packet);
  std::memset(mDoMtx_stack_c::get(), 0, sizeof(Mtx));
  notices(sTwvGrassCheck, *reinterpret_cast<dGrass_packet_c*>(grass->packet), sTwvGrassSpin);
  notices(sTwvFlowerCheck, *reinterpret_cast<dFlower_packet_c*>(flowers->packet), nullptr);
  std::printf("fast_leaves_update_test ok: %lu updates (%lu not shown), %lu matrices compared\n", sOn, sOnUnseen, sLeaves);
  draws<dGrass_packet_c>(150);
  draws<dFlower_packet_c>(150);
  assert(sBlocks > 10000 && sByCalls > 1000 && sRefused == sByCalls);
  std::printf("the draws ok: %lu leaves in blocks, %lu by the original calls, %lu bytes\n", sBlocks, sByCalls, sBytes);
  std::printf("with instances: %lu draws of %lu leaves, %lu bytes, %lu draws without room\n", sInstancedDraws,
              sInstancesDrawn, sInstancedBytes, sInstancedRefused);
  assert(sInstancesDrawn > 10000 && sInstancedRefused > 20);
}
