#pragma once
// tests/map_pass_test.cpp: the few names gfx_vgl/map_pass.cpp takes from the renderer and Aurora,
// for a build of that file alone. The host test compiles a copy of it, so that its
// #include "internal.hpp" finds this one.
#include <algorithm>
#include <bitset>
#include <cstdint>
#include <cstring>
#include <vector>

enum { GX_TF_I4 = 0, GX_CTF_R8 = 0x28, GX_BM_NONE = 0, GX_QUADS = 0x80, GX_TRIANGLES = 0x90, GX_TRIANGLESTRIP = 0x98,
       GX_TRIANGLEFAN = 0xA0 };

namespace aurora::gx {
struct DrawData {
    uint32_t vtxCount = 0, indexCount = 0;
    struct { uintptr_t offset = 0; } idxRange;
    int primitive = GX_TRIANGLES;
    const float* xy = nullptr; // what decode_screen_positions gives
};
struct TexObj {
    const void* data = nullptr;
    uint32_t format() const { return GX_TF_I4; }
    uint32_t width() const { return 0; }
    uint32_t height() const { return 0; }
};
struct State {
    float colorRegs[4][4]{};
    unsigned lineWidth = 6;
    struct { TexObj texObj; } textures[8];
};
inline State g_gxState;
}

namespace twv::vgl {
struct Pipeline {
    struct { std::bitset<8> sampledTextures; } info;
    struct {
        struct { int lineMode = 0; int tevStageCount = 1; } shaderConfig;
        int blendMode = GX_BM_NONE;
        bool depthCompare = false;
    } config;
};
struct Texture {
    struct { uint32_t width = 0, height = 0; } size;
    uint32_t gpu = 0;
    bool efbCopy = false;
    std::vector<uint8_t> cpu;
    uint32_t mapShown = 0;
};
inline void count(const char*, uint32_t = 1) noexcept {}
inline bool decode_screen_positions(const Pipeline&, const aurora::gx::DrawData& data, float, float, float, float, float* xy,
                                    float* = nullptr) noexcept {
    std::memcpy(xy, data.xy, size_t(data.vtxCount) * 2 * sizeof(float));
    return true;
}
uint32_t allocate_storage(uint32_t w, uint32_t h, uint32_t mips) noexcept;
uint32_t allocate_indexed(uint32_t texture, uint32_t w, uint32_t h, const uint8_t* indices, const void* colours) noexcept;
void map_pass_begin(uint32_t w, uint32_t h) noexcept;
bool map_pass_draw(const Pipeline&, const aurora::gx::DrawData&, float left, float top, float width, float height) noexcept;
void map_pass_marker(const char* label) noexcept;
bool map_pass_resolve(Texture& into, uint32_t format) noexcept;
bool map_palette_convert(Texture* source, Texture* target, Texture* palette, bool eightBit) noexcept;
void map_pass_report(uint32_t frames) noexcept;
}
constexpr uint32_t TwvGpuFeatureMapPalette = 67108864u;
extern "C" uint32_t twv_gpu_features();
extern "C" uint64_t twv_vgl_time_us();
extern "C" void twv_vgl_texture_write(uint32_t texture, uint32_t level, uint32_t w, uint32_t h, const void* rgba);
