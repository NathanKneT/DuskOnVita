// --vita-fast-decode-words (gfx_vgl/attribute_stream.hpp move_attribute, gfx_vgl/vertex.cpp): the real
// build_gpu_vertices, vertex stage, format choice and geometry cache over random packets of every
// format, index kind and byte order, off, on and at verify. The bytes that reach the GPU's memory are
// those of the old loops, which the independent reference decoder also gives. A packet's and an
// array's last byte end a page with none after it, so that a read past one stops the test.
// Also --vita-gxm-texgen=all: a packet whose texture matrix numbers do not follow the position matrix's
// is never drawn that way, decoded for the first time or changed since it was kept.
#define TWV_VITA_GEOMETRY_CACHE 1
#define TWV_VITA_VERTEX_CULL 0
#define TWV_VITA_SPARSE_SPANS 0
#define TWV_VITA_CPU_VERTEX_STAGING 1
#define TWV_VITA_SMALL_PACKET_CACHE 1
#define TWV_VITA_UNCACHED_STAGING 1
#define TWV_VITA_CACHE_VALIDATE 0
#define TWV_VITA_STREAM_DECODE 1
#define TWV_VITA_PLANNED_FETCH 0
#define TWV_VITA_FAST_FIXED_SCALE 1
#define TWV_VITA_ATTR_DISPATCH 1
#define TWV_VITA_LAZY_VERTEX_PLAN 1
#define TWV_VITA_CANONICAL_GEOMETRY_KEYS 0
#include "gfx_vgl/attribute_stream.hpp"
#include "gfx_vgl/bundle_options.h"
#include "gfx_vgl/counter_batch.hpp"
#include "gfx_vgl/geometry_cache.hpp"
#include "gfx_vgl/small_packet_policy.hpp"
#include "gfx_vgl/staging_policy.hpp"
#include "gfx_vgl/vertex_contract.hpp"
#include "gfx_vgl/vertex_decoder_control.hpp"
#include "gfx_vgl/vertex_staging.hpp"
#include "gfx_vgl/vertex_work_probe.hpp"
#include <algorithm>
#include <array>
#include <bitset>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <set>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>
namespace aurora::gx {
constexpr unsigned MaxPnMtx = 10;
#include "small_packet_types.inc"
struct ShaderConfig {
    uint8_t vtxStride = 0;
    std::array<AttrConfig, GX_VA_TEX7 + 1> attrs{};
    std::array<ColorChannelConfig, 4> colorChannels{};
    std::array<TcgConfig, 8> tcgs{};
};
struct DrawData {
    uint32_t pipeline = 1, vtxCount = 0, instances = 0;
    struct {
        uint32_t vtxStart = 0;
        std::array<uint32_t, 12> arrayStart{};
        uint32_t currentPnMtx = 0;
    } immediateData;
};
}  // namespace aurora::gx
namespace twv::vita {
void telemetryEvent(const char*, uint64_t) {}
}  // namespace twv::vita
namespace twv::vgl {
struct GeometryKey;
struct Pipeline {
    struct {
        aurora::gx::ShaderConfig shaderConfig;
    } config;
    struct {
        std::bitset<8> sampledTexCoords;
    } info;
    TwvVitaVertexLayout vertexLayout{};
    bool gpuVertex = true, gpuTexgen = true, usesCurrentPn = true, packedConfigured = false;
    uint32_t sourceArrayMask = 0;
    uint8_t texgenIndexed = 0, texgenIndexedPos = 0;
    mutable bool texgenRefused = false;
    PackedFormats packed{};
};
using aurora::gx::AttrConfig;
template <class T> void count(T, uint32_t = 1) {}
// The GPU's memory: one allocation of the exact size per packet.
static std::vector<std::vector<uint8_t>> ring;
static uint32_t memoryClass = 0, features = 0;
static void* twv_vgl_alloc(size_t bytes) {
    ring.emplace_back(bytes, uint8_t(0xa5));
    return ring.back().data();
}
static uint32_t twv_vgl_vertex_write_class(const void*, size_t) { return memoryClass; }
static uint32_t twv_vgl_vertex_is_vram(const void*) { return 0; }
static uint64_t twv_vgl_time_us() { return 0; }
static int twv_vita_bundle_feature(uint32_t) { return 0; }
static uint32_t twv_gpu_features() { return features; }
static int twv_gpu_resident_available() { return 0; }
static void* twv_gpu_resident_alloc(size_t) { std::abort(); }
static void twv_gpu_resident_release(void*) { std::abort(); }
static struct {
    bool contains(const uint8_t*, size_t) const { return false; }
} staticGeometry;
static void resident_index_clear() {}
static uint32_t XXH32(const void* data, size_t bytes, uint32_t seed) {
    uint32_t h = seed ^ 2166136261u;
    for (size_t i = 0; i < bytes; ++i) h = (h ^ static_cast<const uint8_t*>(data)[i]) * 16777619u;
    return h;
}
static StaticCert static_packet_cert(const Pipeline&, const aurora::gx::DrawData&, size_t) { return {}; }
static bool static_verify() { return false; }
static int painterModes[16];
static int painter_mode(unsigned option) { return painterModes[option]; }
static int (*twv_vita_fast_painter_mode)(unsigned) = painter_mode;
#include "small_packet_vertex_stage.inc"
#include "small_packet_build.inc"
#include "small_packet_formats.inc"
}  // namespace twv::vgl
using namespace twv::vgl;

