// patches/aurora/0032: the GX functions write their commands with one move of the FIFO's write
// position. This program is built twice (tools/host_tests.sh), with Dusklight's own sources and with
// the patched ones; both run the same random calls and print the bytes and Aurora's shadow registers
// after every call, which have to be the same:
// into a roomy buffer, into one that keeps growing, and into display lists that end up too small.
#include <dolphin/gx.h>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#include "gx/fifo.hpp"
#include "dolphin/gx/__gx.h"

namespace aurora::gx::fifo {
namespace detail {
uint8_t* sBufferData = nullptr;
uint32_t sBufferSize = 0, sBufferCapacity = 0;
bool sInDisplayList = false;
uint8_t* sDlBuffer = nullptr;
uint32_t sDlSize = 0, sDlWritePos = 0;
}
static unsigned long sGrown = 0;
void write_data_grow(const void* data, uint32_t length) {
  using namespace detail;
  sBufferCapacity = sBufferSize + length + sGrown % 7; // tight, so that it grows in the middle of commands
  sBufferData = static_cast<uint8_t*>(std::realloc(sBufferData, sBufferCapacity));
  std::memcpy(sBufferData + sBufferSize, data, length);
  sBufferSize += length;
  ++sGrown;
}
void patch_u32(uint32_t offset, uint32_t val) {
  const uint32_t be = bswap(val);
  std::memcpy(detail::sBufferData + offset, &be, 4);
}
static unsigned long sFinished = 0;
void finish_draw() noexcept {++sFinished;}
void drain() {}
void publish() noexcept {}
void note_draw_done() noexcept {}
DrawDoneCallback set_draw_done_callback(DrawDoneCallback callback) noexcept {return callback;}
bool in_display_list() {return detail::sInDisplayList;}
uint32_t get_buffer_size() {return detail::sInDisplayList ? detail::sDlWritePos : detail::sBufferSize;}
}

// GXInit's calls into files that are not built here; GXInit itself is not called.
extern "C" {
GXRenderModeObj GXNtsc480IntDf{};
void GXSetCopyClear(GXColor, u32) {std::abort();}
void GXSetDispCopySrc(u16, u16, u16, u16) {std::abort();}
void GXSetDispCopyDst(u16, u16) {std::abort();}
u32 GXSetDispCopyYScale(f32) {std::abort();}
void GXSetCopyFilter(GXBool, u8 (*)[2], GXBool, u8*) {std::abort();}
void GXSetDispCopyGamma(GXGamma) {std::abort();}
void GXInitFifoBase(GXFifoObj*, void*, u32) {std::abort();}
void GXSetCPUFifo(GXFifoObj*) {std::abort();}
void GXSetGPFifo(GXFifoObj*) {std::abort();}
}

