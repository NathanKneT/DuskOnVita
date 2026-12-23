// --vita-fast-<name> (fast_painter.hpp). The selection happens on the game thread before game_main;
// the frame hook runs on the game thread after each painter.
#include "runtime/fast_painter.hpp"
#include "runtime/fast_mist.hpp"
#include "runtime/fast_shape_mtx.hpp"
#include "runtime/map_key.hpp"
#include "runtime/telemetry.hpp"

#include <atomic>
#include <cstdio>

// patches/aurora/0020 (fifo.cpp): the wake mode in use and its counts (worker signals, worker sleeps,
// waiter signals, waiter sleeps, lost wakeups). Weak: absent in a build without the GX worker.
extern "C" int twv_gx_fast_wake_stats(uint32_t* counts, unsigned n) noexcept __attribute__((weak));
// patches/aurora/0021 (GXDispList.cpp): the static list cache's mode and counts (calls from the cache,
// map lookups, verified calls, mismatches).
extern "C" int twv_gx_fast_static_dl_stats(uint32_t* counts, unsigned n) noexcept __attribute__((weak));

// patches/aurora/0023 (regs.cpp): the gen-mode switch's mode and counts (writes short-circuited,
// verify candidates, decode mismatches, pipeline rebuilds checked, rebuilds that gave another pipeline).
extern "C" int twv_gx_fast_gen_mode_stats(uint32_t* counts, unsigned n) noexcept __attribute__((weak));

// patches/aurora/0025 (regs.cpp): the reg-repeats switch's mode and counts (BP writes not decoded,
// light loads not decoded, BP mismatches, light mismatches).
extern "C" int twv_gx_fast_reg_repeats_stats(uint32_t* counts, unsigned n) noexcept __attribute__((weak));

// patches/aurora/0026 (command_processor.cpp): the draw-runs switch's mode and counts (runs, draws
// joined, verify candidates, verify mismatches).
extern "C" int twv_gx_fast_draw_runs_stats(uint32_t* counts, unsigned n) noexcept __attribute__((weak));

// patches/aurora/0027 (command_processor.cpp, measurement only): what ended each look ahead (8
// reasons for runs, 8 for draws that stayed alone), then the runs by size (quads, triangles).
extern "C" void twv_gx_fast_draw_runs_census(uint32_t* counts, unsigned n) noexcept __attribute__((weak));

// patches/aurora/0034 (command_processor.cpp), --vita-fast-shape-mtx=verify: matrix pairs compared, different.
extern "C" void twv_gx_pn_mtx_checks(uint32_t* counts) noexcept __attribute__((weak));

// gfx_vgl/pipeline_fast.cpp, --vita-fast-pipeline-regs: its mode and counts (pipelines found by registers,
// of those looked up by the config too, register sets seen, sets held now, draws before every register
// was written, checks that gave another pipeline).
extern "C" int twv_vita_pipeline_regs_stats(uint32_t* counts, unsigned n) noexcept __attribute__((weak));

// patches/aurora/0037 (regs.cpp): the lazy-regs switch's mode and counts (registers that waited, registers
// decoded, times they were, registers decoded once more by verify, mismatches).
extern "C" int twv_gx_fast_lazy_regs_stats(uint32_t* counts, unsigned n) noexcept __attribute__((weak));

// gfx_vgl/backend.cpp: 1 while the backend drops every draw into an offscreen framebuffer.
extern "C" int twv_vita_offscreen_draws_dropped(void) __attribute__((weak));

// gfx_vgl/gpu_common.cpp: the clock, for the minimap's game-thread time.
extern "C" uint64_t twv_vgl_time_us(void) __attribute__((weak));