static uint32_t state = 0x1b873593;
static uint32_t rnd() {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}
// Memory with a 32-bit address, as the draw data hold, that ends where no page follows.
struct Guarded {
    uint8_t* base;
    size_t room;
    explicit Guarded(size_t bytes) {
        const size_t page = size_t(sysconf(_SC_PAGESIZE));
        room = (bytes + page - 1) / page * page;
        base = static_cast<uint8_t*>(mmap(nullptr, room + page, PROT_READ | PROT_WRITE,
                                          MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0));
        assert(base != MAP_FAILED && mprotect(base + room, page, PROT_NONE) == 0);
    }
    uint8_t* last(size_t bytes) const {
        assert(bytes <= room);
        return base + room - bytes;
    }
};
static uint32_t address(const uint8_t* p) { return uint32_t(reinterpret_cast<uintptr_t>(p)); }
static unsigned width(const AttrConfig& a, unsigned attr) {
    if (attr < GX_VA_POS) return 1;
    if (attr == GX_VA_CLR0 || attr == GX_VA_CLR1)
        return a.compType == GX_RGB565 || a.compType == GX_RGBA4 ? 2 : a.compType == GX_RGB8 || a.compType == GX_RGBA6 ? 3 : 4;
    return a.cnt * (a.compType <= GX_S8 ? 1 : a.compType <= GX_S16 ? 2 : 4);
}
// The switches are read once per process; here once per build.
static void reset(int words, int blocks, bool patient) {
    painterModes[6] = blocks;
    painterModes[7] = patient;
    painterModes[15] = words;
    residentAllocatorConfigured = false;
    streamDecodeControl = VertexDecoderControl{true};
    assert(streamDecodeControl.select(1));
    lazyVertexPlanControl = VertexDecoderControl{true};
    assert(lazyVertexPlanControl.select(1));
    uncachedStagingControl = VertexDecoderControl{true};
    assert(uncachedStagingControl.select(1));
    smallPacketControl = VertexDecoderControl{true};
    assert(smallPacketControl.select(1));
    geometry_cache_clear();
    ring.clear();
}

