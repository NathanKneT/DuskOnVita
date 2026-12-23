// Vita process entry. Validates port options and records clock policy before
// handing control to Dusklight's unmodified PC entry point
// (src/m_Do/m_Do_main.cpp game_main) with the disc image the start-up search found
// (disc/disc_report.h), the console's language and its confirm button (runtime/player_settings.hpp).
#include "runtime/telemetry.hpp"
#include "runtime/renderer_options.hpp"
#include "runtime/gpu_options.hpp"
#include "runtime/clock_policy.hpp"
#include "runtime/run_control.hpp"
#if TWV_PGO_COUNTS
#include "runtime/profile_counts.hpp"
#endif
#include "runtime/run_sequence.hpp"
#include "runtime/fast_shadow_collect.hpp"
#include "runtime/startup_check.hpp"
#include "runtime/vita_settings.hpp"
#include "ui/startup_screen.hpp"
#include "runtime/fast_actors.hpp"
#include "runtime/visual_skips.hpp"
#include "audio/audio_out.hpp"
#include "runtime/fast_painter.hpp"
#include "runtime/player_settings.hpp"
#include "disc/disc_file.hpp"
#include "disc/disc_report.h"

#include <psp2/io/dirent.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/power.h>

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <strings.h>
#include <sys/stat.h>

#ifndef TWV_BUILD_NAME // this executable's name in the package, "NAME.bin" (cmake/VitaApp.cmake)
#define TWV_BUILD_NAME "eboot"
#endif

int game_main(int argc, char* argv[]); // Dusklight, built with int-sized enums; plain types only
// Plain integer C ABI across SDK short-enum / game int-enum domains.
extern "C" int twv_vita_stream_decode_select(int enabled) __attribute__((weak));
extern "C" int twv_vita_neon_compare_select(int enabled) __attribute__((weak));
extern "C" int twv_vita_shadow_image_skip_select(int enabled) __attribute__((weak));
extern "C" int twv_vita_vertex_cull_select(int enabled) __attribute__((weak));
extern "C" int twv_vita_sparse_spans_select(int enabled) __attribute__((weak));
extern "C" int twv_vita_small_packets_select(int enabled) __attribute__((weak));
extern "C" int twv_vita_uncached_staging_select(int enabled) __attribute__((weak));
extern "C" int twv_vita_gx_fast_select(int enabled) noexcept __attribute__((weak));
extern "C" int twv_vita_lazy_vertex_plan_select(int enabled) __attribute__((weak));
extern "C" int twv_vita_static_geometry_select(int mode) __attribute__((weak));
// T2 (patches/aurora/0007): FIFO processing on its own worker; the game thread then keeps core 0.
extern "C" int twv_vita_gx_thread_select(int enabled) __attribute__((weak));
extern "C" int twv_vita_shader_capture_select(int enabled) __attribute__((weak));
extern "C" int twv_vita_neon_decode_select(int mode) __attribute__((weak));
extern "C" int twv_vita_pipeline_fast_select(int mode) __attribute__((weak));
extern "C" int twv_gxm_texture_pool_select(unsigned mib) __attribute__((weak));
extern "C" int twv_gxm_shader_compiler_reload_select(unsigned every, int fail) __attribute__((weak));
extern "C" int twv_gxm_shader_compiler_heap_select(unsigned mib) __attribute__((weak));
extern "C" int twv_gxm_shader_wait_select(int mode) __attribute__((weak));
extern "C" int twv_gxm_shader_compiler_memory_select(int memory) __attribute__((weak));
extern "C" int twv_gxm_shader_cache_select(int on) __attribute__((weak));
// --vita-os-forget (patches/dusklight/0079, src/dusk/stubs.cpp): 0 on, 1 count, 2 off; 1 when taken.
extern "C" int OSSetSyncForgetMode(int mode) __attribute__((weak));
// Strong on purpose: it pulls runtime/gx_thread.o (and the worker's core hook) into the link.
extern "C" int twv_vita_gx_thread_pin_main(void);
// --vita-cpu-counters (runtime/cpu_counters.hpp); absent in null-graphics and host builds.
extern "C" int twv_vita_cpu_counters_start(void) __attribute__((weak));
// G0/G1 (gfx_vgl/gpu_dispatch.cpp): backend, draw digest and frame capture. Absent in null-graphics builds.
extern "C" int twv_vita_gpu_select(int backend, int digest, uint32_t digest_first, uint32_t digest_last,
                                   uint32_t capture_first, uint32_t capture_last, uint32_t capture_step,
                                   int capture_match, uint32_t features, uint32_t split_scenes) __attribute__((weak));
#if TWV_VITA_BENCHMARK
extern "C" int twv_vita_benchmark_enable(const char*);
#endif
// Test-only scripted pad input (runtime/input_script.cpp); absent in benchmark builds.
extern "C" int twv_vita_input_script_load(const char* path) __attribute__((weak));
// patches/dusklight/0015: fixed 30 Hz game ticks, at most N per loop (game clock, plain C entry).
extern "C" void dusk_vita_fixed_ticks(int max_ticks_per_loop) __attribute__((weak));
// patches/dusklight/0110: the main loop waits for the next tick's time, not 1/30 s after its last wait.
extern "C" void dusk_vita_tick_pacing(int on) __attribute__((weak));
// --vita-frame-overlap (aurora/frame_overlap.hpp): needs the GX worker; absent in null-graphics builds.
extern "C" int twv_vita_frame_overlap_select(int enabled) __attribute__((weak));
// --vita-import-saves (aurora/save_safety.cpp): strong, so the card's save-safety hooks are linked.
extern "C" int twv_vita_save_import_select(int mode);
// runtime/system_params.cpp: the console's language and Enter button (SCE_SYSTEM_PARAM_*), -1 unread.
extern "C" int twv_vita_system_params(int* language, int* enterButton, int* initResult);
// The settings page (ui/settings_screen.cpp): the port settings in force; absent without graphics.
namespace twv::vita {
void settingsConfigure(const VitaSettings& inForce, const VitaSettings& stored, const char* discId) __attribute__((weak));
const char* settingsOpenHint() __attribute__((weak));
}

// Explicit CPU allocation budget; renderer allocations stay outside newlib.
// MEM1/ARAM reserves are bounded independently in the Aurora adapter.
extern "C" {
unsigned int _newlib_heap_size_user = 160 * 1024 * 1024;
}