namespace {
uint32_t sUnseenMaps = 0; // maps left out (on) or that would have been (verify)
uint32_t sMinimapsSent = 0; // minimap passes whose path was sent (the minimap drawn)
int sMinimapChoosable = 0; // the settings page's Minimap entry may change unseen-map
int sModes[twv::vita::FastPainterOptionCount] = {};
constexpr unsigned ReceiptFrames = 300;
unsigned sFrames = 0;
uint32_t sLostReported = 0, sMismatchReported = 0, sGenModeReported = 0, sRegRepeatsReported = 0,
         sDrawRunsReported = 0, sLazyRegsReported = 0;

// The minimap's passes on the game thread since the last receipts: how many, their time and the longest.
uint64_t sMinimapStart = 0, sMinimapUs = 0;
uint32_t sMinimapPasses = 0, sMinimapMaxUs = 0;
// map-cache (patches/dusklight/0090): game thread, but the notes come from the GX worker.
twv::vita::MapKey sMapKey;
uint32_t sMapId = 0, sMapHits = 0, sMapMisses[twv::vita::MapMissCount] = {};
std::atomic<uint32_t> sMapNotes[twv::vita::MapCacheNoteCount];
std::atomic<bool> sMapLost{false};
uint32_t sMapDiffersReported = 0;
uint32_t map_differs() {
    return sMapNotes[twv::vita::MapCachePictureDiffers].load(std::memory_order_relaxed) +
           sMapNotes[twv::vita::MapCacheColoursDiffer].load(std::memory_order_relaxed);
}
void minimap_receipts() {
    // Only once a minimap path was sent (with the play profile and the Minimap entry off, never).
    if (sMinimapsSent) twv::vita::telemetryEvent("minimap_passes_sent", sMinimapsSent);
    char text[176];
    if (sMinimapPasses) {
        std::snprintf(text, sizeof text, "passes=%lu;us=%llu;us_per_pass=%llu;max_us=%lu", (unsigned long)sMinimapPasses,
                      (unsigned long long)sMinimapUs, (unsigned long long)(sMinimapUs / sMinimapPasses),
                      (unsigned long)sMinimapMaxUs);
        twv::vita::telemetryText("minimap_game_thread", text);
        sMinimapUs = 0;
        sMinimapPasses = sMinimapMaxUs = 0;
    }
    // Verify looks at the map screens' colours too, minimap or not.
    const int cache = sModes[twv::vita::FastMapCache];
    if (cache == twv::vita::FastOff || (!sMinimapsSent && cache != twv::vita::FastVerify)) return;
    twv::vita::telemetryEvent("fast_map_cache_mode", cache);
    twv::vita::telemetryEvent("fast_map_cache_hits", sMapHits);
    int n = 0;
    for (unsigned i = 0; i < twv::vita::MapMissCount; ++i)
        n += std::snprintf(text + n, sizeof text - size_t(n), "%s%s=%lu", i ? ";" : "", twv::vita::MapMissNames[i],
                           (unsigned long)sMapMisses[i]);
    twv::vita::telemetryText("fast_map_cache_misses", text);
    const auto note = [](int what) { return sMapNotes[what].load(std::memory_order_relaxed); };
    twv::vita::telemetryEvent("fast_map_cache_checked", note(twv::vita::MapCacheChecked));
    twv::vita::telemetryEvent("fast_map_cache_picture_mismatches", note(twv::vita::MapCachePictureDiffers));
    twv::vita::telemetryEvent("fast_map_cache_colour_mismatches", note(twv::vita::MapCacheColoursDiffer));
    sMapDiffersReported = map_differs();
}

uint32_t sShadowLists[3]; // patches/dusklight/0066: joined, plain, verify mismatches
uint32_t sLeaves[4]; // patches/dusklight/0082: blocks, original calls, verified, mismatches
uint32_t sLeavesReported = 0;
uint32_t sHud[4]; // patches/dusklight/0086: written once, original calls, verified, mismatches
uint32_t sHudReported = 0;
uint32_t sMist[4]; // patches/dusklight/0106: quads of the first layer, of the second, verified, mismatches
uint32_t sMistReported = 0;
uint32_t sParticles[4]; // patches/dusklight/0109: draws by texture, particles in them, verified, mismatches
uint32_t sParticlesReported = 0;
uint32_t sShapeMtx[3]; // patches/dusklight/0088: groups as one command, their matrix pairs, groups left to the original
uint32_t sShapeMtxReported = 0;
uint32_t shape_mtx_differ() {
    uint32_t checks[2] = {};
    if (twv_gx_pn_mtx_checks) twv_gx_pn_mtx_checks(checks);
    return checks[1];
}
void receipts() {
    if (sModes[twv::vita::FastShapeMtx] != twv::vita::FastOff) {
        uint32_t checks[2] = {};
        if (twv_gx_pn_mtx_checks) twv_gx_pn_mtx_checks(checks);
        twv::vita::telemetryEvent("fast_shape_mtx_mode", sModes[twv::vita::FastShapeMtx]);
        twv::vita::telemetryEvent("fast_shape_mtx_groups", sShapeMtx[0]);
        twv::vita::telemetryEvent("fast_shape_mtx_pairs", sShapeMtx[1]);
        twv::vita::telemetryEvent("fast_shape_mtx_original", sShapeMtx[2]);
        twv::vita::telemetryEvent("fast_shape_mtx_verified", checks[0]);
        twv::vita::telemetryEvent("fast_shape_mtx_mismatches", checks[1]);
        sShapeMtxReported = checks[1];
    }
    if (twv_vita_pipeline_regs_stats && sModes[twv::vita::FastPipelineRegs] != twv::vita::FastOff) {
        uint32_t p[6] = {};
        twv::vita::telemetryEvent("fast_pipeline_regs_mode", twv_vita_pipeline_regs_stats(p, 6));
        twv::vita::telemetryEvent("fast_pipeline_regs_found", p[0]);
        twv::vita::telemetryEvent("fast_pipeline_regs_checked", p[1]);
        twv::vita::telemetryEvent("fast_pipeline_regs_sets", p[2]);
        twv::vita::telemetryEvent("fast_pipeline_regs_held", p[3]);
        twv::vita::telemetryEvent("fast_pipeline_regs_unwritten", p[4]);
        twv::vita::telemetryEvent("fast_pipeline_regs_mismatches", p[5]);
    }
    if (twv_gx_fast_lazy_regs_stats && sModes[twv::vita::FastLazyRegs] != twv::vita::FastOff) {
        uint32_t z[5] = {};
        twv::vita::telemetryEvent("fast_lazy_regs_mode", twv_gx_fast_lazy_regs_stats(z, 5));
        twv::vita::telemetryEvent("fast_lazy_regs_waited", z[0]);
        twv::vita::telemetryEvent("fast_lazy_regs_decoded", z[1]);
        twv::vita::telemetryEvent("fast_lazy_regs_flushes", z[2]);
        twv::vita::telemetryEvent("fast_lazy_regs_verified", z[3]);
        twv::vita::telemetryEvent("fast_lazy_regs_mismatches", z[4]);
        sLazyRegsReported = z[4];
    }
    if (sModes[twv::vita::FastLeaves] != twv::vita::FastOff) {
        twv::vita::telemetryEvent("fast_leaves_mode", sModes[twv::vita::FastLeaves]);
        twv::vita::telemetryEvent("fast_leaves_blocks", sLeaves[0]);
        twv::vita::telemetryEvent("fast_leaves_original", sLeaves[1]);
        twv::vita::telemetryEvent("fast_leaves_verified", sLeaves[2]);
        twv::vita::telemetryEvent("fast_leaves_mismatches", sLeaves[3]);
        sLeavesReported = sLeaves[3];
    }
    if (sModes[twv::vita::FastHud] != twv::vita::FastOff) {
        twv::vita::telemetryEvent("fast_hud_mode", sModes[twv::vita::FastHud]);
        twv::vita::telemetryEvent("fast_hud_blocks", sHud[0]);
        twv::vita::telemetryEvent("fast_hud_original", sHud[1]);
        twv::vita::telemetryEvent("fast_hud_verified", sHud[2]);
        twv::vita::telemetryEvent("fast_hud_mismatches", sHud[3]);
        sHudReported = sHud[3];
    }
    if (sModes[twv::vita::FastMist] != twv::vita::FastOff && (sMist[0] || sMist[2])) { // only where there is mist
        twv::vita::telemetryEvent("fast_mist_mode", sModes[twv::vita::FastMist]);
        twv::vita::telemetryEvent("fast_mist_first_quads", sMist[0]);
        twv::vita::telemetryEvent("fast_mist_second_quads", sMist[1]);
        twv::vita::telemetryEvent("fast_mist_verified", sMist[2]);
        twv::vita::telemetryEvent("fast_mist_mismatches", sMist[3]);
        sMistReported = sMist[3];
    }
    if (sModes[twv::vita::FastParticles] != twv::vita::FastOff) {
        twv::vita::telemetryEvent("fast_particles_mode", sModes[twv::vita::FastParticles]);
        twv::vita::telemetryEvent("fast_particles_draws", sParticles[0]);
        twv::vita::telemetryEvent("fast_particles_joined", sParticles[1]);
        twv::vita::telemetryEvent("fast_particles_verified", sParticles[2]);
        twv::vita::telemetryEvent("fast_particles_mismatches", sParticles[3]);
        sParticlesReported = sParticles[3];
    }
    if (sModes[twv::vita::FastUnseenMap] != twv::vita::FastOff) {
        twv::vita::telemetryEvent("fast_unseen_map_mode", sModes[twv::vita::FastUnseenMap]);
        twv::vita::telemetryEvent("fast_unseen_map_maps", sUnseenMaps);
    }
    minimap_receipts();
    if (twv_gx_fast_gen_mode_stats) {
        uint32_t g[5] = {};
        const int mode = twv_gx_fast_gen_mode_stats(g, 5);
        twv::vita::telemetryEvent("fast_gen_mode_mode", mode);
        twv::vita::telemetryEvent("fast_gen_mode_short", g[0]);
        twv::vita::telemetryEvent("fast_gen_mode_candidates", g[1]);
        twv::vita::telemetryEvent("fast_gen_mode_decode_mismatches", g[2]);
        twv::vita::telemetryEvent("fast_gen_mode_rebuilds_checked", g[3]);
        twv::vita::telemetryEvent("fast_gen_mode_pipeline_mismatches", g[4]);
        sGenModeReported = g[2] + g[4];
    }
    if (sModes[twv::vita::FastShadowLists] != twv::vita::FastOff) {
        twv::vita::telemetryEvent("fast_shadow_lists_mode", sModes[twv::vita::FastShadowLists]);
        twv::vita::telemetryEvent("fast_shadow_lists_joined", sShadowLists[0]);
        twv::vita::telemetryEvent("fast_shadow_lists_plain", sShadowLists[1]);
        twv::vita::telemetryEvent("fast_shadow_lists_mismatches", sShadowLists[2]);
    }
    if (twv_gx_fast_draw_runs_stats && sModes[twv::vita::FastDrawRuns] != twv::vita::FastOff) {
        uint32_t d[4] = {};
        const int mode = twv_gx_fast_draw_runs_stats(d, 4);
        twv::vita::telemetryEvent("fast_draw_runs_mode", mode);
        twv::vita::telemetryEvent("fast_draw_runs_runs", d[0]);
        twv::vita::telemetryEvent("fast_draw_runs_joined", d[1]);
        twv::vita::telemetryEvent("fast_draw_runs_candidates", d[2]);
        twv::vita::telemetryEvent("fast_draw_runs_mismatches", d[3]);
        sDrawRunsReported = d[3];
        if (twv_gx_fast_draw_runs_census) {
            uint32_t c[24] = {};
            twv_gx_fast_draw_runs_census(c, 24);
            // Three lines: a text receipt holds 254 characters.
            static const char* const names[3] = {"fast_draw_runs_ends_run", "fast_draw_runs_ends_alone",
                                                 "fast_draw_runs_sizes"};
            static const char* const formats[3] = {
                "avail=%lu;bp=%lu;xf=%lu;cp=%lu;draw=%lu;other=%lu;limit=%lu;indexed=%lu",
                "avail=%lu;bp=%lu;xf=%lu;cp=%lu;draw=%lu;other=%lu;limit=%lu;indexed=%lu",
                "q4=%lu;q16=%lu;q64=%lu;qmore=%lu;t4=%lu;t16=%lu;t64=%lu;tmore=%lu"};
            for (unsigned g = 0; g < 3; ++g) {
                const uint32_t* v = c + g * 8;
                char text[176];
                std::snprintf(text, sizeof text, formats[g], (unsigned long)v[0], (unsigned long)v[1],
                              (unsigned long)v[2], (unsigned long)v[3], (unsigned long)v[4], (unsigned long)v[5],
                              (unsigned long)v[6], (unsigned long)v[7]);
                twv::vita::telemetryText(names[g], text);
            }
        }
    }
    if (twv_gx_fast_reg_repeats_stats && sModes[twv::vita::FastRegRepeats] != twv::vita::FastOff) {
        uint32_t r[4] = {};
        const int mode = twv_gx_fast_reg_repeats_stats(r, 4);
        twv::vita::telemetryEvent("fast_reg_repeats_mode", mode);
        twv::vita::telemetryEvent("fast_reg_repeats_bp", r[0]);
        twv::vita::telemetryEvent("fast_reg_repeats_lights", r[1]);
        twv::vita::telemetryEvent("fast_reg_repeats_bp_mismatches", r[2]);
        twv::vita::telemetryEvent("fast_reg_repeats_light_mismatches", r[3]);
        sRegRepeatsReported = r[2] + r[3];
    }
    if (twv_gx_fast_static_dl_stats) {
        uint32_t s[4] = {};
        const int mode = twv_gx_fast_static_dl_stats(s, 4);
        twv::vita::telemetryEvent("fast_static_dl_mode", mode);
        twv::vita::telemetryEvent("fast_static_dl_cached", s[0]);
        twv::vita::telemetryEvent("fast_static_dl_map", s[1]);
        twv::vita::telemetryEvent("fast_static_dl_verified", s[2]);
        twv::vita::telemetryEvent("fast_static_dl_mismatches", s[3]);
        sMismatchReported = s[3];
    }
    if (!twv_gx_fast_wake_stats) return;
    uint32_t c[5] = {};
    const int mode = twv_gx_fast_wake_stats(c, 5);
    twv::vita::telemetryEvent("fast_gx_wake_mode", mode);
    twv::vita::telemetryEvent("fast_gx_wake_worker_signals", c[0]);
    twv::vita::telemetryEvent("fast_gx_wake_worker_sleeps", c[1]);
    twv::vita::telemetryEvent("fast_gx_wake_waiter_signals", c[2]);
    twv::vita::telemetryEvent("fast_gx_wake_waiter_sleeps", c[3]);
    twv::vita::telemetryEvent("fast_gx_wake_lost", c[4]);
    sLostReported = c[4];
}
}  // namespace

