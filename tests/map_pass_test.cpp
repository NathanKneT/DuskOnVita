// gfx_vgl/map_pass.cpp itself, from the back quad to the texture on screen, with a stand-in for the
// renderer around it (tests/fake_map_pass/internal.hpp): random paths, cursors, palettes, targets
// and lost writes, with --vita-fast-map-cache off, on and verify, and with --vita-gxm-map-palette.
// What the texture holds is always a full redraw's picture. tests/map_key_test.cpp has the game's side.
#include "internal.hpp"
#include "gfx_vgl/map_cache.hpp"
#include "runtime/fast_painter.hpp"
#include "runtime/telemetry.hpp"
#include <cassert>
#include <cstdio>
#include <map>
#include <random>
#include <string>

using namespace twv::vgl;
using aurora::gx::DrawData;
using aurora::gx::g_gxState;

static int cacheMode = 0;
static unsigned notes[8], writes = 0, lostWrites = 0, indexed = 0;
static bool loseNext = false, gpuColours = false;
static std::map<uint32_t, std::vector<uint8_t>> storage;
static std::map<std::string, std::string> receipts;

extern "C" int twv_vita_fast_painter_mode(unsigned option) { return option == twv::vita::FastMapCache ? cacheMode : 0; }
extern "C" void twv_vita_map_cache_note(int what) { ++notes[what]; }
extern "C" uint32_t twv_gxm_texture_writes_lost(void) { return lostWrites; }
extern "C" uint64_t twv_vgl_time_us() { static uint64_t t = 0; return ++t; }
extern "C" void twv_vgl_texture_write(uint32_t texture, uint32_t level, uint32_t w, uint32_t h, const void* rgba) {
    assert(level == 0 && storage.count(texture));
    ++writes;
    if (loseNext) { // the pool is full: the texture keeps its older picture
        loseNext = false;
        ++lostWrites;
        return;
    }
    const auto* bytes = static_cast<const uint8_t*>(rgba);
    storage[texture].assign(bytes, bytes + size_t(w) * h * 4);
}
uint32_t twv::vgl::allocate_storage(uint32_t w, uint32_t h, uint32_t) noexcept {
    static uint32_t next = 0;
    storage[++next].assign(size_t(w) * h * 4, 0xEE);
    return next;
}
extern "C" uint32_t twv_gpu_features() { return gpuColours ? TwvGpuFeatureMapPalette : 0; }
// The texture as the GPU shows it: each index in its colour.
uint32_t twv::vgl::allocate_indexed(uint32_t texture, uint32_t w, uint32_t h, const uint8_t* indices, const void* colours) noexcept {
    assert(gpuColours && (!texture || storage.count(texture)));
    ++indexed;
    if (loseNext) {
        loseNext = false;
        ++lostWrites;
        return 0;
    }
    if (!texture) texture = allocate_storage(w, h, 1);
    auto& rgba = storage[texture];
    rgba.resize(size_t(w) * h * 4);
    for (size_t i = 0; i < size_t(w) * h; ++i) std::memcpy(&rgba[i * 4], static_cast<const uint8_t*>(colours) + indices[i] * 4, 4);
    return texture;
}
void twv::vita::telemetryText(const char* name, const char* text) { receipts[name] = text; }

struct Shape {
    int index = 0;
    bool line = false;
    float xy[6]{};
};
static std::mt19937 rng(11);
static float at(uint32_t limit) { return float(int(rng() % (limit + 8)) - 4) + float(rng() % 4) * .25f; }
static Shape shape(uint32_t w, uint32_t h, int index) {
    Shape s;
    s.index = index;
    s.line = rng() % 3 == 0;
    for (int i = 0; i < 3; ++i) {
        s.xy[2 * i] = at(w);
        s.xy[2 * i + 1] = at(h);
    }
    return s;
}
static void flat(int index) { g_gxState.colorRegs[1][0] = float(index) / 255.f; }
static void send(const Shape& s, uint32_t w, uint32_t h) {
    Pipeline p;
    p.config.shaderConfig.lineMode = s.line ? 2 : 0;
    DrawData d;
    d.vtxCount = 3;
    d.xy = s.xy;
    flat(s.index);
    assert(map_pass_draw(p, d, 0, 0, float(w), float(h)));
}
static void back(uint32_t w, uint32_t h, int index) {
    static const float quad[8]{};
    Pipeline p;
    DrawData d;
    d.vtxCount = 4;
    d.primitive = GX_QUADS;
    d.xy = quad;
    flat(index);
    map_pass_begin(w, h);
    assert(map_pass_draw(p, d, 0, 0, float(w), float(h)));
}
static void mark(twv::vita::MapMark what, uint32_t id) {
    char label[twv::vita::MapMarkBytes];
    twv::vita::mapMarkWrite(label, what, id);
    map_pass_marker(label);
}
// The picture a full redraw gives; empty when there is no path.
static std::vector<uint8_t> full(uint32_t w, uint32_t h, int ground, const std::vector<Shape>& path, const std::vector<Shape>& over) {
    if (path.empty() && over.empty()) return {};
    MapPicture p;
    p.begin(w, h, uint8_t(ground));
    for (const auto* list : {&path, &over})
        for (const auto& s : *list)
            map_draw(p, s.line ? MapShape::LineStrip : MapShape::Triangles, s.xy, 3, nullptr, 0, uint8_t(s.index), 1.f);
    return p.px;
}

