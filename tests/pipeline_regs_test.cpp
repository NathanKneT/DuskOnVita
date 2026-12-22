// --vita-fast-pipeline-regs (gfx_vgl/pipeline_regs.hpp, gfx_vgl/pipeline_fast.cpp): random register
// writes through Aurora's own handlers, then a draw's config fill and pipeline lookup, against the
// backend's original of both. The key itself: any register bit that changes the config changes it.
#include "pipeline_regs_host.hpp"
#include "gfx_vgl/pipeline_regs.hpp"

#include <map>
#include <random>
#include <set>
#include <unordered_map>

namespace aurora::gx {
GXState g_gxState{};
namespace { constexpr Module Log{"test"}; }
#include "pipeline_regs_sizes.inc"
#define populate_pipeline_config original_populate
namespace {
struct Scope { Scope(int, size_t) {} };
int sCpuCostProbe;
}
}
namespace twv::vgl { using CpuDescriptorScope = aurora::gx::Scope; }
namespace aurora::gx {
#include "pipeline_regs_populate.inc"
#undef populate_pipeline_config
void set_logical_viewport(const gfx::Viewport&) noexcept {}
void set_logical_scissor(const gfx::ClipRect&) noexcept {}
void copy_tex(const void*, GXBool) noexcept {}
}
#define TWV_GX_DECODE_REF 0
static int fastDecode = 1;
extern "C" int twv_vita_gx_fast_enabled(void) noexcept { return fastDecode; }
#include "gx_decode_regs.inc"

using namespace aurora::gx;
using twv::vgl::PipelineRegsKey;

// What pipeline_fast.cpp calls: the original lookup finds or makes a pipeline by its whole config.
static std::vector<PipelineConfig> pipelines;
static unsigned originalLookups, originalFills, mismatchEvents;
static int regsMode;
static uint32_t pipeline_of(const PipelineConfig& c) {
    static std::unordered_map<std::string, uint32_t> ids;
    const auto [it, added] = ids.emplace(std::string(reinterpret_cast<const char*>(&c), sizeof c), uint32_t(ids.size()));
    if (added) pipelines.push_back(c);
    return it->second;
}
namespace twv::vgl { void count(const char*, uint32_t) noexcept {} }
namespace twv::vita {
void telemetryEvent(const char* name, long long) { mismatchEvents += std::strcmp(name, "fast_pipeline_regs_mismatch") == 0; }
}
extern "C" {
uint32_t twv_gpu_features(void) { return TwvGpuFeaturePipelineMemo; }
uint64_t twv_vgl_time_us(void) { return 0; }
int twv_vita_fast_painter_mode(unsigned option) { return option == 16 ? regsMode : 0; }
int twv_vita_pipeline_fast_select(int mode);
int twv_vita_pipeline_config_unfilled(uint32_t pipeline, const void* config) noexcept;
int twv_vita_pipeline_regs_stats(uint32_t* counts, unsigned n) noexcept;
void __real__ZN6aurora2gx24populate_pipeline_configERNS0_14PipelineConfigE11GXPrimitive8GXVtxFmt(
    PipelineConfig& c, GXPrimitive p, GXVtxFmt f) noexcept {
    ++originalFills;
    original_populate(c, p, f);
}
aurora::gfx::PipelineRef __real__ZN6aurora3gfx12pipeline_refINS_2gx14PipelineConfigEEEjRKT_(const PipelineConfig& c) {
    ++originalLookups;
    return pipeline_of(c);
}
void __wrap__ZN6aurora2gx24populate_pipeline_configERNS0_14PipelineConfigE11GXPrimitive8GXVtxFmt(
    PipelineConfig& c, GXPrimitive p, GXVtxFmt f) noexcept;
aurora::gfx::PipelineRef __wrap__ZN6aurora3gfx12pipeline_refINS_2gx14PipelineConfigEEEjRKT_(const PipelineConfig& c);
}

static std::mt19937 rng(20261222);
static uint32_t v(uint32_t n) { return rng() % n; }

