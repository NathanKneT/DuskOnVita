// --vita-fast-lazy-regs (patches/aurora/0037): random command streams go through Aurora's original decoder and
// through the loop that notes the raw registers and decodes them when a draw needs them. At every draw, EFB copy and
// other command outside the loop, and at the end of every range, the whole GX state must be the same. A change flag
// the loop does not set must announce nothing that changed since the draw before. The sources come from
// tools/gx_decode_verify_fixture.py; a static list is given to the original decoder as its commands, a block of
// matrices as the XF loads it stands for.
//   gx_lazy_regs_test MODE [alone|wrong|watch]: 0 off, 1 on, 2 verify; alone: without gen-mode and reg-repeats;
//   wrong: verify must notice a field that was tampered with; watch: only verify's own count (0 expected).
#include <algorithm>
#include <array>
#include <bit>
#include <bitset>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <limits>
#include <random>
#include <span>
#include <string>
#include <vector>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#include <dolphin/gx.h>
#include <dolphin/gd/GDGeometry.h>
#include <aurora/math.hpp>
#include "runtime/fast_shape_mtx.hpp"

#define REQUIRE(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); std::abort(); } } while (0)
static void (*onFatal)(const char* text, unsigned long long where) = nullptr;
namespace aurora {
struct Module {
    const char* name;
    template<class... A> void debug(const char*, const A&...) const {}
    template<class... A> void warn(const char*, const A&...) const {}
    template<class... A> void error(const char*, const A&...) const {}
    template<class... A> [[noreturn]] void fatal(const char* text, const A&... args) const {
        unsigned long long where = 0;
        [[maybe_unused]] const auto add = [&](const auto& a) {
            if constexpr (std::is_arithmetic_v<std::decay_t<decltype(a)>>) where = where * 1000003 + (unsigned long long)a;
        };
        (add(args), ...);
        if (onFatal) onFatal(text, where);
        std::fprintf(stderr, "fatal: %s\n", text);
        std::abort();
    }
};
}
namespace fmt { template<class A> std::string format(const char*, const A&) { return {}; } }
#define CHECK(cond, ...) do { if (!(cond)) Log.fatal(__VA_ARGS__); } while (false)
#define AURORA_ASSERT(cond, ...) CHECK(cond, __VA_ARGS__)
#define FATAL(...) Log.fatal(__VA_ARGS__)
#define LIKELY [[likely]]
#define UNLIKELY [[unlikely]]
#define ZoneScoped
#define ZoneScopedN(x)
#include "gx_decode_types.inc"
#include "gx_decode_vita_names.inc"
namespace aurora::gx { GXState g_gxState{}, g_gxStateRef{}; }

using aurora::gx::GXState;
using Bytes = std::vector<u8>;
// 0 the loop under test, 1 the original decoder.
static int side = 0;
static bool tamper = false;
static GXState& state() { return side ? aurora::gx::g_gxStateRef : aurora::gx::g_gxState; }
// What a command outside the loop saw.
struct Seen {
    char kind;
    u64 a, b;
    u8 dirty;
    alignas(GXState) u8 bytes[sizeof(GXState)];
};
constexpr unsigned MaxSeen = 512;
static Seen* seen[2];
static unsigned seenCount[2];
static void see(char kind, u64 a = 0, u64 b = 0) {
    REQUIRE(seenCount[side] < MaxSeen);
    Seen& s = seen[side][seenCount[side]++];
    s.kind = kind, s.a = a, s.b = b, s.dirty = state().dirty;
    std::memcpy(s.bytes, &state(), sizeof s.bytes);
    if (kind == 'd') {
        state().dirty = 0;
        if (tamper && side == 0) state().tevStages[seenCount[0] % 16].colorOp.clamp ^= 1;
    }
}

namespace aurora::gx {
void set_render_viewport(const gfx::Viewport& v) noexcept {
    auto& s = state();
    if (v.left != s.renderViewport.left || v.width != s.renderViewport.width) s.dirty |= DirtyUniform;
    s.renderViewport = v;
}
void set_logical_viewport(const gfx::Viewport& v) noexcept {
    state().logicalViewport = v;
    set_render_viewport(v);
}
void set_render_scissor(const gfx::ClipRect& v) noexcept { state().renderScissor = v; }
void set_logical_scissor(const gfx::ClipRect& v) noexcept { state().logicalScissor = v, set_render_scissor(v); }
void copy_tex(const void* dest, GXBool clear) noexcept { see('c', reinterpret_cast<uintptr_t>(dest), clear); }
void evict_texture_object(u32 id) noexcept {
    see('e', id);
    for (auto& slot : state().loadedTextures)
        if (slot.texObjId == id) slot = {}, state().dirty |= DirtyTextures;
}
void evict_tlut_object(u32 id) noexcept { see('l', id); }
void evict_copy_texture(const void* ptr) noexcept { see('y', reinterpret_cast<uintptr_t>(ptr)); }
void pop_debug_group() noexcept { see('p'); }
namespace texture { void invalidate_bindings() noexcept { see('v'); } }
}
namespace aurora::gfx {
namespace depth_peek { void request_snapshot() noexcept { see('z'); } }
void begin_offscreen(u32 w, u32 h) noexcept { see('b', w, h); }
void end_offscreen() noexcept { see('o'); }
static Bytes pushed[3]; // what the last draw of the loop under test pushed: indices, vertices, instances
static Range push(unsigned what, const u8* data, size_t size) {
    if (side == 0) pushed[what].assign(data, data + size);
    return {0, u32(size)};
}
Range push_indices(const u8* data, size_t size, u32) noexcept { return push(0, data, size); }
Range push_verts(const u8* data, size_t size, u32) noexcept { return push(1, data, size); }
Range push_storage(const u8* data, size_t size) noexcept { return push(2, data, size); }
void push_debug_group(std::string) noexcept { see('g'); }
void insert_debug_marker(std::string) noexcept { see('m'); }
}