namespace {
// SDK output-buffer ABI (from a data abort on a Vita 1000): arm-vita-eabi uses short enums,
// so out-parameters are structs of the pinned size or word-sized buffers only.
static_assert(sizeof(SceKernelFreeMemorySizeInfo) == 0x10, "sceKernelGetFreeMemorySize output");

// The play profile: g2c's GXM line, applied when the command
// line chooses no renderer option and no GPU backend or feature. Diagnostics (digest, captures,
// GPU timing, shader capture) do not count as a choice. --vita-profile=off keeps every path off.
constexpr const char* PlayProfile[] = {
    "--vita-opt-bundle=on", "--vita-memory-pools=ram64", "--vita-gx-decode=on", "--vita-lazy-vertex-plan=on",
    "--vita-stream-decode=on", "--vita-small-packets=on", "--vita-uncached-staging=on",
    "--vita-static-geometry=on", "--vita-gx-thread=on", "--vita-shadow-image-skip=on", "--vita-pipeline-fast=on",
    "--vita-gpu=gxm", "--vita-gxm-resident=on", "--vita-gxm-compact=colors", "--vita-gxm-primitives=on"};
// Real-shadow ground polygons (patches/dusklight/0018) with the play profile when the command line
// does not choose: on, after Vita3K verify runs (title veil shot, Ordon, the opening) found every
// fast list identical to the original. It takes the veil shot's tick from 7.4 to 2.4 ms in Vita3K.
constexpr int FastShadowCollectPlay = twv::vita::FastShadowCollectOn;
// Frame overlap (aurora/frame_overlap.hpp) with the play profile when the command line does not
// choose: on. Console g6, Ordon at 75 %: 20.5 FPS off, 25.9 FPS on, both at 30 game ticks/s; the
// main thread's wait for the GX worker went from 16.2 to 6.7 ms per frame. A Vita3K verify run found
// no vertex array or static display list changed by the overlapped tick (632,213 and 789,040 checks).
constexpr int FrameOverlapPlay = 1;
// Exact actor execute fast paths (runtime/fast_actors.hpp) with the play profile when the command
// line does not choose, per switch. Vita3K verify runs of the six bench-v2 places (idle and walk,
// build 20fe19e) found no difference: search 933,888 searches, bg-list 1,974,272 terrain queries,
// flow-bind 8,190+ bindings (no mismatch receipt anywhere). obstacle saw no difference either, but
// only a few thousand uses (twilight Castle Town's passers are hidden, and checkObstacle returns
// before searching for hidden ones), so it stays off until a light-world Castle Town verify run.
constexpr int FastActorPlay[twv::vita::FastActorSwitchCount] = {
    twv::vita::FastActorOff, // obstacle
    twv::vita::FastActorOn,  // search
    twv::vita::FastActorOn,  // bg-list
    twv::vita::FastActorOn,  // flow-bind
    twv::vita::FastActorOn,  // mtx (aurora 0022, dusklight 0037): console m1 verify 10.6 M products, 0 differences; the
                             // same operations in other registers since (runtime/fast_mtx.h)
    // Round 2 and the envelope products, on since the console session of 10 Nov
    // (docs/benchmarks.csv): execute per tick 16.9 -> 14.7 ms in Ordon centre, 11.4 -> 9.5 ms in Kakariko, with
    // the four on together. Vita3K verify in the six places: no difference in any of them.
    twv::vita::FastActorOn,  // search-index (dusklight 0039)
    twv::vita::FastActorOn,  // hair (dusklight 0041)
    twv::vita::FastActorOn,  // rnd (dusklight 0040)
    twv::vita::FastActorOn,  // envelopes (dusklight 0053)
    // The pad read's kept values (aurora 0024), on since the console session of 10 Nov: verify with
    // hands on the buttons compared 2,292 reads, no difference; the tick's input step went from
    // 1.5 ms per tick to about 1.05 ms per frame.
    twv::vita::FastActorOn,  // pad
    // The pad values kept from SDL's events (aurora 0024): on since 13 Nov. Verified on the console
    // on 12 Nov and on in every console run since, the hand-played ones included.
    twv::vita::FastActorOn,  // pad-events
    // The material diff's display list writes (dusklight 0081): on since the console session of
    // 15 Dec. The diff went from 2.7 to 1.5 ms per tick in Ordon centre and from 2.3 to 1.3 in
    // Kakariko; Ordon 14.0 -> 14.6 FPS standing and 16.0 -> 17.2 walking, Kakariko 17.8 -> 19.1 and
    // 19.2 -> 20.5. Verify compared 430,220 lists in the two places, no difference.
    twv::vita::FastActorOn,  // gd-write
    // The next thirteen and the six of FastPainterPlay that came with them (fastPainterIsNew): on since 23 Dec.
    // Console, all nineteen with the options below, seven places standing and walking, each reference run twice
    // (0.8 FPS apart at most): Ordon 16.9 -> 26.8 FPS, Kakariko 20.7 -> 27.3, Faron's enemies 11.6 -> 26.4, the
    // Temple of Time 8.5 -> 28.4, the Palace of Twilight 12.3 -> 17.0; faster in every one. Verify, twelve rooms:
    // no difference.
    twv::vita::FastActorOn,  // gd-blocks (dusklight 0083)
    twv::vita::FastActorOn,  // hidden-diff
    twv::vita::FastActorOn,  // leaves-update
    twv::vita::FastActorOn,  // anim-keys
    twv::vita::FastActorOn,  // hidden-shadow
    twv::vita::FastActorOn,  // bg-boxes
    twv::vita::FastActorOn,  // bg-prisms
    twv::vita::FastActorOn,  // hidden-weights
    twv::vita::FastActorOn,  // hidden-lines
    twv::vita::FastActorOn,  // joints
    twv::vita::FastActorOn,  // crowd
    twv::vita::FastActorOn,  // sound-mix
    twv::vita::FastActorOn,  // unpack
};
static_assert(FastActorPlay[twv::vita::FastActorSwitchCount - 1] == twv::vita::FastActorOn, "a switch is missing above");
// GXM additions the play profile turns on, each unless the command line chooses it. Console, 10 Nov:
// the pipeline memo (with gen-mode and pipeline-info the worker's pipeline step fell from 10.7 to
// 5.1 ms in Ordon centre, 13.6 to 3.7 in Hyrule Field) and direct default-uniform writes (backend
// step 24.0 -> 23.1 ms; every program passed the layout check on the console's GXM).
// Console, 23 Dec: draw-merge, texgen and shared-scales came with the switches above, the GPU's time the same
// within 0.3 ms standing; screen-copy made 17 pictures without a failure, 40 ms once at each opening. light-loop
// stays off: 27 shaders fewer out of 239, for 0.5 to 1.1 ms more of the GPU in every frame.
struct PlayGxmOption {
    bool twv::vita::GpuOptions::*typed;
    const char* token;
};
constexpr PlayGxmOption PlayGxmOptions[] = {
    {&twv::vita::GpuOptions::pipelineMemoSelected, "--vita-gxm-pipeline-memo=on"},
    {&twv::vita::GpuOptions::uniformDirectSelected, "--vita-gxm-uniform-direct=on"},
    {&twv::vita::GpuOptions::drawMergeSelected, "--vita-gxm-draw-merge=on"},
    {&twv::vita::GpuOptions::texgenSelected, "--vita-gxm-texgen=all"},
    {&twv::vita::GpuOptions::sharedScalesSelected, "--vita-gxm-shared-scales=on"},
    {&twv::vita::GpuOptions::screenCopySelected, "--vita-gxm-screen-copy=on"},
    // On in the 0.9.5 candidate; its console check decides.
    {&twv::vita::GpuOptions::mapPaletteSelected, "--vita-gxm-map-palette=on"},
    {&twv::vita::GpuOptions::leafInstancesSelected, "--vita-gxm-leaf-instances=on"},
};
// The same for the disc image's reads, the compiled shaders' file and the shader compiler's memory. Console,
// 23 Dec: the area changes of the seven places took 14.4 s in all instead of 23.0; no compiled shader is read from a
// file of its own any more (4 to 9 ms each before, 34 ms once at the start now); a compile is 21 to 24 % shorter,
// with the same program for each of the 191 shaders compiled both ways.
constexpr int DiscReadsPlay = 1;      // --vita-disc-reads=direct
constexpr int ShaderCachePlay = 2;    // --vita-shader-cache=pack
constexpr int CompilerMemoryPlay = 1; // --vita-shader-compiler-heap=pool
constexpr int TickPacingPlay = 1;     // --vita-tick-pacing=on: in the 0.9.5 candidate; its console check decides

// "<prefix><a>" -> choice 0, "<prefix><b>" -> choice 1 (returns 1); another value or a second
// time -> -1; any other token -> 0.
int wordOption(const char* token, const char* prefix, const char* a, const char* b, int& choice) {
    const std::size_t n = std::strlen(prefix);
    if (std::strncmp(token, prefix, n) != 0) return 0;
    if (choice >= 0) return -1;
    if (std::strcmp(token + n, a) == 0) choice = 0;
    else if (std::strcmp(token + n, b) == 0) choice = 1;
    else return -1;
    return 1;
}

// Start-up errors (runtime/startup_check.hpp): receipts, then a screen that waits for a button.
twv::vita::MessageText startupText;
const char* argsSource = nullptr; // "args.txt", "sequence.txt", or null: built-in options
const char* argsToken = nullptr;  // the option being read, when one is
const char* argsProblem = "start-up options rejected";
bool argsNext = false; // a chained sequence: its next run starts by itself after the screen
void argsError(const char* text) {
    twv::vita::telemetryText("args_error", text);
    argsProblem = text;
}
[[noreturn]] void argsExit() {
    twv::vita::arguments_message(startupText, argsSource, argsProblem, argsToken);
    twv::vita::startupErrorExit(startupText, 2, argsNext);
}

// The image the disc search chose: its disc header, then FST and file extents, read through its
// container (gcm_nod.cpp reads the same bytes). An image whose files end past the disc's last byte
// (a copy or dump that stopped early) gets its own screen.
twv::vita::DiscCheck checkDiscFiles(const TwvDiscReport& report) {
    using namespace twv::vita;
    static uint8_t head[DiscHeaderBytes];
    const long long n = twv_disc_read(report.path, 0, head, sizeof head);
    DiscCheck d = check_disc_header(head, n > 0 ? std::size_t(n) : 0, report.disc_bytes);
    if (d.problem == DiscProblem::None) {
        std::unique_ptr<uint8_t[]> fst(new (std::nothrow) uint8_t[d.fstSize]);
        if (fst && twv_disc_read(report.path, d.fstOffset, fst.get(), d.fstSize) == (long long)d.fstSize)
            check_disc_files(d, fst.get(), d.fstSize);
        else d.problem = DiscProblem::Unreadable;
    }
    return d;
}

// Disc-like files next to the missing game.iso ("Zelda.iso, tp.rvz"), for the message.
bool similarDiscFiles(char* out, std::size_t size) {
    out[0] = 0;
    const SceUID dir = sceIoDopen(twv::vita::DataRoot);
    if (dir < 0) return false;
    static const char* const extensions[] = {".iso", ".gcm", ".ciso", ".rvz", ".wbfs", ".gcz", ".wia", ".nkit", ".tgc"};
    SceIoDirent entry{};
    unsigned found = 0;
    while (found < 2 && sceIoDread(dir, &entry) > 0) {
        const char* name = entry.d_name;
        const std::size_t length = std::strlen(name);
        // A disc extension at the end ("Zelda.iso", "tp.rvz"), or a name starting "game.iso" with more
        // after it (a hidden Windows extension: "game.iso.iso", "game.iso.txt").
        bool disc = strncasecmp(name, "game.iso", 8) == 0 && length > 8;
        for (const char* ext : extensions) {
            const std::size_t e = std::strlen(ext);
            disc = disc || (length > e && strcasecmp(name + length - e, ext) == 0);
        }
        if (!disc || std::strcmp(name, "game.iso") == 0) continue;
        const std::size_t used = std::strlen(out);
        const int written = std::snprintf(out + used, size - used, "%s%s", found ? ", " : "", name);
        ++found;
        if (written < 0 || std::size_t(written) >= size - used) break; // the hint is full: keep what fits
    }
    sceIoDclose(dir);
    return found != 0;
}

// config.json in the data folder (Dusklight's user settings), for the few keys read before the game
// starts: backend.isoPath, game.language and vita.confirmButton. Empty when absent or too large.
// A save that could not be put in its place is still under its temporary name; Dusklight reads it
// there (patches/dusklight/0101), and so does this.
const char* readConfigJson() {
    static char text[64 * 1024];
    text[0] = 0;
    FILE* file = nullptr;
    for (const char* name : {"config.json", ".config.json.tmp"}) {
        char path[160];
        std::snprintf(path, sizeof path, "%s/%s", twv::vita::DataRoot, name);
        if (!file) file = std::fopen(path, "rb");
    }
    if (file) {
        const auto n = std::fread(text, 1, sizeof text - 1, file);
        const bool tooLong = n == sizeof text - 1 && std::fgetc(file) != EOF;
        std::fclose(file);
        text[tooLong ? 0 : n] = 0;
        if (tooLong) twv::vita::telemetryText("config_json", "larger than 64 KiB; not read before the game");
    }
    return text;
}

// Inserts two game arguments before the user's own (index 5), so a later user --cvar still wins.
bool insertGameArgs(char** gameArgs, int& gameArgc, char* a, char* b) {
    if (gameArgc + 2 > 31) return false;
    for (int i = gameArgc - 1; i >= 5; --i) gameArgs[i + 2] = gameArgs[i];
    gameArgs[5] = a;
    gameArgs[6] = b;
    gameArgc += 2;
    return true;
}

void logFreeMemory(const char* phase) {
    SceKernelFreeMemorySizeInfo info{};
    info.size = sizeof info;
    if (sceKernelGetFreeMemorySize(&info) < 0) return;
    twv::vita::telemetryText("memory_phase", phase);
    twv::vita::telemetryEvent("free_user_kib", (long long)(info.size_user / 1024));
    twv::vita::telemetryEvent("free_cdram_kib", (long long)(info.size_cdram / 1024));
    twv::vita::telemetryEvent("free_phycont_kib", (long long)(info.size_phycont / 1024));
}

void selectClocks(const twv::vita::ClockOptions& options) {
    using namespace twv::vita;
    const ClockNative native{
        scePowerGetArmClockFrequency, scePowerGetBusClockFrequency,
        scePowerGetGpuClockFrequency, scePowerGetGpuXbarClockFrequency,
        scePowerSetArmClockFrequency, scePowerSetBusClockFrequency,
        scePowerSetGpuClockFrequency, scePowerSetGpuXbarClockFrequency,
    };
    const auto receipt = applyClockPolicy(options.mode, native);
    telemetryText("clock_mode", clockModeName(options.mode));
    telemetryEvent("clock_mode_explicit", options.selected);
    telemetryEvent("clock_setter_attempts", receipt.settersAttempted ? 4 : 0);
    const char* names[]{"arm", "bus", "gpu", "gpu_xbar"};
    const int initial[]{receipt.initial.arm, receipt.initial.bus, receipt.initial.gpu, receipt.initial.gpuXbar};
    const int observed[]{receipt.observed.arm, receipt.observed.bus, receipt.observed.gpu, receipt.observed.gpuXbar};
    const int requested[]{Legacy444Requests.arm, Legacy444Requests.bus, Legacy444Requests.gpu, Legacy444Requests.gpuXbar};
    const int results[]{receipt.setterResults.arm, receipt.setterResults.bus, receipt.setterResults.gpu, receipt.setterResults.gpuXbar};
    for (unsigned i = 0; i < 4; ++i) {
        char event[64];
        std::snprintf(event, sizeof event, "clock_initial_%s_mhz_result", names[i]);
        telemetryEvent(event, initial[i]);
        if (receipt.settersAttempted) {
            std::snprintf(event, sizeof event, "clock_set_%s_requested_mhz", names[i]);
            telemetryEvent(event, requested[i]);
            std::snprintf(event, sizeof event, "clock_set_%s_result", names[i]);
            telemetryEvent(event, results[i]);
        }
        std::snprintf(event, sizeof event, "clock_observed_%s_mhz_result", names[i]);
        telemetryEvent(event, observed[i]);
    }
    // Retain existing boot fields as aliases of the signed observed readings.
    telemetryEvent("arm_mhz", receipt.observed.arm);
    telemetryEvent("gpu_mhz", receipt.observed.gpu);
}
}