static void bp(uint32_t reg, uint32_t value) { fifo::handle_bp(reg << 24 | (value & 0xFFFFFF)); }
static void xf(uint32_t reg, uint32_t value) {
    const uint32_t big = __builtin_bswap32(value);
    fifo::handle_xf(uint16_t(0x1000 + reg), {reinterpret_cast<const u8*>(&big), 4});
}
// The registers a config is made of, each with the bits that keep the decoder and the attribute sizes in
// the values games use.
struct Reg { char kind; uint32_t reg, mask, value; };
static std::vector<Reg> registers() {
    std::vector<Reg> r;
    for (uint32_t i = 0; i < 16; ++i) r.push_back({'b', 0x10 + i, 0x1FFFFF, 0});
    r.push_back({'b', 0x25, 0xFFFF, 0});
    r.push_back({'b', 0x26, 0xFFFF, 0});
    r.push_back({'b', 0x27, 0xFFFFFF, 0});
    for (uint32_t i = 0; i < 8; ++i) r.push_back({'b', 0x28 + i, 0xFFFFFF, 0x81000 | 0x81});
    r.push_back({'b', 0x40, 0x7F, 0x17});
    r.push_back({'b', 0x41, 0xFFFF, 0x4BD});
    r.push_back({'b', 0x42, 0x1FF, 0});
    r.push_back({'b', 0x43, 0x79, 1}); // pixel formats 0 and 1
    for (uint32_t i = 0; i < 32; ++i) r.push_back({'b', 0xC0 + i, 0xFFFFFF, 0x08FFFF});
    r.push_back({'b', 0xE8, 0x7FF, 0});
    r.push_back({'b', 0xF1, 0xF00000, 0});
    r.push_back({'b', 0xF3, 0xFFFFFF, 0x3F0000});
    for (uint32_t i = 0; i < 8; ++i) r.push_back({'b', 0xF6 + i, 0xFFFFFF, i & 1 ? 0xEu : 4u});
    r.push_back({'c', 0x50, 0x1FFFF, 1 << 9});
    r.push_back({'c', 0x60, 0xFFFF, 0});
    for (uint32_t f = 0; f < 8; ++f) {
        r.push_back({'c', 0x70 + f, 0xFFFFFFFF, 1});
        r.push_back({'c', 0x80 + f, 0xFFFFFFFF, 0});
        r.push_back({'c', 0x90 + f, 0xFFFFFFFF, 0});
    }
    for (uint32_t i = 0; i < 12; ++i) r.push_back({'c', 0xB0 + i, 0xFF, 12});
    for (uint32_t i = 0; i < 4; ++i) r.push_back({'x', 0x0E + i, 0x7FFF, 0x400});
    r.push_back({'x', 0x18, 0x3FFFFFFF, 0x3CF3CF00});
    r.push_back({'x', 0x19, 0xFFFFFF, 0xF3CF3C});
    for (uint32_t i = 0; i < 8; ++i) r.push_back({'x', 0x40 + i, 0x3FFFF, 5 << 7});
    for (uint32_t i = 0; i < 8; ++i) r.push_back({'x', 0x50 + i, 0x13F, 0x3D});
    return r;
}
static std::vector<Reg> regs = registers();
// Values the decoder or the attribute sizes stop on: a texgen matrix above the identity, a component type
// above F32 (colours: above RGBA8).
static bool allowed(const Reg& r, uint32_t value) {
    const auto type = [&](unsigned shift, unsigned most) { return (value >> shift & 7) <= most; };
    if (r.kind == 'x' && r.reg == 0x18)
        for (unsigned i = 0; i < 4; ++i) if ((value >> (6 + i * 6) & 0x3F) > 60) return false;
    if (r.kind != 'c') return true;
    if (r.reg >> 4 == 7) return type(1, 4) && type(10, 4) && type(14, 5) && type(18, 5) && type(22, 4);
    if (r.reg >> 4 == 8) return type(1, 4) && type(10, 4) && type(19, 4) && type(28, 4);
    if (r.reg >> 4 == 9) return type(6, 4) && type(15, 4) && type(24, 4);
    return true;
}
static uint32_t random_value(const Reg& r) {
    for (;;) {
        const uint32_t value = rng() & r.mask;
        if (allowed(r, value)) return value;
    }
}
static void write(Reg& r, uint32_t value) {
    r.value = value & r.mask;
    if (r.kind == 'b') bp(r.reg, r.value);
    else if (r.kind == 'c') fifo::handle_cp(u8(r.reg), r.value);
    else xf(r.reg, r.value);
}
static void counts(uint32_t tev, uint32_t gens, uint32_t ind, uint32_t cull) {
    bp(0x00, gens | 1 << 4 | (tev - 1) << 10 | cull << 14 | ind << 16);
}
static PipelineConfig config_now(GXPrimitive p, GXVtxFmt f) {
    PipelineConfig c;
    std::memset(static_cast<void*>(&c), 0, sizeof c);
    original_populate(c, p, f);
    return c;
}
static unsigned line_mode(GXPrimitive p) { return p == GX_LINES ? 1 : p == GX_LINESTRIP ? 2 : p == GX_POINTS ? 3 : 0; }
static std::vector<uint32_t> key_now(GXPrimitive p, GXVtxFmt f) {
    static PipelineRegsKey key;
    key.word.fill(0xDEADBEEF);
    assert(twv::vgl::pipeline_regs_key(g_gxState, f, line_mode(p), key));
    assert(key.words <= key.MaxWords);
    return {key.word.data(), key.word.data() + key.words};
}
constexpr GXPrimitive Primitives[] = {GX_TRIANGLES, GX_QUADS, GX_TRIANGLESTRIP, GX_LINES, GX_LINESTRIP, GX_POINTS};