// Hooks of the Vita build.
static int mode = 1, genMode = 1, regRepeats = 1;
static bool counted = false, timed = false;
static unsigned long long marks = 0, lists = 0, listMismatches = 0;
extern "C" int twv_vita_gx_fast_enabled() noexcept { return 1; }
extern "C" int twv_gx_fast_lazy_regs() noexcept { return mode; }
extern "C" int twv_gx_fast_gen_mode() noexcept { return genMode; }
extern "C" int twv_gx_fast_reg_repeats() noexcept { return regRepeats; }
extern "C" bool twv_decode_probe_census() noexcept { return counted; }
extern "C" bool twv_decode_probe_timing() noexcept { return timed; }
extern "C" void twv_decode_probe_mark(unsigned) noexcept { ++marks; }
extern "C" void twv_gfx_static_dl(const u8* list, u32, u32) noexcept { lists += list != nullptr; }
extern "C" void twv_gfx_static_dl_mismatch() noexcept { ++listMismatches; }
extern "C" void twv_gfx_array_base(u32) noexcept {}
static unsigned XXH32(const void* data, size_t size, unsigned seed) {
    u32 h = 2166136261u ^ seed;
    for (size_t i = 0; i < size; ++i) h = (h ^ static_cast<const u8*>(data)[i]) * 16777619u;
    return h;
}

// patches/aurora/0041: the instanced draws sent, for the loop under test only. The original decoder gets the same
// model as an indexed draw.
struct Instanced { u32 count, color; Bytes indices, vertices, entries; };
static std::deque<Instanced> instanced;
static unsigned long long instancedDraws = 0;
static void see_instances(aurora::gfx::Range range, u32 count, u32 color) {
    using aurora::gfx::pushed;
    REQUIRE(side == 0 && !instanced.empty());
    const Instanced& want = instanced.front();
    REQUIRE(count == want.count && color == want.color && range.size == want.entries.size());
    REQUIRE(pushed[0] == want.indices && pushed[1] == want.vertices && pushed[2] == want.entries);
    instanced.pop_front();
    ++instancedDraws;
}
// A draw: the command, a vertex count, four bytes per vertex.
#define DRAW_SEAMS(ns) \
    namespace aurora::gx::ns { \
    struct ProcessResult { uint32_t bytesProcessed; bool drawDone; }; \
    static void handle_draw(u8 cmd, ByteReader& reader) noexcept { \
        const u16 n = reader.read<u16>(); \
        reader.skip(size_t(n) * 4); \
        see('d', cmd, n); \
    } \
    static u32 calc_vtx_size(GXVtxFmt) noexcept { return 4; } \
    static void draw_prim(GXPrimitive prim, GXVtxFmt fmt, u16 n, ByteReader& reader) noexcept { \
        reader.skip(size_t(n) * 4); \
        see('d', u64(prim) | u64(fmt), n); \
    } \
    static void push_gx_draw(GXPrimitive prim, GXVtxFmt fmt, u16 n, gfx::Range, gfx::Range, u32 indices, \
                             gfx::Range entries = {}, u32 count = 0, u32 color = 0) noexcept { \
        see('d', u64(prim) | u64(fmt), n | u64(indices) << 32); \
        if (count) see_instances(entries, count, color); \
    } \
    }
DRAW_SEAMS(fifo)
DRAW_SEAMS(fifo_reference)

#define __vita__ 1
#define TWV_GX_DECODE_REF 0
#include "gx_decode_regs.inc"
#include "gx_decode_process_vita.inc"
#undef TWV_GX_DECODE_REF
#undef __vita__
#define fifo fifo_reference
#define g_gxState g_gxStateRef
#include "gx_decode_regs_pristine.inc"
#include "gx_decode_process_pristine.inc"
#undef g_gxState
#undef fifo