int main(int, char**) {
    argsSource = argsToken = nullptr;
    twv::vita::telemetryInit();
    twv::vita::installFaultReceipts();
    logFreeMemory("boot");

    // User data (config, saves) lives in the Vita data folder via Borealis' standard
    // --user-dir option; Dusklight's cache and logs stay in SDL's preference path
    // (ux0:data/TwilitRealm/Dusklight on the Vita), as upstream chooses it.
    static char arg0[] = "twilight-vita";
    static char arg1[] = "--user-dir";
    static char arg2[128];
    static char arg3[] = "--dvd";
    static char arg4[TWV_DISC_PATH_BYTES];
    std::snprintf(arg2, sizeof arg2, "%s", twv::vita::DataRoot);
    twv::vita::telemetryText("user_dir", arg2);

    // The disc image before anything else (disc/disc_report.h): config.json's backend.isoPath,
    // game.iso, then any image in our folder or ux0:data/dusklight/, read in place; then the chosen image's
    // files, through its container. Dusklight's own checks would end in its prelaunch menu, which the
    // Vita build does not have (a black screen): each problem gets a screen that says what to do.
    // The disc header decides the region (save folder) and the languages on offer.
    const char* configJson = readConfigJson();
    static char configuredDisc[TWV_DISC_PATH_BYTES];
    if (!twv::vita::json_string(twv::vita::json_top_level_value(configJson, "backend.isoPath"), configuredDisc,
                                sizeof configuredDisc))
        configuredDisc[0] = 0;
    static TwvDiscReport disc;
    twv_disc_find(configuredDisc, &disc);
    twv::vita::telemetryText("disc_search", disc.searched);
    twv::vita::telemetryText("disc_status", twv_disc_status_name(disc.status));
    twv::vita::telemetryText("disc_path", disc.path);
    if (disc.format[0]) twv::vita::telemetryText("disc_format", disc.format);
    if (disc.game_id[0]) twv::vita::telemetryText("disc_id", disc.game_id);
    if (disc.detail[0]) twv::vita::telemetryText("disc_detail", disc.detail);
    {
        using namespace twv::vita;
        DiscCheck check = disc_search_problem(disc);
        if (check.problem == DiscProblem::None) check = checkDiscFiles(disc);
        telemetryText("disc_check", DiscProblemNames[int(check.problem)]);
        if (check.needed) telemetryEvent("disc_needed_bytes", static_cast<long long>(check.needed));
        if (check.problem != DiscProblem::None) {
            if (check.problem == DiscProblem::Missing)
                telemetryText("no_disc", "Supply your own game.iso in ux0:data/twilight-vita/");
            static char similar[SimilarLimit + 1];
            const bool found = (check.problem == DiscProblem::Missing || check.problem == DiscProblem::NotAFile) &&
                               similarDiscFiles(similar, sizeof similar);
            if (found) telemetryText("disc_similar_files", similar);
            disc_message(startupText, check, disc.path, found ? similar : nullptr);
            startupErrorExit(startupText, 2);
        }
    }
    {
        char text[96];
        std::snprintf(text, sizeof text, "%c %s rev %d, saves in %s/", disc.region,
                      disc.region == 'P' ? "Europe" : disc.region == 'J' ? "Japan" : "USA", disc.revision,
                      twv_disc_card_folder(disc.region));
        twv::vita::telemetryText("disc_region", text);
        twv::vita::telemetryText("disc_languages", twv::vita::disc_languages_text(disc.region));
        twv::vita::telemetryEvent("disc_bytes", (long long)disc.disc_bytes);
        twv::vita::telemetryEvent("disc_file_bytes", (long long)disc.file_bytes);
        if (disc.block_bytes) twv::vita::telemetryEvent("disc_block_bytes", disc.block_bytes);
        twv::vita::telemetryEvent("disc_tested_on_vita", disc.region == 'P');
    }
    std::snprintf(arg4, sizeof arg4, "%s", disc.path);
    // Optional native test entry; no actor/camera placement or fabricated save.
    // Original game_main owns option validation and original stage/spawn loading.
    static char extra[512];
    char* gameArgs[32] = {arg0, arg1, arg2, arg3, arg4};
    int gameArgc = 5;
    twv::vita::RendererOptions rendererOptions;
    twv::vita::GpuOptions gpuOptions;
    twv::vita::ClockOptions clockOptions;
    twv::vita::ExitAfterOption exitAfter;
    // A test sequence (run_sequence.hpp) takes precedence over args.txt until
    // its last run has been launched.
    static char sequenceText[twv::vita::SequenceFileLimit + 1];
    bool haveArgs = false, fromSequence = false, sequenceNext = false;
    [[maybe_unused]] unsigned sequenceRun = 0; // from 1; 0 outside a sequence. The counting build names its file by it
    if (FILE* file = std::fopen(twv::vita::SequenceFile, "rb")) {
        argsSource = "sequence.txt";
        const auto n = std::fread(sequenceText, 1, sizeof sequenceText - 1, file);
        const bool tooLong = n == sizeof sequenceText - 1 && std::fgetc(file) != EOF;
        std::fclose(file);
        if (tooLong) {
            argsError("sequence.txt exceeds 4096 bytes");
            argsExit();
        }
        sequenceText[n] = 0;
        const std::uint32_t check = twv::vita::sequence_check(sequenceText);
        char state[twv::vita::SequenceStateSize] = {};
        if (FILE* stateFile = std::fopen(twv::vita::SequenceStateFile, "rb")) {
            state[std::fread(state, 1, sizeof state - 1, stateFile)] = 0;
            std::fclose(stateFile);
        }
        if (twv::vita::sequence_state_is_older(state, check)) {
            twv::vita::telemetryText("sequence_state_older", state);
            state[0] = 0;
        }
        const auto save = [check](unsigned next, const char* name) {
            char text[twv::vita::SequenceStateSize];
            twv::vita::format_sequence_state(text, next, name, check);
            FILE* stateFile = std::fopen(twv::vita::SequenceStateFile, "wb");
            if (!stateFile) return false;
            const bool written = std::fputs(text, stateFile) >= 0;
            return std::fclose(stateFile) == 0 && written;
        };
        const unsigned index = twv::vita::parse_sequence_state(state);
        twv::vita::SequenceRun run;
        if (twv::vita::select_sequence_run(sequenceText, index, run)) {
            if (std::strlen(run.args) >= sizeof extra) {
                argsNext = save(index + 1, "") && run.next();
                argsError("sequence run exceeds 511 bytes");
                argsExit();
            }
            std::snprintf(extra, sizeof extra, "%s", run.args);
            haveArgs = fromSequence = true;
            sequenceNext = run.next();
            char build[twv::vita::BuildNameSize];
            const int asked = twv::vita::take_build_name(extra, build);
            const bool another = asked > 0 && std::strcmp(build, TWV_BUILD_NAME) != 0;
            const bool started = another && twv::vita::sequence_build_started(state, build);
            if (another && !started && save(index, build)) {
                char path[32];
                std::snprintf(path, sizeof path, "app0:%s.bin", build);
                twv::vita::telemetryText("sequence_build", path);
                twv::vita::telemetryEvent("sequence_build_failed", twv::vita::runControlStart(path));
            }
            // Advance before starting, so a crash moves on at the next launch. Without the saved position
            // the next start would be this run again, and so on.
            const bool saved = save(index + 1, "");
            sequenceNext = argsNext = sequenceNext && saved;
            if (asked < 0 || another) {
                argsError(asked < 0 ? "--vita-build needs one build's name" :
                          started ? "the build this run asks for did not get to this run" :
                                    "the build this run asks for did not start");
                argsExit();
            }
            sequenceRun = index + 1;
            twv::vita::telemetryText("sequence_label", run.label);
            twv::vita::telemetryText("build_name", TWV_BUILD_NAME);
            twv::vita::telemetryEvent("sequence_index", index);
            twv::vita::telemetryEvent("sequence_count", run.count);
            twv::vita::telemetryEvent("sequence_state_saved", saved);
        } else {
            twv::vita::telemetryEvent("sequence_complete", run.count);
            argsSource = nullptr;
        }
    }
#if TWV_PGO_COUNTS
    twv::vita::profileCountsBegin(sequenceRun);
#endif
    if (!haveArgs) {
        if (FILE* file = std::fopen("ux0:data/twilight-vita/args.txt", "rb")) {
            argsSource = "args.txt";
            const auto n = std::fread(extra, 1, sizeof extra - 1, file);
            const bool tooLong = n == sizeof extra - 1 && std::fgetc(file) != EOF;
            std::fclose(file);
            if (tooLong) {
                argsError("args.txt exceeds 511 bytes");
                argsExit();
            }
            extra[n] = 0;
            haveArgs = true;
        }
    }
    // Port-owned option: 1 consumed, 0 not ours (a game argument), -1 rejected (the receipt is
    // written; the caller exits). Typed options and the play profile go through the same path.
    const auto portOption = [&](const char* token) -> int {
        if (std::strncmp(token, "--vita-build", sizeof "--vita-build" - 1) == 0) {
            argsError("--vita-build=NAME belongs in sequence.txt"); // taken out of a run's line above
            return -1;
        }
        const int clockOption = clockOptions.consume(token);
        if (clockOption < 0) {
            argsError("clock mode invalid or selected more than once; use --vita-clocks=system|legacy444");
            return -1;
        }
        if (clockOption > 0) return 1;
        const int exitOption = exitAfter.consume(token);
        if (exitOption < 0) {
            argsError("--vita-exit-after needs 10..3600 seconds, once");
            return -1;
        }
        if (exitOption > 0) return 1;
        const int gpuOption = gpuOptions.consume(token);
        if (gpuOption < 0) {
            argsError("GPU option invalid or selected more than once; see runtime/gpu_options.hpp");
            return -1;
        }
        if (gpuOption > 0) {
            twv::vita::telemetryText("gpu_option", token);
            return 1;
        }
        const int rendererOption=rendererOptions.consume(token);
        const bool unavailable=(rendererOption==1 && (!twv_vita_stream_decode_select ||
                !twv_vita_stream_decode_select(rendererOptions.streamDecode))) ||
            (rendererOption==2 && (!twv_vita_neon_compare_select ||
                !twv_vita_neon_compare_select(rendererOptions.neonCompare))) ||
            (rendererOption==3 && (!twv_vita_shadow_image_skip_select ||
                !twv_vita_shadow_image_skip_select(rendererOptions.shadowImageSkip))) ||
            (rendererOption==4 && (!twv_vita_vertex_cull_select ||
                !twv_vita_vertex_cull_select(rendererOptions.vertexCull))) ||
            (rendererOption==5 && (!twv_vita_sparse_spans_select ||
                !twv_vita_sparse_spans_select(rendererOptions.sparseSpans))) ||
            (rendererOption==12 && (!twv_vita_small_packets_select ||
                !twv_vita_small_packets_select(rendererOptions.smallPackets))) ||
            (rendererOption==13 && (!twv_vita_uncached_staging_select ||
                !twv_vita_uncached_staging_select(rendererOptions.uncachedStaging))) ||
            (rendererOption==14 && (!twv_vita_gx_fast_select ||
                !twv_vita_gx_fast_select(rendererOptions.gxDecode))) ||
            (rendererOption==15 && (!twv_vita_lazy_vertex_plan_select ||
                !twv_vita_lazy_vertex_plan_select(rendererOptions.lazyVertexPlan))) ||
            (rendererOption==16 && (!twv_vita_static_geometry_select ||
                !twv_vita_static_geometry_select(rendererOptions.staticGeometry))) ||
            (rendererOption==17 && (!twv_vita_gx_thread_select ||
                !twv_vita_gx_thread_select(rendererOptions.gxThread))) ||
            (rendererOption==18 && (!twv_vita_shader_capture_select ||
                !twv_vita_shader_capture_select(rendererOptions.shaderCapture))) ||
            (rendererOption==19 && (!twv_vita_neon_decode_select ||
                !twv_vita_neon_decode_select(rendererOptions.neonDecode))) ||
            (rendererOption==20 && (!twv_vita_pipeline_fast_select ||
                !twv_vita_pipeline_fast_select(rendererOptions.pipelineFast)));
        if(rendererOption<0 || unavailable) {
            argsError("renderer option unavailable, invalid or selected more than once");
            return -1;
        }
        if(rendererOption==1) {
            twv::vita::telemetryText("vertex_stream_requested",rendererOptions.streamDecode?"on":"off");
            return 1;
        }
        if(rendererOption==2) {
            twv::vita::telemetryText("geometry_neon_requested",rendererOptions.neonCompare?"on":"off");
            return 1;
        }
        if(rendererOption==3) {
            twv::vita::telemetryText("shadow_image_skip_requested",rendererOptions.shadowImageSkip?"on":"off");
            return 1;
        }
        if(rendererOption==4) {
            twv::vita::telemetryText("vertex_cull_requested",rendererOptions.vertexCull?"on":"off");
            return 1;
        }
        if(rendererOption==5) {
            twv::vita::telemetryText("sparse_spans_requested",rendererOptions.sparseSpans?"on":"off");
            return 1;
        }
        if(rendererOption==12 || rendererOption==13) {
            twv::vita::telemetryText(rendererOption==12?"small_packets_requested":"uncached_staging_requested",
                (rendererOption==12?rendererOptions.smallPackets:rendererOptions.uncachedStaging)?"on":"off");
            return 1;
        }
        if(rendererOption==14) {
            twv::vita::telemetryText("gx_decode_requested",rendererOptions.gxDecode?"on":"off");
            return 1;
        }
        if(rendererOption==15) {
            twv::vita::telemetryText("lazy_vertex_plan_requested",rendererOptions.lazyVertexPlan?"on":"off");
            return 1;
        }
        if(rendererOption==19) {
            const char* names[]={"off","on","verify"};
            twv::vita::telemetryText("neon_decode_requested",names[rendererOptions.neonDecode]);
            return 1;
        }
        if(rendererOption==20) {
            const char* names[]={"off","on","verify"};
            twv::vita::telemetryText("pipeline_fast_requested",names[rendererOptions.pipelineFast]);
            return 1;
        }
        if(rendererOption==18) {
            twv::vita::telemetryText("shader_capture_requested",rendererOptions.shaderCapture?"on":"off");
            return 1;
        }
        if(rendererOption==17) {
            twv::vita::telemetryText("gx_thread_requested",rendererOptions.gxThread?"on":"off");
            return 1;
        }
        if(rendererOption==16) {
            const char* names[]={"off","on","verify"};
            twv::vita::telemetryText("static_geometry_requested",names[rendererOptions.staticGeometry]);
            return 1;
        }
        if(rendererOption>=6) {
            twv::vita::telemetryText("render_bundle_option",token);
            return 1;
        }
        return 0;
    };
    // Read here only:
    // --vita-profile=play|off: the play profile. Implicit (play) for no args.txt, or one that chooses
    //   no renderer option, GPU backend or feature and no --vita-ticks (clocks, exit timers, receipts,
    //   input scripts and diagnostics do not count); never for a sequence.txt run. Explicitly with
    //   diagnostics only.
    // --vita-ticks=fixed|frames|single: game ticks at a fixed 30 Hz, at most 2 per loop (patches/
    //   dusklight/0015), or one per presented frame as before. Default fixed with the play profile.
    //   single: fixed, at most one per loop, so a run slower than 30 FPS (the emulator) runs exactly
    //   one tick per frame and frames match between runs (A/B captures).
    // --vita-receipts=full|quiet|brief: default quiet with the implicit play profile (free play).
    //   brief: quiet, with a window of thread times every 90 frames instead of 300 (hand-played
    //   console runs).
    // --vita-frame-overlap=on|off|verify: the next game tick runs while the GX worker finishes the last
    //   frame (aurora/frame_overlap.hpp). Default on with the play profile (FrameOverlapPlay), off
    //   otherwise. Needs the GX worker (the play profile has it);
    //   not a renderer choice, so the implicit play profile stays. verify: frames end as with off, and
    //   game memory the frame read in place is checked for changes made by the next tick.
    // --vita-fast-shadow-collect=off|on|verify (runtime/fast_shadow_collect.hpp): not a renderer
    //   choice, so it leaves the play profile alone. Default: FastShadowCollectPlay with the profile.
    // --vita-import-saves=auto|off (aurora/save_safety.hpp, docs/ARCHITECTURE.md): default auto,
    //   in every profile. auto: at boot, .gci files in ux0:data/twilight-vita/import/ and the save
    //   save (ux0:data/TwilitRealm/Dusklight/<region>/Card A) are copied into the card when they are
    //   saves for this disc and the card has no file of that name; never moved or overwritten.
    // --vita-fast-<name>=off|on|verify (runtime/fast_actors.hpp): the same as the shadow collection,
    //   per switch; default FastActorPlay with the profile, off otherwise.
    // --vita-language=system|english|german|french|spanish|italian|japanese (or en de fr es it ja) and
    // --vita-confirm=system|cross|circle: player settings (runtime/player_settings.hpp), over
    // config.json's game.language / vita.confirmButton. --vita-disc-read-test=MIB: read speed of
    // the disc image through its container before the game starts (receipts only).
    int profileChoice = -1, receiptsChoice = -1, ticksChoice = -1, overlapChoice = -1, fastShadowChoice = -1;
    bool briefReceipts = false;
    int importChoice = -1;
    int fastActorChoices[twv::vita::FastActorSwitchCount];
    for (int& choice : fastActorChoices) choice = -1;
    // --vita-skip-hidden-draw / --vita-skip-offscreen-anim=off|on, --vita-state-digest=off|on
    // (runtime/visual_skips.hpp); settingsVisualSkip holds the settings page's choices (off until set).
    int visualSkipChoices[twv::vita::VisualSkipCount];
    for (int& choice : visualSkipChoices) choice = -1;
    int settingsVisualSkip[twv::vita::VisualSkipCount] = {};
    int stateDigestChoice = -1;
    // --vita-sync-loads=off|on (runtime/visual_skips.hpp): test only, for emulator comparison runs.
    int syncLoadsChoice = -1;
    // --vita-cpu-counters=off|on (runtime/cpu_counters.hpp): test only.
    int cpuCountersChoice = -1;
    // --vita-audio-priority=default|high (audio/audio_out.hpp): the sound thread's priority.
    int audioPriorityChoice = -1;
    // --vita-audio-core=2|3 (audio/audio_out.hpp): 3 only with the CapUnlocker plugin, else 2 all the same.
    int audioCoreChoice = -1;
    // --vita-audio-pull=frame|subframe (audio/audio_out.hpp): how much sound one render call makes.
    //   Default subframe with the play profile, frame otherwise.
    int audioPullChoice = -1;
    // --vita-place=X,Y,Z,ANGLE (runtime/visual_skips.hpp): bench lines only.
    bool placeChosen = false;
    float placeX = 0.0f, placeY = 0.0f, placeZ = 0.0f;
    int placeAngle = 0;
    // --vita-fast-present-bg=off|on (runtime/visual_skips.hpp, patches/dusklight/0058).
    int presentBgChoice = -1;
    // --vita-fast-particle-palette=off|on (runtime/visual_skips.hpp, patches/dusklight/0059).
    int particlePaletteChoice = -1;
    // --vita-crowd=full|half|low (runtime/visual_skips.hpp); settingsCrowd: the settings page's level.
    int crowdChoice = -1, settingsCrowd = twv::vita::CrowdFull;
    // --vita-fast-<name>=off|on|verify (runtime/fast_painter.hpp): painter speed-ups, not renderer
    //   choices either. Default: FastPainterPlay with the profile, off otherwise.
    int fastPainterChoices[twv::vita::FastPainterOptionCount];
    for (int& c : fastPainterChoices) c = -1;
    // --vita-fast-new=off|on|verify: test only, one mode for every switch that is new in this version
    //   (fastActorIsNew, fastPainterIsNew), except those typed by themselves: all of them do not fit in
    //   the 511 bytes of a line.
    int fastNewChoice = -1;
    int languageArg = twv::vita::LangNone, confirmArg = -1;
    long discReadTestMib = 0;
    // --vita-gxm-texture-pool=MIB (test only, gfx_gxm/gxm_backend.cpp): the GXM texture pool's size
    // instead of 32 MiB, so that an emulator run reaches a full pool in a few area changes.
    long texturePoolMib = 0;
    // --vita-shader-compiler-reload=N|fail:N (test only, gfx_gxm/gxm_backend.cpp): the GXM backend
    // reloads its shader compiler before every Nth compile (N), or reports every Nth compile as an
    // internal error (fail:N), so a short console run goes through the recovery path. Not a renderer
    // option: the play profile stays. GXM only (vitaGL has its own copy of the compiler).
    long compilerReloadEvery = 0;
    bool compilerReloadFail = false;
    // --vita-shader-compiler-heap=MIB (test only, gfx_gxm/gxm_backend.cpp): the GXM shader compiler
    // allocates from a private heap of MIB MiB (4..64) instead of newlib's malloc (0.9.0's, the
    // default), so a short console run reaches its "heap full" reloads; it makes compiles 3 to 6 times
    // slower. Not a renderer option either; GXM only; combines with --vita-shader-compiler-reload.
    // =pool: from a pool made for the compiler's many small blocks (gfx_gxm/gxm_compiler_pool.hpp),
    // =verify: every shader compiled with newlib's malloc and with the pool, timed and compared.
    long compilerHeapMib = 0;
    int compilerMemory = -1; // 0 newlib, 1 pool, 2 verify; -1 when not typed
    // --vita-shader-cache=on|pack|off (gfx_gxm/gxm_backend.cpp): compiled shaders each in a file of their own, or
    // also in one file read at the start; =off (test only): neither read from the memory card nor written to it,
    // every place is a first visit. GXM only.
    int shaderCache = -1;
    // --vita-disc-reads=stdio|direct (disc/disc_file.hpp): the game's reads of the disc image through SDL and the
    // C library, 1 KiB at a time, or each one read of the file.
    int discReadsChoice = -1;
    // --vita-tick-pacing=off|on (patches/dusklight/0110): with fixed ticks, a late picture is made up for by the next
    // ones, or its delay stays and adds up with the others until two ticks fall in one picture.
    int tickPacingChoice = -1;
    // --vita-shader-wait=always|entry|never (gfx_gxm/gxm_backend.cpp): whether the game stands still while
    // it compiles a shader met for the first time. Not a renderer option: the play profile stays. -1 when not typed.
    int shaderWait = -1;
    // --vita-os-forget=on|count|off (test only, patches/dusklight/0079): how Dusklight's OS side
    // tables release the entries of dead guest objects. on (the default) erases them; count finds and
    // counts them but erases nothing (the tables grow as before 0079); off does nothing. Settles on
    // the console, one session each and without a rebuild, what the release costs (os_sync_forget at
    // each area change). Not a renderer option: the play profile stays. -1 when not typed.
    int osForgetMode = -1;
    bool inputScript = false;
    if (haveArgs) {
        for (char* token = std::strtok(extra, " \t\r\n"); token; token = std::strtok(nullptr, " \t\r\n")) {
            argsToken = token;
            if (std::strncmp(token, "--vita-fast-new", 15) == 0 && (token[15] == '=' || !token[15])) {
                int mode = token[15] ? int(twv::vita::FastVerify) : -1;
                while (mode >= 0 && std::strcmp(token + 16, twv::vita::FastModeNames[mode]) != 0) --mode;
                if (mode < 0 || fastNewChoice >= 0) {
                    argsError("--vita-fast-new needs off, on or verify, once");
                    argsExit();
                }
                fastNewChoice = mode;
                continue;
            }
            if (const int choice = twv::vita::fastActorOption(token, fastActorChoices)) {
                if (choice < 0) {
                    argsError("--vita-fast-<name> needs off, on or verify, once per name");
                    argsExit();
                }
                continue;
            }
            if (const int choice = twv::vita::visualSkipOption(token, visualSkipChoices, stateDigestChoice)) {
                if (choice < 0) {
                    argsError("--vita-skip-hidden-draw, --vita-skip-offscreen-anim, --vita-rest-creatures and "
                              "--vita-state-digest need off or on, once each");
                    argsExit();
                }
                continue;
            }
            if (const int choice =
                    wordOption(token, "--vita-fast-particle-palette=", "off", "on", particlePaletteChoice)) {
                if (choice < 0) {
                    argsError("--vita-fast-particle-palette needs off or on, once");
                    argsExit();
                }
                continue;
            }
            if (const int choice = wordOption(token, "--vita-fast-present-bg=", "off", "on", presentBgChoice)) {
                if (choice < 0) {
                    argsError("--vita-fast-present-bg needs off or on, once");
                    argsExit();
                }
                continue;
            }
            if (std::strncmp(token, "--vita-place=", 13) == 0) {
                if (placeChosen || std::sscanf(token + 13, "%f,%f,%f,%d", &placeX, &placeY, &placeZ, &placeAngle) != 4 ||
                    placeAngle < -32768 || placeAngle > 32767) {
                    argsError("--vita-place needs X,Y,Z,ANGLE, once");
                    argsExit();
                }
                placeChosen = true;
                continue;
            }
            if (const int choice = wordOption(token, "--vita-audio-pull=", "frame", "subframe", audioPullChoice)) {
                if (choice < 0) {
                    argsError("--vita-audio-pull needs frame or subframe, once");
                    argsExit();
                }
                continue;
            }
            if (const int choice = wordOption(token, "--vita-audio-priority=", "default", "high", audioPriorityChoice)) {
                if (choice < 0) {
                    argsError("--vita-audio-priority needs default or high, once");
                    argsExit();
                }
                continue;
            }
            if (const int choice = wordOption(token, "--vita-audio-core=", "2", "3", audioCoreChoice)) {
                if (choice < 0) {
                    argsError("--vita-audio-core needs 2 or 3, once");
                    argsExit();
                }
                continue;
            }
            if (const int choice = wordOption(token, "--vita-sync-loads=", "off", "on", syncLoadsChoice)) {
                if (choice < 0) {
                    argsError("--vita-sync-loads needs off or on, once");
                    argsExit();
                }
                continue;
            }
            if (const int choice = twv::vita::crowdOption(token, crowdChoice)) {
                if (choice < 0) {
                    argsError("--vita-crowd needs full, half or low, once");
                    argsExit();
                }
                continue;
            }
            if (const int choice = wordOption(token, "--vita-cpu-counters=", "off", "on", cpuCountersChoice)) {
                if (choice < 0) {
                    argsError("--vita-cpu-counters needs off or on, once");
                    argsExit();
                }
                continue;
            }
            if (std::strncmp(token, "--vita-language=", 16) == 0) {
                if (languageArg != twv::vita::LangNone ||
                    (languageArg = twv::vita::parse_language(token + 16)) == twv::vita::LangNone) {
                    argsError("--vita-language needs system, english, german, french, spanish, italian or japanese, once");
                    argsExit();
                }
                continue;
            }
            if (std::strncmp(token, "--vita-confirm=", 15) == 0) {
                twv::vita::Confirm choice;
                if (confirmArg >= 0 || !twv::vita::parse_confirm(token + 15, choice)) {
                    argsError("--vita-confirm needs system, cross or circle, once");
                    argsExit();
                }
                confirmArg = int(choice);
                continue;
            }
            if (std::strncmp(token, "--vita-gxm-texture-pool=", 24) == 0) {
                if (texturePoolMib || !twv::vita::json_int(token + 24, texturePoolMib) || texturePoolMib < 4 ||
                    texturePoolMib > 64) {
                    argsError("--vita-gxm-texture-pool needs 4..64 MiB, once");
                    argsExit();
                }
                continue;
            }
            if (std::strncmp(token, "--vita-shader-compiler-reload=", 30) == 0) {
                const char* value = token + 30;
                const bool fail = std::strncmp(value, "fail:", 5) == 0;
                if (fail) value += 5;
                // Digits only: json_int alone would take "4x" as 4.
                if (compilerReloadEvery || std::strspn(value, "0123456789") != std::strlen(value) ||
                    !twv::vita::json_int(value, compilerReloadEvery) ||
                    compilerReloadEvery < 1 || compilerReloadEvery > 1000) {
                    argsError("--vita-shader-compiler-reload needs N or fail:N (N 1..1000), once");
                    argsExit();
                }
                compilerReloadFail = fail;
                continue;
            }
            if (std::strncmp(token, "--vita-shader-compiler-heap=", 28) == 0) {
                const char* value = token + 28;
                const int memory = std::strcmp(value, "newlib") == 0 ? 0 : std::strcmp(value, "pool") == 0 ? 1 :
                                   std::strcmp(value, "verify") == 0 ? 2 : -1;
                if (compilerHeapMib || compilerMemory >= 0 ||
                    (memory < 0 && (std::strspn(value, "0123456789") != std::strlen(value) ||
                     !twv::vita::json_int(value, compilerHeapMib) || compilerHeapMib < 4 || compilerHeapMib > 64))) {
                    argsError("--vita-shader-compiler-heap needs newlib, pool, verify or 4..64 MiB, once");
                    argsExit();
                }
                compilerMemory = memory;
                continue;
            }
            if (std::strncmp(token, "--vita-shader-wait=", 19) == 0) {
                const char* value = token + 19;
                const int mode = std::strcmp(value, "always") == 0 ? 0 : std::strcmp(value, "entry") == 0 ? 1 :
                                 std::strcmp(value, "never") == 0 ? 2 : -1;
                if (shaderWait >= 0 || mode < 0) {
                    argsError("--vita-shader-wait needs always, entry or never, once");
                    argsExit();
                }
                shaderWait = mode;
                continue;
            }
            if (std::strncmp(token, "--vita-shader-cache=", 20) == 0) {
                const char* value = token + 20;
                const int mode = std::strcmp(value, "on") == 0 ? 1 : std::strcmp(value, "pack") == 0 ? 2 :
                                 std::strcmp(value, "off") == 0 ? 0 : -1;
                if (shaderCache >= 0 || mode < 0) {
                    argsError("--vita-shader-cache needs on, pack or off, once");
                    argsExit();
                }
                shaderCache = mode;
                continue;
            }
            if (std::strncmp(token, "--vita-os-forget=", 17) == 0) {
                const char* value = token + 17;
                const int mode = std::strcmp(value, "on") == 0 ? 0 : std::strcmp(value, "count") == 0 ? 1 :
                                 std::strcmp(value, "off") == 0 ? 2 : -1;
                if (osForgetMode >= 0 || mode < 0) {
                    argsError("--vita-os-forget needs on, count or off, once");
                    argsExit();
                }
                osForgetMode = mode;
                continue;
            }
            if (const int choice = wordOption(token, "--vita-disc-reads=", "stdio", "direct", discReadsChoice)) {
                if (choice < 0) {
                    argsError("--vita-disc-reads needs stdio or direct, once");
                    argsExit();
                }
                continue;
            }
            if (std::strncmp(token, "--vita-disc-read-test=", 22) == 0) {
                if (discReadTestMib || !twv::vita::json_int(token + 22, discReadTestMib) || discReadTestMib < 1 ||
                    discReadTestMib > 1024) {
                    argsError("--vita-disc-read-test needs 1..1024 MiB, once");
                    argsExit();
                }
                continue;
            }
            if (std::strcmp(token, "--vita-frame-overlap=verify") == 0) {
                if (overlapChoice >= 0) {
                    argsError("--vita-frame-overlap needs on, off or verify, once");
                    argsExit();
                }
                overlapChoice = 2;
                continue;
            }
            if (const int choice = wordOption(token, "--vita-frame-overlap=", "off", "on", overlapChoice)) {
                if (choice < 0) {
                    argsError("--vita-frame-overlap needs on, off or verify, once");
                    argsExit();
                }
                continue;
            }
            if (const int choice = twv::vita::fastShadowCollectOption(token, fastShadowChoice)) {
                if (choice < 0) {
                    argsError("--vita-fast-shadow-collect needs off, on or verify, once");
                    argsExit();
                }
                continue;
            }
            if (const int choice = twv::vita::fastPainterOption(token, fastPainterChoices)) {
                if (choice < 0) {
                    argsError("--vita-fast-<name> needs off, on or verify, once");
                    argsExit();
                }
                continue;
            }
            if (std::strcmp(token, "--vita-ticks=single") == 0) {
                if (ticksChoice >= 0) {
                    argsError("--vita-ticks needs fixed, frames or single, once");
                    argsExit();
                }
                ticksChoice = 2;
                continue;
            }
            if (const int choice = wordOption(token, "--vita-ticks=", "frames", "fixed", ticksChoice)) {
                if (choice < 0) {
                    argsError("--vita-ticks needs fixed, frames or single, once");
                    argsExit();
                }
                continue;
            }
            if (const int choice = wordOption(token, "--vita-tick-pacing=", "off", "on", tickPacingChoice)) {
                if (choice < 0) {
                    argsError("--vita-tick-pacing needs off or on, once");
                    argsExit();
                }
                continue;
            }
            if (const int choice = wordOption(token, "--vita-profile=", "off", "play", profileChoice)) {
                if (choice < 0) {
                    argsError("--vita-profile needs play or off, once");
                    argsExit();
                }
                continue;
            }
            if (std::strcmp(token, "--vita-receipts=brief") == 0 && receiptsChoice < 0) {
                receiptsChoice = 1;
                briefReceipts = true;
                continue;
            }
            if (const int choice = wordOption(token, "--vita-receipts=", "full", "quiet", receiptsChoice)) {
                if (choice < 0) {
                    argsError("--vita-receipts needs full, quiet or brief, once");
                    argsExit();
                }
                continue;
            }
            if (const int choice = wordOption(token, "--vita-import-saves=", "off", "auto", importChoice)) {
                if (choice < 0) {
                    argsError("--vita-import-saves needs auto or off, once");
                    argsExit();
                }
                continue;
            }
            if (std::strncmp(token, "--vita-input-script=", 20) == 0) {
                // A file in the data folder: letters, digits, '.', '_' and '-' only.
                const char* name = token + 20;
                bool valid = *name && std::strlen(name) <= 64 && !inputScript;
                for (const char* c = name; valid && *c; ++c)
                    valid = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') ||
                            *c == '.' || *c == '_' || *c == '-';
                char path[160];
                std::snprintf(path, sizeof path, "%s/%s", twv::vita::DataRoot, name);
                if (!valid || !twv_vita_input_script_load || !twv_vita_input_script_load(path)) {
                    argsError("--vita-input-script needs one readable, valid script in the data folder");
                    argsExit();
                }
                inputScript = true;
                twv::vita::telemetryText("input_script", name);
                continue;
            }
            const int port = portOption(token);
            if (port < 0) {argsExit();}
            if (port > 0) continue;
            if(std::strncmp(token,"--vita-benchmark=",17)==0) {
#if TWV_VITA_BENCHMARK
                if(twv_vita_benchmark_enable(token+17))continue;
#endif
                argsError("benchmark unavailable, unknown or selected more than once");
                argsExit();
            }
            // Nothing after this reads a --vita- option: a misspelt one would make a run that looks
            // like the reference.
            if (std::strncmp(token, "--vita-", 7) == 0) {
                argsError("no such option in this version");
                argsExit();
            }
            if (gameArgc == 31) {
                argsError("too many arguments");
                argsExit();
            }
            gameArgs[gameArgc++] = token;
            twv::vita::telemetryText("extra_arg", token);
        }
        argsToken = nullptr; // later errors are about the combination, not one option
    }
    // The player's port settings (runtime/vita_settings.hpp, written by the settings page): defaults
    // below args.txt, which wins option by option. A sequence.txt run (bench and test lines) does not
    // use them, so a player's choice never changes a measurement; the settings page gets them anyway.
    const twv::vita::StartSettings start =
        twv::vita::start_settings(fromSequence, twv::vita::VitaSettingsFile, twv::vita::VitaSettingsTemp);
    const twv::vita::VitaSettings& stored = start.used;
    twv::vita::telemetryText("vita_settings", fromSequence ? "ignored (sequence run)" :
                             start.read > 0 ? (start.problems ? "read (values ignored)" : "read") :
                             start.read == 0 ? "none" : "unreadable or too large; ignored");
    if (start.problems && !fromSequence) twv::vita::telemetryEvent("vita_settings_ignored_values", start.problems);
    if (stored.performanceSet && !clockOptions.selected) {
        // Not "explicit": clock_mode_explicit stays 0; clock_mode_source says where it came from.
        clockOptions.mode = stored.batterySaver ? twv::vita::ClockMode::System : twv::vita::ClockMode::Legacy444;
        twv::vita::telemetryText("clock_mode_source", "vita_settings.json");
    } else {
        twv::vita::telemetryText("clock_mode_source", clockOptions.selected ? "args" : "default");
    }
    // Play profile, through the same parse-and-select path as typed options: it applies only when
    // no renderer or backend option was typed, so each selector still runs once. Only in builds
    // with every path it needs (the perf build); elsewhere the old all-off defaults stay.
    const bool explicitRenderer = rendererOptions.any_choice() || gpuOptions.any_choice();
    const bool profileBuilt = twv_vita_stream_decode_select && twv_vita_shadow_image_skip_select &&
        twv_vita_small_packets_select && twv_vita_uncached_staging_select && twv_vita_gx_fast_select &&
        twv_vita_lazy_vertex_plan_select && twv_vita_static_geometry_select && twv_vita_gx_thread_select &&
        twv_vita_pipeline_fast_select && twv_vita_gpu_select;
    if (profileChoice == 1 && (explicitRenderer || !profileBuilt)) {
        argsError("--vita-profile=play with explicit renderer options or in a build without its paths");
        argsExit();
    }
    const bool implicitProfile = profileChoice < 0 && !fromSequence && !explicitRenderer && ticksChoice < 0 &&
        profileBuilt;
    const bool playProfile = profileChoice == 1 || implicitProfile;
    if (playProfile)
        for (const char* token : PlayProfile)
            if (portOption(token) != 1) {
                argsError("play profile option rejected");
                argsSource = nullptr; // the build's own option, not the file's
                argsToken = token;
                argsExit();
            }
    // The profile's GXM additions, each unless the command line chose it (on, off or verify).
    if (playProfile)
        for (const PlayGxmOption& option : PlayGxmOptions)
            if (!(gpuOptions.*option.typed) && portOption(option.token) != 1) {
                argsError("play profile option rejected");
                argsSource = nullptr;
                argsToken = option.token;
                argsExit();
            }
    // Render size 75 % (720x408, scaled up by the display) unless the command line chose one. Drawn
    // full width, Link's house needs about 67 ms of GPU per frame at 100 % and about 43 at 75 %
    // (fitted from g4 RUN1/RUN2 on the console). --vita-gxm-scale=100 keeps the full size. The
    // player's choice in vita_settings.json replaces the 75 % (never a typed size).
    const char* scaleSource = gpuOptions.scaleSelected ? "args" : "default";
    if (playProfile && !gpuOptions.scaleSelected) {
        static char scale[32];
        std::snprintf(scale, sizeof scale, "--vita-gxm-scale=%d", stored.renderScaleSet ? stored.renderScale : 75);
        if (stored.renderScaleSet) scaleSource = "vita_settings.json";
        if (portOption(scale) != 1) {
            argsError("play profile render scale rejected");
            argsExit();
        }
    } else if (stored.renderScaleSet && !gpuOptions.scaleSelected) {
        scaleSource = "default (vita_settings.json applies with the play profile only)";
    }
    twv::vita::telemetryText("render_scale_source", scaleSource);
    twv::vita::telemetryText("play_profile", implicitProfile ? "on" : playProfile ? "on (explicit)" :
                             profileChoice == 0 ? "off" : fromSequence ? "off (sequence run)" :
                             explicitRenderer ? "off (renderer or GPU options given)" :
                             ticksChoice >= 0 ? "off (--vita-ticks given)" : "not in this build");
    // Fixed 30 Hz game ticks with the play profile: real game speed below 30 FPS. The frame cap is
    // a --cvar before the user's own arguments, so config.json is never rewritten and a later
    // --cvar still wins.
    const bool fixedTicks = ticksChoice >= 0 ? ticksChoice >= 1 : playProfile;
    const int maxTicks = ticksChoice == 2 ? 1 : 2;
    if (fixedTicks) {
        static char cvar[] = "--cvar", frameCap[] = "video.maxFrameRate=30";
        if (gameArgc + 2 > 31 || !dusk_vita_fixed_ticks) {
            argsError("fixed ticks unavailable in this build, or too many arguments");
            argsExit();
        }
        for (int i = gameArgc - 1; i >= 5; --i) gameArgs[i + 2] = gameArgs[i];
        gameArgs[5] = cvar;gameArgs[6] = frameCap;gameArgc += 2;
        dusk_vita_fixed_ticks(maxTicks);
    }
    twv::vita::telemetryEvent("fixed_game_ticks", fixedTicks ? maxTicks : 0);
    if (tickPacingChoice == 1 && !(fixedTicks && dusk_vita_tick_pacing)) {
        argsError("--vita-tick-pacing=on needs the game's fixed ticks (--vita-ticks=fixed, as in the play profile)");
        argsExit();
    }
    const int tickPacing = !fixedTicks || !dusk_vita_tick_pacing ? 0 :
                           tickPacingChoice >= 0 ? tickPacingChoice : playProfile ? TickPacingPlay : 0;
    if (dusk_vita_tick_pacing) dusk_vita_tick_pacing(tickPacing);
    twv::vita::telemetryEvent("tick_pacing", tickPacing);
    // Language and confirm button (runtime/player_settings.hpp): the console's settings unless the
    // player chose in args.txt or config.json; the language fitted to what this disc carries.
    {
        using namespace twv::vita;
        int systemLanguage = -1, systemEnter = -1, appUtil = 0;
        twv_vita_system_params(&systemLanguage, &systemEnter, &appUtil);
        telemetryEvent("system_language", systemLanguage);
        telemetryText("system_language_name", system_language_name(systemLanguage));
        telemetryEvent("system_enter_button", systemEnter);
        telemetryEvent("system_params_apputil_init", appUtil);
        long configValue = 0;
        const int configLanguage = json_int(json_top_level_value(configJson, "game.language"), configValue)
                                       ? config_language(configValue) : LangNone;
        const LanguageChoice language = choose_language(disc.region, languageArg, configLanguage, systemLanguage);
        char text[160];
        std::snprintf(text, sizeof text, "%s (%s%s%s%s)", language_name(language.language), language.source,
                      language.fitted ? ": " : "", language.fitted ? language_name(language.requested) : "",
                      language.fitted ? " is not on this disc" : "");
        telemetryText("language", text);
        telemetryEvent("game_language", language.language);
        // Only when Dusklight would pick something else (config.json's value, or English when it has
        // none): a --cvar before the user's own. An override is never saved to config.json, and it
        // replaces a saved value there at Dusklight's next save, so it is left out when not needed.
        const int dusklightWould = configLanguage >= 0 ? configLanguage : LangEnglish;
        telemetryEvent("game_language_override", language.language != dusklightWould);
        if (language.language != dusklightWould) {
            static char cvar[] = "--cvar", value[40];
            std::snprintf(value, sizeof value, "game.language=%d", language.language);
            if (!insertGameArgs(gameArgs, gameArgc, cvar, value)) {
                argsError("too many arguments for the language setting");
                argsExit();
            }
        }
        Confirm confirm = Confirm::System;
        const char* confirmSource = "default";
        char configConfirm[16];
        if (confirmArg >= 0) {
            confirm = Confirm(confirmArg);
            confirmSource = "args";
        } else if (json_string(json_top_level_value(configJson, "vita.confirmButton"), configConfirm,
                               sizeof configConfirm)) {
            if (parse_confirm(configConfirm, confirm)) confirmSource = "config";
            else telemetryText("config_json", "vita.confirmButton needs system, cross or circle; using system");
        }
        const bool circle = confirm_on_circle(confirm, systemEnter);
        twv_vita_set_confirm_circle(circle);
        std::snprintf(text, sizeof text, "%s (%s %s%s)", circle ? "circle" : "cross", confirmSource,
                      ConfirmNames[int(confirm)], confirm == Confirm::System ? (systemEnter < 0 ? ", unread" :
                      systemEnter == SysEnterCircle ? ", console circle" : ", console cross") : "");
        telemetryText("confirm_button", text);
    }
    const int discReads = discReadsChoice >= 0 ? discReadsChoice : playProfile ? DiscReadsPlay : 0;
    twv_vita_disc_reads_select(discReads);
    if (discReadsChoice >= 0) twv::vita::telemetryText("disc_reads_mode", discReads ? "direct" : "stdio");
    else if (discReads) twv::vita::telemetryText("disc_reads_mode", "direct (default)");
    if (discReadTestMib) {
        // Two passes over the same bytes: 1 MiB requests (whole files) and 32 KiB (small reads).
        static const unsigned chunks[] = {1u << 20, 32u << 10};
        for (unsigned chunk : chunks) {
            TwvDiscReadTest test{};
            const int ok = twv_disc_read_test(disc.path, unsigned(discReadTestMib), chunk, &test);
            char text[160];
            std::snprintf(text, sizeof text, "%s %s chunk=%u bytes=%llu us=%llu kib_per_s=%llu inflated=%llu", disc.format,
                          ok ? "ok" : "failed", chunk, test.bytes, test.micros,
                          test.micros ? test.bytes * 1000000ull / 1024ull / test.micros : 0ull, test.blocks_inflated);
            twv::vita::telemetryText("disc_read_test", text);
        }
    }
    // Frame overlap: after the GX thread choice (typed or from the profile), before the game starts.
    // With the play profile and no typed choice: FrameOverlapPlay.
    const int overlap = overlapChoice >= 0 ? overlapChoice : playProfile ? FrameOverlapPlay : -1;
    if (overlap >= 0 && (!twv_vita_frame_overlap_select || !twv_vita_frame_overlap_select(overlap))) {
        argsError("--vita-frame-overlap=on needs the GX worker (--vita-gx-thread=on, as in the play profile) in a vitaGL/GXM build");
        argsExit();
    }
    twv::vita::telemetryText("frame_overlap_requested", overlapChoice < 0 ?
                             (overlap == 1 ? "default on (play profile)" : "default off") :
                             overlapChoice == 2 ? "verify" : overlapChoice ? "on" : "off");
    const int fastShadow = fastShadowChoice >= 0 ? fastShadowChoice : playProfile ? FastShadowCollectPlay :
        int(twv::vita::FastShadowCollectOff);
    if (!twv_vita_fast_shadow_collect_select(fastShadow)) {
        argsError("fast shadow collection mode rejected");
        argsExit();
    }
    twv::vita::telemetryText(fastShadowChoice >= 0 ? "fast_shadow_collect_requested" : "fast_shadow_collect_default",
                             twv::vita::FastShadowCollectNames[fastShadow]);
    // Save import: used when CARDInit mounts the card, inside game_main.
    twv_vita_save_import_select(importChoice != 0);
    twv::vita::telemetryText("save_import_mode", importChoice < 0 ? "default auto" : importChoice ? "auto" : "off");
    for (int which = 0; which < twv::vita::FastActorSwitchCount; ++which) {
        const bool asNew = fastNewChoice >= 0 && twv::vita::fastActorIsNew(which);
        const int mode = fastActorChoices[which] >= 0 ? fastActorChoices[which] : asNew ? fastNewChoice :
            playProfile ? FastActorPlay[which] : int(twv::vita::FastActorOff);
        if (!twv_vita_fast_actor_select(which, mode)) {
            argsError("fast actor mode rejected");
            argsExit();
        }
        char text[64];
        std::snprintf(text, sizeof text, "%s=%s%s", twv::vita::FastActorSwitchNames[which],
                      twv::vita::FastActorModeNames[mode],
                      fastActorChoices[which] >= 0 ? "" : asNew ? " (new)" : " (default)");
        twv::vita::telemetryText("fast_actor", text);
    }
    // Visual-only speed-ups (runtime/visual_skips.hpp): the command line, else the settings page's
    // choice (vita_settings.json), else off.
    settingsVisualSkip[twv::vita::SkipHiddenDraw] = stored.skipUnseen;
    settingsVisualSkip[twv::vita::SkipOffscreenAnim] = stored.stillAnimals;
    settingsVisualSkip[twv::vita::RestCreatures] = stored.restingAnimals;
    settingsCrowd = stored.crowd;
    for (int which = 0; which < twv::vita::VisualSkipCount; ++which) {
        const int on = visualSkipChoices[which] >= 0 ? visualSkipChoices[which] : settingsVisualSkip[which];
        twv_vita_visual_skip_select(which, on);
        char text[64];
        std::snprintf(text, sizeof text, "%s=%s%s", twv::vita::VisualSkipNames[which], on ? "on" : "off",
                      visualSkipChoices[which] >= 0 ? "" : " (settings)");
        twv::vita::telemetryText("visual_skip", text);
    }
    {
        const int level = crowdChoice >= 0 ? crowdChoice : settingsCrowd;
        twv_vita_crowd_select(level);
        char text[48];
        std::snprintf(text, sizeof text, "crowd=%s%s", twv::vita::CrowdLevelNames[level],
                      crowdChoice >= 0 ? "" : " (settings)");
        twv::vita::telemetryText("visual_skip", text);
    }
    twv_vita_state_digest_select(stateDigestChoice == 1);
    if (stateDigestChoice == 1) twv::vita::telemetryText("state_digest", "on");
    twv_vita_sync_loads_select(syncLoadsChoice == 1);
    twv::vita::audio::setHighPriority(audioPriorityChoice == 1);
    twv::vita::audio::setLastCore(audioCoreChoice == 1);
    // Default with the play profile since 13 Nov (after two console sessions that day: late sound
    // buffers in the Palace of Twilight 29 % -> 0.2 %, Hyrule Field 47 % -> 20 %, no crackle heard).
    const bool subframePull = audioPullChoice >= 0 ? audioPullChoice == 1 : playProfile;
    twv::vita::audio::setSubframePull(subframePull);
    if (subframePull) twv::vita::telemetryText("audio_pull", audioPullChoice == 1 ? "subframe" : "subframe (default)");
    if (placeChosen) {
        twv_vita_place_select(placeX, placeY, placeZ, placeAngle);
        twv::vita::telemetryText("place", "on");
    }
    if (audioPriorityChoice == 1) twv::vita::telemetryText("audio_priority", "high");
    // Both default on with the play profile since 13 Nov: identical pictures on the console on
    // 12 Nov, and both were on in every console run since.
    const bool presentBg = presentBgChoice >= 0 ? presentBgChoice == 1 : playProfile;
    const bool particlePalette = particlePaletteChoice >= 0 ? particlePaletteChoice == 1 : playProfile;
    twv_vita_fast_present_bg_select(presentBg);
    twv_vita_fast_particle_palette_select(particlePalette);
    if (particlePalette) twv::vita::telemetryText("fast_particle_palette", particlePaletteChoice == 1 ? "on" : "on (default)");
    if (presentBg) twv::vita::telemetryText("fast_present_bg", presentBgChoice == 1 ? "on" : "on (default)");
    if (syncLoadsChoice == 1) twv::vita::telemetryText("sync_loads", "on");
    if (cpuCountersChoice == 1) {
        if (!twv_vita_cpu_counters_start) {
            argsError("--vita-cpu-counters is not in this build");
            argsExit();
        }
        twv::vita::telemetryText("cpu_counters", twv_vita_cpu_counters_start() < 0 ? "refused" : "on");
    }
    // The settings page's Minimap (vita_settings.json, on by default): with the play profile and no
    // --vita-fast-unseen-map in args.txt, on turns unseen-map off, so the minimap's path is sent.
    const bool minimapChoosable = playProfile && fastPainterChoices[twv::vita::FastUnseenMap] < 0;
    for (unsigned option = 0; option < twv::vita::FastPainterOptionCount; ++option) {
        const int choice = fastPainterChoices[option];
        const bool minimapHere = option == twv::vita::FastUnseenMap && minimapChoosable;
        const bool minimapSetting = minimapHere && stored.minimap;
        const bool asNew = fastNewChoice >= 0 && twv::vita::fastPainterIsNew(option);
        const int mode = choice >= 0 ? choice : minimapSetting ? int(twv::vita::FastOff) : asNew ? fastNewChoice :
                         playProfile ? twv::vita::FastPainterPlay[option] : int(twv::vita::FastOff);
        if (!twv_vita_fast_painter_select(option, mode)) {
            argsError("fast painter mode rejected");
            argsExit();
        }
        char receipt[64];
        std::snprintf(receipt, sizeof receipt, "%s=%s%s", twv::vita::FastPainterOptionNames[option],
                      twv::vita::FastModeNames[mode],
                      choice >= 0 ? "" : minimapHere && stored.minimapSet ? " (settings)" : asNew ? " (new)" : " (default)");
        twv::vita::telemetryText("fast_painter", receipt);
    }
    twv_vita_minimap_choosable_set(minimapChoosable);
    // Quiet receipts with the implicit profile (free play); sequence runs, explicit profiles and
    // renderer choices keep every receipt, and --vita-receipts decides either way.
    twv::vita::telemetryQuiet(receiptsChoice >= 0 ? receiptsChoice == 1 : implicitProfile);
    if (briefReceipts) {
        twv::vita::telemetryQuietFrames(twv::vita::BriefReceiptFrames);
        twv::vita::telemetryText("receipts", "brief");
    }
    gameArgs[gameArgc] = nullptr;
    if(!twv_vita_bundle_select(rendererOptions.bundle_features(),rendererOptions.memoryProfile)) {
        argsError("render bundle unavailable or selected after first use");
        argsExit();
    }
    if (texturePoolMib) {
        if (!twv_gxm_texture_pool_select || !twv_gxm_texture_pool_select(unsigned(texturePoolMib))) {
            argsError("--vita-gxm-texture-pool needs the GXM backend in this build");
            argsExit();
        }
        twv::vita::telemetryEvent("gxm_texture_pool_requested_mib", texturePoolMib);
    }
    if (compilerReloadEvery) {
        // The renderer is chosen by now (profile or typed): vitaGL compiles through its own copy of
        // libshacccg, which this switch would not touch.
        if (gpuOptions.backend != 1 || !twv_gxm_shader_compiler_reload_select ||
            !twv_gxm_shader_compiler_reload_select(unsigned(compilerReloadEvery), compilerReloadFail)) {
            argsError("--vita-shader-compiler-reload needs the GXM backend (--vita-gpu=gxm, the play profile's)");
            argsExit();
        }
        twv::vita::telemetryEvent(compilerReloadFail ? "shader_compiler_fail_requested" :
                                  "shader_compiler_reload_requested", compilerReloadEvery);
    }
    if (compilerHeapMib) { // as above: vitaGL's copy of the compiler has its own allocator
        if (gpuOptions.backend != 1 || !twv_gxm_shader_compiler_heap_select ||
            !twv_gxm_shader_compiler_heap_select(unsigned(compilerHeapMib))) {
            argsError("--vita-shader-compiler-heap needs the GXM backend (--vita-gpu=gxm, the play profile's)");
            argsExit();
        }
        twv::vita::telemetryEvent("shader_compiler_heap_requested", compilerHeapMib);
    }
    // Not with a private heap (typed): it is the other way to give the compiler its memory.
    if (playProfile && compilerMemory < 0 && !compilerHeapMib && twv_gxm_shader_compiler_memory_select)
        compilerMemory = CompilerMemoryPlay;
    if (compilerMemory >= 0) {
        if (gpuOptions.backend != 1 || !twv_gxm_shader_compiler_memory_select ||
            !twv_gxm_shader_compiler_memory_select(compilerMemory)) {
            argsError("--vita-shader-compiler-heap needs the GXM backend (--vita-gpu=gxm, the play profile's)");
            argsExit();
        }
        twv::vita::telemetryEvent("shader_compiler_memory_requested", compilerMemory);
    }
    if (playProfile && shaderCache < 0 && twv_gxm_shader_cache_select) shaderCache = ShaderCachePlay;
    if (shaderCache >= 0) {
        if (gpuOptions.backend != 1 || !twv_gxm_shader_cache_select || !twv_gxm_shader_cache_select(shaderCache)) {
            argsError("--vita-shader-cache needs the GXM backend (--vita-gpu=gxm, the play profile's)");
            argsExit();
        }
        twv::vita::telemetryEvent("shader_cache_requested", shaderCache);
    }
    if (shaderWait >= 0) {
        if (gpuOptions.backend != 1 || !twv_gxm_shader_wait_select || !twv_gxm_shader_wait_select(shaderWait)) {
            argsError("--vita-shader-wait needs the GXM backend (--vita-gpu=gxm, the play profile's)");
            argsExit();
        }
        twv::vita::telemetryEvent("shader_wait_requested", shaderWait);
    }
    if (osForgetMode >= 0) { // any renderer: the side tables are the game's
        if (!OSSetSyncForgetMode || !OSSetSyncForgetMode(osForgetMode)) {
            argsError("--vita-os-forget is not in this build");
            argsExit();
        }
        static const char* const names[] = {"on", "count", "off"};
        twv::vita::telemetryText("os_forget_requested", names[osForgetMode]);
    }
    if (gpuOptions.any()) {
        if (!gpuOptions.consistent() || !twv_vita_gpu_select ||
            !twv_vita_gpu_select(gpuOptions.backend, gpuOptions.digest, gpuOptions.digestFirst,
                                 gpuOptions.digestLast, gpuOptions.captureFirst, gpuOptions.captureLast,
                                 gpuOptions.captureStep, gpuOptions.captureMatch, gpuOptions.features,
                                 gpuOptions.splitScenes)) {
            argsError("GPU backend not in this build, capture-match without digest, or a GXM feature without --vita-gpu=gxm");
            argsExit();
        }
    }
    twv::vita::telemetryText("gpu_backend_requested", gpuOptions.backend ? "gxm" : "vgl");
    twv::vita::telemetryEvent("render_bundle_compiled",twv_vita_bundle_compiled());
    twv::vita::telemetryEvent("render_bundle_requested_features",rendererOptions.bundle_features());
    twv::vita::telemetryEvent("render_bundle_explicit",rendererOptions.bundleSelected || rendererOptions.featureSelected || rendererOptions.memorySelected);
    twv::vita::telemetryEvent("render_bundle_requested_memory_profile",rendererOptions.memoryProfile);
    if(!rendererOptions.selected)twv::vita::telemetryText("vertex_stream_requested","default off");
    if(!rendererOptions.neonSelected)twv::vita::telemetryText("geometry_neon_requested","default off");
    if(!rendererOptions.shadowSelected)twv::vita::telemetryText("shadow_image_skip_requested","default off");
    if(!rendererOptions.cullSelected)twv::vita::telemetryText("vertex_cull_requested","default off");
    if(!rendererOptions.sparseSelected)twv::vita::telemetryText("sparse_spans_requested","default off");
    if(!rendererOptions.smallSelected)twv::vita::telemetryText("small_packets_requested","default off");
    if(!rendererOptions.uncachedSelected)twv::vita::telemetryText("uncached_staging_requested","default off");
    if(!rendererOptions.gxSelected)twv::vita::telemetryText("gx_decode_requested","default off");
    if(!rendererOptions.lazyPlanSelected)twv::vita::telemetryText("lazy_vertex_plan_requested","default off");
    if(!rendererOptions.staticGeometrySelected)twv::vita::telemetryText("static_geometry_requested","default off");
    if(!rendererOptions.gxThreadSelected)twv::vita::telemetryText("gx_thread_requested","default off");
    if(!rendererOptions.pipelineFastSelected)twv::vita::telemetryText("pipeline_fast_requested","default off");

    // All port-owned options and selection failures have been checked. The
    // original game's CLI validation remains game_main's responsibility.
    selectClocks(clockOptions);
    if (rendererOptions.gxThread)
        twv::vita::telemetryEvent("gx_thread_main_affinity_result", twv_vita_gx_thread_pin_main());
    // The input script's "quit" ends a run without a time limit too.
    twv::vita::runControlExitAfter(exitAfter.seconds, sequenceNext);
    if (exitAfter.selected) twv::vita::telemetryEvent("run_exit_after_requested_s", exitAfter.seconds);
    // The settings page shows what is in force and writes the player's changes back to the file.
    if (twv::vita::settingsConfigure) {
        twv::vita::VitaSettings inForce = stored;
        const uint32_t f = gpuOptions.features;
        inForce.renderScale = gpuOptions.backend != 1 ? 100 : (f & twv::vita::GpuOptions::FeatureScale75) ? 75 :
                              (f & twv::vita::GpuOptions::FeatureScale67) ? 67 :
                              (f & twv::vita::GpuOptions::FeatureScale50) ? 50 : 100;
        inForce.batterySaver = clockOptions.mode == twv::vita::ClockMode::System;
        inForce.minimap = minimapChoosable && stored.minimap;
        twv::vita::settingsConfigure(inForce, start.page, disc.game_id);
    }
    // The first run of a player's own game (no args.txt, no sequence.txt): one screen that says
    // where the settings are. A marker file in the data folder keeps it to once.
    if (!haveArgs && twv::vita::settingsOpenHint) {
        static const char* const WelcomeSeen = "ux0:data/twilight-vita/welcome_seen";
        if (FILE* seen = std::fopen(WelcomeSeen, "rb")) {
            std::fclose(seen);
        } else {
            twv::vita::welcome_message(startupText, twv::vita::settingsOpenHint());
            twv::vita::startupNotice(startupText, 30);
            if (FILE* mark = std::fopen(WelcomeSeen, "wb")) {
                std::fputs("shown\n", mark);
                std::fclose(mark);
            }
        }
    }
    twv::vita::telemetryEvent("game_main_enter", 0);
    std::atexit(twv::vita::telemetrySync); // the game ends the process itself when it refuses an option
    const int result = game_main(gameArgc, gameArgs);
    twv::vita::telemetryEvent("game_main_exit", result);
    twv::vita::telemetrySync();
    sceKernelExitProcess(result);
    return result;
}