namespace {
std::mt19937 rng(32);
uint32_t bits() {return rng();}
int below(int n) {return int(rng() % unsigned(n));}
float real() {
  const uint32_t b = rng();
  float f;
  std::memcpy(&f, &b, 4);
  if (rng() % 4) f = float(int(b)) / 65536.0f; // else any bits: infinities, NaN, subnormals
  return f;
}
float unit() {return float(below(256)) / 255.0f;}
GXColor color() {return {u8(bits()), u8(bits()), u8(bits()), u8(bits())};}

void call() {
  float m[16];
  for (float& f : m) f = real();
  const auto stage = GXTevStageID(below(16));
  switch (below(60)) {
  case 0: GXSetTevColorIn(stage, GXTevColorArg(below(16)), GXTevColorArg(below(16)), GXTevColorArg(below(16)), GXTevColorArg(below(16))); break;
  case 1: GXSetTevAlphaIn(stage, GXTevAlphaArg(below(8)), GXTevAlphaArg(below(8)), GXTevAlphaArg(below(8)), GXTevAlphaArg(below(8))); break;
  case 2: GXSetTevColorOp(stage, GXTevOp(below(2)), GXTevBias(below(3)), GXTevScale(below(4)), below(2), GXTevRegID(below(4))); break;
  case 3: GXSetTevAlphaOp(stage, GXTevOp(below(2)), GXTevBias(below(3)), GXTevScale(below(4)), below(2), GXTevRegID(below(4))); break;
  case 4: GXSetTevColor(GXTevRegID(below(4)), color()); break;
  case 5: GXSetTevColorS10(GXTevRegID(below(4)), {s16(bits()), s16(bits()), s16(bits()), s16(bits())}); break;
  case 6: GXSetAlphaCompare(GXCompare(below(8)), u8(bits()), GXAlphaOp(below(4)), GXCompare(below(8)), u8(bits())); break;
  case 7: GXSetTevOrder(stage, GXTexCoordID(below(8)), GXTexMapID(below(8)), GXChannelID(below(9))); break;
  case 8: GXSetNumTevStages(u8(1 + below(16))); break;
  case 9: GXSetTevKColor(GXTevKColorID(below(4)), color()); break;
  case 10: GXSetTevKColorSel(stage, GXTevKColorSel(below(32))); break;
  case 11: GXSetTevKAlphaSel(stage, GXTevKAlphaSel(below(32))); break;
  case 12: GXSetTevSwapMode(stage, GXTevSwapSel(below(4)), GXTevSwapSel(below(4))); break;
  case 13: GXSetTevSwapModeTable(GXTevSwapSel(below(4)), GXTevColorChan(below(4)), GXTevColorChan(below(4)), GXTevColorChan(below(4)), GXTevColorChan(below(4))); break;
  case 14: GXLoadPosMtxImm(m, u32(below(10) * 3)); break;
  case 15: GXLoadNrmMtxImm(m, u32(below(10) * 3)); break;
  case 16: GXLoadTexMtxImm(m, u32(30 + below(10) * 3), below(2) ? GX_MTX2x4 : GX_MTX3x4); break;
  case 17: GXLoadTexMtxImm(m, u32(64 + below(20) * 3), GX_MTX3x4); break;
  case 18: GXSetProjection(m, below(2) ? GX_ORTHOGRAPHIC : GX_PERSPECTIVE); break;
  case 19: GXSetCurrentMtx(u32(below(10) * 3)); break;
  case 20: GXSetChanCtrl(GXChannelID(below(6)), below(2), GXColorSrc(below(2)), GXColorSrc(below(2)), u32(below(256)), GXDiffuseFn(below(3)), GXAttnFn(below(3))); break;
  case 21: GXSetChanMatColor(GXChannelID(below(6)), color()); break;
  case 22: GXSetChanAmbColor(GXChannelID(below(6)), color()); break;
  case 23: GXSetNumChans(u8(below(3))); break;
  case 24: GXSetBlendMode(GXBlendMode(below(4)), GXBlendFactor(below(8)), GXBlendFactor(below(8)), GXLogicOp(below(16))); break;
  case 25: GXSetZMode(below(2), GXCompare(below(8)), below(2)); break;
  case 26: GXSetNumIndStages(u8(below(5))); break;
  case 27: GXSetTevDirect(stage); break;
  case 28: GXSetIndTexOrder(GXIndTexStageID(below(4)), GXTexCoordID(below(8)), GXTexMapID(below(8))); break;
  case 29: GXClearVtxDesc(); GXSetVtxDesc(GX_VA_POS, GX_DIRECT); GXSetVtxDesc(GX_VA_CLR0, GXAttrType(below(4))); break;
  case 30: GXSetVtxAttrFmt(GXVtxFmt(below(8)), GX_VA_POS, GX_POS_XYZ, GXCompType(below(5)), u8(below(32))); break;
  case 31: GXSetArray(GXAttr(GX_VA_POS + below(12)), reinterpret_cast<const void*>(uintptr_t(bits())), bits(), u8(bits()), below(2)); break;
  case 32: GXSetTexCoordGen2(GXTexCoordID(below(8)), GX_TG_MTX2x4, GXTexGenSrc(4 + below(8)), u32(30 + below(10) * 3), below(2), GX_PTIDENTITY); break;
  case 33: GXSetNumTexGens(u8(below(9))); break;
  case 34: GXSetCullMode(GXCullMode(below(4))); break;
  case 35: {
    GXBegin(GX_TRIANGLES, GXVtxFmt(below(8)), 3);
    for (int i = 0; i < 3; ++i) {
      GXPosition3f32(real(), real(), real());
      GXColor1u32(bits());
      GXTexCoord2s16(s16(bits()), s16(bits()));
    }
    GXEnd();
    break;
  }
  case 36: GXPosition3s16(s16(bits()), s16(bits()), s16(bits())); break;
  case 37: GXPosition2f32(real(), real()); break;
  case 38: GXNormal3f32(real(), real(), real()); break;
  case 39: GXNormal3s16(s16(bits()), s16(bits()), s16(bits())); break;
  case 40: GXColor4u8(u8(bits()), u8(bits()), u8(bits()), u8(bits())); break;
  case 41: GXColor3u8(u8(bits()), u8(bits()), u8(bits())); break;
  case 42: GXTexCoord2f32(real(), real()); break;
  case 43: GXTexCoord2u8(u8(bits()), u8(bits())); break;
  case 44: GXPosition3u8(u8(bits()), u8(bits()), u8(bits())); break;
  case 45: GXPosition3u16(u16(bits()), u16(bits()), u16(bits())); break;
  case 46: GXPosition2s16(s16(bits()), s16(bits())); break;
  case 47: case 48: {
    GXTexObj texture;
    void* const data = reinterpret_cast<void*>(uintptr_t(bits()));
    if (below(2)) {
      GXInitTexObj(&texture, data, u16(1 + below(1024)), u16(1 + below(1024)), GXTexFmt(below(7)), GXTexWrapMode(below(3)), GXTexWrapMode(below(3)), below(2));
    } else {
      GXInitTexObjCI(&texture, data, u16(1 + below(1024)), u16(1 + below(1024)), GX_TF_C8, GX_CLAMP, GX_REPEAT, below(2), u32(below(16)));
    }
    GXLoadTexObj(&texture, GXTexMapID(below(8)));
    break;
  }
  case 49: {
    GXTlutObj palette;
    GXInitTlutObj(&palette, reinterpret_cast<void*>(uintptr_t(bits())), GXTlutFmt(below(3)), u16(1 + below(256)));
    GXLoadTlut(&palette, GXTlut(below(16)));
    break;
  }
  case 50: GXSetScissor(u32(below(600)), u32(below(400)), u32(1 + below(640)), u32(1 + below(480))); break;
  case 51: GXPosition3s8(s8(bits()), s8(bits()), s8(bits())); break;
  case 52: GXPosition2u16(u16(bits()), u16(bits())); break;
  case 53: GXPosition2u8(u8(bits()), u8(bits())); break;
  case 54: GXPosition2s8(s8(bits()), s8(bits())); break;
  case 55: GXNormal3s8(s8(bits()), s8(bits()), s8(bits())); break;
  case 56: GXColor4f32(unit(), unit(), unit(), unit()); break;
  case 57: GXTexCoord2u16(u16(bits()), u16(bits())); break;
  case 58: GXTexCoord2s8(s8(bits()), s8(bits())); break;
  case 59: { // patches/aurora/0040
    GXLightObj light;
    GXInitLightColor(&light, color());
    GXInitLightPos(&light, real(), real(), real());
    GXInitLightDir(&light, real(), real(), real());
    GXInitLightAttn(&light, real(), real(), real(), real(), real(), real());
    GXLoadLightObjImm(&light, GXLightID(1u << below(8)));
    break;
  }
  }
}
void out(const void* data, std::size_t n) {
  const uint32_t length = uint32_t(n);
  std::fwrite(&length, 4, 1, stdout);
  std::fwrite(data, 1, n, stdout);
}
}