// ---- The comparison ----
static unsigned long long draws = 0, others = 0, ranges = 0, dropped = 0;
static void differ(const u8* a, const u8* b) {
    for (size_t i = 0; i < sizeof(GXState); ++i)
        if (a[i] != b[i]) {
            const GXState& s = aurora::gx::g_gxState;
            const auto in = [&](const char* name, const auto& field) {
                const size_t at = reinterpret_cast<const u8*>(&field) - reinterpret_cast<const u8*>(&s);
                if (i >= at && i < at + sizeof field) std::fprintf(stderr, "  %s + %zu\n", name, i - at);
            };
            std::fprintf(stderr, "state byte %zu: %02x, original %02x\n", i, a[i], b[i]);
#define FIELD(x) in(#x, s.x)
            FIELD(pnMtx), FIELD(currentPnMtx), FIELD(proj), FIELD(projType), FIELD(fog), FIELD(alphaCompare);
            FIELD(colorRegs), FIELD(kcolors), FIELD(colorChannelConfig), FIELD(colorChannelState), FIELD(lights);
            FIELD(tevStages), FIELD(loadedTextures), FIELD(loadedTluts), FIELD(texMtxs), FIELD(ptTexMtxs), FIELD(tcgs);
            FIELD(texCoordScales), FIELD(vtxDesc), FIELD(vtxFmts), FIELD(tevSwapTable), FIELD(indStages);
            FIELD(indTexMtxs), FIELD(arrays), FIELD(bpRegCache), FIELD(bpRegValid), FIELD(cpRegCache);
            FIELD(cpRegValid), FIELD(xfRegCache), FIELD(xfRegValid), FIELD(numChans), FIELD(numTexGens);
#undef FIELD
            return;
        }
}
// --vita-fast-gen-mode=on (patches/aurora/0023) leaves the shadows of BP 0x00 and XF 0x09, 0x3F valid where the
// original decoder forgets them.
static void forget_gen_mode(u8* bytes) {
    if (genMode == 0) return;
    GXState& s = *reinterpret_cast<GXState*>(bytes);
    s.bpRegValid[0x00] = s.xfRegValid[0x09] = s.xfRegValid[0x3F] = true;
}
static bool same(const u8* a, const u8* b, const char* what) {
    static const size_t dirtyAt = reinterpret_cast<const u8*>(&aurora::gx::g_gxState.dirty) -
                                  reinterpret_cast<const u8*>(&aurora::gx::g_gxState);
    if (std::memcmp(a, b, dirtyAt) == 0 &&
        std::memcmp(a + dirtyAt + 1, b + dirtyAt + 1, sizeof(GXState) - dirtyAt - 1) == 0)
        return true;
    std::fprintf(stderr, "%s:\n", what);
    alignas(GXState) static u8 masked[sizeof(GXState)];
    std::memcpy(masked, a, sizeof masked);
    masked[dirtyAt] = b[dirtyAt];
    differ(masked, b);
    return false;
}
// The fields a change flag announces, in two states.
static bool group_same(u8 flag, const GXState& a, const GXState& b) {
    using namespace aurora::gx;
    const auto eq = [](const auto& x, const auto& y) { return std::memcmp(&x, &y, sizeof x) == 0; };
#define EQ(x) eq(a.x, b.x)
    if (flag == DirtyPipeline) {
        bool ok = EQ(tevStages) && EQ(colorChannelConfig) && EQ(tcgs) && EQ(tevSwapTable) && EQ(indStages) &&
                  EQ(alphaCompare) && EQ(blendMode) && EQ(blendFacSrc) && EQ(blendFacDst) && EQ(blendOp) &&
                  EQ(depthFunc) && EQ(depthCompare) && EQ(depthUpdate) && EQ(colorUpdate) && EQ(alphaUpdate) &&
                  EQ(pixelFmt) && EQ(zFmt) && EQ(zCompLocBeforeTex) && EQ(dstAlpha) && EQ(fog.type) &&
                  EQ(fog.rangeEnabled) && EQ(cullMode) && EQ(numChans) && EQ(numIndStages) && EQ(numTevStages) &&
                  EQ(numTexGens) && EQ(vtxDesc) && EQ(vtxFmts) && EQ(frontOffset) && EQ(frontScale) &&
                  EQ(backOffset) && EQ(backScale) && EQ(clamp);
        for (unsigned i = 0; i < a.arrays.size(); ++i) ok = ok && EQ(arrays[i].stride) && EQ(arrays[i].le);
        return ok;
    }
    if (flag == DirtyUniform)
        return EQ(pnMtx) && EQ(proj) && EQ(texMtxs) && EQ(ptTexMtxs) && EQ(lights) && EQ(fog) && EQ(colorRegs) &&
               EQ(kcolors) && EQ(colorChannelState) && EQ(texCoordScales) && EQ(indTexMtxs) && EQ(lineWidth) &&
               EQ(pointSize) && EQ(lineTexOffset) && EQ(pointTexOffset) && EQ(lineHalfAspect);
#undef EQ
    return false;
}
static Seen* lastDraw;
static bool hasLastDraw = false;
// chans: the range holds a write of XF 0x09, which marks the pipeline changed since patches/aurora/0036; in the
// original decoder the genMode write behind it does.
static void compare_range(bool chans) {
    using namespace aurora::gx;
    static bool chansBefore = false;
    bool drawn = false;
    REQUIRE(seenCount[0] == seenCount[1]);
    for (unsigned i = 0; i < seenCount[0]; ++i) {
        Seen &a = seen[0][i], &b = seen[1][i];
        forget_gen_mode(a.bytes), forget_gen_mode(b.bytes);
        REQUIRE(a.kind == b.kind && a.a == b.a && a.b == b.b);
        REQUIRE(same(a.bytes, b.bytes, a.kind == 'd' ? "at a draw" : "at another command"));
        if (a.kind != 'd') {
            ++others;
            continue;
        }
        ++draws;
        const u8 more = a.dirty & ~b.dirty & ~DirtyUniform;
        REQUIRE(more == 0 || (more == DirtyPipeline && (chans || chansBefore)));
        drawn = true;
        REQUIRE(((a.dirty ^ b.dirty) & (DirtyTextures | DirtyImmediates)) == 0);
        for (const u8 flag : {u8(DirtyPipeline), u8(DirtyUniform)})
            if ((b.dirty & ~a.dirty & flag) != 0 && hasLastDraw) {
                const GXState &now = *reinterpret_cast<const GXState*>(a.bytes), &then = *reinterpret_cast<const GXState*>(lastDraw->bytes);
                if (!group_same(flag, now, then)) {
                    std::fprintf(stderr, "flag %u is missing, numChans %u -> %u:\n", flag, then.numChans, now.numChans);
                    differ(a.bytes, lastDraw->bytes);
                    std::abort();
                }
                ++dropped;
            }
        std::memcpy(static_cast<void*>(lastDraw), &a, sizeof a);
        hasLastDraw = true;
    }
    seenCount[0] = seenCount[1] = 0;
    chansBefore = chans || (chansBefore && !drawn);
    static Seen ends[2];
    std::memcpy(ends[0].bytes, &g_gxState, sizeof ends[0].bytes), std::memcpy(ends[1].bytes, &g_gxStateRef, sizeof ends[1].bytes);
    forget_gen_mode(ends[0].bytes), forget_gen_mode(ends[1].bytes);
    REQUIRE(same(ends[0].bytes, ends[1].bytes, "after a range"));
}
// One published range, as the worker processes it: a DRAWDONE ends a call, the next one goes on behind it.
static unsigned process_all(const Bytes& data, bool reference) {
    side = reference;
    unsigned calls = 0;
    for (size_t at = 0; at < data.size(); ++calls) {
        u32 bytes;
        bool done;
        if (reference) {
            const auto r = aurora::gx::fifo_reference::process(data.data() + at, u32(data.size() - at));
            bytes = r.bytesProcessed, done = r.drawDone;
        } else {
            const auto r = aurora::gx::fifo::process(data.data() + at, u32(data.size() - at));
            bytes = r.bytesProcessed, done = r.drawDone;
        }
        at += bytes;
        REQUIRE(done || at == data.size());
        see(done ? 'D' : 'E');
    }
    return calls;
}
static void run(const Bytes& tested, const Bytes& original) {
    ++ranges;
    process_all(tested, false);
    process_all(original, true);
}