// Every bit of every register, from states with every number of stages in use: when the config changes,
// so does the key.
static void bits() {
    unsigned flips = 0, changed = 0, same = 0;
    for (unsigned round = 0; round < 40; ++round) {
        for (auto& r : regs) write(r, round % 4 == 0 ? r.value : random_value(r));
        for (auto& a : g_gxState.arrays) a.le = v(2) != 0;
        counts(1 + round % 16, v(9), v(5), v(4));
        const GXPrimitive p = Primitives[v(6)];
        const auto f = GXVtxFmt(v(8));
        const PipelineConfig base = config_now(p, f);
        const auto key = key_now(p, f);
        const auto compare = [&](GXPrimitive primitive, GXVtxFmt format) {
            const PipelineConfig now = config_now(primitive, format);
            const bool differs = std::memcmp(&base, &now, sizeof now) != 0;
            const auto keyNow = key_now(primitive, format);
            assert(!differs || keyNow != key);
            ++flips;
            changed += differs;
            same += !differs && keyNow == key;
        };
        for (auto& r : regs)
            for (uint32_t bit = 0; bit < 32; ++bit) {
                if (!(r.mask >> bit & 1) || !allowed(r, r.value ^ 1u << bit)) continue;
                const uint32_t before = r.value;
                // A source row above 12 or a texgen type the hardware does not have keeps what was there.
                const auto texgens = g_gxState.tcgs;
                write(r, before ^ 1u << bit);
                compare(p, f);
                write(r, before);
                g_gxState.tcgs = texgens;
            }
        for (auto& a : g_gxState.arrays) { a.le ^= 1; compare(p, f); a.le ^= 1; }
        for (GXPrimitive other : Primitives) compare(other, f);
        for (unsigned other = 0; other < 8; ++other) compare(p, GXVtxFmt(other));
        const uint32_t tev = g_gxState.numTevStages, gens = g_gxState.numTexGens, ind = g_gxState.numIndStages;
        const auto cull = uint32_t(g_gxState.cullMode);
        for (uint32_t n = 1; n <= 16; ++n) { counts(n, gens, ind, 0); compare(p, f); }
        for (uint32_t n = 0; n <= 8; ++n) { counts(tev, n, ind, 1); compare(p, f); }
        for (uint32_t n = 0; n <= 4; ++n) { counts(tev, gens, n, 2); compare(p, f); }
        counts(tev, gens, ind, cull == 1 ? 2 : cull == 2 ? 1 : cull);
        for (float clamp : {1.f, -0.f}) { g_gxState.clamp = clamp; compare(p, f); }
        g_gxState.clamp = 0.f;
        // A destination alpha of 255, and none.
        for (auto& r : regs) if (r.kind == 'b' && r.reg == 0x42) {
            const uint32_t before = r.value;
            bp(0x43, 1);
            bp(0x41, 0x4BD);
            write(r, 0x1FF);
            const auto config = config_now(p, f);
            const auto on = key_now(p, f);
            write(r, 0x0FF);
            const auto off = config_now(p, f);
            assert(std::memcmp(&config, &off, sizeof off) != 0 && key_now(p, f) != on);
            write(r, before);
        }
        for (auto& r : regs) if (r.kind == 'b' && (r.reg == 0x41 || r.reg == 0x43)) bp(r.reg, r.value);
        assert(key_now(p, f) == key && std::memcmp(&base, &(const PipelineConfig&)config_now(p, f), sizeof base) == 0);
    }
    assert(changed > 20000 && same > 1000);
    std::set<uint32_t> firstWords; // the counts are in the key, not only in its length
    for (uint32_t tev = 1; tev <= 16; ++tev)
        for (uint32_t gens = 0; gens <= 8; ++gens)
            for (uint32_t ind = 0; ind <= 4; ++ind) {
                counts(tev, gens, ind, 0);
                firstWords.insert(key_now(GX_TRIANGLES, GX_VTXFMT0)[0]);
            }
    assert(firstWords.size() == 16 * 9 * 5);
    std::printf("pipeline_regs_test: %u register changes, %u gave another config, and each of those another key\n", flips,
                changed);
}