// The shadow registers after every call so far, in one number.
static uint64_t sShadow = 14695981039346656037ull;
static void shadow() {
  const auto* bytes = reinterpret_cast<const unsigned char*>(__gx);
  for (std::size_t i = 0; i < sizeof *__gx; ++i) sShadow = (sShadow ^ bytes[i]) * 1099511628211ull;
}

#ifdef TWV_PATCHED
// patches/aurora/0041: the command of an instanced draw, byte for byte as GXAurora.h describes it; and no draw
// begun when it does not fit without the buffer growing, or inside a display list.
extern "C" u8* GXReserveVtxBlock(u32 nbytes);
extern "C" void GXCommitVtxBlock(u32 nbytes);
extern "C" u8* GXBeginInstanced(GXVtxFmt fmt, u16 vertices, const u16* indices, u32 count, u32 instances, u8 color, u32 nbytes);
static void instanced() {
  using namespace aurora::gx::fifo::detail;
  std::vector<uint8_t> list(4096);
  for (int round = 0; round < 3000; ++round) {
    const u16 vertices = u16(1 + below(192));
    const u32 instances = u32(1 + below(1500)), nbytes = vertices * 18u + instances * 52u;
    std::vector<u16> indices(std::size_t(3 * (1 + below(64))));
    for (u16& index : indices) index = u16(below(vertices));
    const GXVtxFmt fmt = GXVtxFmt(below(8));
    const u8 color = u8(below(2));
    const u32 indexBytes = u32(indices.size() * 2), needed = 32 + indexBytes + nbytes;
    // The room there is: too little by some bytes, exactly what is asked for, or more.
    const int spare = below(3) - 1;
    call(); // any state before it
    sBufferSize = 0;
    GXPosition1x8(7); // a flush of the state the call left would otherwise be part of the command
    GXBegin(GX_POINTS, GX_VTXFMT0, 0), GXEnd();
    const uint32_t start = sBufferSize;
    sBufferCapacity = start + needed + uint32_t(spare < 0 ? -1 - below(40) : spare * below(5000));
    sBufferData = static_cast<uint8_t*>(std::realloc(sBufferData, sBufferCapacity));
    if (below(8) == 0) {
      sInDisplayList = true, sDlBuffer = list.data(), sDlSize = 4096, sDlWritePos = 0;
      assert(GXBeginInstanced(fmt, vertices, indices.data(), u32(indices.size()), instances, color, nbytes) == nullptr);
      assert(sDlWritePos == 0 && sBufferSize == start);
      sInDisplayList = false;
    }
    const unsigned long grown = aurora::gx::fifo::sGrown, finished = aurora::gx::fifo::sFinished;
    u8* const block = GXBeginInstanced(fmt, vertices, indices.data(), u32(indices.size()), instances, color, nbytes);
    if (spare < 0) {
      assert(block == nullptr && sBufferSize == start);
      continue;
    }
    std::vector<uint8_t> want = {GX_AURORA, 0, 0x44, uint8_t(0x90 | fmt), color, uint8_t(vertices >> 8), uint8_t(vertices)};
    for (const u32 number : {u32(indices.size()), instances})
      for (int shift = 24; shift >= 0; shift -= 8) want.push_back(uint8_t(number >> shift));
    const auto* own = reinterpret_cast<const uint8_t*>(indices.data()); // the CPU's byte order
    want.insert(want.end(), own, own + indexBytes);
    assert(want.size() == 15 + indexBytes && block == sBufferData + start + want.size());
    std::vector<uint8_t> payload(nbytes);
    for (uint8_t& byte : payload) byte = uint8_t(bits());
    std::memcpy(block, payload.data(), nbytes);
    GXCommitVtxBlock(nbytes);
    GXEnd();
    assert(aurora::gx::fifo::sGrown == grown && aurora::gx::fifo::sFinished == finished + 1); // counted for the worker
    want.insert(want.end(), payload.begin(), payload.end());
    assert(sBufferSize == start + want.size() && std::memcmp(sBufferData + start, want.data(), want.size()) == 0);
    GXBegin(GX_POINTS, GX_VTXFMT0, 0), GXEnd(); // the draw is closed
  }
  std::fprintf(stderr, "gx_commands_test: the instanced draws' commands ok\n");
}
#endif