// ---- The streams ----
static std::mt19937 rng(20261222);
static u32 below(u32 n) { return rng() % n; }
static bool chance(u32 percent) { return below(100) < percent; }
static void put(Bytes& out, u64 value, unsigned bytes) {
    for (unsigned i = bytes; i; --i) out.push_back(u8(value >> (i - 1) * 8));
}
struct Stream {
    Bytes tested, original;
    bool chans = false;
    void both(const Bytes& b) {
        tested.insert(tested.end(), b.begin(), b.end());
        original.insert(original.end(), b.begin(), b.end());
    }
};
// Few values per register, as in a game: most writes repeat a value, or put one back.
static u32 bpPool[256][3], xfPool[0x60][3], cpPool[256][3];
static f32 mtxPool[64][3][12];
static u32 lightPool[8][3][16];
static Bytes texPool[8][4];
static std::deque<Bytes> keptLists;
static u32 xf_value(u32 reg, u32 v) {
    const auto tex = [&](unsigned n) {
        u32 r = 0;
        for (unsigned i = 0; i < n; ++i) r |= (30 + 3 * (v >> (i * 5) & 31) % 33) << i * 6;
        return r;
    };
    if (reg == 0x18) return (v >> 27) % 10 * 3 | tex(4) << 6; // xf_mtx_index_a asserts valid texture matrices
    if (reg == 0x19) return tex(4);
    if (reg >= 0x40 && reg < 0x48) { // one in eight leaves the type or the source as it was
        const bool whole = v % 8 != 0;
        return (v & ~0xFF0u) | (v >> 20) % (whole ? 4 : 6) << 4 | (whole ? u32(v >> 7 & 31) % 13 : 12 + (v >> 24) % 3) << 7;
    }
    return v;
}
static void fill_pools() {
    for (u32 r = 0; r < 256; ++r)
        for (auto& v : bpPool[r]) v = r << 24 | (rng() & 0xFFFFFF);
    for (u32 r = 0; r < 0x60; ++r)
        for (auto& v : xfPool[r]) v = xf_value(r, rng());
    for (u32 r = 0; r < 256; ++r)
        for (auto& v : cpPool[r]) v = r == 0x30 ? xf_value(0x18, rng()) : rng();
    for (auto& slot : mtxPool)
        for (auto& m : slot)
            for (f32& x : m) x = std::bit_cast<f32>(u32(chance(90) ? 0x3F000000u | (rng() & 0x80FFFFFFu) : rng()));
    for (auto& slot : lightPool)
        for (auto& l : slot)
            for (u32& w : l) w = rng();
    for (u32 map = 0; map < 8; ++map) {
        for (Bytes& b : texPool[map]) {
            b = {GX_AURORA};
            put(b, GX_AURORA_LOAD_TEXOBJ, 2);
            put(b, map, 1);
            put(b, 0x1000 + below(3) * 64, 8);
            put(b, 8u << below(3), 4);
            put(b, 8u << below(3), 4);
            put(b, below(2) ? 14 : 6, 4);
            put(b, below(3), 4);
            put(b, below(3), 1);
            put(b, 1 + below(20), 4);
            put(b, below(3), 4);
            REQUIRE(b.size() == 37);
        }
        for (u32 i = 1; i < 3; ++i) { // the same object but for one field
            static const u8 ends[] = {11, 15, 19, 23, 27, 28, 32, 36}; // each field's last byte
            texPool[map][i] = texPool[map][0];
            texPool[map][i][ends[below(8)]] ^= 1;
        }
    }
}
static u32 bp_word(u32 reg) { return chance(93) ? bpPool[reg][below(3)] : reg << 24 | (rng() & 0xFFFFFF); }
static u32 bp_register() {
    for (;;) {
        const u32 reg = chance(70) ? std::array<u32, 40>{0x00, 0x28, 0x29, 0x2A, 0x30, 0x31, 0x32, 0x33, 0x40, 0x41, 0x42, 0x43,
                                                         0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5,
                                                         0xE6, 0xE7, 0xE8, 0xE9, 0xEE, 0xEF, 0xF0, 0xF1, 0xF2, 0xF3, 0xF6, 0xF7,
                                                         0xFC, 0x80, 0x84, 0x88}[below(40)]
                                   : below(256);
        if (reg != 0x45 && reg != 0xFE && (reg != 0x52 || chance(20))) return reg; // DRAWDONE and the mask: elsewhere
    }
}
static void bp(Stream& s, u32 word) {
    Bytes b{u8(0x60 | (chance(98) ? 1 : below(8)))};
    put(b, word, 4);
    s.both(b);
}
static void xf_load(Bytes& b, u32 addr, std::span<const u32> words) {
    b.push_back(GX_LOAD_XF_REG);
    put(b, u32(words.size() - 1) << 16 | addr, 4);
    for (const u32 w : words) put(b, w, 4);
}
static void xf(Stream& s, u32 addr, std::span<const u32> words) {
    Bytes b;
    xf_load(b, addr, words);
    s.both(b);
    s.chans |= addr >= 0x1000 && addr <= 0x1009 && addr + words.size() > 0x1009;
}
static std::array<u32, 12> words_of(const f32 (&m)[12]) { return std::bit_cast<std::array<u32, 12>>(m); }
static void array_base(Stream& s, u32 alias, u64 data, u32 size, u8 le) {
    Bytes b{GX_AURORA};
    put(b, GX_AURORA_LOAD_ARRAYBASE + alias, 2), put(b, data, 8), put(b, size, 4), put(b, le, 1);
    s.both(b);
}
static Bytes draw_bytes() {
    static const u8 prims[] = {0x80, 0x80, 0x90, 0x90, 0x98, 0xA0, 0xA8, 0xB0, 0xB8, 0x88};
    Bytes b{u8(prims[below(10)] | below(8))};
    const u32 n = below(4) * 4;
    put(b, n, 2);
    for (u32 i = 0; i < n * 4; ++i) b.push_back(u8(rng()));
    return b;
}
static void add(Stream& s, bool inList) {
    const u32 what = below(1000);
    if (what < 420) { // a run of BP registers
        for (u32 n = 1 + below(12); n; --n) {
            const u32 reg = bp_register();
            if (chance(12)) bp(s, 0xFE000000u | (chance(80) ? 0xFFu << below(17) : rng() & 0xFFFFFF));
            bp(s, bp_word(reg));
            if ((reg & 0xF8) == 0xE0 && chance(40)) bp(s, bp_word(reg) ^ (chance(30) ? 0x800000u : 0));
        }
    } else if (what < 430) { // a mask whose write comes later
        bp(s, 0xFE000000u | 0xFFu << below(17));
    } else if (what < 480) { // list padding
        s.both(Bytes(1 + below(40), 0));
    } else if (what < 560) { // XF registers, one or several
        const u32 reg = chance(80) ? std::array<u32, 12>{0x05, 0x08, 0x09, 0x0A, 0x0C, 0x0E, 0x10, 0x18, 0x19, 0x3F, 0x40, 0x50}[below(12)]
                                   : below(0x60);
        std::vector<u32> w(chance(60) ? 1 : 1 + below(chance(80) ? 9 : 40));
        for (u32 i = 0; i < w.size(); ++i)
            w[i] = reg + i >= 0x60 ? u32(rng()) : chance(93) ? xfPool[reg + i][below(3)] : chance(30) ? 0 : xf_value(reg + i, rng());
        xf(s, 0x1000 + reg, w);
    } else if (what < 640) { // matrices
        const u32 kind = below(4), slot = below(kind == 2 ? 20 : 10);
        const auto m = words_of(mtxPool[kind == 1 ? 10 + slot : kind == 2 ? 20 + slot : kind == 3 ? 40 + slot : slot][below(3)]);
        const u32 addr = kind == 0 ? slot * 12 : kind == 1 ? 0x78 + slot * 12 : kind == 2 ? 0x500 + slot * 12 : 0x400 + slot * 9;
        xf(s, addr, std::span(m).first(kind == 3 ? 9 : kind == 1 && chance(50) ? 8 : 12));
    } else if (what < 650) { // addresses that hold nothing
        const std::vector<u32> w(1 + below(12), rng());
        xf(s, std::array<u32, 6>{0xF0, 0x200, 0x45A, 0x5F0, 0x680, 0x1060}[below(6)], w);
    } else if (what < 690) { // lights
        const u32 light = below(8), first = chance(85) ? 3 : below(16);
        xf(s, 0x600 + light * 16 + first,
           std::span(lightPool[light][below(3)]).subspan(first, chance(85) ? 16 - first : 1 + below(16 - first)));
    } else if (what < 760) { // CP: the matrix index, descriptors, formats, strides
        const u32 pick = below(10);
        const u32 reg = pick < 5 ? 0x30 : pick == 5 ? 0x50 : pick == 6 ? 0x60 : pick == 7 ? 0x70 + below(0x28) : pick == 8 ? 0xB0 + below(12) : 0x40;
        Bytes b{u8(GX_LOAD_CP_REG | (chance(95) ? 0 : below(8))), u8(reg)};
        put(b, chance(93) ? cpPool[reg][below(3)] : reg == 0x30 ? xf_value(0x18, rng()) : u32(rng()), 4);
        s.both(b);
        if (reg == 0x30 && chance(80)) {
            const std::array<u32, 2> w{xfPool[0x18][below(3)], xfPool[0x19][below(3)]};
            xf(s, 0x1018, std::span(w).first(1 + below(2)));
        }
    } else if (what < 790) { // indexed matrix loads
        const u32 kind = below(4);
        Bytes b{u8(GX_LOAD_INDX_A + kind * 8)};
        put(b, below(4), 2), put(b, 11u << 12 | (kind == 0 ? below(10) * 12 : kind == 1 ? 0x400 + below(8) * 9 : kind == 2 ? 0x78 + below(8) * 12 : 0x500 + below(8) * 12), 2);
        if (kind == 1) b[3] = u8(8 << 4 | (b[3] & 15)); // nine words
        s.both(b);
    } else if (what < 830) {
        array_base(s, below(12), 0x2000 + below(3) * 256, 64u << below(2), u8(chance(97) ? 1 : below(3)));
    } else if (what < 890) {
        s.both(texPool[below(8)][below(4)]);
    } else if (what < 905) { // position and normal matrices as one block
        const u32 slots = 1 + below(1023);
        u8 header[6];
        twv::vita::shape_mtx::header(header, twv::vita::shape_mtx::Load, slots);
        s.tested.insert(s.tested.end(), header, header + 6);
        for (u32 slot = 0; slot < 10; ++slot) {
            if (!(slots >> slot & 1)) continue;
            const auto &pos = mtxPool[slot][below(3)], &nrm = mtxPool[40 + slot][below(3)];
            const u8 *p = reinterpret_cast<const u8*>(pos), *n = reinterpret_cast<const u8*>(nrm);
            s.tested.insert(s.tested.end(), p, p + 48), s.tested.insert(s.tested.end(), n, n + 48);
            const auto pw = words_of(pos), nw = words_of(nrm);
            const std::array<u32, 9> n9{nw[0], nw[1], nw[2], nw[4], nw[5], nw[6], nw[8], nw[9], nw[10]};
            xf_load(s.original, slot * 12, pw), xf_load(s.original, 0x400 + slot * 9, n9);
        }
    } else if (what < 930 && !inList) { // a static list
        Stream list;
        for (u32 n = 1 + below(8); n; --n) add(list, true);
        if (chance(50)) list.both(Bytes(below(32), 0));
        keptLists.push_back(list.tested);
        const Bytes& kept = keptLists.back();
        s.tested.push_back(GX_AURORA);
        put(s.tested, GX_AURORA_CALL_DL_STATIC, 2);
        put(s.tested, reinterpret_cast<uintptr_t>(kept.data()), 8), put(s.tested, kept.size(), 4), put(s.tested, below(50), 4);
        put(s.tested, chance(20) ? XXH32(kept.data(), kept.size(), 0) | 1 : 0, 4);
        s.original.insert(s.original.end(), list.original.begin(), list.original.end());
        s.chans |= list.chans;
    } else if (what < 960) { // the other commands
        Bytes b{GX_AURORA};
        switch (below(14)) {
        case 0: b = {GX_CMD_INVL_VC}; break;
        case 1: put(b, GX_AURORA_LOAD_VIEWPORT_RENDER, 2); for (int i = 0; i < 6; ++i) put(b, std::bit_cast<u32>(f32(below(4) * 100)), 4); break;
        case 2: put(b, GX_AURORA_LOAD_SCISSOR_RENDER, 2); for (int i = 0; i < 4; ++i) put(b, below(4) * 100, 4); break;
        case 3: put(b, GX_AURORA_LOAD_PROJECTION_FULL, 2); for (int i = 0; i < 16; ++i) put(b, std::bit_cast<u32>(f32(below(3))), 4); break;
        case 4: put(b, GX_AURORA_LOAD_TLUT, 2), put(b, below(4), 1), put(b, 0x3000, 8), put(b, below(3), 4), put(b, 16 + below(2), 2), put(b, below(3), 4), put(b, below(2), 4); break;
        case 5: put(b, GX_AURORA_DESTROY_TEXOBJ, 2), put(b, 1 + below(20), 4); break;
        case 6: put(b, GX_AURORA_LOAD_COPY_SRC, 2); for (int i = 0; i < 4; ++i) put(b, below(4) * 100, 4); break;
        case 7: put(b, GX_AURORA_LOAD_COPY_DEST, 2), put(b, 0x4000 + below(3) * 32, 8); break;
        case 8: put(b, GX_AURORA_BEGIN_OFFSCREEN, 2), put(b, 64, 4), put(b, 64, 4); break;
        case 9: put(b, GX_AURORA_END_OFFSCREEN, 2); break;
        case 10: put(b, GX_AURORA_REQUEST_DEPTH_SNAPSHOT, 2); break;
        case 11: { // DRAW_SIZED
            const u32 n = below(4) * 4;
            put(b, GX_AURORA_DRAW_SIZED, 2), put(b, 0x90 | below(8), 1), put(b, n, 4);
            for (u32 i = 0; i < n; ++i) b.push_back(0);
            break;
        }
        case 12: { // DRAW_INDEXED
            const u32 vertices = 1 + below(5), indices = below(3) * 3;
            put(b, GX_AURORA_DRAW_INDEXED, 2), put(b, 0x90 | below(8), 1), put(b, vertices, 2), put(b, indices, 4);
            for (u32 i = 0; i < indices * 2 + vertices * 4; ++i) b.push_back(u8(i));
            break;
        }
        default: { // DRAW_INSTANCED
            const u32 vertices = 1 + below(40), indices = (1 + below(20)) * 3, count = chance(90) ? 1 + below(30) : 0;
            const u8 cmd = u8(0x90 | below(8));
            Instanced sent{count, below(2), Bytes(indices * 2), Bytes(vertices * 4), Bytes(count * 52)};
            for (Bytes* part : {&sent.indices, &sent.vertices, &sent.entries})
                for (u8& byte : *part) byte = u8(rng());
            put(b, GX_AURORA_DRAW_INSTANCED, 2), put(b, cmd, 1), put(b, sent.color, 1), put(b, vertices, 2);
            put(b, indices, 4), put(b, count, 4);
            for (const Bytes* part : {&sent.indices, &sent.vertices, &sent.entries}) b.insert(b.end(), part->begin(), part->end());
            s.tested.insert(s.tested.end(), b.begin(), b.end());
            if (count == 0) return; // nothing to draw
            b = {GX_AURORA};
            put(b, GX_AURORA_DRAW_INDEXED, 2), put(b, cmd, 1), put(b, vertices, 2), put(b, indices, 4);
            for (const Bytes* part : {&sent.indices, &sent.vertices}) b.insert(b.end(), part->begin(), part->end());
            s.original.insert(s.original.end(), b.begin(), b.end());
            instanced.push_back(std::move(sent));
            return;
        }
        }
        s.both(b);
    } else {
        s.both(draw_bytes());
    }
}
// Registers changed and put back: what the original decoder decodes twice and announces, and the draw never sees.
static void add_quiet(Stream& s) {
    const GXState& now = aurora::gx::g_gxStateRef; // the state the range begins with
    for (u32 n = 1 + below(6); n; --n) {
        const u32 pick = below(10);
        if (pick < 6) {
            const u32 reg = bp_register();
            if (reg == 0x52 || reg == 0x65 || !now.bpRegValid[reg] || (reg & 0xF8) == 0xE0) continue;
            bp(s, bp_word(reg));
            bp(s, now.bpRegCache[reg]);
        } else if (pick < 9) {
            const u32 reg = 0x0A + below(8);
            const u32 at = chance(50) ? reg : 0x40 + below(8) + 0x10 * below(2);
            if (!now.xfRegValid[at]) continue;
            const std::array<u32, 1> other{xfPool[at][below(3)]}, same{now.xfRegCache[at]};
            xf(s, 0x1000 + at, other), xf(s, 0x1000 + at, same);
        } else {
            s.both(Bytes(1 + below(9), 0));
        }
    }
    s.both(draw_bytes());
}
// More different values than the loop has room for before a draw.
static void add_long(Stream& s) {
    if (chance(50)) {
        for (u32 n = 300 + below(300); n; --n) bp(s, 0xC0000000u + (below(32) << 24) + (rng() & 0xFFFFFF));
        return;
    }
    for (u32 n = 60; n; --n) {
        std::array<u32, 16> w;
        for (u32& x : w) x = xf_value(0x40, rng() | 1);
        xf(s, 0x1040 + below(8) * below(2), w);
    }
}
static void begin_state() {
    static f32 rows[4][16];
    for (auto& row : rows)
        for (f32& x : row) x = f32(below(1000));
    Stream s;
    for (u32 kind = 0; kind < 4; ++kind) {
        if (kind == 0) { // the first value of a register is the one its shadow begins with
            const std::array<u32, 1> zero{};
            xf(s, 0x1018, zero), xf(s, 0x100A, zero), xf(s, 0x1041, zero), xf(s, 0x1051, zero);
            s.both(draw_bytes());
        }
        array_base(s, 12 + kind, reinterpret_cast<uintptr_t>(rows), sizeof rows, 1);
        Bytes b{GX_LOAD_CP_REG, u8(0xBC + kind)};
        put(b, sizeof rows[0], 4);
        s.both(b);
    }
    // patches/aurora/0036: the number of channels goes back to the one genMode still holds.
    const std::array<u32, 1> one{1}, two{2};
    bp(s, 0x00000010), xf(s, 0x1009, two), s.both(draw_bytes());
    xf(s, 0x1009, one), bp(s, 0x00000010), s.both(draw_bytes());
    run(s.tested, s.original);
    compare_range(true);
}

