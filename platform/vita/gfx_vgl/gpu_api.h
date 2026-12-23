#pragma once
// Enum-ABI firewall: plain fixed-width values only. No SDK/game enum crosses.
#include <stdint.h>
#include <stddef.h>

struct TwvVitaVertex {
    float position[3];
    float color[2][4];
    float texcoord[8][3];
    float normal[3];
    float pn_index;
};
constexpr uint32_t TwvVertexAttributeCount = 13;
constexpr uint32_t TwvVertexAttributeAbsent = UINT32_MAX;
struct TwvVitaVertexLayout {
    uint32_t stride;
    uint32_t offsets[TwvVertexAttributeCount];
    uint32_t components[TwvVertexAttributeCount];
};
static_assert(sizeof(TwvVitaVertexLayout)==108);
struct TwvVitaDrawState {
    uint32_t program, textures[8];
    int depth_test, depth_write, depth_func, cull, blend, src_factor, dst_factor;
    int color_write, alpha_write, subtract;
    int viewport[4], scissor[4];
    float projection[16], color_regs[16], kcolors[16], fog[8];
    uint32_t gpu_vertex;
    // Prefix of the unchanged ten-slot shader palette used by this packet.
    uint32_t pn_vectors;
    uint32_t light_count;
    TwvVitaVertexLayout vertex_layout;
    // The vertex stage's uniforms: at most 120 vectors, and 128 (vitaGL's limit) with texgen_rows.
    // GXM alone may add the three of attr_scale (--vita-gxm-shared-scales), and go past 128 (--vita-gxm-texgen=all).
    float pn_pos[30*4], pn_nrm[30*4];
    float light_pos[8*4], light_dir[8*4], light_color[8*4];
    float light_cos[8*4], light_dist[8*4];
    float channel_mat[4*4], channel_amb[4*4], light_masks[8*4];
    uint32_t texgen_vectors;
    float texgen_rows[48*4];
    // G2 (GXM backend features; zero keeps the G1 meaning: triangles from the index list,
    // or listed when there is none, and F32 attributes). The draw digest hashes the
    // canonical G1 form, so these fields never change a digest by themselves.
    uint32_t primitive;          // TwvPrimitive*
    uint8_t vertex_formats[13];  // TwvFormat* per attribute (gpu_api attribute order)
    uint8_t vertex_counts[13];   // stored components of a packed attribute
    int8_t vertex_fracs[13];     // integer formats: value = raw * 2^-frac
    uint8_t g2_reserved;
    // --vita-gxm-leaf-instances (GXM): when not 0, the draw is made this many times, each time with the next
    // TwvInstance of instance_data (GPU memory, as the vertices). Only with a program that reads them.
    uint32_t instances;
    const void* instance_data;
};
// What the vertex shader's inst_x, inst_y, inst_z and inst_color are read from: the rows of a 3x4 matrix that
// the vertex's position goes through first, and a colour (RGBA8).
struct TwvInstance {float rows[3][4];uint8_t color[4];};
static_assert(sizeof(TwvInstance)==52);
// Where the colour goes (GX_INSTANCE_* of patches/aurora/0041): red, green and blue of colour 0, or colour 1.
constexpr uint32_t TwvInstanceRgb0=0, TwvInstanceColor1=1;
constexpr uint32_t TwvPrimitiveTriangles=0, TwvPrimitiveStrip=1, TwvPrimitiveFan=2, TwvPrimitiveQuads=3;
constexpr uint8_t TwvFormatF32=0, TwvFormatS16=1, TwvFormatU16=2, TwvFormatS8=3, TwvFormatU8=4,
    TwvFormatU8N=5; // U8N: colour bytes normalised by the GPU (c/255)
static_assert(offsetof(TwvVitaDrawState,primitive)%4==0 && sizeof(TwvVitaDrawState)%4==0);
static_assert(sizeof(TwvVitaVertex)==156 && offsetof(TwvVitaVertex,texcoord)==44 &&
              offsetof(TwvVitaVertex,normal)==140 && offsetof(TwvVitaVertex,pn_index)==152,
              "Game/SDK vertex layout must agree across enum ABI domains");
