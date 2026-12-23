#include <algorithm>
#include <array>
#include <cassert>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

// SDK calls are recorded here; no SDK headers, libraries or device are used.
struct SceKernelFreeMemorySizeInfo {
    std::uint32_t size, size_user, size_cdram, size_phycont;
};
int sceKernelGetFreeMemorySize(SceKernelFreeMemorySizeInfo*);
int sceKernelExitProcess(int);
int scePowerGetArmClockFrequency();
int scePowerGetBusClockFrequency();
int scePowerGetGpuClockFrequency();
int scePowerGetGpuXbarClockFrequency();
int scePowerSetArmClockFrequency(int);
int scePowerSetBusClockFrequency(int);
int scePowerSetGpuClockFrequency(int);
int scePowerSetGpuXbarClockFrequency(int);
// The data folder listing for the missing-disc screen (psp2/io/dirent.h).
using SceUID = int;
struct SceIoDirent {
    char d_name[256];
};
SceUID sceIoDopen(const char*);
int sceIoDread(SceUID, SceIoDirent*);
int sceIoDclose(SceUID);

#define main clockEntryUnderTest
#include "clock_entry_fixture.inc"
#undef main

namespace {
// The GXM additions the play profile turns on unless typed.
using GpuBits = twv::vita::GpuOptions;
constexpr std::uint32_t PlayGxmAdditions = GpuBits::FeaturePipelineMemo + GpuBits::FeatureUniformDirect +
    GpuBits::FeatureDrawMerge + GpuBits::FeatureTexgenAll + GpuBits::FeatureSharedScales + GpuBits::FeatureScreenCopy +
    GpuBits::FeatureMapPalette + GpuBits::FeatureLeafInstances;
struct EntryState {
    std::vector<std::string> calls, nativeCalls, gameArgs;
    std::map<std::string, long long> events;
    std::map<std::string, std::string> text;
    std::map<std::string, int> selections;
    std::vector<int> exits;
    std::array<unsigned, 4> reads{};
    bool bundleAvailable = true, rendererAvailable = true;
    unsigned bundleCalls = 0, gameCalls = 0, benchmarkCalls = 0;
    std::uint32_t bundleFeatures = 0, memoryProfile = 0;
    unsigned exitAfter = 0;
    bool exitNext = false;
    std::string started;   // runControlStart's argument
    bool errorNext = false; // startupErrorExit's: the next run follows its screen
    bool refused = false;  // its refusal, kept over run()
    int gameResult = 7;
    bool quiet = false, gpuCalled = false;
    unsigned quietFrames = 0; // telemetryQuietFrames (--vita-receipts=brief)
    bool audioCore3 = false;
    bool subframePull = false; // audio::setSubframePull (default with the play profile)
    int presentBg = -1, particlePalette = -1; // their selects (default on with the play profile)
    int gpuBackend = -1;
    std::uint32_t gpuFeatures = 0;
    int overlap = -1;
    int fastShadow = -1; // twv_vita_fast_shadow_collect_select's argument, -1 when not called
    int saveImport = -1; // twv_vita_save_import_select's argument, -1 when not called
    std::map<int, int> fastActors; // twv_vita_fast_actor_select's arguments by switch
    std::vector<int> fastPainter; // twv_vita_fast_painter_select's modes, by option
    int compilerReload = -1; // twv_gxm_shader_compiler_reload_select's arguments, -1 when not called
    int compilerFail = -1;
    int compilerHeap = -1; // twv_gxm_shader_compiler_heap_select's argument, -1 when not called
    int compilerMemory = -1, shaderCache = -1; // the same for ..._memory_select and twv_gxm_shader_cache_select
    int shaderWait = -1;                       // and for twv_gxm_shader_wait_select
    int discReads = -1;                        // and for twv_vita_disc_reads_select
    int osForget = -1;     // OSSetSyncForgetMode's argument, -1 when not called
    // settingsConfigure (ui/settings_screen.cpp): what the settings page is given.
    bool configured = false;
    twv::vita::VitaSettings inForce, stored;
    std::string disc;
} state;
constexpr const char* SettingsFile = "ux0:data/twilight-vita/vita_settings.json";
const char* axes[]{"arm", "bus", "gpu", "gpu_xbar"};
constexpr std::array<int, 4> initial{321, -17, 111, INT_MIN};
constexpr std::array<int, 4> observed{-71, 202, -73, 144};
constexpr std::array<int, 4> setterResults{-101, INT_MIN, 2, -104};

int getClock(unsigned axis) {
    const std::string name = std::string("get_") + axes[axis];
    state.calls.push_back(name); state.nativeCalls.push_back(name);
    assert(state.reads[axis] < 2);
    return state.reads[axis]++ == 0 ? initial[axis] : observed[axis];
}
int setClock(unsigned axis, int value) {
    const std::string name = std::string("set_") + axes[axis] + "=" + std::to_string(value);
    state.calls.push_back(name); state.nativeCalls.push_back(name);
    return setterResults[axis];
}
int selectRenderer(const char* name, int enabled) {
    state.calls.emplace_back(name); state.selections[name] = enabled;
    return state.rendererAvailable;
}
void writeFile(const char* path, const std::string& value) {
    std::ofstream file(path, std::ios::binary);
    assert(file); file.write(value.data(), value.size()); assert(file);
}
// A minimal plain GameCube image for the start-up disc check: header, DOL, FST with one file.
std::string gameCubeImage(const char* id) {
    std::string image(0x3000, '\0');
    const auto be32 = [&](std::size_t at, std::uint32_t v) {
        for (int i = 0; i < 4; ++i) image[at + i] = char(v >> (24 - 8 * i));
    };
    image.replace(0, 6, id);
    be32(0x1C, 0xC2339F3Du);
    be32(0x420, 0x2500); be32(0x424, 0x2600); be32(0x428, 24);
    image[0x2600] = 1; be32(0x2608, 2);
    be32(0x2610, 0x2800); be32(0x2614, 0x800);
    return image;
}
std::string discImage = gameCubeImage("GZ2P01");
// startupErrorExit never returns on the Vita; here it unwinds back to run().
struct StartupExit {
    int code;
};
int run(const char* args, bool disc = true, bool bundle = true, bool renderer = true, int gameResult = 7) {
    const bool refused = state.refused;
    state = {}; state.bundleAvailable = bundle; state.rendererAvailable = renderer; state.refused = refused;
    state.gameResult = gameResult;
    if (args) writeFile("ux0:data/twilight-vita/args.txt", args);
    else std::filesystem::remove("ux0:data/twilight-vita/args.txt");
    if (disc) writeFile("ux0:data/twilight-vita/game.iso", discImage);
    else std::filesystem::remove("ux0:data/twilight-vita/game.iso");
    // Existing entry behavior ignores the process argv; args.txt remains the
    // supported option source, even if a process argument resembles our option.
    char arg0[] = "host", ignored[] = "--vita-clocks=legacy444";
    char* argv[]{arg0, ignored, nullptr};
    try {
        return clockEntryUnderTest(2, argv);
    } catch (const StartupExit& exit) {
        return exit.code;
    }
}
void checkRejected(int result) {
    assert(result == 2 && state.gameCalls == 0 && state.exits == std::vector<int>{2});
    assert(state.nativeCalls.empty());
    assert(state.text.count("args_error"));
    // The screen says what the receipt says.
    assert(state.text.at("startup_screen") == "args_error" && state.text.at("screen_problem") == state.text.at("args_error") + ".");
}
void checkClocks(bool legacy, bool explicitMode) {
    assert(state.gameCalls == 1 && state.bundleCalls == 1);
    assert(state.text.at("clock_mode") == (legacy ? "legacy444" : "system"));
    assert(state.events.at("clock_mode_explicit") == explicitMode);
    assert(state.events.at("clock_setter_attempts") == (legacy ? 4 : 0));
    std::vector<std::string> expected{"get_arm", "get_bus", "get_gpu", "get_gpu_xbar"};
    if (legacy) expected.insert(expected.end(), {"set_arm=444", "set_bus=222", "set_gpu=222", "set_gpu_xbar=166"});
    expected.insert(expected.end(), {"get_arm", "get_bus", "get_gpu", "get_gpu_xbar"});
    assert(state.nativeCalls == expected);
    const auto bundle = std::find(state.calls.begin(), state.calls.end(), "bundle");
    const auto firstClock = std::find(state.calls.begin(), state.calls.end(), "get_arm");
    const auto game = std::find(state.calls.begin(), state.calls.end(), "game");
    assert(bundle < firstClock && firstClock < game);
    const std::array<int, 4> requested{444, 222, 222, 166};
    for (unsigned i = 0; i < 4; ++i) {
        const std::string axis = axes[i];
        assert(state.events.at("clock_initial_" + axis + "_mhz_result") == initial[i]);
        assert(state.events.at("clock_observed_" + axis + "_mhz_result") == observed[i]);
        if (legacy) {
            assert(state.events.at("clock_set_" + axis + "_requested_mhz") == requested[i]);
            assert(state.events.at("clock_set_" + axis + "_result") == setterResults[i]);
        } else {
            assert(!state.events.count("clock_set_" + axis + "_requested_mhz"));
            assert(!state.events.count("clock_set_" + axis + "_result"));
        }
    }
    assert(state.events.at("arm_mhz") == observed[0] && state.events.at("gpu_mhz") == observed[2]);
    assert(state.exits == std::vector<int>{state.gameResult});
    assert(state.gameArgs.size() >= 5);
    assert(std::vector<std::string>(state.gameArgs.begin(), state.gameArgs.begin() + 5) ==
        (std::vector<std::string>{"twilight-vita", "--user-dir", "ux0:data/twilight-vita", "--dvd", "ux0:data/twilight-vita/game.iso"}));
    for (const auto& arg : state.gameArgs) assert(arg.find("--vita-clocks=") != 0);
}
}