extern "C" int twv_vita_fast_painter_select(unsigned option, int mode) {
    if (option >= twv::vita::FastPainterOptionCount || mode < twv::vita::FastOff || mode > twv::vita::FastVerify)
        return 0;
    sModes[option] = mode;
    return 1;
}

extern "C" int twv_vita_fast_painter_mode(unsigned option) {
    return option < twv::vita::FastPainterOptionCount ? sModes[option] : 0;
}

extern "C" int twv_gx_fast_wake_mode(void) noexcept {return sModes[twv::vita::FastGxWake];}
extern "C" int twv_gx_fast_static_dl_mode(void) noexcept {return sModes[twv::vita::FastStaticDl];}
extern "C" int twv_gx_fast_gen_mode(void) noexcept {return sModes[twv::vita::FastGenMode];}
extern "C" int twv_gx_fast_reg_repeats(void) noexcept {return sModes[twv::vita::FastRegRepeats];}
extern "C" int twv_gx_fast_draw_runs(void) noexcept {return sModes[twv::vita::FastDrawRuns];}
extern "C" int twv_gx_fast_lazy_regs(void) noexcept {return sModes[twv::vita::FastLazyRegs];}
// patches/dusklight/0066: the shadow-lists switch and its counts.
extern "C" int twv_vita_fast_shadow_lists(void) {return sModes[twv::vita::FastShadowLists];}
extern "C" void twv_vita_shadow_list_note(int what) {
    if (what >= 0 && what < 3) ++sShadowLists[what];
}
// patches/dusklight/0082: the leaves switch and one room's counts.
extern "C" int twv_vita_fast_leaves(void) {return sModes[twv::vita::FastLeaves];}
extern "C" void twv_vita_fast_leaves_note(uint32_t blades, uint32_t original, uint32_t verified,
                                          uint32_t mismatches) {
    sLeaves[0] += blades;
    sLeaves[1] += original;
    sLeaves[2] += verified;
    sLeaves[3] += mismatches;
}
// patches/dusklight/0086: the hud switch and one TEV block's outcome.
extern "C" int twv_vita_fast_hud(void) {return sModes[twv::vita::FastHud];}
extern "C" void twv_vita_fast_hud_note(int what) {
    if (what >= 0 && what < 4) ++sHud[what];
}
// patches/dusklight/0106: the mist switch, and one layer drawn (quads) or compared with the game's own.
extern "C" int twv_vita_fast_mist(void) {return sModes[twv::vita::FastMist];}
extern "C" void twv_vita_fast_mist_note(int layer, uint32_t quads, uint32_t verified, uint32_t mismatches) {
    sMist[layer ? 1 : 0] += quads;
    sMist[2] += verified;
    sMist[3] += mismatches;
}
// patches/dusklight/0109: the particles switch, and one effect drawn by texture, or quads compared.
extern "C" int twv_vita_fast_particles(void) {return sModes[twv::vita::FastParticles];}
extern "C" void twv_vita_fast_particles_note(uint32_t draws, uint32_t particles, uint32_t verified, uint32_t mismatches) {
    sParticles[0] += draws;
    sParticles[1] += particles;
    sParticles[2] += verified;
    sParticles[3] += mismatches;
}
// patches/dusklight/0088: the shape-mtx switch and one group's matrix pairs (0: the original calls kept).
extern "C" int twv_vita_fast_shape_mtx(void) {return sModes[twv::vita::FastShapeMtx];}
extern "C" void twv_vita_fast_shape_mtx_note(unsigned pairs) {
    ++sShapeMtx[pairs ? 0 : 2];
    sShapeMtx[1] += pairs;
}
extern "C" int twv_vita_unseen_map_skip(void) {
    const int mode = sModes[twv::vita::FastUnseenMap];
    if (mode == twv::vita::FastOff || !twv_vita_offscreen_draws_dropped || !twv_vita_offscreen_draws_dropped()) {
        ++sMinimapsSent;
        if (twv_vgl_time_us) sMinimapStart = twv_vgl_time_us();
        return 0;
    }
    ++sUnseenMaps;
    sMinimapStart = 0;
    if (mode == twv::vita::FastOn) return 1;
    ++sMinimapsSent;
    if (twv_vgl_time_us) sMinimapStart = twv_vgl_time_us();
    return 0;
}
extern "C" void twv_vita_minimap_sent(void) {
    if (!sMinimapStart) return; // left out, or no clock
    const uint64_t us = twv_vgl_time_us() - sMinimapStart;
    sMinimapStart = 0;
    ++sMinimapPasses;
    sMinimapUs += us;
    if (us > sMinimapMaxUs) sMinimapMaxUs = uint32_t(us);
}
extern "C" int twv_vita_map_cache_begin(void) {
    if (sModes[twv::vita::FastMapCache] == twv::vita::FastOff) return 0;
    sMapKey.begin();
    return 1;
}
extern "C" void twv_vita_map_cache_add(unsigned part, uint32_t word) { sMapKey.add(part, word); }
extern "C" int twv_vita_map_cache_end(void) {
    const auto answer = sMapKey.end(sMapLost.exchange(false, std::memory_order_relaxed));
    sMapId = answer.id;
    if (answer.same) {
        ++sMapHits;
        return sModes[twv::vita::FastMapCache] == twv::vita::FastVerify ? twv::vita::MapCacheUseCheck : twv::vita::MapCacheUse;
    }
    ++sMapMisses[answer.miss];
    return answer.id ? twv::vita::MapCacheKeep : twv::vita::MapCacheSend;
}
extern "C" const char* twv_vita_map_cache_mark(int mark) {
    static char label[twv::vita::MapMarkBytes];
    twv::vita::mapMarkWrite(label, twv::vita::MapMark(mark), sMapId);
    return label;
}
extern "C" void twv_vita_map_cache_note(int what) {
    if (what < 0 || what >= twv::vita::MapCacheNoteCount) return;
    sMapNotes[what].fetch_add(1, std::memory_order_relaxed);
    if (what == twv::vita::MapCacheLost) sMapLost.store(true, std::memory_order_relaxed);
}
extern "C" void twv_vita_minimap_choosable_set(int choosable) { sMinimapChoosable = choosable != 0; }
extern "C" int twv_vita_minimap_choosable(void) { return sMinimapChoosable; }
extern "C" int twv_vita_minimap_select(int on) {
    if (!sMinimapChoosable) return 0;
    sModes[twv::vita::FastUnseenMap] = on ? int(twv::vita::FastOff) : twv::vita::FastPainterPlay[twv::vita::FastUnseenMap];
    return 1;
}