// The state's defaults, which no register says: with one register never written, either no key, or a key
// that the register's first write of 0 changes if it changes the config.
static void unwritten() {
    static PipelineRegsKey key;
    unsigned refused = 0, changed = 0;
    for (auto& late : regs) {
        g_gxState = GXState{};
        for (auto& r : regs) if (&r != &late) write(r, r.value);
        // Every attribute in use, half of them indexed, and every stage.
        fifo::handle_cp(0x50, 0x1FFFF & (0x15555 | 0xCC00));
        if (&late != &regs[0] && !(late.kind == 'c' && late.reg == 0x60)) fifo::handle_cp(0x60, 0xB9B9);
        if (late.kind == 'c' && late.reg == 0x50) g_gxState.cpRegValid.reset(0x50);
        counts(16, 8, 4, 1);
        const auto f = GXVtxFmt(late.kind == 'c' ? late.reg & 7 : 0);
        const uint32_t kept = late.value;
        if (!twv::vgl::pipeline_regs_key(g_gxState, f, 0, key)) {
            ++refused;
            assert(late.kind == 'b');
            write(late, kept);
            assert(twv::vgl::pipeline_regs_key(g_gxState, f, 0, key));
            continue;
        }
        const auto before = key_now(GX_TRIANGLES, f);
        const auto config = config_now(GX_TRIANGLES, f);
        write(late, 0);
        const auto after = config_now(GX_TRIANGLES, f);
        const bool differs = std::memcmp(&config, &after, sizeof after) != 0;
        assert(!differs || key_now(GX_TRIANGLES, f) != before);
        changed += differs;
        late.value = kept;
    }
    // The stages in use only.
    g_gxState = GXState{};
    for (auto& r : regs) {
        const bool stage = r.kind == 'b' && ((r.reg >= 0xC6 && r.reg <= 0xDF) || (r.reg >= 0x13 && r.reg <= 0x1F) ||
                                             (r.reg >= 0x2A && r.reg <= 0x2F) || (r.reg >= 0x25 && r.reg <= 0x27));
        if (!stage) write(r, r.value);
    }
    counts(3, 2, 0, 0);
    assert(twv::vgl::pipeline_regs_key(g_gxState, 0, 0, key));
    counts(4, 2, 0, 0);
    assert(!twv::vgl::pipeline_regs_key(g_gxState, 0, 0, key));
    counts(3, 2, 1, 0);
    assert(!twv::vgl::pipeline_regs_key(g_gxState, 0, 0, key));
    for (auto& r : regs) write(r, r.value);
    assert(twv::vgl::pipeline_regs_key(g_gxState, 0, 0, key) && refused == 70 && changed > 20);
    std::printf("pipeline_regs_test: %u registers refused before their first write, %u whose first write changes the config\n",
                refused, changed);
}