int sceKernelGetFreeMemorySize(SceKernelFreeMemorySizeInfo* info) {
    assert(info->size == sizeof *info); info->size_user = 1024; return 0;
}
int sceKernelExitProcess(int result) { state.exits.push_back(result); return 0; }
int scePowerGetArmClockFrequency() { return getClock(0); }
int scePowerGetBusClockFrequency() { return getClock(1); }
int scePowerGetGpuClockFrequency() { return getClock(2); }
int scePowerGetGpuXbarClockFrequency() { return getClock(3); }
int scePowerSetArmClockFrequency(int value) { return setClock(0, value); }
int scePowerSetBusClockFrequency(int value) { return setClock(1, value); }
int scePowerSetGpuClockFrequency(int value) { return setClock(2, value); }
int scePowerSetGpuXbarClockFrequency(int value) { return setClock(3, value); }
namespace twv::vita {
void telemetryInit() { state.calls.emplace_back("init"); }
void installFaultReceipts() { state.calls.emplace_back("fault_receipts"); }
void telemetryEvent(const char* name, long long value) { state.events[name] = value; }
void telemetryText(const char* name, const char* value) {
    state.text[name] = value;
    if (std::strncmp(value, "unseen-map=", 11) == 0) state.text["unseen-map"] = value; // one receipt of many: fast_painter
}
void telemetryFlush() {}
void telemetrySync() { state.calls.emplace_back("sync"); }
void runControlExitAfter(unsigned seconds, bool next) {
    state.calls.emplace_back("exit_after"); state.exitAfter = seconds; state.exitNext = next;
}
// Accepted, the process ends there and another begins; here it unwinds back to run().
int runControlStart(const char* executable) {
    state.started = executable;
    if (state.refused) return -5;
    throw StartupExit{100};
}
void telemetryQuiet(bool quiet) { state.quiet = quiet; }
void telemetryQuietFrames(unsigned frames) { state.quietFrames = frames; }
void startupErrorExit(const MessageText& text, int code, bool nextRun) {
    state.errorNext = nextRun;
    state.text["startup_screen"] = text.kind;
    state.text["screen_title"] = text.message.title;
    state.text["screen_problem"] = text.message.items[0].text ? text.message.items[0].text : "";
    for (const auto& item : text.message.items)
        if (item.text && item.style == ui::Style::Path) state.text["screen_path"] = item.text;
    state.exits.push_back(code);
    throw StartupExit{code};
}
void settingsConfigure(const VitaSettings& inForce, const VitaSettings& stored, const char* discId) {
    state.configured = true;
    state.inForce = inForce;
    state.stored = stored;
    state.disc = discId ? discId : "";
}
// The first-run screen (ui/startup_screen.cpp) returns after a button or its time; here at once.
const char* settingsOpenHint() { return "Settings: the test's gesture"; }
void startupNotice(const MessageText& text, std::uint32_t seconds) {
    state.text["startup_notice"] = text.kind;
    state.text["startup_notice_first_line"] = text.message.items[0].text ? text.message.items[0].text : "";
    state.events["startup_notice_seconds"] = seconds;
}
}
std::vector<std::string> folder; // what sceIoDread lists
std::size_t folderNext = 0;
SceUID sceIoDopen(const char* path) {
    folderNext = 0;
    return std::string(path) == "ux0:data/twilight-vita" ? 5 : -1;
}
int sceIoDread(SceUID dir, SceIoDirent* entry) {
    assert(dir == 5);
    if (folderNext >= folder.size()) return 0;
    std::snprintf(entry->d_name, sizeof entry->d_name, "%s", folder[folderNext++].c_str());
    return 1;
}
int sceIoDclose(SceUID dir) { assert(dir == 5); return 0; }
#if TWV_TEST_PLAY_PROFILE
// With a GPU selector present, a build has every path the play profile needs.
extern "C" int twv_vita_gpu_select(int backend, int, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t,
                                   std::uint32_t, int, std::uint32_t features, std::uint32_t) {
    state.calls.emplace_back("gpu"); state.gpuCalled = true; state.gpuBackend = backend; state.gpuFeatures = features;
    return 1;
}
int fixedTicks = -1;
extern "C" void dusk_vita_fixed_ticks(int ticks) { fixedTicks = ticks; }
int tickPacing = -1;
extern "C" void dusk_vita_tick_pacing(int on) { tickPacing = on; }
#endif
extern "C" int twv_vita_stream_decode_select(int value) { return selectRenderer("stream", value); }
extern "C" int twv_vita_neon_compare_select(int value) { return selectRenderer("neon", value); }
extern "C" int twv_vita_shadow_image_skip_select(int value) { return selectRenderer("shadow", value); }
extern "C" int twv_vita_vertex_cull_select(int value) { return selectRenderer("cull", value); }
extern "C" int twv_vita_sparse_spans_select(int value) { return selectRenderer("sparse", value); }
extern "C" int twv_vita_small_packets_select(int value) { return selectRenderer("small", value); }
extern "C" int twv_vita_uncached_staging_select(int value) { return selectRenderer("uncached", value); }
extern "C" int twv_vita_gx_fast_select(int value) noexcept { return selectRenderer("gx", value); }
extern "C" int twv_vita_lazy_vertex_plan_select(int value) { return selectRenderer("lazy_plan", value); }
extern "C" int twv_vita_static_geometry_select(int value) { return selectRenderer("static", value); }
extern "C" int twv_vita_gx_thread_select(int value) { return selectRenderer("gx_thread", value); }
extern "C" int twv_vita_gx_thread_pin_main() { state.calls.emplace_back("pin_main"); return 0; }
// As aurora_vita.cpp: on needs the GX worker chosen first.
extern "C" int twv_vita_frame_overlap_select(int value) {
    state.calls.emplace_back("frame_overlap"); state.overlap = value;
    return !value || (state.selections.count("gx_thread") && state.selections.at("gx_thread"));
}
extern "C" int twv_vita_shader_capture_select(int value) { return selectRenderer("capture", value); }
extern "C" int twv_vita_neon_decode_select(int value) { return selectRenderer("neon_decode", value); }
extern "C" int twv_vita_pipeline_fast_select(int value) { return selectRenderer("pipeline_fast", value); }
// Not a renderer choice: recorded apart, so the play profile's selections stay as they are.
extern "C" int twv_vita_fast_shadow_collect_select(int mode) {
    assert(state.fastShadow == -1); state.fastShadow = mode; return mode >= 0 && mode <= 2;
}
// --vita-import-saves (aurora/save_safety.cpp): not a renderer choice either; set once per boot.
extern "C" int twv_vita_save_import_select(int mode) {
    assert(state.saveImport == -1); state.saveImport = mode; return 1;
}
extern "C" int twv_vita_fast_actor_select(int which, int mode) {
    assert(!state.fastActors.count(which)); state.fastActors[which] = mode;
    return which >= 0 && which < twv::vita::FastActorSwitchCount && mode >= 0 && mode <= 2;
}
// Visual-only speed-ups (runtime/visual_skips.hpp): one call per switch, then the state digest.
extern "C" int twv_vita_visual_skip_select(int which, int on) {
    return which >= 0 && which < twv::vita::VisualSkipCount && (on == 0 || on == 1);
}
extern "C" void twv_vita_state_digest_select(int) {}
extern "C" void twv_vita_sync_loads_select(int) {}
// --vita-cpu-counters (runtime/cpu_counters.cpp): called once and only when asked; refused when negative.
int cpuCounterCalls = 0, cpuCounterResult = 0;
extern "C" int twv_vita_cpu_counters_start() { ++cpuCounterCalls; return cpuCounterResult; }
extern "C" void twv_vita_place_select(float, float, float, int) {}
// audio/audio_out.hpp: --vita-audio-priority, --vita-audio-core.
namespace twv::vita::audio {
void setHighPriority(bool) {}
void setLastCore(bool on) { state.audioCore3 = on; }
void setSubframePull(bool on) { state.subframePull = on; }
}
extern "C" void twv_vita_fast_present_bg_select(int on) { state.presentBg = on; }
extern "C" void twv_vita_fast_particle_palette_select(int on) { state.particlePalette = on; }
extern "C" int twv_vita_crowd_select(int level) {
    return level >= 0 && level < twv::vita::CrowdLevelCount;
}
// The painter speed-ups (runtime/fast_painter.hpp) are not renderer choices either: one call per
// option, in order.
extern "C" int twv_vita_fast_painter_select(unsigned option, int mode) {
    assert(option == state.fastPainter.size()); state.fastPainter.push_back(mode); return mode >= 0 && mode <= 2;
}
// The settings page's Minimap entry: choosable with the play profile when args.txt leaves unseen-map.
int minimapChoosable = -1;
extern "C" void twv_vita_minimap_choosable_set(int choosable) { minimapChoosable = choosable; }
extern "C" int twv_vita_bundle_select(std::uint32_t features, std::uint32_t memory) {
    state.calls.emplace_back("bundle"); ++state.bundleCalls;
    state.bundleFeatures = features; state.memoryProfile = memory; return state.bundleAvailable;
}
extern "C" std::uint32_t twv_vita_bundle_compiled() { return 1; }
// --vita-shader-compiler-reload (gfx_gxm/gxm_backend.cpp): a test switch, not a renderer option.
extern "C" int twv_gxm_shader_compiler_reload_select(unsigned every, int fail) {
    state.compilerReload = int(every); state.compilerFail = fail; return every >= 1 && every <= 1000;
}
// --vita-shader-compiler-heap (gfx_gxm/gxm_backend.cpp): a test switch too.
extern "C" int twv_gxm_shader_compiler_heap_select(unsigned mib) {
    state.compilerHeap = int(mib); return mib >= 4 && mib <= 64;
}
extern "C" int twv_gxm_shader_compiler_memory_select(int memory) {
    state.compilerMemory = memory; return memory >= 0 && memory <= 2;
}
extern "C" int twv_gxm_shader_wait_select(int mode) {
    state.shaderWait = mode; return 1;
}
extern "C" int twv_gxm_shader_cache_select(int on) {
    state.shaderCache = on; return 1;
}
// --vita-os-forget (patches/dusklight/0079, Dusklight's stubs.cpp): a test switch for any renderer.
extern "C" int OSSetSyncForgetMode(int mode) {
    state.osForget = mode; return mode >= 0 && mode <= 2;
}
// The disc search (disc/disc_locate.cpp, tested in disc_image_test.cpp): here game.iso when the
// fixture file exists, its ID and region from its first bytes, read in place as an ISO. A search
// problem the entry must show is forced with discStatus/discFormat/discDetail.
int systemLanguage = -1, systemEnter = -1, confirmCircle = -1;
int discStatus = TWV_DISC_OK;
const char* discFormat = "ISO";
const char* discDetail = "";
std::string readDiscFixture() {
    std::ifstream file("ux0:data/twilight-vita/game.iso", std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}
extern "C" int twv_disc_find(const char* configured, TwvDiscReport* out) {
    (void)configured;
    *out = TwvDiscReport{};
    std::snprintf(out->path, sizeof out->path, "%s", "ux0:data/twilight-vita/game.iso");
    std::snprintf(out->searched, sizeof out->searched, "%s", "ux0:data/twilight-vita/game.iso=ok");
    if (!std::filesystem::exists("ux0:data/twilight-vita/game.iso")) return out->status = TWV_DISC_NO_IMAGE;
    const std::string image = readDiscFixture();
    out->file_bytes = out->disc_bytes = image.size();
    std::snprintf(out->format, sizeof out->format, "%s", discFormat);
    std::snprintf(out->detail, sizeof out->detail, "%s", discDetail);
    for (std::size_t i = 0; i < 6 && i < image.size(); ++i) out->game_id[i] = image[i] >= 0x20 && image[i] < 0x7f ? image[i] : '?';
    out->region = out->game_id[3];
    return out->status = discStatus;
}
extern "C" long long twv_disc_read(const char* path, unsigned long long offset, void* out, unsigned len) {
    assert(std::string(path) == "ux0:data/twilight-vita/game.iso");
    const std::string image = readDiscFixture();
    if (offset >= image.size()) return 0;
    const std::size_t n = std::min<std::size_t>(len, image.size() - offset);
    std::memcpy(out, image.data() + offset, n);
    return (long long)n;
}
extern "C" const char* twv_disc_status_name(int status) { return status == TWV_DISC_OK ? "ok" : "problem"; }
extern "C" const char* twv_disc_card_folder(char region) { return region == 'P' ? "EUR" : "USA"; }
extern "C" int twv_disc_read_test(const char*, unsigned, unsigned, TwvDiscReadTest* out) { *out = {}; return 0; }
extern "C" void twv_vita_disc_reads_select(int direct) { state.discReads = direct; } // disc/disc_file.cpp
extern "C" int twv_vita_system_params(int* language, int* enter, int* init) {
    *language = systemLanguage; *enter = systemEnter; *init = 0; return systemLanguage >= 0;
}
extern "C" void twv_vita_set_confirm_circle(int circle) { confirmCircle = circle; }
#if TWV_VITA_BENCHMARK
extern "C" int twv_vita_benchmark_enable(const char* name) {
    state.calls.emplace_back("benchmark");
    return ++state.benchmarkCalls == 1 && std::string(name) == "C1-FIGHT";
}
#endif
int game_main(int argc, char* argv[]) {
    state.calls.emplace_back("game"); ++state.gameCalls;
    assert(argv[argc] == nullptr);
    for (int i = 0; i < argc; ++i) state.gameArgs.emplace_back(argv[i]);
    return state.gameResult;
}

int main() {
    const auto previous = std::filesystem::current_path();
    auto pattern = (std::filesystem::temp_directory_path() / "twv-clock-entry-XXXXXX").string();
    const char* directory = mkdtemp(pattern.data()); assert(directory);
    const auto root = std::filesystem::path(directory);
    std::filesystem::current_path(root);
    std::filesystem::create_directories("ux0:data/twilight-vita");
#if TWV_TEST_PLAY_PROFILE
    // The first run of a player's own game: the welcome screen once (a marker file), with the
    // settings page's own gesture line; never when args.txt drives the run.
    {
        const char* seen = "ux0:data/twilight-vita/welcome_seen";
        std::filesystem::remove(seen);
        assert(run("--vita-clocks=legacy444") == 7);
        assert(!state.text.count("startup_notice") && !std::filesystem::exists(seen));
        assert(run(nullptr) == 7 && state.gameCalls == 1);
        assert(state.text.at("startup_notice") == "welcome" && std::filesystem::exists(seen));
        assert(state.text.at("startup_notice_first_line") == "Settings: the test's gesture." &&
               state.events.at("startup_notice_seconds") == 30);
        assert(run(nullptr) == 7 && !state.text.count("startup_notice"));
    }
    // Play profile, implicit: no args.txt (or one without any port option) -> g2c's GXM line through
    // the same selectors, fixed game ticks with a 30 FPS cap before the user's arguments, quiet receipts.
    fixedTicks = -1;
    assert(run(nullptr) == 7); checkClocks(true, false);
    // Features: primitives, compact colours, resident (15) and the 75 % render size (64).
    assert(state.text.at("play_profile") == "on" && state.gpuBackend == 1 && state.gpuFeatures == 79u + PlayGxmAdditions);
    assert(state.selections == (std::map<std::string, int>{{"stream", 1}, {"shadow", 1}, {"small", 1},
        {"uncached", 1}, {"gx", 1}, {"lazy_plan", 1}, {"static", 1}, {"gx_thread", 1}, {"pipeline_fast", 1}}));
    assert(state.bundleFeatures == TWV_BUNDLE_CORE && state.memoryProfile == 2 && state.quiet);
    assert(state.events.at("gx_thread_main_affinity_result") == 0);
    assert(fixedTicks == 2 && state.events.at("fixed_game_ticks") == 2);
    assert(std::vector<std::string>(state.gameArgs.begin() + 5, state.gameArgs.end()) ==
        (std::vector<std::string>{"--cvar", "video.maxFrameRate=30"}));
    assert(state.fastShadow == FastShadowCollectPlay &&
           state.text.at("fast_shadow_collect_default") == twv::vita::FastShadowCollectNames[FastShadowCollectPlay]);
    std::vector<int> painter(std::begin(twv::vita::FastPainterPlay), std::end(twv::vita::FastPainterPlay));
    painter[twv::vita::FastUnseenMap] = twv::vita::FastOff; // the minimap is shown
    assert(state.fastPainter == painter);
    // A typed choice of a GXM addition wins over the profile's: off stays off, verify adds its bit.
    const struct { const char* name; const char* on; const char* off; std::uint32_t bit; } additions[] = {
        {"pipeline-memo", "on", "off", GpuBits::FeaturePipelineMemo},
        {"uniform-direct", "on", "off", GpuBits::FeatureUniformDirect},
        {"draw-merge", "on", "off", GpuBits::FeatureDrawMerge},
        {"texgen", "all", "fit", GpuBits::FeatureTexgenAll},
        {"shared-scales", "on", "off", GpuBits::FeatureSharedScales},
        {"screen-copy", "on", "off", GpuBits::FeatureScreenCopy},
        {"map-palette", "on", "off", GpuBits::FeatureMapPalette},
        {"leaf-instances", "on", "off", GpuBits::FeatureLeafInstances}};
    std::uint32_t added = 0;
    for (const auto& addition : additions) {
        const std::string option = std::string("--vita-gxm-") + addition.name + "=";
        assert(run((option + addition.on).c_str()) == 7 && state.text.at("play_profile") == "on" &&
               state.gpuFeatures == 79u + PlayGxmAdditions);
        assert(run((option + addition.off).c_str()) == 7 && state.text.at("play_profile") == "on" &&
               state.gpuFeatures == 79u + PlayGxmAdditions - addition.bit);
        added += addition.bit;
    }
    assert(added == PlayGxmAdditions && std::size(additions) == std::size(PlayGxmOptions));
    assert(run("--vita-gxm-uniform-direct=verify --vita-gxm-draw-merge=verify --vita-gxm-texgen=fit") == 7 &&
           state.text.at("play_profile") == "on" && state.gpuFeatures == 79u + PlayGxmAdditions +
           GpuBits::FeatureUniformDirectVerify + GpuBits::FeatureDrawMergeVerify - GpuBits::FeatureTexgenAll);
    // The light loop is not the profile's, and keeps it.
    assert(run("--vita-gxm-light-loop=on") == 7 && state.text.at("play_profile") == "on" &&
           state.gpuFeatures == 79u + PlayGxmAdditions + GpuBits::FeatureLightLoop);
    // Without the profile none of them is asked for.
    assert(run("--vita-profile=off") == 7 && !state.gpuFeatures && state.discReads == 0 && state.shaderCache == -1 &&
           state.compilerMemory == -1);
    // --vita-fast-<name> is not a renderer choice: the implicit profile stays on.
    fixedTicks = -1;
    assert(run("--vita-fast-gx-wake=verify") == 7 && state.text.at("play_profile") == "on");
    assert(state.fastPainter.size() == twv::vita::FastPainterOptionCount &&
           state.fastPainter[twv::vita::FastGxWake] == 2 && state.selections.at("gx_thread") == 1);
    assert(state.fastPainter[twv::vita::FastStaticDl] == twv::vita::FastPainterPlay[twv::vita::FastStaticDl]);
    // --vita-fast-shadow-collect is not a renderer choice: the implicit profile stays on.
    fixedTicks = -1;
    assert(run("--vita-fast-shadow-collect=verify --stage R_SP01,4,2,0") == 7 && state.text.at("play_profile") == "on");
    assert(state.fastShadow == 2 && state.text.at("fast_shadow_collect_requested") == "verify" && fixedTicks == 2);
    assert(state.selections.at("gx_thread") == 1 && state.gameArgs.back() == "R_SP01,4,2,0");
    // --vita-import-saves leaves the implicit profile on too.
    assert(run("--vita-import-saves=off") == 7 && state.text.at("play_profile") == "on" && state.saveImport == 0);
    assert(run("--vita-profile=off --vita-fast-shadow-collect=on") == 7 && state.fastShadow == 1);
    assert(state.text.at("play_profile") == "off" && state.selections.empty());
    // --vita-fast-<name>: every switch selected once, the play profile's default unless typed.
    assert(int(state.fastActors.size()) == twv::vita::FastActorSwitchCount && state.fastActors.at(0) == 0);
    fixedTicks = -1;
    assert(run("--vita-fast-obstacle=verify --stage R_SP01,4,2,0") == 7 && state.text.at("play_profile") == "on");
    assert(state.fastActors.at(twv::vita::FastObstacle) == 2 &&
           state.fastActors.at(twv::vita::FastSearch) == FastActorPlay[twv::vita::FastSearch]);
    constexpr int lastSwitch = twv::vita::FastActorSwitchCount - 1;
    assert(state.text.at("fast_actor") == std::string(twv::vita::FastActorSwitchNames[lastSwitch]) + "=" +
           twv::vita::FastActorModeNames[FastActorPlay[lastSwitch]] + " (default)");
    fixedTicks = -1;
    const std::string typed = std::string("--stage R_SP01,4,2,0 --vita-fast-search=on --vita-fast-") +
        twv::vita::FastActorSwitchNames[lastSwitch] + "=verify";
    assert(run(typed.c_str()) == 7 && state.fastActors.at(twv::vita::FastObstacle) == FastActorPlay[0] &&
           state.fastActors.at(twv::vita::FastSearch) == 1 && state.fastActors.at(lastSwitch) == 2 &&
           state.text.at("fast_actor") == std::string(twv::vita::FastActorSwitchNames[lastSwitch]) + "=verify");
    // --vita-fast-new: one mode for the switches new in this version, a typed one apart, the others as ever.
    for (int mode = 0; mode < 3; ++mode) {
        fixedTicks = -1;
        const std::string all = std::string("--vita-fast-new=") + twv::vita::FastModeNames[mode] +
            " --vita-fast-joints=verify --vita-fast-hud=off --vita-fast-search=off";
        assert(run(all.c_str()) == 7 && state.text.at("play_profile") == "on");
        int actors = 0, painters = 0;
        for (int which = 0; which < twv::vita::FastActorSwitchCount; ++which) {
            const bool isNew = which >= twv::vita::FastGdBlocks;
            assert(state.fastActors.at(which) == (which == twv::vita::FastJoints ? 2 : which == twv::vita::FastSearch ? 0 :
                                                  isNew ? mode : FastActorPlay[which]));
            // On without the option, all but obstacle, which waits for a reason of its own.
            assert(isNew == twv::vita::fastActorIsNew(which) && FastActorPlay[which] == (which != twv::vita::FastObstacle));
            actors += isNew;
        }
        for (unsigned option = 0; option < twv::vita::FastPainterOptionCount; ++option) {
            const bool isNew = twv::vita::fastPainterIsNew(option);
            assert(twv::vita::FastPainterPlay[option] == twv::vita::FastOn);
            // hud is typed off in this line; unseen-map is off because the minimap is shown.
            assert(state.fastPainter[option] == (option == twv::vita::FastHud || option == twv::vita::FastUnseenMap ? 0 :
                                                 isNew ? mode : twv::vita::FastPainterPlay[option]));
            painters += isNew;
        }
        assert(actors == 13 && painters == 8);
    }
    fixedTicks = -1;
    for (const char* bad : {"--vita-fast-new", "--vita-fast-new=", "--vita-fast-new=ON", "--vita-fast-new=1",
                            "--vita-fast-new=on --vita-fast-new=on", "--vita-fast-new=o"})
        checkRejected(run(bad));
    for (const char* bad : {"--vita-fast-obstacle=ON", "--vita-fast-obstacle=", "--vita-fast-obstacle",
                            "--vita-fast-obstacle=on --vita-fast-obstacle=off"})
        checkRejected(run(bad));
    fixedTicks = -1;
    assert(run("--stage R_SP01,4,2,0 --cvar video.maxFrameRate=20") == 7 && state.text.at("play_profile") == "on");
    assert(fixedTicks == 2 && std::vector<std::string>(state.gameArgs.begin() + 5, state.gameArgs.end()) ==
        (std::vector<std::string>{"--cvar", "video.maxFrameRate=30", "--stage", "R_SP01,4,2,0", "--cvar",
                                  "video.maxFrameRate=20"}));
    // Clocks, exit timers, receipts and diagnostics left in args.txt keep the implicit profile.
    fixedTicks = -1;
    assert(run("--vita-clocks=legacy444") == 7); checkClocks(true, true);
    assert(state.text.at("play_profile") == "on" && state.gpuBackend == 1 && state.gpuFeatures == 79u + PlayGxmAdditions);
    assert(state.selections.at("gx_thread") == 1 && state.quiet && fixedTicks == 2);
    assert(std::vector<std::string>(state.gameArgs.begin() + 5, state.gameArgs.end()) ==
        (std::vector<std::string>{"--cvar", "video.maxFrameRate=30"}));
    // A typed render size keeps the profile and wins over its 75 %: 100 % adds no feature, 67 % adds 128.
    fixedTicks = -1;
    assert(run("--vita-gxm-scale=100") == 7 && state.text.at("play_profile") == "on" && state.gpuFeatures == 15u + PlayGxmAdditions);
    fixedTicks = -1;
    assert(run("--vita-gxm-scale=67") == 7 && state.text.at("play_profile") == "on" && state.gpuFeatures == 143u + PlayGxmAdditions);
    fixedTicks = -1;
    assert(run("--vita-exit-after=60 --vita-shader-capture=on --vita-receipts=full --stage R_SP01,4,2,0") == 7);
    assert(state.text.at("play_profile") == "on" && state.selections.at("capture") == 1);
    assert(state.selections.at("static") == 1 && state.gpuBackend == 1 && !state.quiet && fixedTicks == 2);
    // The shader compiler reload test switch keeps the profile, and is written to the receipts.
    fixedTicks = -1;
    assert(run("--vita-shader-compiler-reload=5") == 7 && state.text.at("play_profile") == "on");
    assert(state.compilerReload == 5 && state.compilerFail == 0 && state.events.at("shader_compiler_reload_requested") == 5);
    assert(!state.events.count("shader_compiler_fail_requested"));
    assert(state.gpuBackend == 1 && state.gpuFeatures == 79u + PlayGxmAdditions && fixedTicks == 2);
    // fail:N (injected compiler failures) the same way, with its own receipt.
    fixedTicks = -1;
    assert(run("--vita-shader-compiler-reload=fail:7") == 7 && state.text.at("play_profile") == "on");
    assert(state.compilerReload == 7 && state.compilerFail == 1 && state.events.at("shader_compiler_fail_requested") == 7);
    assert(!state.events.count("shader_compiler_reload_requested") && state.gpuBackend == 1 && fixedTicks == 2);
    // Refused without the GXM backend: vitaGL compiles through its own copy of the compiler.
    for (const char* bad : {"--vita-profile=off --vita-shader-compiler-reload=5",
                            "--vita-gpu=vgl --vita-shader-compiler-reload=fail:3"}) {
        checkRejected(run(bad));
        assert(state.compilerReload == -1);
    }
    // The compiler heap test switch the same way, alone and with fail:N in the same run.
    fixedTicks = -1;
    assert(run("--vita-shader-compiler-heap=6") == 7 && state.text.at("play_profile") == "on");
    assert(state.compilerHeap == 6 && state.events.at("shader_compiler_heap_requested") == 6 && state.compilerReload == -1);
    assert(state.compilerMemory == -1 && !state.events.count("shader_compiler_memory_requested")); // its own memory: no pool
    assert(state.gpuBackend == 1 && state.gpuFeatures == 79u + PlayGxmAdditions && fixedTicks == 2);
    fixedTicks = -1;
    assert(run("--vita-shader-compiler-reload=fail:7 --vita-shader-compiler-heap=4") == 7);
    assert(state.text.at("play_profile") == "on" && state.compilerHeap == 4 && state.compilerReload == 7);
    assert(state.compilerFail == 1 && state.events.at("shader_compiler_fail_requested") == 7);
    assert(state.events.at("shader_compiler_heap_requested") == 4 && state.gpuBackend == 1 && fixedTicks == 2);
    assert(run("--vita-shader-compiler-heap=64 --vita-shader-compiler-reload=3") == 7);
    assert(state.compilerHeap == 64 && state.compilerReload == 3 && state.compilerFail == 0);
    for (const char* bad : {"--vita-profile=off --vita-shader-compiler-heap=6",
                            "--vita-gpu=vgl --vita-shader-compiler-heap=8"}) {
        checkRejected(run(bad));
        assert(state.compilerHeap == -1);
    }
    // The compiler's pool and the shaders' one file are the play profile's, unless typed.
    fixedTicks = -1;
    assert(run("--vita-shader-compiler-heap=verify --vita-shader-cache=off") == 7 && state.text.at("play_profile") == "on");
    assert(state.compilerMemory == 2 && state.shaderCache == 0 && state.compilerHeap == -1 && fixedTicks == 2);
    assert(state.events.at("shader_compiler_memory_requested") == 2 && state.events.at("shader_cache_requested") == 0);
    assert(state.gpuBackend == 1 && state.gpuFeatures == 79u + PlayGxmAdditions);
    assert(run("--vita-shader-compiler-heap=pool --vita-shader-compiler-reload=3") == 7 && state.compilerMemory == 1 &&
           state.compilerReload == 3 && state.shaderCache == ShaderCachePlay);
    assert(run("--vita-shader-cache=on --vita-shader-compiler-heap=newlib") == 7 && state.compilerMemory == 0 &&
           state.shaderCache == 1);
    assert(run("--vita-shader-cache=pack") == 7 && state.shaderCache == 2 && state.text.at("play_profile") == "on");
    assert(run(nullptr) == 7 && state.compilerMemory == CompilerMemoryPlay && state.shaderCache == ShaderCachePlay &&
           state.events.at("shader_compiler_memory_requested") == 1 && state.events.at("shader_cache_requested") == 2);
    for (const char* bad : {"--vita-profile=off --vita-shader-compiler-heap=pool", "--vita-gpu=vgl --vita-shader-cache=off",
                            "--vita-shader-compiler-heap=pool --vita-shader-compiler-heap=6",
                            "--vita-shader-compiler-heap=6 --vita-shader-compiler-heap=pool",
                            "--vita-shader-compiler-heap=pool --vita-shader-compiler-heap=pool",
                            "--vita-shader-compiler-heap=Pool", "--vita-shader-cache=", "--vita-shader-cache=0", "--vita-shader-cache=2",
                            "--vita-shader-cache=off --vita-shader-cache=on"}) {
        checkRejected(run(bad));
        assert(state.compilerMemory == -1 && state.shaderCache == -1);
    }
    // Which shaders the game waits for.
    fixedTicks = -1;
    // The disc image read directly unless asked otherwise.
    assert(run(nullptr) == 7 && state.discReads == DiscReadsPlay && state.text.at("disc_reads_mode") == "direct (default)");
    assert(run("--vita-disc-reads=direct") == 7 && state.discReads == 1 && state.text.at("disc_reads_mode") == "direct" &&
           state.text.at("play_profile") == "on");
    assert(run("--vita-disc-reads=stdio") == 7 && state.discReads == 0 && state.text.at("disc_reads_mode") == "stdio");
    for (const char* bad : {"--vita-disc-reads", "--vita-disc-reads=", "--vita-disc-reads=on",
                            "--vita-disc-reads=direct --vita-disc-reads=direct"})
        checkRejected(run(bad));
    assert(run("--vita-shader-wait=entry") == 7 && state.text.at("play_profile") == "on" && state.shaderWait == 1 &&
           state.events.at("shader_wait_requested") == 1 && state.gpuFeatures == 79u + PlayGxmAdditions && fixedTicks == 2);
    assert(run("--vita-shader-wait=never --vita-shader-cache=off") == 7 && state.shaderWait == 2 && state.shaderCache == 0);
    assert(run("--vita-shader-wait=always") == 7 && state.shaderWait == 0);
    assert(run(nullptr) == 7 && state.shaderWait == -1 && !state.events.count("shader_wait_requested"));
    for (const char* bad : {"--vita-profile=off --vita-shader-wait=entry", "--vita-gpu=vgl --vita-shader-wait=never",
                            "--vita-shader-wait=", "--vita-shader-wait=on",
                            "--vita-shader-wait=entry --vita-shader-wait=entry"}) {
        checkRejected(run(bad));
        assert(state.shaderWait == -1);
    }
    // --vita-os-forget keeps the play profile too, alone and beside another test switch; not typed,
    // Dusklight keeps its default (on) and no receipt is written.
    fixedTicks = -1;
    assert(run("--vita-os-forget=count") == 7 && state.text.at("play_profile") == "on");
    assert(state.osForget == 1 && state.text.at("os_forget_requested") == "count");
    assert(state.gpuBackend == 1 && state.gpuFeatures == 79u + PlayGxmAdditions && fixedTicks == 2);
    fixedTicks = -1;
    assert(run("--vita-shader-compiler-heap=6 --vita-os-forget=off") == 7 && state.text.at("play_profile") == "on");
    assert(state.osForget == 2 && state.text.at("os_forget_requested") == "off" && state.compilerHeap == 6);
    assert(fixedTicks == 2);
    assert(run(nullptr) == 7 && state.osForget == -1 && !state.text.count("os_forget_requested"));
    // A renderer, GPU backend or feature choice, or --vita-ticks, turns it off (the old all-off defaults
    // for everything not chosen, full receipts).
    fixedTicks = -1;
    assert(run("--vita-gx-thread=on --stage R_SP01,4,2,0") == 7);
    assert(state.text.at("play_profile") == "off (renderer or GPU options given)" && state.selections.size() == 1);
    assert(!state.gpuCalled && !state.quiet && fixedTicks == -1 && state.gameArgs.size() == 7);
    assert(run("--vita-gpu=vgl") == 7 && state.text.at("play_profile") == "off (renderer or GPU options given)");
    assert(state.selections.empty() && state.gpuBackend == 0 && !state.quiet && fixedTicks == -1);
    assert(run("--vita-ticks=frames") == 7 && state.text.at("play_profile") == "off (--vita-ticks given)");
    assert(state.selections.empty() && !state.gpuCalled && !state.quiet && fixedTicks == -1);
    // Explicit: diagnostics allowed, renderer or backend choices refused; ticks and receipts overridable.
    assert(run("--vita-profile=play --vita-shader-capture=on --vita-exit-after=60 --stage R_SP01,4,2,0") == 7);
    assert(state.text.at("play_profile") == "on (explicit)" && state.selections.at("capture") == 1);
    assert(state.selections.at("static") == 1 && state.gpuBackend == 1 && !state.quiet && fixedTicks == 2);
    assert(tickPacing == TickPacingPlay);
    fixedTicks = -1;
    assert(run("--vita-profile=play --vita-ticks=frames") == 7 && fixedTicks == -1 && state.gameArgs.size() == 5);
    assert(tickPacing == 0);
    // single: fixed ticks, at most one per loop (emulator A/B runs), with the same frame cap.
    fixedTicks = -1;
    assert(run("--vita-profile=play --vita-ticks=single") == 7 && fixedTicks == 1 && tickPacing == TickPacingPlay);
    assert(state.events.at("fixed_game_ticks") == 1 && state.text.at("play_profile") == "on (explicit)");
    assert(std::vector<std::string>(state.gameArgs.begin() + 5, state.gameArgs.end()) ==
        (std::vector<std::string>{"--cvar", "video.maxFrameRate=30"}));
    assert(run("--vita-ticks=single") == 7 && state.text.at("play_profile") == "off (--vita-ticks given)");
    assert(run("--vita-profile=play --vita-receipts=quiet") == 7 && state.quiet);
    assert(state.quietFrames == 0);
    assert(run("--vita-profile=play --vita-receipts=brief") == 7 && state.quiet && state.quietFrames == 90);
    assert(state.subframePull); // the play profile renders the sound in small steps
    assert(state.presentBg == 1 && state.particlePalette == 1); // and has both of these on
    assert(run("--vita-profile=play --vita-fast-present-bg=off --vita-fast-particle-palette=off") == 7 &&
           state.presentBg == 0 && state.particlePalette == 0);
    assert(run("--vita-profile=play --vita-audio-pull=frame") == 7 && !state.subframePull);
    // The sound's core is a player's choice (CapUnlocker): alone on the line it leaves the play profile on.
    assert(run("--vita-audio-core=3") == 7 && state.audioCore3 && state.text.at("play_profile") == "on");
    assert(run("--vita-audio-core=2") == 7 && !state.audioCore3 && state.text.at("play_profile") == "on");
    assert(run("--vita-profile=off") == 7 && !state.subframePull && state.presentBg == 0 && state.particlePalette == 0);
    assert(run("--vita-profile=off --stage R_SP01,4,2,0") == 7 && state.text.at("play_profile") == "off");
    assert(state.selections.empty() && !state.gpuCalled && state.gameArgs.size() == 7);
    for (const char* bad : {"--vita-profile=play --vita-gx-thread=on", "--vita-profile=play --vita-gpu=vgl",
                            "--vita-profile=maybe", "--vita-profile=off --vita-profile=off", "--vita-receipts=loud",
                            "--vita-ticks=sometimes", "--vita-ticks=fixed --vita-ticks=fixed",
                            "--vita-audio-core=4", "--vita-audio-core=3 --vita-audio-core=3",
                            "--vita-ticks=single --vita-ticks=single", "--vita-ticks=fixed --vita-ticks=single",
                            "--vita-fast-shadow-collect=maybe", "--vita-fast-shadow-collect=",
                            "--vita-fast-shadow-collect=on --vita-fast-shadow-collect=on"})
        checkRejected(run(bad));
    // --vita-tick-pacing: the profile's choice unless typed; only with fixed ticks; not a renderer option.
    tickPacing = -1;
    assert(run(nullptr) == 7 && tickPacing == TickPacingPlay && state.events.at("tick_pacing") == TickPacingPlay);
    for (const int on : {0, 1}) {
        assert(run(on ? "--vita-tick-pacing=on" : "--vita-tick-pacing=off") == 7 && tickPacing == on);
        assert(state.events.at("tick_pacing") == on && state.text.at("play_profile") == "on" && fixedTicks == 2);
    }
    assert(run("--vita-ticks=fixed --vita-tick-pacing=on") == 7 && tickPacing == 1);
    assert(run("--vita-ticks=fixed") == 7 && tickPacing == 0);
    assert(run("--vita-ticks=frames") == 7 && tickPacing == 0 && state.events.at("tick_pacing") == 0);
    assert(run("--vita-profile=off --vita-tick-pacing=off") == 7 && tickPacing == 0);
    for (const char* bad : {"--vita-tick-pacing", "--vita-tick-pacing=", "--vita-tick-pacing=verify",
                            "--vita-tick-pacing=on --vita-tick-pacing=on", "--vita-ticks=frames --vita-tick-pacing=on",
                            "--vita-profile=off --vita-tick-pacing=on"})
        checkRejected(run(bad));
    // --vita-frame-overlap: on by default with the play profile (selected like a typed =on), off
    // without it (no selector call); on/off keep the implicit profile and are selected after its GX
    // worker, before the game; on needs the worker; a bad or repeated value fails.
    assert(run(nullptr) == 7 && state.overlap == 1 &&
           state.text.at("frame_overlap_requested") == "default on (play profile)");
    {
        const auto thread = std::find(state.calls.begin(), state.calls.end(), "gx_thread");
        const auto overlap = std::find(state.calls.begin(), state.calls.end(), "frame_overlap");
        const auto game = std::find(state.calls.begin(), state.calls.end(), "game");
        assert(thread < overlap && overlap < game);
    }
    assert(run("--vita-profile=off") == 7 && state.overlap == -1 && state.text.at("frame_overlap_requested") == "default off");
    assert(run("--vita-gx-thread=on") == 7 && state.overlap == -1 && state.text.at("frame_overlap_requested") == "default off");
    fixedTicks = -1;
    assert(run("--vita-frame-overlap=on --stage R_SP01,4,2,0") == 7 && state.text.at("play_profile") == "on");
    assert(state.overlap == 1 && state.text.at("frame_overlap_requested") == "on" && fixedTicks == 2);
    assert(state.selections.at("gx_thread") == 1 && state.gpuFeatures == 79u + PlayGxmAdditions && state.quiet);
    {
        const auto thread = std::find(state.calls.begin(), state.calls.end(), "gx_thread");
        const auto overlap = std::find(state.calls.begin(), state.calls.end(), "frame_overlap");
        const auto game = std::find(state.calls.begin(), state.calls.end(), "game");
        assert(thread < overlap && overlap < game);
    }
    assert(std::vector<std::string>(state.gameArgs.begin() + 5, state.gameArgs.end()) ==
        (std::vector<std::string>{"--cvar", "video.maxFrameRate=30", "--stage", "R_SP01,4,2,0"}));
    assert(run("--vita-frame-overlap=off") == 7 && state.overlap == 0 && state.text.at("play_profile") == "on");
    assert(state.text.at("frame_overlap_requested") == "off");
    assert(run("--vita-gx-thread=on --vita-frame-overlap=on") == 7 && state.overlap == 1);
    assert(state.text.at("play_profile") == "off (renderer or GPU options given)");
    assert(run("--vita-profile=off --vita-frame-overlap=off") == 7 && state.overlap == 0);
    // verify: mode 2, same requirements.
    assert(run("--vita-frame-overlap=verify") == 7 && state.overlap == 2 && state.text.at("play_profile") == "on");
    assert(state.text.at("frame_overlap_requested") == "verify");
    for (const char* bad : {"--vita-profile=off --vita-frame-overlap=on", "--vita-gx-thread=off --vita-frame-overlap=on",
                            "--vita-frame-overlap=maybe", "--vita-frame-overlap=on --vita-frame-overlap=on",
                            "--vita-profile=off --vita-frame-overlap=verify", "--vita-frame-overlap=verify --vita-frame-overlap=verify",
                            "--vita-frame-overlap=on --vita-frame-overlap=verify", "--vita-frame-overlap=verify --vita-frame-overlap=on"})
        checkRejected(run(bad));
    // Never implicit for a sequence run: vitaGL reference lines stay vitaGL.
    writeFile("ux0:data/twilight-vita/sequence.txt", "o1: --stage F_SP103,1,3,-1\n");
    std::filesystem::remove("ux0:data/twilight-vita/sequence_state.txt");
    assert(run(nullptr) == 7 && !state.quiet && state.text.at("play_profile") == "off (sequence run)");
    assert(state.selections.empty() && !state.gpuCalled);
    std::filesystem::remove("ux0:data/twilight-vita/sequence.txt");
    std::filesystem::remove("ux0:data/twilight-vita/sequence_state.txt");
    // vita_settings.json (the settings page): its render size replaces the profile's 75 %, never a
    // typed size; the page is told what is in force and what the file held.
    writeFile(SettingsFile, "{\"renderScale\": 50}");
    assert(run(nullptr) == 7 && state.text.at("play_profile") == "on" && state.gpuFeatures == 15u + 256u + PlayGxmAdditions);
    assert(state.text.at("render_scale_source") == "vita_settings.json" && state.text.at("vita_settings") == "read");
    assert(state.configured && state.inForce.renderScale == 50 && state.stored.renderScaleSet &&
           state.stored.renderScale == 50 && state.disc == "GZ2P01");
    assert(run("--vita-gxm-scale=100") == 7 && state.gpuFeatures == 15u + PlayGxmAdditions && state.inForce.renderScale == 100);
    assert(state.text.at("render_scale_source") == "args" && state.stored.renderScale == 50);
    assert(run("--vita-gxm-scale=67") == 7 && state.gpuFeatures == 143u + PlayGxmAdditions && state.inForce.renderScale == 67);
    // A renderer choice turns the profile off; the file's size waits for the profile.
    assert(run("--vita-gpu=vgl") == 7 && state.gpuBackend == 0 && state.inForce.renderScale == 100);
    assert(state.text.at("render_scale_source") == "default (vita_settings.json applies with the play profile only)");
    // The minimap: shown with the play profile, its path sent (unseen-map off), also with an older version's
    // file, which has no key for it; the file's choice hides it; a typed unseen-map wins and the page cannot change it.
    assert(run(nullptr) == 7 && minimapChoosable == 1 && state.inForce.minimap && !state.stored.minimapSet &&
           state.fastPainter[twv::vita::FastUnseenMap] == twv::vita::FastOff && state.text.at("unseen-map") == "unseen-map=off (default)");
    writeFile(SettingsFile, "{\"minimap\": false}");
    assert(run(nullptr) == 7 && minimapChoosable == 1 && !state.inForce.minimap && state.stored.minimapSet &&
           state.fastPainter[twv::vita::FastUnseenMap] == twv::vita::FastOn && state.text.at("unseen-map") == "unseen-map=on (settings)");
    assert(run("--vita-fast-unseen-map=on") == 7 && minimapChoosable == 0 && !state.inForce.minimap &&
           state.fastPainter[twv::vita::FastUnseenMap] == twv::vita::FastOn);
    assert(run("--vita-gpu=vgl") == 7 && minimapChoosable == 0 && !state.inForce.minimap &&
           state.fastPainter[twv::vita::FastUnseenMap] == twv::vita::FastOff);
    writeFile(SettingsFile, "{\"renderScale\": 100, \"performance\": \"battery\"}");
    assert(run(nullptr) == 7 && state.gpuFeatures == 15u + PlayGxmAdditions && state.inForce.renderScale == 100);
    checkClocks(false, false);
    assert(state.inForce.batterySaver && state.text.at("clock_mode_source") == "vita_settings.json");
    // A sequence run (bench lines) ignores the file: the profile's 75 % and 444 MHz, as without it.
    writeFile("ux0:data/twilight-vita/sequence.txt", "b1: --vita-profile=play --stage F_SP103,0,23,-1\n");
    std::filesystem::remove("ux0:data/twilight-vita/sequence_state.txt");
    writeFile(SettingsFile, "{\"renderScale\": 50, \"performance\": \"battery\", \"showFps\": true}");
    assert(run(nullptr) == 7 && state.text.at("play_profile") == "on (explicit)" && state.gpuFeatures == 79u + PlayGxmAdditions);
    checkClocks(true, false);
    assert(state.text.at("vita_settings") == "ignored (sequence run)" && state.text.at("render_scale_source") == "default");
    // None of them is in force, but the page gets the file's, so a change there keeps the others.
    assert(state.stored.any_set() && !state.inForce.showFps && state.inForce.renderScale == 75);
    writeFile(SettingsFile, "{\"minimap\": false}");
    std::filesystem::remove("ux0:data/twilight-vita/sequence_state.txt");
    assert(run(nullptr) == 7 && !state.stored.minimap && state.inForce.minimap && minimapChoosable == 1 &&
           state.fastPainter[twv::vita::FastUnseenMap] == twv::vita::FastOff);
    std::filesystem::remove("ux0:data/twilight-vita/sequence.txt");
    std::filesystem::remove("ux0:data/twilight-vita/sequence_state.txt");
    std::filesystem::remove(SettingsFile);
    std::filesystem::current_path(previous);
    std::filesystem::remove_all(root);
    std::puts("clock_entry_test: implicit play profile unless renderer/GPU choices or --vita-ticks (clocks, timers, diagnostics kept), explicit with diagnostics only, never for sequence runs; fixed ticks, frame cap before user args, quiet receipts; vita_settings.json below args.txt, ignored by sequence runs passed");
    return 0;
#endif
    // vita_settings.json (the settings page) below args.txt: its performance mode applies when
    // --vita-clocks is not typed (not "explicit"); bad values are ignored; a sequence run ignores it.
    writeFile(SettingsFile, "{\"performance\": \"battery\", \"renderScale\": 50, \"showFps\": true, \"openGesture\": \"front\"}");
    assert(run(nullptr) == 7); checkClocks(false, false);
    assert(state.text.at("vita_settings") == "read" && state.text.at("clock_mode_source") == "vita_settings.json");
    assert(state.text.at("render_scale_source") == "default (vita_settings.json applies with the play profile only)");
    assert(state.configured && state.inForce.batterySaver && state.inForce.showFps && state.inForce.renderScale == 100);
    assert(state.inForce.gesture == twv::vita::OpenGesture::Front && state.stored.renderScaleSet && state.stored.renderScale == 50);
    assert(run("--vita-clocks=legacy444") == 7); checkClocks(true, true);
    assert(state.text.at("clock_mode_source") == "args" && !state.inForce.batterySaver && state.stored.batterySaver);
    writeFile(SettingsFile, "{\"performance\": \"normal\"}");
    assert(run("--vita-clocks=system") == 7); checkClocks(false, true);
    assert(run(nullptr) == 7); checkClocks(true, false);
    writeFile(SettingsFile, "{\"renderScale\": 33, \"performance\": \"turbo\", \"openGesture\": \"rear\"}");
    assert(run(nullptr) == 7); checkClocks(true, false);
    assert(state.text.at("vita_settings") == "read (values ignored)" && state.events.at("vita_settings_ignored_values") == 2);
    assert(state.text.at("clock_mode_source") == "default" && state.stored.gestureSet && !state.stored.renderScaleSet);
    writeFile(SettingsFile, std::string(5000, ' '));
    assert(run(nullptr) == 7); checkClocks(true, false);
    assert(state.text.at("vita_settings") == "unreadable or too large; ignored" && !state.stored.any_set());
    writeFile(SettingsFile, "{\"performance\": \"battery\"}");
    writeFile("ux0:data/twilight-vita/sequence.txt", "s1: --stage F_SP103,1,3,-1\n");
    std::filesystem::remove("ux0:data/twilight-vita/sequence_state.txt");
    assert(run(nullptr) == 7); checkClocks(true, false);
    assert(state.text.at("vita_settings") == "ignored (sequence run)" && !state.inForce.batterySaver);
    std::filesystem::remove("ux0:data/twilight-vita/sequence.txt");
    std::filesystem::remove("ux0:data/twilight-vita/sequence_state.txt");
    std::filesystem::remove(SettingsFile);
    assert(run(nullptr) == 7 && state.text.at("vita_settings") == "none" && state.disc == "GZ2P01");
    assert(run(nullptr) == 7); checkClocks(true, false); assert(state.gameArgs.size() == 5);
    assert(state.exitAfter == 0 && !state.events.count("sequence_index") && !state.events.count("sequence_complete"));
    // No play profile in this build: the fast shadow collection is off unless chosen.
    assert(state.fastShadow == 0 && state.text.at("fast_shadow_collect_default") == "off");
    assert(state.fastPainter == std::vector<int>(twv::vita::FastPainterOptionCount, 0));
    assert(run("--vita-fast-static-dl=on --vita-fast-gx-wake=verify") == 7);
    assert(state.fastPainter[twv::vita::FastGxWake] == 2 && state.fastPainter[twv::vita::FastStaticDl] == 1);
    for (const char* bad : {"--vita-fast-gx-wake=ON", "--vita-fast-static-dl=onx",
                            "--vita-fast-gx-wake=off --vita-fast-gx-wake=on"})
        checkRejected(run(bad));
    assert(run("--vita-fast-shadow-collect=on --vita-clocks=system") == 7); checkClocks(false, true);
    assert(state.fastShadow == 1 && state.text.at("fast_shadow_collect_requested") == "on" && state.gameArgs.size() == 5);
    for (const char* bad : {"--vita-fast-shadow-collect=ON", "--vita-fast-shadow-collect=onx",
                            "--vita-fast-shadow-collect=off --vita-fast-shadow-collect=verify"})
        checkRejected(run(bad));
    // --vita-import-saves: auto unless off, passed on before the game starts, never a game argument.
    assert(run(nullptr) == 7 && state.saveImport == 1 && state.text.at("save_import_mode") == "default auto");
    assert(run("--vita-import-saves=off --vita-clocks=system") == 7); checkClocks(false, true);
    assert(state.saveImport == 0 && state.text.at("save_import_mode") == "off" && state.gameArgs.size() == 5);
    assert(run("--vita-import-saves=auto") == 7 && state.saveImport == 1 && state.text.at("save_import_mode") == "auto");
    for (const char* bad : {"--vita-import-saves=on", "--vita-import-saves=", "--vita-import-saves=OFF",
                            "--vita-import-saves=off --vita-import-saves=auto"})
        checkRejected(run(bad));
    assert(run("--vita-clocks=system") == 7); checkClocks(false, true);
    assert(run("--vita-clocks=legacy444") == 7); checkClocks(true, true);
    assert(run("--stage R_SP01,4,2,0 --vita-clocks=legacy444 --spawn 1") == 7);
    checkClocks(true, true);
    assert(std::vector<std::string>(state.gameArgs.begin() + 5, state.gameArgs.end()) ==
        (std::vector<std::string>{"--stage", "R_SP01,4,2,0", "--spawn", "1"}));
    assert(run("--vita-stream-decode=on --vita-clocks=legacy444 --vita-opt-bundle=on "
               "--vita-compact-st=off --vita-memory-pools=ram64 --vita-small-packets=on "
               "--vita-uncached-staging=off --vita-neon-compare=on --vita-shadow-image-skip=off "
               "--vita-vertex-cull=on --vita-sparse-spans=off") == 7);
    checkClocks(true, true);
    assert(state.gameArgs.size() == 5 && state.bundleFeatures == 6 && state.memoryProfile == 2);
    assert(state.selections == (std::map<std::string, int>{{"stream", 1}, {"neon", 1}, {"shadow", 0},
        {"cull", 1}, {"sparse", 0}, {"small", 1}, {"uncached", 0}}));
    assert(run("--vita-clocks=legacy444 --vita-gx-decode=on --stage R_SP01,4,2,0") == 7);
    checkClocks(true, true);
    assert(state.selections.at("gx") == 1 && state.text.at("gx_decode_requested") == "on");
    assert(state.gameArgs.size() == 7);
    for(const char* bad : {"--vita-gx-decode", "--vita-gx-decode=ON",
                          "--vita-clocks=legacy444 --vita-gx-decode=on --vita-gx-decode=off"})
        checkRejected(run(bad));
    checkRejected(run("--vita-clocks=legacy444 --vita-gx-decode=on", true, true, false));
    assert(run("--vita-clocks=legacy444 --vita-lazy-vertex-plan=on --stage R_SP01,4,2,0") == 7);
    checkClocks(true,true);
    assert(state.selections.at("lazy_plan")==1&&state.text.at("lazy_vertex_plan_requested")=="on");
    assert(state.gameArgs.size()==7);
    assert(run("--vita-lazy-vertex-plan=off")==7);checkClocks(true,false);
    assert(state.selections.at("lazy_plan")==0&&state.gameArgs.size()==5);
    for(const char* bad:{"--vita-lazy-vertex-plan","--vita-lazy-vertex-plan=", "--vita-lazy-vertex-plan=ON",
                        "--vita-lazy-vertex-plan=1","--vita-lazy-vertex-plan=onx",
                        "--vita-clocks=legacy444 --vita-lazy-vertex-plan=on --vita-lazy-vertex-plan=off"})
        checkRejected(run(bad));
    checkRejected(run("--vita-clocks=legacy444 --vita-lazy-vertex-plan=on",true,true,false));
    checkRejected(run("--vita-lazy-vertex-plan-extra=on")); // another name, and no option has it
    assert(state.text.at("args_error")=="no such option in this version");
    for (const char* bad : {"--vita-clocks", "--vita-clocks=", "--vita-clocks=444",
                            "--vita-clocks=System", "--vita-clocks=system=legacy444",
                            "--vita-clocks=legacy444 --vita-clocks=system",
                            "--vita-clocks=system --vita-clocks=system",
                            "--vita-clocks=legacy444 --vita-clocks=legacy444",
                            "--vita-clocks=legacy444 --vita-opt-bundle=invalid",
                            "--vita-opt-bundle=invalid --vita-clocks=legacy444",
                            "--vita-clocks=legacy444 --vita-stream-decode=on --vita-stream-decode=off",
                            "--vita-clocks=legacy444 --vita-benchmark=unknown"}) checkRejected(run(bad));
    checkRejected(run("--vita-clocks=legacy444", true, false));
    checkRejected(run("--vita-clocks=legacy444 --vita-stream-decode=on", true, true, false));
    std::string tooMany = "--vita-clocks=legacy444";
    for (unsigned i = 0; i < 26; ++i) tooMany += " x";
    assert(run(tooMany.c_str()) == 7); checkClocks(true, true);
    assert(state.gameArgs.size() == 31);
    tooMany += " x";
    checkRejected(run(tooMany.c_str()));
    checkRejected(run((std::string("--vita-clocks=legacy444 ") + std::string(512, ' ')).c_str()));
    assert(run(std::string(511, ' ').c_str()) == 7); checkClocks(true, false);
    assert(run("--vita-clocks=legacy444", false) == 2);
    assert(state.nativeCalls.empty() && state.gameCalls == 0 && state.text.count("no_disc"));
    // Game-owned option semantics are validated once by the original game.
    // Their result is preserved; the port consumes only its own clock option.
    assert(run("--game-owned-option --vita-clocks=legacy444", true, true, true, 23) == 23);
    checkClocks(true, true); assert(state.gameArgs.back() == "--game-owned-option");
    checkRejected(run("--vita-clocks-extra=system"));
    // T3 static geometry: a three-way start-up choice, passed to the renderer, not to the game.
    assert(run("--vita-static-geometry=verify --stage R_SP01,4,2,0") == 7); checkClocks(true, false);
    assert(state.selections.at("static") == 2 && state.text.at("static_geometry_requested") == "verify");
    assert(state.gameArgs.size() == 7);
    assert(run("--stage R_SP01,4,2,0") == 7);
    assert(!state.selections.count("static") && state.text.at("static_geometry_requested") == "default off");
    for (const char* bad : {"--vita-static-geometry=1", "--vita-static-geometry=on --vita-static-geometry=off"})
        checkRejected(run(bad));
    checkRejected(run("--vita-static-geometry=on", true, true, false));
    // T2 GX worker thread: selected for Aurora, and the game thread pinned after the clocks.
    assert(run("--vita-gx-thread=on --stage R_SP01,4,2,0") == 7); checkClocks(true, false);
    assert(state.selections.at("gx_thread") == 1 && state.text.at("gx_thread_requested") == "on");
    assert(state.events.at("gx_thread_main_affinity_result") == 0 && state.gameArgs.size() == 7);
    {
        const auto pin = std::find(state.calls.begin(), state.calls.end(), "pin_main");
        const auto lastClock = std::find(state.calls.rbegin(), state.calls.rend(), "get_gpu_xbar");
        const auto game = std::find(state.calls.begin(), state.calls.end(), "game");
        assert(pin != state.calls.end() && lastClock.base() <= pin && pin < game);
    }
    assert(run("--vita-gx-thread=off") == 7); checkClocks(true, false);
    assert(state.selections.at("gx_thread") == 0 && !state.events.count("gx_thread_main_affinity_result"));
    assert(run("") == 7 && state.text.at("gx_thread_requested") == "default off");
    for (const char* bad : {"--vita-gx-thread=1", "--vita-gx-thread=on --vita-gx-thread=on"}) checkRejected(run(bad));
    checkRejected(run("--vita-gx-thread=on", true, true, false));
    // Shader source capture: a renderer start-up choice, never passed to the game.
    assert(run("--vita-shader-capture=on") == 7 && state.selections.at("capture") == 1);
    assert(state.text.at("shader_capture_requested") == "on" && state.gameArgs.size() == 5);
    checkRejected(run("--vita-shader-capture=yes"));
    // NEON decode: three-way renderer choice.
    assert(run("--vita-neon-decode=verify") == 7 && state.selections.at("neon_decode") == 2);
    assert(state.text.at("neon_decode_requested") == "verify" && state.gameArgs.size() == 5);
    checkRejected(run("--vita-neon-decode=fast"));
    // Fast pipeline lookup: three-way renderer choice.
    assert(run("--vita-pipeline-fast=verify") == 7 && state.selections.at("pipeline_fast") == 2);
    assert(state.text.at("pipeline_fast_requested") == "verify" && state.gameArgs.size() == 5);
    assert(run("") == 7 && state.text.at("pipeline_fast_requested") == "default off");
    for (const char* bad : {"--vita-pipeline-fast=1", "--vita-pipeline-fast=on --vita-pipeline-fast=off"})
        checkRejected(run(bad));
    // Exit timer: consumed by the port, never passed to the game.
    assert(run("--vita-exit-after=90 --stage R_SP01,4,2,0") == 7); checkClocks(true, false);
    assert(state.exitAfter == 90 && state.events.at("run_exit_after_requested_s") == 90);
    assert(std::vector<std::string>(state.gameArgs.begin() + 5, state.gameArgs.end()) ==
        (std::vector<std::string>{"--stage", "R_SP01,4,2,0"}));
    for (const char* bad : {"--vita-exit-after", "--vita-exit-after=", "--vita-exit-after=9",
                            "--vita-exit-after=3601", "--vita-exit-after=90s", "--vita-exit-after=-5",
                            "--vita-exit-after=90 --vita-exit-after=90"}) checkRejected(run(bad));
    // A misspelt option is refused: the run would pass for the one without it.
    for (const char* bad : {"--vita-", "--vita-no-such-option=on", "--vita-fast-nothing=on", "--vita-gxm-shared-scale=on",
                            "--stage R_SP01,4,2,0 --vita-profil=play"}) {
        checkRejected(run(bad));
        assert(state.text.at("args_error") == "no such option in this version");
    }
    // A sequence file runs its lines in order, one per launch, then args.txt again.
    writeFile("ux0:data/twilight-vita/sequence.txt",
        "# T1\r\nhouse-off: --vita-clocks=system --stage R_SP01,4,2,0\r\n\n"
        "  outside-on:   --vita-exit-after=95 --stage F_SP103,1,3,-1  \n--spawn 2\n");
    std::filesystem::remove("ux0:data/twilight-vita/sequence_state.txt");
    assert(run("--vita-clocks=system --args-file-only") == 7); checkClocks(false, true);
    assert(state.text.at("sequence_label") == "house-off");
    assert(state.events.at("sequence_index") == 0 && state.events.at("sequence_count") == 3);
    assert(state.events.at("sequence_state_saved") == 1 && state.exitAfter == 0);
    assert(std::vector<std::string>(state.gameArgs.begin() + 5, state.gameArgs.end()) ==
        (std::vector<std::string>{"--stage", "R_SP01,4,2,0"}));
    assert(run("--vita-clocks=system --args-file-only") == 7); checkClocks(true, false);
    assert(state.text.at("sequence_label") == "outside-on" && state.events.at("sequence_index") == 1);
    assert(state.exitAfter == 95);
    assert(std::vector<std::string>(state.gameArgs.begin() + 5, state.gameArgs.end()) ==
        (std::vector<std::string>{"--stage", "F_SP103,1,3,-1"}));
    assert(run("--vita-clocks=system --args-file-only") == 7); checkClocks(true, false);
    assert(state.text.at("sequence_label").empty() && state.events.at("sequence_index") == 2);
    assert(std::vector<std::string>(state.gameArgs.begin() + 5, state.gameArgs.end()) ==
        (std::vector<std::string>{"--spawn", "2"}));
    assert(run("--vita-clocks=system --args-file-only") == 7); checkClocks(false, true);
    assert(state.events.at("sequence_complete") == 3 && !state.events.count("sequence_index"));
    assert(state.gameArgs.back() == "--args-file-only");
    writeFile("ux0:data/twilight-vita/sequence_state.txt", "garbage");
    assert(run("--vita-clocks=system") == 7); assert(state.events.at("sequence_index") == 0);
    // "chain" alone on a line, anywhere: a run that ends itself starts the next one, the last one does not. As
    // people type it: capitals, a ':', a comment, an editor's UTF-8 mark.
    const std::string three = "a: --vita-exit-after=90\nb: --vita-exit-after=91\nc: --vita-exit-after=92\n";
    for (const std::string& text : {"chain\n" + three, three + "  chain \r\n", "Chain\n" + three, "chain:\n" + three,
                                    "chain # all of it\n" + three, "CHAIN:  #x\n" + three,
                                    "\xEF\xBB\xBF" "chain\n" + three, "\xEF\xBB\xBF" + three + "chain"}) {
        writeFile("ux0:data/twilight-vita/sequence.txt", text);
        std::filesystem::remove("ux0:data/twilight-vita/sequence_state.txt");
        for (unsigned i = 0; i < 3; ++i) {
            assert(run("--vita-clocks=system") == 7 && state.events.at("sequence_index") == i);
            assert(state.events.at("sequence_count") == 3 && state.exitAfter == 90 + i && state.exitNext == (i < 2));
        }
        assert(run("--vita-exit-after=93") == 7 && state.events.at("sequence_complete") == 3);
        assert(state.exitAfter == 93 && !state.exitNext);
    }
    writeFile("ux0:data/twilight-vita/sequence.txt", "a: --vita-exit-after=90\nb: --vita-exit-after=91\nchain: --vita-exit-after=92\n");
    std::filesystem::remove("ux0:data/twilight-vita/sequence_state.txt");
    for (unsigned i = 0; i < 3; ++i) assert(run(nullptr) == 7 && state.exitAfter == 90 + i && !state.exitNext);
    assert(state.text.at("sequence_label") == "chain");
    // A run without a time limit (it ends by the input script's "quit") hands over too.
    writeFile("ux0:data/twilight-vita/sequence.txt", "chain\na: --spawn 1\nb: --spawn 2\n");
    std::filesystem::remove("ux0:data/twilight-vita/sequence_state.txt");
    assert(run(nullptr) == 7 && state.exitAfter == 0 && state.exitNext && !state.events.count("run_exit_after_requested_s"));
    assert(run(nullptr) == 7 && state.exitAfter == 0 && !state.exitNext);
    // What the state file says before the mark of its list, which is always there.
    const auto stateFile = [] {
        std::ifstream file("ux0:data/twilight-vita/sequence_state.txt", std::ios::binary);
        const std::string text(std::istreambuf_iterator<char>(file), {});
        const auto mark = text.find(" #");
        assert(mark != std::string::npos && text.size() == mark + 11 && text.back() == '\n');
        return text.substr(0, mark);
    };
    // Another list starts at its first run, wherever the one before was; the same one goes on.
    assert(stateFile() == "2" && run("--spawn 9") == 7 && state.events.at("sequence_complete") == 2);
    writeFile("ux0:data/twilight-vita/sequence.txt", "chain\na: --spawn 1\nb: --spawn 3\n");
    assert(run(nullptr) == 7 && state.events.at("sequence_index") == 0 && state.text.count("sequence_state_older"));
    assert(run(nullptr) == 7 && state.events.at("sequence_index") == 1 && !state.text.count("sequence_state_older"));
    // A position written by hand says nothing of the list.
    writeFile("ux0:data/twilight-vita/sequence_state.txt", "1\r\n");
    assert(run(nullptr) == 7 && state.events.at("sequence_index") == 1);
    // A run that asks for another build: it is started and finds the same run; the state keeps its place.
    writeFile("ux0:data/twilight-vita/sequence.txt",
              "chain\na: --vita-exit-after=90\nb: --vita-build=pgo --vita-exit-after=91\nc: --vita-exit-after=92 --vita-build=eboot\n");
    std::filesystem::remove("ux0:data/twilight-vita/sequence_state.txt");
    assert(run(nullptr) == 7 && state.exitAfter == 90 && state.exitNext && state.started.empty());
    assert(state.text.at("build_name") == "eboot" && stateFile() == "1");
    assert(run(nullptr) == 100 && state.started == "app0:pgo.bin" && state.gameCalls == 0 && stateFile() == "1 pgo");
    assert(!state.events.count("sequence_index"));
    // Started for this run and still not that build (a package put together wrong): one error, then the next run.
    checkRejected(run(nullptr)); assert(state.started.empty() && stateFile() == "2" && state.errorNext);
    // The build's own name in the option: nothing to start.
    assert(run(nullptr) == 7 && state.exitAfter == 92 && !state.exitNext && state.started.empty() && stateFile() == "3");
    assert(state.gameArgs.back() != "--vita-build=eboot");
    // The system refuses: the error is shown, and the next launch takes the next run.
    writeFile("ux0:data/twilight-vita/sequence_state.txt", "1");
    state.refused = true;
    checkRejected(run(nullptr)); assert(state.started == "app0:pgo.bin" && state.events.at("sequence_build_failed") == -5);
    assert(stateFile() == "2" && state.errorNext);
    state.refused = false;
    // That mark in a file another list left: this list's first run starts its build.
    writeFile("ux0:data/twilight-vita/sequence_state.txt", "1 pgo #00000000\n");
    assert(run(nullptr) == 7 && state.events.at("sequence_index") == 0 && state.started.empty());
    // Another run's or another build's mark does not count as started.
    for (const char* mark : {"1 pg", "1 pgo2", "1pgo", "1", "1  pgo"}) {
        writeFile("ux0:data/twilight-vita/sequence_state.txt", mark);
        assert(run(nullptr) == 100 && state.started == "app0:pgo.bin" && stateFile() == "1 pgo");
    }
    for (const char* bad : {"--vita-build", "--vita-build=", "--vita-build=../x", "--vita-build=PGO", "--vita-build=abcdefghijklmnop",
                            "--vita-build=pgo --vita-build=pgo"}) {
        writeFile("ux0:data/twilight-vita/sequence.txt", std::string("a: ") + bad + "\nb: --vita-exit-after=90\n");
        std::filesystem::remove("ux0:data/twilight-vita/sequence_state.txt");
        checkRejected(run(nullptr)); assert(state.started.empty() && stateFile() == "1" && !state.errorNext);
        assert(run(nullptr) == 7 && state.exitAfter == 90);
    }
    writeFile("ux0:data/twilight-vita/sequence.txt", std::string(4097, '#'));
    checkRejected(run("--vita-clocks=system"));
    // A line that is too long is one run's problem: the next launch takes the next run, a chain by itself.
    for (const bool chain : {false, true}) {
        writeFile("ux0:data/twilight-vita/sequence.txt",
                  std::string("x: ") + std::string(520, 'a') + "\ny: --vita-exit-after=90\n" + (chain ? "chain\n" : ""));
        writeFile("ux0:data/twilight-vita/sequence_state.txt", "0");
        checkRejected(run("--vita-clocks=system")); assert(state.errorNext == chain);
        assert(run("--vita-clocks=system") == 7 && state.exitAfter == 90 && !state.exitNext);
    }
    writeFile("ux0:data/twilight-vita/sequence.txt", "only: --vita-clocks=bad");
    writeFile("ux0:data/twilight-vita/sequence_state.txt", "0");
    checkRejected(run("--vita-clocks=system"));
    std::filesystem::remove("ux0:data/twilight-vita/sequence.txt");
    std::filesystem::remove("ux0:data/twilight-vita/sequence_state.txt");
    // Start-up screens (runtime/startup_check.hpp): the file the option came from, and the option.
    writeFile("ux0:data/twilight-vita/sequence.txt", "only: --vita-ticks=sometimes");
    writeFile("ux0:data/twilight-vita/sequence_state.txt", "0");
    checkRejected(run(nullptr));
    assert(state.text.at("screen_title") == "Problem in sequence.txt" &&
           state.text.at("screen_path") == "ux0:data/twilight-vita/sequence.txt");
    std::filesystem::remove("ux0:data/twilight-vita/sequence.txt");
    std::filesystem::remove("ux0:data/twilight-vita/sequence_state.txt");
    checkRejected(run("--stage R_SP01,4,2,0 --vita-build=pgo")); // only a sequence's run can ask for a build
    assert(state.started.empty() && !state.errorNext);
    checkRejected(run("--stage R_SP01,4,2,0 --vita-ticks=sometimes"));
    assert(state.text.at("screen_title") == "Problem in args.txt" &&
           state.text.at("screen_path") == "ux0:data/twilight-vita/args.txt" &&
           state.text.at("screen_problem") == "--vita-ticks needs fixed, frames or single, once.");
    // The disc, checked before anything else: missing (disc-like files in the folder are named), too
    // short to read, not a disc, the other regions Dusklight accepts, another game, cut short.
    // (The search reads .iso/.ciso/.gcz images itself; the hint names files it does not take.)
    folder = {"notes.txt", "game.iso.txt", "Zelda.nkit", "game.iso.zip"};
    assert(run("--vita-clocks=system", false) == 2 && state.gameCalls == 0 && state.nativeCalls.empty());
    assert(state.text.at("startup_screen") == "disc_missing" && state.text.count("no_disc") &&
           state.text.at("disc_similar_files") == "game.iso.txt, Zelda.nkit" &&
           state.text.at("screen_path") == "ux0:data/twilight-vita/game.iso");
    folder.clear();
    discImage = "host fixture";
    assert(run(nullptr) == 2 && state.text.at("startup_screen") == "disc_unreadable");
    discImage = std::string(0x3000, 'x');
    assert(run(nullptr) == 2 && state.text.at("startup_screen") == "disc_not_gamecube");
    discImage = gameCubeImage("GZ2E01");
    assert(run("--vita-clocks=system") == 7 && state.text.at("disc_id") == "GZ2E01" &&
           state.events.at("disc_tested_on_vita") == 0);
    discImage = gameCubeImage("GALE01");
    assert(run(nullptr) == 2 && state.text.at("startup_screen") == "disc_wrong_game");
    discImage = gameCubeImage("GZ2P01").substr(0, 0x2900); // ends inside its only file
    assert(run(nullptr) == 2 && state.text.at("startup_screen") == "disc_truncated" &&
           state.events.at("disc_needed_bytes") == 0x3000);
    discImage = gameCubeImage("GZ2P01");
    assert(run("--vita-clocks=system") == 7 && state.text.at("disc_check") == "ok" &&
           state.events.at("disc_tested_on_vita") == 1 && !state.text.count("startup_screen"));
    // The search's own problems, each on its screen: a format it only names, a damaged CISO, NKit, a
    // Wii disc, a Twilight Princess revision Dusklight does not take; the chosen CISO's files then
    // read through its container (here the plain fixture).
    const struct { int status; const char* format; const char* detail; const char* screen; } searchProblems[] = {
        {TWV_DISC_UNSUPPORTED_FORMAT, "RVZ", "RVZ disc images are not supported by the Vita build", "disc_container"},
        {TWV_DISC_UNSUPPORTED_FORMAT, "CISO", "CISO file size mismatch", "disc_damaged"},
        {TWV_DISC_UNSUPPORTED_FORMAT, "NKit", "NKit images are not supported", "disc_nkit"},
        {TWV_DISC_WRONG_DISC, "ISO", "a Wii disc; the Vita reads the GameCube disc", "disc_wii"},
        {TWV_DISC_WRONG_DISC, "ISO", "GZ2P01 disc 0 revision 1; Dusklight accepts disc 0 revision 0", "disc_wrong_game"},
        {TWV_DISC_UNREADABLE, "", "the file is empty", "disc_unreadable"},
        {TWV_DISC_UNREADABLE, "", "not a file", "disc_not_a_file"},
        {TWV_DISC_NOT_GAMECUBE, "unknown", "no GameCube disc magic", "disc_not_gamecube"},
    };
    for (const auto& problem : searchProblems) {
        discStatus = problem.status; discFormat = problem.format; discDetail = problem.detail;
        assert(run(nullptr) == 2 && state.gameCalls == 0 && state.text.at("startup_screen") == problem.screen &&
               state.text.at("screen_path") == "ux0:data/twilight-vita/game.iso");
    }
    assert(state.text.at("disc_detail") == "no GameCube disc magic");
    discStatus = TWV_DISC_OK; discDetail = "";
    discFormat = "CISO";
    assert(run("--vita-clocks=system") == 7 && state.text.at("disc_check") == "ok" && state.text.at("disc_format") == "CISO");
    discImage = gameCubeImage("GZ2P01").substr(0, 0x2900);
    assert(run(nullptr) == 2 && state.text.at("startup_screen") == "disc_truncated");
    discImage = gameCubeImage("GZ2P01");
    discFormat = "ISO";
    // Language and confirm button (runtime/player_settings.hpp; the disc is the fake GZ2P01).
    // English with no choice anywhere: Dusklight's default, nothing added.
    systemLanguage = -1; systemEnter = -1;
    assert(run("--vita-clocks=system") == 7 && state.gameArgs.size() == 5 && confirmCircle == 0);
    assert(state.text.at("language") == "english (default)" && state.events.at("game_language_override") == 0);
    assert(state.text.at("confirm_button") == "cross (default system, unread)");
    // The console in Brazilian Portuguese with circle as Enter: Spanish, A on circle.
    systemLanguage = 17; systemEnter = 0;
    assert(run("--vita-clocks=system --stage R_SP01,4,2,0") == 7 && confirmCircle == 1);
    assert(std::vector<std::string>(state.gameArgs.begin() + 5, state.gameArgs.end()) ==
        (std::vector<std::string>{"--cvar", "game.language=3", "--stage", "R_SP01,4,2,0"}));
    assert(state.text.at("language") == "spanish (system)" && state.events.at("system_language") == 17);
    assert(state.text.at("confirm_button") == "circle (default system, console circle)");
    // args.txt wins over the console; config.json's own language is left to Dusklight.
    assert(run("--vita-language=it --vita-confirm=cross") == 7 && confirmCircle == 0);
    assert(state.gameArgs.size() == 7 && state.gameArgs[6] == "game.language=4");
    assert(state.text.at("confirm_button") == "cross (args cross)");
    writeFile("ux0:data/twilight-vita/config.json",
              "{\n    \"backend.isoPath\": \"ux0:data/twilight-vita/game.iso\",\n    \"game.language\": 1,\n"
              "    \"vita.confirmButton\": \"cross\"\n}");
    assert(run("--vita-clocks=system") == 7 && state.gameArgs.size() == 5 && confirmCircle == 0);
    assert(state.text.at("language") == "german (config)" && state.text.at("confirm_button") == "cross (config cross)");
    assert(run("--vita-language=system") == 7 && state.gameArgs[6] == "game.language=3");
    // A save the card refused to put in config.json's place: the same choices, read under its temporary
    // name (patches/dusklight/0101); with both files there, config.json's.
    std::filesystem::rename("ux0:data/twilight-vita/config.json", "ux0:data/twilight-vita/.config.json.tmp");
    assert(run("--vita-clocks=system") == 7 && state.gameArgs.size() == 5 && confirmCircle == 0);
    assert(state.text.at("language") == "german (config)" && state.text.at("confirm_button") == "cross (config cross)");
    writeFile("ux0:data/twilight-vita/config.json",
              "{\n    \"game.language\": 2,\n    \"vita.confirmButton\": \"circle\"\n}");
    assert(run("--vita-clocks=system") == 7 && state.gameArgs.size() == 5 && confirmCircle == 1);
    assert(state.text.at("language") == "french (config)" && state.text.at("confirm_button") == "circle (config circle)");
    std::filesystem::remove("ux0:data/twilight-vita/.config.json.tmp");
    std::filesystem::remove("ux0:data/twilight-vita/config.json");
    systemLanguage = -1; systemEnter = -1;
    for (const char* bad : {"--vita-language=portuguese", "--vita-language=en --vita-language=de",
                            "--vita-confirm=square", "--vita-confirm=cross --vita-confirm=circle",
                            "--vita-disc-read-test=0", "--vita-disc-read-test=2000",
                            "--vita-shader-compiler-reload=0", "--vita-shader-compiler-reload=1001",
                            "--vita-shader-compiler-reload=", "--vita-shader-compiler-reload=4x",
                            "--vita-shader-compiler-reload=2 --vita-shader-compiler-reload=2",
                            "--vita-shader-compiler-reload=fail:", "--vita-shader-compiler-reload=fail:0",
                            "--vita-shader-compiler-reload=fail:1001", "--vita-shader-compiler-reload=fail5",
                            "--vita-shader-compiler-reload=fail:2x",
                            "--vita-shader-compiler-reload=3 --vita-shader-compiler-reload=fail:3"}) {
        checkRejected(run(bad));
        assert(state.compilerReload == -1);
    }
    for (const char* bad : {"--vita-shader-compiler-heap=3", "--vita-shader-compiler-heap=65",
                            "--vita-shader-compiler-heap=0", "--vita-shader-compiler-heap=",
                            "--vita-shader-compiler-heap=6x", "--vita-shader-compiler-heap=+6",
                            "--vita-shader-compiler-heap=-6", "--vita-shader-compiler-heap=6MiB",
                            "--vita-shader-compiler-heap=6 --vita-shader-compiler-heap=6",
                            "--vita-shader-compiler-heap=6 --vita-shader-compiler-heap=8"}) {
        checkRejected(run(bad));
        assert(state.compilerHeap == -1 && state.compilerReload == -1);
    }
    // --vita-cpu-counters=off|on in every build; the console may refuse and the game starts all the same.
    cpuCounterCalls = 0;
    assert(run(nullptr) == 7 && run("--vita-cpu-counters=off") == 7 && cpuCounterCalls == 0);
    assert(run("--vita-cpu-counters=on") == 7 && cpuCounterCalls == 1 && state.text.at("cpu_counters") == "on");
    cpuCounterResult = -1;
    assert(run("--vita-cpu-counters=on") == 7 && cpuCounterCalls == 2 && state.text.at("cpu_counters") == "refused");
    cpuCounterResult = 0;
    for (const char* bad : {"--vita-cpu-counters=", "--vita-cpu-counters=ON", "--vita-cpu-counters=1",
                            "--vita-cpu-counters=on --vita-cpu-counters=off"})
        checkRejected(run(bad)), assert(cpuCounterCalls == 2);
    // --vita-os-forget=on|count|off in every build and with any renderer (the side tables are the
    // game's): the three words, once, nothing else.
    assert(run("--vita-os-forget=on") == 7 && state.osForget == 0 && state.text.at("os_forget_requested") == "on");
    assert(run("--vita-profile=off --vita-os-forget=count") == 7 && state.osForget == 1);
    assert(run("--vita-clocks=legacy444 --vita-os-forget=off") == 7 && state.osForget == 2);
    for (const char* bad : {"--vita-os-forget=", "--vita-os-forget=ON", "--vita-os-forget=counts",
                            "--vita-os-forget=of", "--vita-os-forget=1", "--vita-os-forget=on,off",
                            "--vita-os-forget=on --vita-os-forget=on", "--vita-os-forget=on --vita-os-forget=off"}) {
        checkRejected(run(bad));
        assert(state.osForget == -1);
    }
#if TWV_VITA_BENCHMARK
    assert(run("--vita-clocks=legacy444 --vita-benchmark=C1-FIGHT") == 7);
    checkClocks(true, true); assert(state.benchmarkCalls == 1 && state.gameArgs.size() == 5);
    checkRejected(run("--vita-benchmark=C1-FIGHT --vita-clocks=legacy444 --vita-benchmark=C1-FIGHT"));
#else
    checkRejected(run("--vita-clocks=legacy444 --vita-benchmark=C1-FIGHT"));
#endif
    std::filesystem::current_path(previous);
    std::filesystem::remove_all(root);
    std::puts("clock_entry_test: real entry preserves game/renderer CLI; validates port options before clocks; signed receipts and benchmark build variants passed");
}