int main() {
  using namespace aurora::gx::fifo::detail;
  sBufferCapacity = 1u << 20;
  sBufferData = static_cast<uint8_t*>(std::malloc(sBufferCapacity));
  for (int round = 0; round < 400; ++round) {
    sBufferSize = 0;
    if (round >= 200) { // a full buffer: every command makes it grow
      sBufferCapacity = 1;
      sBufferData = static_cast<uint8_t*>(std::realloc(sBufferData, 1));
    }
    for (int i = 0; i < 300; ++i) call(), shadow();
    out(sBufferData, sBufferSize);
    out(&sShadow, sizeof sShadow);
  }
  assert(aurora::gx::fifo::sGrown > 1000);
  for (int round = 0; round < 400; ++round) {
    std::vector<uint8_t> list(std::size_t(64 + below(2000)), uint8_t(0xA5));
    sInDisplayList = true;
    sDlBuffer = list.data();
    sDlSize = uint32_t(list.size() - 16);
    sDlWritePos = 0;
    for (int i = 0; i < 40; ++i) call(), shadow();
    sInDisplayList = false;
    for (std::size_t i = sDlSize; i < list.size(); ++i) assert(list[i] == 0xA5);
    out(&sDlWritePos, 4);
    out(list.data(), list.size());
    out(&sShadow, sizeof sShadow);
  }
  std::fprintf(stderr, "gx_commands_test: %lu buffer growths\n", aurora::gx::fifo::sGrown);
#ifdef TWV_PATCHED
  sBufferCapacity = 1u << 20;
  sBufferData = static_cast<uint8_t*>(std::realloc(sBufferData, sBufferCapacity));
  instanced();
#endif
  std::free(sBufferData);
  return 0;
}
