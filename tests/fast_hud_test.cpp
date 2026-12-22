// patches/dusklight/0086 and patches/aurora/0033 (--vita-fast-hud): Dusklight's own J2D TEV blocks with
// random contents, through the original calls and as one block. What they leave has to be the same: the
// last value of every register written, and Aurora's shadow registers.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>
#include <vector>
#define private public // the blocks' arrays, for GXExpectTevSetup below
#include "JSystem/JSystem.h"
#include "JSystem/J2DGraph/J2DMatBlock.h"
#undef private
#undef CHECK
#include "dolphin/gx/__gx.h"

namespace aurora::gx::fifo {
namespace detail {
uint8_t* sBufferData = nullptr;
uint32_t sBufferSize = 0, sBufferCapacity = 0;
bool sInDisplayList = false;
uint8_t* sDlBuffer = nullptr;
uint32_t sDlSize = 0, sDlWritePos = 0;
}
void write_data_grow(const void* data, uint32_t length) {
  using namespace detail;
  sBufferCapacity = sBufferSize + length;
  sBufferData = static_cast<uint8_t*>(std::realloc(sBufferData, sBufferCapacity));
  std::memcpy(sBufferData + sBufferSize, data, length);
  sBufferSize += length;
}
}

static int sMode = 0;
static unsigned long sNotes[4];
extern "C" int twv_vita_fast_hud(void) {return sMode;}
extern "C" void twv_vita_fast_hud_note(int what) {++sNotes[what];}

namespace {
using namespace aurora::gx::fifo::detail;
std::mt19937 rng(86);
u32 below(u32 n) {return rng() % n;}
u8 any(u32 n) {return below(6) == 0 ? 0xFF : u8(below(n));}

struct Contents {
  J2DTevOrderInfo order[16];
  J2DGXColorS10 color[4];
  J2DTevStageInfo stage[16];
  J2DTevSwapModeInfo swap[16];
  JUtility::TColor kColor[4];
  u8 kColorSel[16], kAlphaSel[16];
  J2DTevSwapModeTableInfo table[4];
  J2DIndTevStageInfo indirect[16];
  u8 count;
};
void change(Contents& c, int part) {
  const u32 i = below(c.count);
  const auto bit = [] {return u8(below(2));};
  switch (part) {
  case 0: c.order[i] = {any(8), any(8), u8(below(8) ? below(9) : 0xFF), 0}; break;
  case 1: {
    GXColorS10 v{s16(rng()), s16(rng()), s16(rng()), s16(rng())};
    c.color[below(4)] = v;
    break;
  }
  case 2: {
    J2DTevStageInfo& s = c.stage[i];
    const auto op = [] {return u8(below(3) ? below(2) : 8 + below(8));};
    s = {0, u8(below(16)), u8(below(16)), u8(below(16)), u8(below(16)), op(), u8(below(3)), u8(below(4)), bit(), u8(below(4)),
         u8(below(8)), u8(below(8)), u8(below(8)), u8(below(8)), op(), u8(below(3)), u8(below(4)), bit(), u8(below(4)), 0};
    c.swap[i].mRasSel = u8(below(4));
    c.swap[i].mTexSel = u8(below(4));
    break;
  }
  case 3: c.kColor[below(4)].set(u8(rng()), u8(rng()), u8(rng()), u8(rng())); break;
  case 4: c.kColorSel[i] = any(32); break;
  case 5: c.kAlphaSel[i] = any(32); break;
  case 6: c.table[below(4)] = {u8(below(4)), u8(below(4)), u8(below(4)), u8(below(4))}; break;
  case 7:
    c.indirect[i] = {u8(below(4)), u8(below(4)), u8(below(8)), u8(below(12)), u8(below(7)), u8(below(7)), bit(), bit(), u8(below(4)), 0, 0, 0};
    break;
  }
}
Contents random_contents(u32 stages) {
  Contents c{};
  c.count = u8(1 + below(stages));
  for (int i = 0; i < 16; ++i) {
    c.order[i] = j2dDefaultTevOrderInfoNull;
    c.stage[i] = j2dDefaultTevStageInfo;
    c.indirect[i] = j2dDefaultIndTevStageInfo;
    c.kColorSel[i] = c.kAlphaSel[i] = 0xFF;
  }
  for (int i = 0; i < 4; ++i) c.color[i] = GXColorS10{0, 0, 0, 0};
  for (int n = 0; n < 120; ++n) change(c, int(below(8)));
  return c;
}
// Through the class' own setters; virtual, so one function does for the five.
void fill(J2DTevBlock& block, const Contents& c, u32 stages) {
  if (stages > 1) block.setTevStageNum(c.count);
  for (u32 i = 0; i < stages; ++i) {
    block.setTevOrder(i, J2DTevOrder(c.order[i]));
    J2DTevStage stage(c.stage[i]);
    stage.setTevSwapModeInfo(c.swap[i]);
    block.setTevStage(i, stage);
    block.setTevSwapModeInfo(i, c.swap[i]);
    block.setTevKColorSel(i, c.kColorSel[i]);
    block.setTevKAlphaSel(i, c.kAlphaSel[i]);
    block.setIndTevStage(i, J2DIndTevStage(c.indirect[i]));
  }
  for (u32 i = 0; i < 4; ++i) {
    block.setTevColor(i, c.color[i]);
    block.setTevKColor(i, c.kColor[i]);
    block.setTevSwapModeTable(i, J2DTevSwapModeTable(c.table[i]));
  }
}

struct Left {
  std::map<u32, u32> registers; // the konst colours, which share the TEV colours' addresses, at 0x100 + address
  std::vector<uint8_t> shadow;
  u32 bytes;
  bool operator==(const Left& o) const {return registers == o.registers && shadow == o.shadow;}
};
Left run(J2DTevBlock& block, const __GXData_struct& before, int mode) {
  std::memcpy(__gx, &before, sizeof before);
  sBufferSize = 0;
  sMode = mode;
  block.setGX();
  Left left;
  left.bytes = sBufferSize;
  assert(sBufferSize % 5 == 0);
  for (u32 at = 0; at < sBufferSize; at += 5) {
    const uint8_t* b = sBufferData + at;
    assert(b[0] == 0x61);
    const u32 v = u32(b[1]) << 24 | b[2] << 16 | b[3] << 8 | b[4];
    const u32 address = v >> 24;
    left.registers[address + (address >= 0xE0 && address < 0xE8 && (v >> 23 & 1) ? 0x100 : 0)] = v;
  }
  left.shadow.assign(reinterpret_cast<const uint8_t*>(__gx), reinterpret_cast<const uint8_t*>(__gx + 1));
  return left;
}
void random_shadow(__GXData_struct& gx) {
  std::memset(&gx, 0, sizeof gx);
  for (u32 i = 0; i < 8; ++i) {
    gx.tref[i] = (0x28 + i) << 24 | (rng() & 0xFFFFFF);
    gx.tevKsel[i] = (0xF6 + i) << 24 | (rng() & 0xFFFFFF);
  }
  for (u32 i = 0; i < 16; ++i) {
    gx.tevc[i] = (0xC0 + 2 * i) << 24 | (rng() & 0xFFFFFF);
    gx.teva[i] = (0xC1 + 2 * i) << 24 | (rng() & 0xFFFFFF);
    gx.texmapId[i] = rng();
  }
  gx.genMode = rng() & 0xFFFFFF;
  gx.dirtyState = below(32);
}
unsigned long originalBytes = 0, blockBytes = 0;

template <class Block> void blocks(u32 stages, int rounds) {
  alignas(Block) static uint8_t storage[2][sizeof(Block)];
  for (int round = 0; round < rounds; ++round) {
    Block& block = *new (storage[0]) Block;
    Contents contents = random_contents(stages);
    if (stages == 1) contents.count = 1;
    fill(block, contents, stages);
    __GXData_struct before;
    random_shadow(before);
    const Left original = run(block, before, 0);
    unsigned long* n = sNotes;
    const unsigned long fast = n[0], same = n[2];
    const Left once = run(block, before, 1);
    assert(n[0] == fast + 1 && once == original && once.bytes < original.bytes);
    assert(once.bytes == 5 * once.registers.size()); // each register once
    const Left verified = run(block, before, 2);
    assert(n[2] == same + 1 && n[3] == 0 && verified == original && verified.bytes == original.bytes);
    originalBytes += original.bytes;
    blockBytes += once.bytes;

    // The check has to see one changed value.
    if (round % 4 == 0) {
      Contents changed = contents;
      while (std::memcmp(&changed, &contents, sizeof changed) == 0) change(changed, int(below(8)));
      Block& other = *new (storage[1]) Block;
      fill(other, changed, stages);
      if (!(run(other, before, 0) == original)) { // another value may leave the same registers
        std::memcpy(__gx, &before, sizeof before);
        sBufferSize = 0;
        sMode = 0;
        const Block& p = block;
        const GXTevSetup setup{contents.count, reinterpret_cast<const u8*>(p.mTevOrder), reinterpret_cast<const u8*>(p.mTevStage),
                               reinterpret_cast<const u32*>(p.mIndTevStage), p.mTevKColorSel, p.mTevKAlphaSel,
                               reinterpret_cast<const u8*>(p.mTevSwapModeTable), p.mTevColor, p.mTevKColor};
        assert(GXExpectTevSetup(&setup));
        other.setGX();
        assert(!GXCheckTevSetup());
      }
    }
  }
}
}