extern "C" {
int twv_vgl_init(void);
void twv_vgl_shutdown(void);
void twv_vgl_begin(void);
void twv_vgl_end(void);
void* twv_vgl_alloc(size_t size);
uint32_t twv_vgl_geometry_cache_budget(uint32_t current_payload);
uint32_t twv_vgl_vertex_is_vram(const void* address);
// SDK classification only;0 unknown,1 legacyVRAM,2 exact verified uncached RAM,
// 3 other. Only use on existing GPU scratch outputs; never proof of GPU mapping.
uint32_t twv_vgl_vertex_write_class(const void* address,size_t bytes);
// Optional low-rate cumulative telemetry,4 events/call; does not force a flush.
void twv_vgl_vertex_write_class_report(void);
// Main-thread wall-time categories, integer ABI only. Values are microseconds;
// GL submission time includes CPU driver work, not isolated GPU execution time.
constexpr uint32_t TWV_PROFILE_VERTEX = 0, TWV_PROFILE_SUBMIT = 1,
    TWV_PROFILE_SHADER = 2, TWV_PROFILE_STATE = 3, TWV_PROFILE_PIPELINE = 4,
    TWV_PROFILE_PRESENT = 5, TWV_PROFILE_FIFO = 6,
    TWV_PROFILE_GAME_EXECUTE = 7, TWV_PROFILE_GAME_AUDIO = 8,
    TWV_PROFILE_VI_CALLBACKS = 9, TWV_PROFILE_PAINTER = 10,
    TWV_PROFILE_EVENTS = 11,
    // Inside the game tick (profile_hooks.cpp, all inclusive and nested in GAME_EXECUTE):
    // actor Execute, actor/scene Draw, 3D particle calc, real-shadow ground polygon collection
    // (inside Draw), cutscene update (inside Execute). SHADOW_CALLS adds 1000 per collection.
    TWV_PROFILE_TICK_EXECUTE = 12, TWV_PROFILE_TICK_DRAW = 13, TWV_PROFILE_TICK_PARTICLE3D = 14,
    TWV_PROFILE_TICK_SHADOW_COLLECT = 15, TWV_PROFILE_TICK_DEMO = 16,
    TWV_PROFILE_TICK_SHADOW_CALLS = 17,
    // Diagnostic runs only (full receipts): actor background correction (dBgS_Acch::CrrPos, which
    // makes its own ground/wall queries), every ground and line query (many inside CrrPos), hit
    // collision (dCcS::Move); BG_QUERIES adds 1 per ground or line query.
    TWV_PROFILE_TICK_BG_ACCH = 18, TWV_PROFILE_TICK_BG_GROUND = 19, TWV_PROFILE_TICK_BG_LINE = 20,
    TWV_PROFILE_TICK_CC_MOVE = 21, TWV_PROFILE_TICK_BG_QUERIES = 22,
    // Game thread blocked on the GX worker (FIFO drain, or the --vita-frame-overlap settle).
    TWV_PROFILE_GX_WAIT = 23,
    // The game's frame limiter sleeping inside the painter (JFWDisplay::beginRender -> waitForTick,
    // nested in PAINTER): pacing, not painter work.
    TWV_PROFILE_PAINTER_SLEEP = 24,
    // The main loop outside the ticks and the painter: sleeps outside the painter (the loop's frame
    // limiter and the game clock's wait for a tick due soon), aurora_end_frame (publish, draw-done
    // wait, scene probe), aurora_begin_frame, and every frame-overlap settle called from the loop or
    // from the game's GXDrawDone (worker wait included; inside the tick's draw phase for the latter).
    TWV_PROFILE_LOOP_SLEEP = 25, TWV_PROFILE_END_FRAME = 26, TWV_PROFILE_BEGIN_FRAME = 27,
    TWV_PROFILE_SETTLE = 28,
    // Between the main loop's marks (patches/dusklight/0054, profile_hooks.cpp twv_vita_loop_mark):
    // the loop head (frame begin to the tick count: VI wait, render size, UI update, game clock),
    // per tick the input reads (pad, mouse, gyro, combos) and the tail (camera commands, audio,
    // commit), the presentation set-up, its draw pass and its end, and the loop tail after the frame
    // end (the limiter's sleep is LOOP_SLEEP, inside it).
    TWV_PROFILE_LOOP_HEAD = 29, TWV_PROFILE_TICK_INPUT = 30, TWV_PROFILE_TICK_TAIL = 31,
    TWV_PROFILE_PRESENT_PREP = 32, TWV_PROFILE_PRESENT_PASS = 33, TWV_PROFILE_PRESENT_END = 34,
    TWV_PROFILE_LOOP_TAIL = 35,
    // The tick's input step (TICK_INPUT) split into its parts (patches/dusklight/0055,
    // profile_hooks.cpp twv_vita_input_mark): tick set-up, touch-control sync, PADRead, action
    // bindings, pad state update, pad conversion, mouse and gyro, combos.
    TWV_PROFILE_INPUT_SETUP = 36, TWV_PROFILE_INPUT_TOUCH = 37, TWV_PROFILE_INPUT_PAD_READ = 38,
    TWV_PROFILE_INPUT_BINDS = 39, TWV_PROFILE_INPUT_PAD_UPDATE = 40, TWV_PROFILE_INPUT_CONVERT = 41,
    TWV_PROFILE_INPUT_SENSORS = 42, TWV_PROFILE_INPUT_COMBOS = 43,
    // SETTLE split into its parts (console, 13 Nov, one step per picture: 2 to 3 ms of settle per picture
    // beside the worker wait): the FIFO settle (worker wait, the next frame's bytes moved to the
    // front), the backend's frame end (scene end and flip, then the caches' frame ends and the
    // receipts), and the deferred frame begin (scene begin and clear).
    TWV_PROFILE_SETTLE_FIFO = 44, TWV_PROFILE_SETTLE_SCENE_END = 45, TWV_PROFILE_SETTLE_FRAME_END = 46,
    TWV_PROFILE_SETTLE_BEGIN = 47, TWV_PROFILE_COUNT = 48;
uint64_t twv_vgl_time_us(void);
void twv_vgl_profile_add(uint32_t category, uint64_t microseconds);
uint32_t twv_vgl_program(const char* vertex, const char* fragment);
void twv_vgl_program_delete(uint32_t program);
void twv_vgl_draw(const TwvVitaDrawState* state, const void* vertices,
                  uint32_t vertex_count, const uint16_t* indices, uint32_t index_count);
uint32_t twv_vgl_texture(uint32_t width, uint32_t height, uint32_t levels);
void twv_vgl_texture_write(uint32_t texture, uint32_t level, uint32_t width, uint32_t height, const void* rgba);
// An 8-bit picture and the 256 RGBA colours of its values as one texture, the GPU looking the colours up: in
// place of `texture`'s picture, or as a new texture when that is 0. Returns it, or 0 when the backend cannot or
// has no room, and `texture` keeps what it had.
uint32_t twv_vgl_texture_indexed(uint32_t texture, uint32_t width, uint32_t height, const uint8_t* indices, const void* colours);
void twv_vgl_texture_delete(uint32_t texture);
// The picture drawn so far in this frame, at half size, as a new texture (its size in width and height);
// 0 when the backend cannot. What is drawn next goes over the same colours, against an empty depth
// buffer. Waits for the GPU: once per menu or area change, never in every frame.
uint32_t twv_vgl_screen_copy(uint32_t* width, uint32_t* height);
// Sets object parameters; does not promise to leave that object bound. Draws
// explicitly bind every sampled texture unit after all parameter updates.
void twv_vgl_texture_sampler(uint32_t texture, int min_filter, int mag_filter, int wrap_s, int wrap_t);
// Current-draw request for logical GX unit0..7, independently of texture IDs.
// Requires initialized persistent sampler objects. Returns0 on invalid unit,
// initialization or GL error; caller must stop before required draw submission.
// Draw consumes requests even when rejected; absent units use legacy sampler0.
int twv_vgl_texture_sampler_unit(uint32_t unit,int min_filter,int mag_filter,int wrap_s,int wrap_t);
void twv_vgl_clear(float r, float g, float b, float a, float depth, unsigned mask,
                   int x, int y, int width, int height);
// G2: backend features chosen at start-up (gpu_dispatch.cpp). Only the GXM backend offers
// them; with vitaGL every bit reads 0 and the front end keeps its G1 behaviour.
constexpr uint32_t TwvGpuFeaturePrimitives=1u;     // TwvVitaDrawState.primitive may be non-zero
constexpr uint32_t TwvGpuFeatureCompact=2u;        // packed integer attributes (positions, normals, UVs)
constexpr uint32_t TwvGpuFeatureCompactColors=4u;  // RGBA8 colours as U8N
constexpr uint32_t TwvGpuFeatureResident=8u;      // certified geometry and static-list indices in GPU memory
constexpr uint32_t TwvGpuFeatureTiming=16u;       // diagnostic: GPU and present timing receipts
constexpr uint32_t TwvGpuFeatureSplit=32u;        // diagnostic: frames split into twv_gpu_split_scenes() scenes
constexpr uint32_t TwvGpuFeatureScale75=64u,TwvGpuFeatureScale67=128u,TwvGpuFeatureScale50=256u; // diagnostic render size
constexpr uint32_t TwvGpuFeatureUniformReuse=512u; // reuse unchanged default-uniform reservations (G3 first step)
constexpr uint32_t TwvGpuFeaturePipelineMemo=1024u; // front end: memo of the last pipeline looked up and checked
constexpr uint32_t TwvGpuFeatureUniformSplit=2048u; // G3: lighting uniforms in vertex uniform buffer 1, uploaded on change
constexpr uint32_t TwvGpuFeatureUniformSplitVerify=4096u; // with it: every reuse rebuilt and compared
constexpr uint32_t TwvGpuFeatureFragmentSplit=8192u; // G3 step 2: TEV registers, konst and fog in fragment uniform buffer 1
constexpr uint32_t TwvGpuFeatureFragmentSplitVerify=16384u; // with it: every reuse rebuilt and compared
constexpr uint32_t TwvGpuFeatureUniformDirect=32768u; // default uniforms written straight into the reserved buffers
constexpr uint32_t TwvGpuFeatureUniformDirectVerify=65536u; // with it: written as before, every direct write compared
constexpr uint32_t TwvGpuFeatureDrawSplit=131072u; // diagnostic: each draw's backend time split into its steps
constexpr uint32_t TwvGpuFeatureSubmitThread=262144u; // draws are handed to a third thread that makes the backend's draw calls
constexpr uint32_t TwvGpuFeatureSubmitVerify=524288u; // with it: each draw is waited for before the worker continues (no overlap)
constexpr uint32_t TwvGpuFeatureDrawMerge=1048576u; // neighbouring quad/list draws with the same state and adjoining vertices become one draw
constexpr uint32_t TwvGpuFeatureDrawMergeVerify=2097152u; // with it: decided and counted, every draw still sent on its own
constexpr uint32_t TwvGpuFeatureSharedScales=4194304u; // attribute scales in a uniform, not in the vertex shader's text
constexpr uint32_t TwvGpuFeatureScreenCopy=8388608u; // the screen copies the game keeps behind a menu or an area change are made
constexpr uint32_t TwvGpuFeatureLightLoop=16777216u; // the vertex shader's lights in a loop: one text for any number of them
constexpr uint32_t TwvGpuFeatureTexgenAll=33554432u; // texture coordinates on the GPU for every material, past 128 uniform vectors too
constexpr uint32_t TwvGpuFeatureMapPalette=67108864u; // map pictures through twv_vgl_texture_indexed
constexpr uint32_t TwvGpuFeatureLeafInstances=134217728u; // grass and flowers as instances of one leaf (TwvVitaDrawState.instances)
uint32_t twv_gpu_features(void);
uint32_t twv_gpu_split_scenes(void);              // 0 without the split
int twv_gpu_leaf_instances(void);                 // TwvGpuFeatureLeafInstances, until the renderer could not draw some
void twv_gpu_leaf_instances_refuse(void);
// GPU memory for cached geometry that the backend retires only after the GPU is done with it
// (vitaGL: its resident arena; GXM: a CDRAM arena retired by frame fence).
int twv_gpu_resident_available(void);
void* twv_gpu_resident_alloc(size_t bytes);
void twv_gpu_resident_release(void* ptr);
}
// Memory receipts (textures.cpp, texture_memory): the GXM texture pool, from gfx_gxm/gxm_backend.cpp
// (declared weak where it is used: absent without the GXM backend, 0 when GXM is not drawing).
struct TwvGxmTexturePool {
    uint32_t size, used, largest, fragments, live, retired;
    uint64_t allocFailures, missingBinds;
    uint32_t residentUsed, residentLargest;
};
extern "C" {
int twv_gxm_texture_pool(TwvGxmTexturePool* out);
uint32_t twv_gxm_texture_bytes(uint32_t texture); // pool bytes the texture holds, 0 when none
// backend.cpp, after twv_vgl_program returned 0: 1 when the GXM backend may compile that program
// later (its compiler failed and is reloaded), 0 otherwise and whenever GXM is not drawing.
int twv_gxm_program_retryable(void);
// backend.cpp, --vita-shader-wait. After twv_vgl_program returned 0: a ticket when the program's shaders are
// being compiled while the game plays on, 0 when it failed. twv_gxm_program_ready: 1 once it can be asked for again.
uint32_t twv_gxm_program_ticket(void);
int twv_gxm_program_ready(uint32_t ticket);
// backend.cpp: a draw's own program is not there. stood_in: drawn with another one (program_retry.hpp), or left out.
void twv_gxm_program_missing(int stood_in);
uint32_t twv_vgl_area_changes(void); // area changes so far (textures.cpp)
uint32_t twv_vgl_area_open(void); // the last of them whose place is there
// The C heap in use and the kernel's free user RAM and CDRAM, in bytes (gpu_common.cpp); 0 when unknown.
void twv_vgl_memory_now(uint64_t* heap_used, uint64_t* user_free, uint64_t* cdram_free);
}