static void run(int mode, bool palette_on_gpu) {
    cacheMode = mode;
    gpuColours = palette_on_gpu;
    indexed = 0;
    std::fill(std::begin(notes), std::end(notes), 0u);
    writes = 0;
    uint32_t w = 48, h = 36, id = 0;
    int ground = 4;
    std::vector<Shape> path, over;
    Texture copy, targets[2], palette;
    palette.cpu.resize(204 * 4);
    for (auto& c : palette.cpu) c = uint8_t(rng());
    const auto resize = [&] {
        copy = Texture{};
        copy.size = {w, h};
        for (auto& t : targets) {
            t = Texture{};
            t.size = {w, h};
        }
    };
    resize();
    bool send_path = true;
    unsigned kept = 0, shownFrames = 0, empty = 0, misses = 0, skippedWrites = 0, firsts = 0;
    for (unsigned frame = 0; frame < 8000; ++frame) {
        switch (rng() % 12) {
        case 0: // another room
            if (rng() % 5 == 0) {
                path.clear();
                for (unsigned i = rng() % 6; i--;) path.push_back(shape(w, h, int(5 + rng() % 90)));
                send_path = true;
            }
            break;
        case 1: case 2: case 3: // Link and the doors
            over.clear();
            if (!path.empty())
                for (unsigned i = 1 + rng() % 3; i--;) over.push_back(shape(w, h, int(100 + rng() % 90)));
            break;
        case 4: case 5: palette.cpu[(rng() % 2 ? 0x2D : rng() % 204) * 4 + rng() % 4] ^= uint8_t(1 + rng() % 255); break;
        case 6:
            if (rng() % 60 == 0) {
                w = 20 + rng() % 40;
                h = 16 + rng() % 40;
                path.clear();
                over.clear();
                resize();
                send_path = true;
            }
            break;
        case 7: { // another off-screen pass, not a map
            Pipeline p;
            p.info.sampledTextures.set(0);
            DrawData d;
            d.vtxCount = 4;
            map_pass_begin(w, h);
            assert(!map_pass_draw(p, d, 0, 0, float(w), float(h)));
            Texture other;
            other.size = {w, h};
            assert(!map_pass_resolve(other, GX_CTF_R8) && other.cpu.empty());
            break;
        }
        default: break;
        }
        if (path.empty()) over.clear();
        // The pass, as the game sends it: the path or a mark for the kept one, then what lies over it.
        back(w, h, ground);
        const bool use = mode != twv::vita::FastOff && !send_path && id;
        const bool wrongId = use && rng() % 200 == 0; // the renderer has not got that path
        if (use) {
            mark(twv::vita::MapMarkUse, wrongId ? id + 1000000 : id);
            ++kept;
        } else {
            for (const auto& s : path) send(s, w, h);
            if (mode != twv::vita::FastOff) mark(twv::vita::MapMarkKeep, ++id);
            send_path = false;
        }
        for (const auto& s : over) send(s, w, h);
        if (use && mode == twv::vita::FastVerify) {
            mark(twv::vita::MapMarkCheck, id);
            for (const auto& s : path) send(s, w, h);
            for (const auto& s : over) send(s, w, h);
        }
        const auto before = copy.cpu;
        const bool lost = wrongId && mode == twv::vita::FastOn;
        const bool resolved = map_pass_resolve(copy, GX_CTF_R8);
        auto want = full(w, h, ground, path, over);
        if (lost) { // the last picture stays for this frame, and the path comes again
            want = before;
            send_path = true;
            ++misses;
        }
        assert(resolved == !want.empty() && copy.cpu == want);
        Texture& target = targets[rng() % 8 == 0];
        const unsigned writesBefore = writes, lostBefore = lostWrites;
        const uint32_t had = target.gpu;
        loseNext = !want.empty() && rng() % 50 == 0;
        const bool shown = map_palette_convert(&copy, &target, &palette, true);
        loseNext = false;
        // Colours on the GPU, and no room for a first picture: nothing to show, this once.
        const bool noRoom = gpuColours && !had && lostWrites != lostBefore;
        assert(shown == (!want.empty() && !noRoom) && target.efbCopy == !shown);
        assert(!had || target.gpu == had); // one storage per texture, for as long as it lives
        if (!shown) {
            ++(noRoom ? firsts : empty);
            continue;
        }
        ++shownFrames;
        skippedWrites += writes == writesBefore && !gpuColours;
        if (lostWrites != lostBefore) continue; // an older picture, this once
        std::vector<uint8_t> colours(want.size() * 4);
        map_colours(want.data(), want.size(), palette.cpu.data(), palette.cpu.size() / 4, colours.data());
        assert(storage[target.gpu] == colours);
    }
    assert(shownFrames > 4000 && empty > 100);
    // The GPU has the colours: none is looked up here, except to verify the map cache.
    if (gpuColours && mode != twv::vita::FastVerify) assert(indexed == shownFrames + firsts && !writes);
    else assert(!indexed && !firsts);
    if (mode == twv::vita::FastOn) assert(kept > 5000 && (skippedWrites > 1500 || gpuColours) && misses > 10 && notes[twv::vita::MapCacheLost] == misses);
    else assert(skippedWrites == 0);
    if (mode == twv::vita::FastVerify) assert(notes[twv::vita::MapCacheChecked] > 5000);
    assert(!notes[twv::vita::MapCachePictureDiffers] && !notes[twv::vita::MapCacheColoursDiffer]);
    map_pass_report(8000);
    assert(!receipts["gfx_map_pass_window"].empty() && receipts["gfx_map_cache_window"].empty() == (mode == twv::vita::FastOff));
    std::printf("map_pass_test: %s%s, %u pictures as a full redraw; %u from the kept path, %u without a write, %u asked again\n",
                twv::vita::FastModeNames[mode], gpuColours ? ", colours on the GPU" : "", shownFrames, kept, skippedWrites, misses);
    receipts.clear();
}