// Draws as the command processor makes them, on the real pipeline_fast.cpp. From `slowFrom` on without the
// fast register decode: every draw then reads the whole config (aurora 0004), so none may leave it as it was.
static void draws(unsigned rounds, unsigned slowFrom) {
    static PipelineConfig config; // Aurora's draw cache keeps one
    std::map<std::vector<uint32_t>, uint32_t> seen;
    unsigned unfilled = 0;
    // Materials that come back, each written whole, now and then with one register changed.
    struct Material { std::vector<uint32_t> values; uint32_t tev, gens, ind, cull, le; };
    std::vector<Material> materials(300);
    for (auto& m : materials) {
        const bool near = &m != materials.data() && v(2); // one or two registers away from another material
        if (near) m = materials[v(uint32_t(&m - materials.data()))];
        else {
            for (auto& r : regs) m.values.push_back(random_value(r));
            m.tev = 1 + v(v(4) ? 4 : 16), m.gens = v(v(4) ? 4 : 9), m.ind = v(4) ? 0 : v(5), m.cull = v(4), m.le = rng();
        }
        if (near)
            for (unsigned n = 1 + v(2); n; --n) {
                const uint32_t at = v(uint32_t(regs.size()));
                m.values[at] = random_value(regs[at]);
            }
    }
    size_t material = 0;
    for (unsigned i = 0; i < rounds; ++i) {
        fastDecode = i < slowFrom;
        if (v(3)) material = v(uint32_t(materials.size()));
        const Material& m = materials[material];
        for (size_t r = 0; r < regs.size(); ++r) write(regs[r], m.values[r]);
        counts(m.tev, m.gens, m.ind, m.cull);
        for (unsigned a = 0; a < 12; ++a) g_gxState.arrays[GX_VA_POS + a].le = m.le >> a & 1;
        if (v(8) == 0) {
            auto& r = regs[v(uint32_t(regs.size()))];
            write(r, random_value(r));
        }
        const GXPrimitive p = Primitives[v(12) ? 0 : v(6)];
        const auto f = GXVtxFmt(v(12) ? 0 : v(8));
        __wrap__ZN6aurora2gx24populate_pipeline_configERNS0_14PipelineConfigE11GXPrimitive8GXVtxFmt(config, p, f);
        const uint32_t id = __wrap__ZN6aurora3gfx12pipeline_refINS_2gx14PipelineConfigEEEjRKT_(config);
        const PipelineConfig expected = config_now(p, f);
        assert(id < pipelines.size() && std::memcmp(&pipelines[id], &expected, sizeof expected) == 0);
        assert(config.shaderConfig.fogRangeEnabled == expected.shaderConfig.fogRangeEnabled);
        assert(fastDecode || std::memcmp(&config, &expected, sizeof expected) == 0);
        if (twv_vita_pipeline_config_unfilled(id, &config)) ++unfilled;
        else assert(std::memcmp(&config, &expected, sizeof expected) == 0);
        assert(!twv_vita_pipeline_config_unfilled(id + 1, &config) && !twv_vita_pipeline_config_unfilled(id, &expected));
        const auto [it, added] = seen.emplace(key_now(p, f), id);
        assert(it->second == id);
        (void)added;
    }
    uint32_t c[6] = {};
    const int mode = twv_vita_pipeline_regs_stats(c, 6);
    assert(mode == (slowFrom < rounds ? 0 : regsMode) && c[5] == 0 && mismatchEvents == 0);
    if (regsMode == 0 || slowFrom == 0) assert(!unfilled && !c[0]);
    if (mode == 1) assert(unfilled > rounds / 4 && c[0] > unfilled && c[0] - unfilled == c[1] && c[1] >= c[0] / 128);
    if (mode == 2) assert(!unfilled && c[0] == c[1] && c[1] > rounds / 4);
    if (mode) assert(c[2] >= seen.size() && c[3] <= twv::vgl::PipelineRegsTable::MaxEntries);
    std::printf("pipeline_regs_test: mode %d, %u draws, %zu register sets, %zu pipelines, %u found by registers, %u checked\n",
                mode, rounds, seen.size(), pipelines.size(), c[0], c[1]);
}