extern "C" void twv_vita_fast_painter_frame(void) {
    bool now = ++sFrames % ReceiptFrames == 0 || sLeaves[3] != sLeavesReported ||
               sHud[3] != sHudReported || sMist[3] != sMistReported || sParticles[3] != sParticlesReported;
    // A lost wakeup or a static list mismatch reports at once (verify), not only with the group.
    if (!now && twv_gx_fast_wake_stats && sModes[twv::vita::FastGxWake] == twv::vita::FastVerify) {
        uint32_t c[5] = {};
        twv_gx_fast_wake_stats(c, 5);
        now = c[4] != sLostReported;
    }
    if (!now && twv_gx_fast_static_dl_stats && sModes[twv::vita::FastStaticDl] == twv::vita::FastVerify) {
        uint32_t s[4] = {};
        twv_gx_fast_static_dl_stats(s, 4);
        now = s[3] != sMismatchReported;
    }
    if (!now && twv_gx_fast_gen_mode_stats && sModes[twv::vita::FastGenMode] == twv::vita::FastVerify) {
        uint32_t g[5] = {};
        twv_gx_fast_gen_mode_stats(g, 5);
        now = g[2] + g[4] != sGenModeReported;
    }
    if (!now && twv_gx_fast_draw_runs_stats && sModes[twv::vita::FastDrawRuns] == twv::vita::FastVerify) {
        uint32_t d[4] = {};
        twv_gx_fast_draw_runs_stats(d, 4);
        now = d[3] != sDrawRunsReported;
    }
    if (!now && twv_gx_fast_reg_repeats_stats && sModes[twv::vita::FastRegRepeats] == twv::vita::FastVerify) {
        uint32_t r[4] = {};
        twv_gx_fast_reg_repeats_stats(r, 4);
        now = r[2] + r[3] != sRegRepeatsReported;
    }
    if (!now && twv_gx_fast_lazy_regs_stats && sModes[twv::vita::FastLazyRegs] == twv::vita::FastVerify) {
        uint32_t z[5] = {};
        twv_gx_fast_lazy_regs_stats(z, 5);
        now = z[4] != sLazyRegsReported;
    }
    if (!now && sModes[twv::vita::FastMapCache] == twv::vita::FastVerify) now = map_differs() != sMapDiffersReported;
    if (!now && sModes[twv::vita::FastShapeMtx] == twv::vita::FastVerify) now = shape_mtx_differ() != sShapeMtxReported;
    if (now) receipts();
}
