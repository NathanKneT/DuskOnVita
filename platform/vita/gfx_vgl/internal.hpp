#pragma once
// Aurora/game domain: int enums. SDK access exclusively through gpu_api.h.
#include "gx/gx.hpp"
#include "gx/pipeline.hpp"
#include "gpu_api.h"
#include "vertex_contract.hpp"
#include "light_plan.hpp"
#include "program_retry.hpp"
#include "counter_batch.hpp"
#include <string>
#include <vector>

namespace twv::vgl {
struct Pipeline {
    aurora::gx::PipelineConfig config{};
    aurora::gx::ShaderInfo info{};
    uint32_t programs[9]{};
    // A variant whose program failed is asked for again from programRetryFrame on (program_retry.hpp).
    uint16_t programFailures[9]{};
    uint32_t programRetryFrame[9]{};
    bool drawn = false;
    bool vertexTraced = false;
    bool gpuVertex = false;
    bool gpuTexgen = false;
    int texgenRows[8]{}, postRows[8]{};
    unsigned texgenVectors = 0;
    // --vita-gxm-texgen=all, coordinates whose matrix number is in each vertex, a bit each. That number follows
    // the position matrix's: it is the texture matrix of the same number (from texgenPalette on, the last thirty
    // of texgen_rows) or, for those of texgenIndexedPos, that position matrix itself. A packet that says
    // otherwise sets texgenRefused, and the CPU computes the pipeline's coordinates again (refuse_gpu_texgen).
    uint8_t texgenIndexed = 0, texgenIndexedPos = 0;
    int texgenPalette = -1;
    mutable bool texgenRefused = false;
    uint32_t sourceArrayMask = 0;
    bool usesCurrentPn = true;
    TwvVitaVertexLayout vertexLayout{};
    // G2 packed formats (GXM backend): set once, before the pipeline's first decode and shader.
    PackedFormats packed{};
    bool packedConfigured = false;
    // Instanced draws (patches/aurora/0041). A pipeline that draws them: 1 + where the instance's colour goes
    // (TwvInstanceRgb0, TwvInstanceColor1), else 0. And the two that draw them with this pipeline's state, by
    // the same: 0, none yet.
    uint8_t instanceColor = 0;
    uint32_t instanced[2]{};
};
struct Texture : aurora::gfx::TextureRef {
    uint32_t gpu = 0;
    bool deferredUpload = false;
    // The pool had no room for it, even after a relief: drawn as the missing texture until Aurora
    // makes it again (patches/aurora/0029, textures.cpp storage_missing).
    bool storageFailed = false;
    // Destination of an EFB copy (or of its palette conversion) that holds nothing to show: it has no
    // storage until something writes it (textures.cpp; map_pass.cpp, screen_copy.cpp).
    bool efbCopy = false;
    // CPU copy, for the map screens (map_pass.cpp): a palette's colours (RGBA, one per entry), or
    // a map picture's palette indices (one byte per pixel) inside its copy's texture. Empty otherwise.
    std::vector<uint8_t> cpu;
    // map_pass.cpp: the number of the coloured map picture this texture's storage holds; 0 none.
    uint32_t mapShown = 0;
    Texture(uint32_t w,uint32_t h,uint32_t mips,uint32_t format,bool deferred=false);
    ~Texture();
};
void count(const char* name, uint32_t amount=1) noexcept;
void count(CounterId id,uint32_t amount=1) noexcept;
void count_game(CounterId id,uint32_t amount=1) noexcept; // game thread only, see backend.cpp
TwvVitaVertex* build_vertices(const Pipeline&,const aurora::gx::DrawData&) noexcept;
// vertex.cpp: where each vertex of a draw lands in a target whose viewport is (left, top, width,
// height): x and y in pixels, y down; and, when `st` is given, its first texture coordinate as
// sent. For draws that are drawn on the CPU (map_pass.cpp).
bool decode_screen_positions(const Pipeline&,const aurora::gx::DrawData&,float left,float top,float width,float height,float* xy,
                             float* st=nullptr) noexcept;
// map_pass.cpp: the map screens' off-screen pass, drawn on the CPU.
void map_pass_begin(uint32_t w,uint32_t h) noexcept;
bool map_pass_draw(const Pipeline&,const aurora::gx::DrawData&,float left,float top,float width,float height) noexcept;
// A debug marker in the stream: the minimap's kept path (runtime/map_key.hpp); any other is ignored.
void map_pass_marker(const char* label) noexcept;
bool map_pass_resolve(Texture& into,uint32_t format) noexcept;
bool map_palette_convert(Texture* source,Texture* target,Texture* palette,bool eightBit) noexcept;
// screen_copy.cpp (--vita-gxm-screen-copy): the picture kept behind a menu or an area change. The marker
// that announces it, and a copy of the screen: true when `into` now holds the picture.
void screen_copy_marker(const char* label) noexcept;
bool screen_copy_resolve(Texture& into) noexcept;
// The map passes' cost over the last `frames` frames (gfx_map_pass_window), then a new window.
void map_pass_report(uint32_t frames) noexcept;
bool gpu_vertex_supported(const Pipeline&) noexcept;
void* build_gpu_vertices(const Pipeline&,const aurora::gx::DrawData&,unsigned& pnSlots,bool& culled) noexcept;
TwvVitaVertexLayout gpu_vertex_layout(const Pipeline&) noexcept;
// textures.cpp: the texture pool, who keeps its textures, and the system's memory, as receipts;
// texture_memory_frame (every frame end, once the GX worker has finished the frame) writes them at
// each area change.
void texture_memory(const char* tag) noexcept;
void texture_memory_frame() noexcept;
// textures.cpp: pool storage for a texture, with a relief when the pool is full; 0 when none.
uint32_t allocate_storage(uint32_t w,uint32_t h,uint32_t mips) noexcept;
uint32_t allocate_indexed(uint32_t texture,uint32_t w,uint32_t h,const uint8_t* indices,const void* colours) noexcept; // twv_vgl_texture_indexed
uint32_t allocate_screen_copy() noexcept; // the same for the screen as drawn so far (twv_vgl_screen_copy)
void geometry_cache_end_frame() noexcept;
void geometry_cache_clear() noexcept;
void geometry_cache_report() noexcept;
void configure_gpu_texgen(Pipeline&) noexcept;
void configure_texgen_index(Pipeline&,const aurora::gx::DrawData&) noexcept; // at the first draw, before the shader
void refuse_gpu_texgen(Pipeline&) noexcept;
void configure_gpu_cache_dependencies(Pipeline&) noexcept;
void configure_packed_formats(Pipeline&) noexcept;
const void* static_resident_indices(const uint8_t* data,size_t size) noexcept;
LightPlan gpu_light_plan(const Pipeline&) noexcept;
// variant: of the program it is drawn with, 0 when its text has no light.
void gpu_vertex_uniforms(TwvVitaDrawState&,const Pipeline&,unsigned pnSlots,const LightPlan&,unsigned variant) noexcept;
std::string gpu_vertex_shader(const Pipeline&,unsigned lightCount);
std::string vertex_shader(const Pipeline&,unsigned lightCount);
std::string fragment_shader(const Pipeline&);
}