// A pipeline that is not the one the config gives: seen within 128 lookups, and the switch goes off.
static void wrong() {
    static PipelineConfig config;
    const auto draw = [&] {
        __wrap__ZN6aurora2gx24populate_pipeline_configERNS0_14PipelineConfigE11GXPrimitive8GXVtxFmt(config, GX_TRIANGLES, GX_VTXFMT0);
        return __wrap__ZN6aurora3gfx12pipeline_refINS_2gx14PipelineConfigEEEjRKT_(config);
    };
    const uint32_t first = draw(), again = draw();
    assert(first == again);
    g_gxState.colorUpdate ^= 1; // a state no register write made
    unsigned stale = 0;
    while (draw() == first) assert(++stale < 256);
    uint32_t c[6] = {};
    const int mode = twv_vita_pipeline_regs_stats(c, 6);
    assert(c[5] == 1 && mismatchEvents == 1 && mode == (regsMode == 2 ? 2 : 0));
    assert(draw() != first && !twv_vita_pipeline_config_unfilled(first, &config));
}

static void table() {
    twv::vgl::PipelineRegsTable t;
    PipelineRegsKey key;
    const auto make = [&](uint32_t n) {
        key.words = 14 + n % 5;
        for (unsigned i = 0; i < key.words; ++i) key.word[i] = i == n % key.words ? n + 8 : 7;
    };
    make(1);
    assert(t.find(key, 5) == t.Missing);
    // All in one slot's run, then more than it holds.
    for (uint32_t n = 0; n < 3 * t.MaxEntries; ++n) {
        make(n);
        const uint32_t hash = n % 3 ? 0xFFFFFFFFu - n % 2 : twv::vgl::pipeline_regs_hash(key);
        assert(t.find(key, hash) == t.Missing);
        t.insert(key, hash, n * 3);
        assert(t.find(key, hash) == n * 3 && t.size() <= t.MaxEntries);
    }
    assert(t.cleared() == 2);
    for (uint32_t n = 2 * t.MaxEntries; n < 3 * t.MaxEntries; ++n) {
        make(n);
        assert(t.find(key, n % 3 ? 0xFFFFFFFFu - n % 2 : twv::vgl::pipeline_regs_hash(key)) == n * 3);
    }
}

int main(int argc, char** argv) {
    regsMode = argc > 1 ? std::atoi(argv[1]) : 1;
    if (argc > 2 && std::strcmp(argv[2], "slow") == 0) {
        const unsigned from = argc > 3 ? unsigned(std::atoi(argv[3])) : 0;
        assert(twv_vita_pipeline_fast_select(1));
        draws(12000, from);
        return 0;
    }
    assert(twv_vita_pipeline_fast_select(1));
    unwritten();
    if (argc > 2) {
        wrong();
        std::printf("pipeline_regs_test: mode %d, another pipeline noticed\n", regsMode);
        return 0;
    }
    if (regsMode == 1) {
        table();
        bits();
    }
    draws(60000, 60000);
}