// An incomplete command must stop both with the same message, at the same place, in the same state.
static int receipt = -1;
static void write_receipt(const char* text, unsigned long long where) {
    std::array<u64, 2> head{XXH32(text, std::strlen(text), 0), where};
    state().dirty = 0;
    REQUIRE(write(receipt, head.data(), sizeof head) == ssize_t(sizeof head));
    REQUIRE(write(receipt, &state(), sizeof(GXState)) == ssize_t(sizeof(GXState)));
    std::_Exit(86);
}
static std::pair<int, Bytes> last_words(const Bytes& data, bool reference) {
    int fds[2];
    REQUIRE(pipe(fds) == 0);
    const pid_t pid = fork();
    REQUIRE(pid >= 0);
    if (pid == 0) {
        close(fds[0]), receipt = fds[1], onFatal = write_receipt;
        process_all(data, reference);
        std::_Exit(0);
    }
    close(fds[1]);
    Bytes all;
    std::array<u8, 4096> chunk;
    for (ssize_t n; (n = read(fds[0], chunk.data(), chunk.size())) > 0;) all.insert(all.end(), chunk.begin(), chunk.begin() + n);
    close(fds[0]);
    int status = 0;
    REQUIRE(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
    return {WEXITSTATUS(status), all};
}
static unsigned incomplete(const Bytes& command) {
    for (size_t n = 1; n < command.size(); ++n) {
        Bytes data{GX_LOAD_BP_REG, 0xC0, 1, 2, 3, 0, 0, GX_LOAD_BP_REG, 0xE2, 0, 0, 7};
        data.insert(data.end(), command.begin(), command.begin() + n);
        const auto a = last_words(data, false), b = last_words(data, true);
        REQUIRE(b.first == 86 && !b.second.empty() && a == b);
    }
    return unsigned(command.size() - 1);
}

int main(int argc, char** argv) {
    using namespace aurora::gx;
    REQUIRE(argc >= 2);
    mode = std::atoi(argv[1]);
    const bool wrong = argc > 2 && std::strcmp(argv[2], "wrong") == 0, watch = argc > 2 && std::strcmp(argv[2], "watch") == 0;
    if (argc > 2 && std::strcmp(argv[2], "alone") == 0) genMode = regRepeats = 0;
    for (auto& s : seen) s = static_cast<Seen*>(std::calloc(MaxSeen, sizeof(Seen)));
    lastDraw = static_cast<Seen*>(std::calloc(1, sizeof(Seen)));
    // The same padding on both sides, so that whole states can be compared.
    std::memcpy(static_cast<void*>(&g_gxStateRef), &g_gxState, sizeof g_gxState);
    fill_pools();
    begin_state();
    const u32 total = 40000;
    for (u32 range = 0; range < total; ++range) {
        if (range % 2000 == 1999) fill_pools();
        if (chance(4)) counted = chance(40); // a frame whose writes are counted takes the old loop
        if (chance(4)) timed = chance(40);
        Stream s;
        const bool quiet = chance(30);
        if (quiet) add_quiet(s);
        else for (u32 n = 1 + below(12); n; --n) add(s, false);
        if (chance(1)) add_long(s);
        if (!quiet && chance(80)) s.both(draw_bytes());
        if (chance(3)) { // DRAWDONE, then more commands
            Bytes b{GX_LOAD_BP_REG, GX_BP_REG_DRAWDONE, 0, 0, 2};
            s.both(b);
            add(s, false);
        }
        if (wrong || watch) {
            tamper = wrong && range % 50 == 25;
            process_all(s.tested, false);
            seenCount[0] = 0;
        } else {
            run(s.tested, s.original);
            compare_range(s.chans);
        }
        if (range % 64 == 63) keptLists.clear();
    }
    uint32_t counts[5];
    REQUIRE(fifo::twv_gx_fast_lazy_regs_stats(counts, 5) == mode);
    if (watch) {
        std::printf("gx_lazy_regs_test: verify alone counts %u wrong\n", counts[4]);
        return counts[4] != 0;
    }
    if (wrong) {
        REQUIRE(mode == 2 && counts[4] > 100);
        std::printf("gx_lazy_regs_test: %u of the fields changed behind verify's back noticed\n", counts[4]);
        return 0;
    }
    REQUIRE(listMismatches == 0 && lists > 1000 && (mode == 0 || dropped > 1000));
    REQUIRE(instanced.empty() && instancedDraws > 300);
    REQUIRE((mode == 0) == (counts[2] == 0) && (mode == 2) == (counts[3] != 0) && counts[4] == 0);
    counted = timed = false;
    // A static list whose bytes are not those of its call; a DRAWDONE in a list ends that list only.
    {
        const Bytes list{GX_LOAD_BP_REG, 0xC0, 9, 9, 9, GX_LOAD_BP_REG, GX_BP_REG_DRAWDONE, 0, 0, 2, GX_LOAD_BP_REG, 0xC0, 8, 8, 8};
        Bytes data{GX_AURORA};
        put(data, GX_AURORA_CALL_DL_STATIC, 2), put(data, reinterpret_cast<uintptr_t>(list.data()), 8);
        put(data, list.size(), 4), put(data, 1, 4), put(data, 3, 4);
        data.insert(data.end(), {GX_LOAD_BP_REG, 0xC2, 7, 7, 7});
        side = 0;
        const auto r = fifo::process(data.data(), u32(data.size()));
        REQUIRE(r.bytesProcessed == data.size() && !r.drawDone && listMismatches == 1);
        REQUIRE(g_gxState.bpRegCache[0xC0] == 0xC0090909u && g_gxState.bpRegCache[0xC2] == 0xC2070707u);
        // the original decoder's way to the same place
        const Bytes same{GX_LOAD_BP_REG, 0xC0, 9, 9, 9, GX_LOAD_BP_REG, GX_BP_REG_DRAWDONE, 0, 0, 2, GX_LOAD_BP_REG, 0xC2, 7, 7, 7};
        process_all(same, true);
        seenCount[1] = 0;
        g_gxState.dirty = g_gxStateRef.dirty;
        compare_range(false);
    }
    unsigned cut = incomplete({GX_LOAD_BP_REG, 0x52, 0, 8, 0}) + incomplete({GX_LOAD_CP_REG, 0x70, 0, 0, 0, 0});
    Bytes b;
    xf_load(b, 0, std::array<u32, 12>{});
    cut += incomplete(b);
    b = {GX_AURORA}, put(b, GX_AURORA_LOAD_ARRAYBASE, 2), put(b, 0, 8), put(b, 48, 4), put(b, 1, 1);
    cut += incomplete(b) + incomplete(texPool[0][0]) + incomplete({0x90, 0, 1, 1, 2, 3, 4});
    std::printf("gx_lazy_regs_test mode %d: %llu ranges, %llu draws (%llu of instances) and %llu other commands with the original "
                "decoder's state, %llu change flags fewer, %llu static lists, %u incomplete commands; %u registers waited, "
                "%u decoded, %u decoded again by verify, %u wrong\n",
                mode, ranges, draws, instancedDraws, others, dropped, lists, cut, counts[0], counts[1], counts[3], counts[4]);
    std::fflush(stdout);
    std::_Exit(0);
}