int main() {
  sBufferCapacity = 1u << 16;
  sBufferData = static_cast<uint8_t*>(std::malloc(sBufferCapacity));
  blocks<J2DTevBlock1>(1, 4000);
  blocks<J2DTevBlock2>(2, 4000);
  blocks<J2DTevBlock4>(4, 4000);
  blocks<J2DTevBlock8>(8, 2000);
  blocks<J2DTevBlock16>(16, 2000);

  // No room, and a display list being recorded: the original calls.
  J2DTevBlock2 block;
  fill(block, random_contents(2), 2);
  __GXData_struct before;
  random_shadow(before);
  const Left original = run(block, before, 0);
  sBufferCapacity = 100;
  sBufferData = static_cast<uint8_t*>(std::realloc(sBufferData, sBufferCapacity));
  assert(sNotes[1] == 0);
  const Left grown = run(block, before, 1);
  assert(sNotes[1] == 1 && grown == original && grown.bytes == original.bytes);
  std::vector<uint8_t> list(4096);
  for (int mode = 1; mode < 3; ++mode) {
    std::memcpy(__gx, &before, sizeof before);
    sInDisplayList = true;
    sDlBuffer = list.data();
    sDlSize = u32(list.size());
    sDlWritePos = sBufferSize = 0;
    sMode = mode;
    block.setGX();
    sInDisplayList = false;
    assert(sNotes[1] == 1ul + mode && sBufferSize == 0 && sDlWritePos == original.bytes);
  }
  assert(sNotes[3] == 0);
  std::printf("fast_hud_test ok: %lu blocks, %lu bytes instead of %lu\n", sNotes[0], blockBytes, originalBytes);
  std::free(sBufferData);
  return 0;
}