int main() {
    const unsigned counts[] = {1, 2, 3, 4, 7, 24, 31, 32, 40, 255, 256, 257, 300, 512, 513, 1000};
    std::set<unsigned> kinds;
    std::vector<Guarded> arrayMemory;
    for (unsigned i = 0; i < 12; ++i) arrayMemory.emplace_back(300 * 16);
    const Guarded packetMemory(1000 * 255);
    uint64_t packets = 0, vertices = 0, replays = 0, invalid = 0, packedPackets = 0, oracleVertices = 0, refused = 0, followed = 0;
    for (unsigned trial = 0; trial < 1500; ++trial) {
        Pipeline p;
        auto& cfg = p.config.shaderConfig;
        for (auto& channel : cfg.colorChannels) {
            channel.matSrc = rnd() % 4 ? GX_SRC_VTX : GX_SRC_REG;
            channel.ambSrc = GX_SRC_REG;
            channel.lightingEnabled = bool(rnd() % 2);
        }
        for (unsigned tc = 0; tc < 8; ++tc) {
            cfg.tcgs[tc].src = GXTexGenSrc(GX_TG_TEX0 + (trial % 4 ? tc : rnd() % 8));
            if (rnd() % 3 == 0) p.info.sampledTexCoords.set(tc);
        }
        unsigned stride = 0;
        for (unsigned attr = GX_VA_PNMTXIDX; attr <= GX_VA_TEX7; ++attr) {
            auto& a = cfg.attrs[attr];
            if (attr < GX_VA_POS) a.attrType = rnd() % 3 ? GX_NONE : GX_DIRECT;
            else a.attrType = uint8_t(attr == GX_VA_POS ? 1 + rnd() % 3 : rnd() % 4);
            const bool colour = attr == GX_VA_CLR0 || attr == GX_VA_CLR1;
            a.cnt = uint8_t(attr == GX_VA_POS ? (rnd() % 4 ? 3 : 2) : attr == GX_VA_NRM ? 3 : colour ? 4 : rnd() % 4 ? 2 : 1);
            a.compType = uint8_t(colour ? (rnd() % 3 ? unsigned(GX_RGBA8) : rnd() % 6) : rnd() % 5);
            a.frac = uint8_t(rnd() % 16);
            a.le = bool(rnd() % 2);
            a.offset = uint8_t(stride);
            a.stride = uint8_t(width(a, attr) + rnd() % 4);
            if (a.attrType != GX_NONE) stride += a.attrType == GX_DIRECT ? width(a, attr) : a.attrType == GX_INDEX8 ? 1 : 2;
        }
        assert(stride && stride <= 255);
        cfg.vtxStride = uint8_t(stride);
        const bool rawST = trial % 5 != 0;
        p.vertexLayout = compact_vertex_layout(uint32_t(p.info.sampledTexCoords.to_ulong()), rnd() % 4, bool(rnd() % 2), rawST);
        features = trial % 6 == 0 ? 0 : TwvGpuFeatureCompact | (trial % 6 == 1 ? 0 : uint32_t(TwvGpuFeatureCompactColors));
        configure_packed_formats(p);
        packedPackets += p.packed.any();
        // An attribute left as floats has no shift: --vita-gxm-shared-scales multiplies it by 2^-shift too.
        for (unsigned slot = 0; slot < TwvVertexAttributeCount; ++slot)
            assert(p.packed.format[slot] != TwvFormatF32 || p.packed.frac[slot] == 0);

        // Sources that end with their last value.
        const unsigned last = 256 + rnd() % 40;
        aurora::gx::DrawData draw;
        for (unsigned i = 0; i < 12; ++i) {
            const auto& a = cfg.attrs[GX_VA_POS + i];
            const size_t bytes = size_t(a.attrType == GX_INDEX8 ? 255 : last) * a.stride + width(a, GX_VA_POS + i);
            uint8_t* array = arrayMemory[i].last(bytes);
            for (size_t b = 0; b < bytes; ++b) array[b] = uint8_t(rnd() >> 11);
            draw.immediateData.arrayStart[i] = address(array);
        }
        draw.vtxCount = counts[rnd() % std::size(counts)];
        const size_t bytes = size_t(stride) * draw.vtxCount;
        uint8_t* packet = packetMemory.last(bytes);
        for (size_t b = 0; b < bytes; ++b) packet[b] = uint8_t(rnd() >> 7);
        for (unsigned v = 0; v < draw.vtxCount; ++v)
            for (unsigned attr = GX_VA_PNMTXIDX; attr <= GX_VA_TEX7; ++attr) {
                const auto& a = cfg.attrs[attr];
                uint8_t* at = packet + size_t(v) * stride + a.offset;
                if (attr == GX_VA_PNMTXIDX && a.attrType == GX_DIRECT) *at = uint8_t(rnd() % 30);
                if (attr >= GX_VA_POS && a.attrType == GX_INDEX16) {
                    const unsigned index = v % 7 ? rnd() % (last + 1) : last;
                    at[0] = uint8_t(index >> 8);
                    at[1] = uint8_t(index);
                }
            }
        // An index no matrix slot has, somewhere: every mode refuses the packet.
        const auto& pn = cfg.attrs[GX_VA_PNMTXIDX];
        const bool bad = trial % 16 == 7;
        if (bad && pn.attrType == GX_DIRECT) packet[size_t(rnd() % draw.vtxCount) * stride + pn.offset] = uint8_t(30 + rnd() % 226);
        // Matrix numbers that follow the position matrix's: a texture matrix, or the position matrix itself.
        if (!bad && pn.attrType == GX_DIRECT)
            for (unsigned tc = 0; tc < 8; ++tc) {
                const auto& a = cfg.attrs[GX_VA_TEX0MTXIDX + tc];
                if (a.attrType != GX_DIRECT || rnd() % 3 == 0) continue;
                p.texgenIndexed |= uint8_t(1u << tc);
                const bool own = rnd() % 3 == 0;
                if (own) p.texgenIndexedPos |= uint8_t(1u << tc);
                for (unsigned v = 0; v < draw.vtxCount; ++v)
                    packet[size_t(v) * stride + a.offset] = uint8_t(packet[size_t(v) * stride + pn.offset] + (own ? 0 : 30));
            }
        draw.immediateData.currentPnMtx = bad ? 10 : rnd() % 10;
        draw.immediateData.vtxStart = address(packet);
        draw.pipeline = trial;
        memoryClass = trial % 3 ? uint32_t(VertexWriteClass::VerifiedUncachedRam) : 0;

        const size_t outputBytes = size_t(draw.vtxCount) * p.vertexLayout.stride;
        std::vector<uint8_t> expected;
        unsigned expectedSlots = 0;
        const bool patient = trial & 1;
        for (int words : {0, 1, 2})
            for (int blocks : {0, 1}) {
                reset(words, blocks, patient);
                const uint64_t wordPackets = decodeWordPackets;
                // Three times: decoded, then stored (at once, or the second time when patient), then replayed.
                for (unsigned time = 0; time < 3; ++time) {
                    unsigned slots = 77;
                    bool culled = true;
                    const uint64_t hits = geometryCache.stats.hits;
                    const auto* out = static_cast<const uint8_t*>(build_gpu_vertices(p, draw, slots, culled));
                    assert(!culled);
                    if (bad) {
                        assert(!out);
                        ++invalid;
                        continue;
                    }
                    assert(out && out == ring.back().data() && ring.back().size() == outputBytes);
                    if (expected.empty()) {
                        expected.assign(out, out + outputBytes);
                        expectedSlots = slots;
                        const VertexStage stage(p, draw, true);
                        assert(p.packed.any() ? stage.validate_packed_streams(p.vertexLayout, out, slots, p.packed)
                                              : stage.validate_raw_streams(p.vertexLayout, out, slots));
                        oracleVertices += draw.vtxCount;
                    }
                    assert(slots == expectedSlots && !std::memcmp(out, expected.data(), outputBytes));
                    replays += geometryCache.stats.hits != hits;
                    ++packets;
                    vertices += draw.vtxCount;
                }
                assert(bad || (words ? decodeWordPackets != wordPackets : decodeWordPackets == wordPackets));
                if (!p.texgenIndexed) continue;
                assert(!p.texgenRefused);
                ++followed;
                // One number is changed, the packet being kept or not: refused each time, and drawn again once it is back.
                unsigned tc = rnd() % 8;
                while (!(p.texgenIndexed & (1u << tc))) tc = (tc + 1) % 8;
                uint8_t& number = packet[size_t(rnd() % draw.vtxCount) * stride + cfg.attrs[GX_VA_TEX0MTXIDX + tc].offset];
                const uint8_t was = number;
                number = uint8_t(was + 1 + rnd() % 255);
                unsigned slots = 77;
                bool culled = true;
                assert(!build_gpu_vertices(p, draw, slots, culled) && p.texgenRefused && !culled);
                ++refused;
                number = was;
                p.texgenRefused = false;
                const auto* out = static_cast<const uint8_t*>(build_gpu_vertices(p, draw, slots, culled));
                assert(out && !p.texgenRefused && slots == expectedSlots && !std::memcmp(out, expected.data(), outputBytes));
            }
        if (bad) continue;
        for (unsigned attr = GX_VA_POS; attr <= GX_VA_TEX7; ++attr)
            if (const auto& a = cfg.attrs[attr]; a.attrType != GX_NONE) kinds.insert(attr << 16 | a.attrType << 12 | a.compType << 8 | a.cnt << 4 | a.le);
    }
    assert(decodeWordMismatches == 0 && decodeBlockMismatches == 0);
    assert(decodeWordPackets > 1000 && decodeWordVerified > 1000 && decodeWordCopies > 50 && replays > 500 && invalid > 100 && packedPackets > 500);
    assert(refused == followed && refused > 1000);
    std::printf("decode_words_test: %llu packets, %llu vertices with the same bytes off, on and at verify, %zu kinds of attributes; %llu "
                "big packets copied block by block, %llu replayed from the cache, %llu refused; %llu vertices against the reference decoder; "
                "%llu packets refused for a matrix number\n",
                (unsigned long long)packets, (unsigned long long)vertices, kinds.size(), (unsigned long long)decodeWordCopies,
                (unsigned long long)replays, (unsigned long long)invalid, (unsigned long long)oracleVertices, (unsigned long long)refused);
}