// Every index there is, with palettes shorter than that: past the end nothing is drawn. And another format than
// the 8-bit one, or another shape than the copy's, is not a map picture.
static void indices(bool palette_on_gpu) {
    gpuColours = palette_on_gpu;
    cacheMode = twv::vita::FastOn;
    Texture copy, palette;
    copy.size = {32, 8};
    for (int i = 0; i < 256; ++i) copy.cpu.push_back(uint8_t(i));
    for (const size_t entries : {size_t(204), size_t(256), size_t(1)}) {
        Texture target;
        target.size = copy.size;
        palette.cpu.resize(entries * 4);
        for (auto& c : palette.cpu) c = uint8_t(1 + rng() % 255);
        assert(map_palette_convert(&copy, &target, &palette, true));
        const auto& shown = storage.at(target.gpu);
        for (size_t i = 0; i < 256; ++i)
            for (size_t b = 0; b < 4; ++b) assert(shown[i * 4 + b] == (i < entries ? palette.cpu[i * 4 + b] : 0));
        Texture other, turned;
        other.size = copy.size;
        turned.size = {8, 32};
        assert(!map_palette_convert(&copy, &other, &palette, false) && other.efbCopy && !other.gpu);
        assert(!map_palette_convert(&copy, &turned, &palette, true) && turned.efbCopy && !turned.gpu);
    }
    std::printf("map_pass_test: every index in its colour%s\n", gpuColours ? ", colours on the GPU" : "");
}

// verify: a kept path that is not the full one is counted, a side that draws nothing included.
static void wrong() {
    cacheMode = twv::vita::FastVerify;
    const uint32_t w = 32, h = 24;
    Texture copy;
    copy.size = {w, h};
    Shape a, b;
    a.index = 9;
    b.index = 12;
    for (Shape* s : {&a, &b}) {
        const float xy[] = {2, 2, 20, 3, 6, 18};
        std::copy(std::begin(xy), std::end(xy), s->xy);
    }
    uint32_t id = 5000000;
    const auto differs = [&](const Shape* keptPath, const Shape* fullPath) {
        std::fill(std::begin(notes), std::end(notes), 0u);
        back(w, h, 4);
        if (keptPath) send(*keptPath, w, h);
        mark(twv::vita::MapMarkKeep, ++id);
        map_pass_resolve(copy, GX_CTF_R8);
        assert(!notes[twv::vita::MapCacheChecked] && !notes[twv::vita::MapCachePictureDiffers]);
        back(w, h, 4);
        mark(twv::vita::MapMarkUse, id);
        mark(twv::vita::MapMarkCheck, id);
        if (fullPath) send(*fullPath, w, h);
        assert(map_pass_resolve(copy, GX_CTF_R8) == (fullPath != nullptr));
        assert(notes[twv::vita::MapCacheChecked] + notes[twv::vita::MapCachePictureDiffers] == 1);
        return notes[twv::vita::MapCachePictureDiffers] == 1;
    };
    assert(!differs(&a, &a) && !differs(nullptr, nullptr));
    assert(differs(&a, &b) && differs(&a, nullptr) && differs(nullptr, &a));
    std::puts("map_pass_test: verify counts a wrong kept path, an empty one or an empty full pass included");
}

int main() {
    for (const bool gpu : {false, true})
        for (const int mode : {int(twv::vita::FastOff), int(twv::vita::FastOn), int(twv::vita::FastVerify)}) run(mode, gpu);
    for (const bool gpu : {false, true}) indices(gpu);
    gpuColours = false;
    wrong();
}
