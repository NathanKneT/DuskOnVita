#pragma once
// --vita-fast-<name>=off|on|verify: painter-side speed-ups with the same picture and the same GX
// command stream. Not renderer choices, so the play profile stays (main_vita.cpp); each has a
// play-profile default here. Plain integer C ABI between main_vita.cpp, this file, Aurora and the
// game patches.
//   gx-wake (patches/aurora/0020): the GX worker and the game thread wake each other at the same
//     points with a flag and a semaphore instead of std::atomic wait/notify. verify: timed sleeps,
//     lost wakeups counted.
//   static-dl (patches/aurora/0021): a display list by reference takes its id from a cache of the
//     map's answers (same pointer, size and map generation) instead of a lock and a map lookup.
//     verify: the map is asked too and its id written; different ids counted.
// GX worker speed-ups with the same draws, in the same list because they are selected the same way:
//   gen-mode (patches/aurora/0023): a genMode / numChans / numTexGens write that leaves the decoded
//     state as it is no longer marks the pipeline changed (J3D sends the three with every material,
//     and each invalidated the others' shadow registers). verify: handled as before; pipeline
//     rebuilds that only such writes asked for are counted, and those that gave another pipeline.
//   pipeline-info (gfx_vgl/backend.cpp twv_vita_pipeline_info_copy): the pipeline a lookup has just
//     returned for a config is not compared with that config a second time. verify: compared as
//     before, the comparisons that on would skip counted.
// Painter work the backend throws away:
//   unseen-map (patches/dusklight/0052): while the backend drops every draw into an offscreen
//     framebuffer (it has none yet), the minimap's and the map screen's polygons and lines are not
//     sent. verify counts the maps it would leave out and sends them. Since 0073 only the minimap's
//     path is left out; the map screens' pass is drawn on the CPU (gfx_vgl/map_pass.cpp). The
//     settings page's Minimap entry (off by default) turns it off with the play profile, so that
//     the minimap's path is sent and drawn on the CPU too (twv_vita_minimap_select).
// The minimap, when it is drawn (unseen-map off):
//   map-cache (patches/dusklight/0090, runtime/map_key.hpp, gfx_vgl/map_cache.hpp): the outline and
//     the rooms are sent once and kept as pixels; while the place, the floor, the view, the rooms
//     and their switches stay the same, only the doors, icons and cursors are sent and drawn over
//     them. A map picture (the map screens' too) is coloured again only where it changed, and its
//     texture is left alone when nothing did. verify: the pass is drawn from the kept path, then in
//     full; the two pictures are compared, the colours too, and the full ones are shown.
// The geometry cache's shape:
//   wide-cache (gfx_vgl/geometry_cache.hpp set_ways): a packet is looked for in a group of 8 entries
//     instead of 4 (the same 512 entries), so a packet is no longer decoded every frame because
//     four others share its group. verify: as on, and every cache hit is decoded again by the
//     reference decoder and compared.
//   patient-cache (gfx_vgl/geometry_cache.hpp set_patient): a packet is copied into the cache the
//     second time its key is seen, not the first, and an entry survives one frame without use.
//     Packets whose key is new every frame (an animated model's two vertex buffers in turn, the
//     grass) are then no longer stored and thrown away every frame. verify: as on, and every
//     cache hit is decoded again by the reference decoder and compared.
// The GX worker's register decode:
//   reg-repeats (patches/aurora/0025): a TEV colour or konst write of the value last decoded for
//     its address and kind, and a light load of the words last decoded, do not go to their
//     handlers (J3D sends both with every material). verify: the handler still runs and the state
//     it writes is compared before and after.
//   draw-runs (patches/aurora/0026): quad or triangle-list draw commands that follow each other
//     with nothing changed between them (snow, rain, twilight squares, text: one quad per draw in
//     the game) are sent to the backend as one draw. verify: nothing is joined, and each draw that
//     would have joined is checked against Aurora's own change flags.
//   shadow-lists (patches/dusklight/0066): a simple (blob) shadow draws its volume three times,
//     and the volume's display list is eight triangle strips of 3 to 5 vertices, so one shadow is
//     24 draws on the GX worker with nothing changed between them: 358 of the 905 draws per frame
//     in the Ordon village overview (13 shadows; Vita3K census, 12 Nov). On: the volume is drawn
//     from a list in which Aurora's own load-time joiner (aurora::gx::dl::optimize, the one every
//     J3D shape goes through) has made the eight strips one indexed draw of the same 16 triangles
//     in the same order, called by reference. verify: the joined list is built and its size
//     checked, and the game's own list is drawn.
// The vertex decode of large packets:
//   decode-blocks (gfx_vgl/vertex.cpp build_gpu_vertices): a packet of more than 256 vertices is
//     decoded 256 vertices at a time by the same decoder, so each block's output stays in the
//     first-level cache across the decoder's passes. verify: the packet is also decoded in one
//     piece and compared; that result is used, differences are counted.
//   decode-words (gfx_vgl/attribute_stream.hpp move_attribute): the decoder's loops for F32 values,
//     packed integers and colours read a field once instead of once per vertex and move words, and
//     the blocks of a large packet go to the GPU's memory one by one instead of through a copy of
//     the whole packet. verify: every packet is decoded both ways and compared; the old loops'
//     result is used, differences are counted.
//   pipeline-regs (gfx_vgl/pipeline_regs.hpp): a draw's pipeline is looked up by the GX registers its
//     description is made of, about 25 words, before the ~700 bytes of that description are filled
//     and hashed. One found pipeline in 128 is looked up by its description too; another answer turns
//     the switch off. verify: every one is, and the description's answer is used.
//   lazy-regs (patches/aurora/0037): the GX worker notes the raw value of a register and decodes it when
//     a draw needs it, instead of at each write; two thirds of the writes it decodes are replaced
//     before that. verify: after every draw's registers they are all decoded once more, which must
//     change nothing, and the raw values are compared with the original arithmetic's.
// Painter work on the game thread, the same bytes for the GX worker:
//   leaves (patches/dusklight/0082, runtime/fast_leaves.hpp): the grass and the flowers write each
//     blade's vertices into the FIFO as one block instead of four GX calls per vertex, and sort a
//     room's blades into their buckets in one walk of the list. verify: the original calls draw,
//     and every blade's bytes are compared with the block's.
// Painter work with fewer commands, which leave the same registers:
//   hud (patches/dusklight/0086, patches/aurora/0033): a J2D material's TEV registers are written
//     once each, as one block, instead of by 13 GX calls and 9 more per stage that send some of
//     them up to six times. verify: the original calls run, and the registers and Aurora's shadow
//     state they leave are compared with the block's.
//   shape-mtx (patches/dusklight/0088, patches/aurora/0034, runtime/fast_shape_mtx.hpp): the matrices a
//     group of a model's vertices uses are computed straight into one command, instead of nine calls
//     and four commands each. verify: the original calls load them, and the GX worker compares what
//     they left with the command's.
//   mist (patches/dusklight/0106, runtime/fast_mist.hpp): the Palace of Twilight's dark mist, up to 2,000
//     particles drawn in two layers, one quad per draw: one walk of the particles prepares both, and each
//     layer is one draw, the second with its TEV colours in its vertices. verify: the original calls draw,
//     and every quad, colour and particle is compared.
//   particles (patches/dusklight/0109): the effects Dusklight still draws one particle at a time, because each
//     has a texture of its own or turns along its direction, are batches too: a draw per texture where the
//     particles only add to the picture, else one per run of the same texture. A batch's quads are blocks
//     instead of GX calls. verify: the original calls draw, the quads each texture would get are compared
//     with the emitter's list, and the blocks with the calls' bytes.
#include <cstdint>
#include <cstring>

namespace twv::vita {
enum : int { FastOff = 0, FastOn = 1, FastVerify = 2 };
constexpr const char* FastModeNames[] = {"off", "on", "verify"};
enum FastPainterOption : unsigned {
    FastGxWake, FastStaticDl, FastGenMode, FastPipelineInfo, FastUnseenMap, FastWideCache,
    FastDecodeBlocks, FastPatientCache, FastRegRepeats, FastDrawRuns, FastShadowLists, FastLeaves,
    FastHud, FastMapCache, FastShapeMtx, FastDecodeWords, FastPipelineRegs, FastLazyRegs, FastMist,
    FastParticles, FastPainterOptionCount
};
constexpr const char* FastPainterOptionNames[FastPainterOptionCount] = {"gx-wake", "static-dl", "gen-mode",
                                                                        "pipeline-info", "unseen-map",
                                                                        "wide-cache", "decode-blocks",
                                                                        "patient-cache", "reg-repeats",
                                                                        "draw-runs", "shadow-lists", "leaves",
                                                                        "hud", "map-cache", "shape-mtx",
                                                                        "decode-words", "pipeline-regs",
                                                                        "lazy-regs", "mist", "particles"};
// Play-profile defaults: the first five on since the console session of 10 Nov
// (docs/benchmarks.csv). Vita3K verify in the six bench-v2 places found no lost wakeup, no
// different list id, no different pipeline and no differing draw digest; on the console the GX
// worker fell by 6.6 ms in Ordon centre, 8.0 in Kakariko and 13.6 in Hyrule Field with the five on
// together (and the pipeline memo). unseen-map only acts while the backend drops offscreen draws.
// wide-cache and decode-blocks: on since the console session of 10 Nov: verify compared 34,323
// cache hits and 572 large packets on the console without a difference; the worker fell by 1 to 1.7
// ms in Ordon centre. patient-cache: on since the console session of 11 Nov: verify compared 29,981
// cache hits on the console without a difference; Kakariko stores 16 packets per frame instead of
// 77 and its worker fell by 1.3 to 1.6 ms.
// draw-runs and shadow-lists: on since 13 Nov, after the console sessions of 12 and 13 Nov.
// draw-runs: the Palace of Twilight 7.0 -> 13.3 FPS and Snowpeak Ruins room 9 8.7 -> 18.9, 0
// mismatches in verify and in every run since. shadow-lists: the Ordon overview 8.7 -> 9.9 FPS,
// 27,186 volumes joined, 0 mismatches.
// reg-repeats: on since 13 Nov as well: no mismatch of BP writes or light loads in any console run
// since 12 Nov.
// leaves, hud, shape-mtx, decode-words, pipeline-regs, lazy-regs: on since the console session of 23 Dec
// (FastActorPlay in main_vita.cpp).
// mist, particles: on in the 0.9.5 candidate; its console check decides.
// map-cache: on, but it only acts on map pictures: the minimap, which the settings page leaves off,
// and the colours of the map screens. Checked on the host only so far (tests/map_key_test.cpp,
// tests/map_cache_test.cpp).
constexpr int FastPainterPlay[FastPainterOptionCount] = {FastOn, FastOn, FastOn, FastOn, FastOn, FastOn,
                                                         FastOn, FastOn, FastOn, FastOn, FastOn, FastOn,
                                                         FastOn, FastOn, FastOn, FastOn, FastOn, FastOn,
                                                         FastOn, FastOn};
// The switches that came with this version, for --vita-fast-new (main_vita.cpp).
constexpr bool fastPainterIsNew(unsigned option) {
    return option == FastLeaves || option == FastHud || option >= FastShapeMtx;
}

// "--vita-fast-<name>=off|on|verify" for a name above: 1 (choices[option] set), -1 for another
// value or a second time, 0 for any other token.
inline int fastPainterOption(const char* token, int (&choices)[FastPainterOptionCount]) {
    constexpr const char Prefix[] = "--vita-fast-";
    if (std::strncmp(token, Prefix, sizeof Prefix - 1) != 0) return 0;
    const char* name = token + sizeof Prefix - 1;
    for (unsigned option = 0; option < FastPainterOptionCount; ++option) {
        const std::size_t n = std::strlen(FastPainterOptionNames[option]);
        if (std::strncmp(name, FastPainterOptionNames[option], n) != 0 || name[n] != '=') continue;
        if (choices[option] >= 0) return -1;
        for (int mode = 0; mode < 3; ++mode)
            if (std::strcmp(name + n + 1, FastModeNames[mode]) == 0) {
                choices[option] = mode;
                return 1;
            }
        return -1;
    }
    return 0;
}
// What the renderer reports about the kept path (gfx_vgl/map_pass.cpp, on the GX worker).
enum MapCacheNote : int {
    MapCacheLost,           // the game asked for a kept path that is not there
    MapCacheChecked,        // verify: a pass drawn both ways, the same picture
    MapCachePictureDiffers, // verify: a pass drawn both ways, another picture
    MapCacheColoursDiffer,  // verify: the rows coloured again do not give the full result
    MapCacheNoteCount
};
// What the game does with a minimap pass (twv_vita_map_cache_end).
enum MapCacheAction : int {
    MapCacheSend,    // send the path, nothing kept
    MapCacheKeep,    // send the path, then the keep mark
    MapCacheUse,     // send the use mark instead of the path
    MapCacheUseCheck // verify: the use mark, the moving part, the check mark, then everything
};
}  // namespace twv::vita

extern "C" {
// main_vita.cpp, before game_main: 0 off, 1 on, 2 verify. Returns 0 for an unknown option or mode.
int twv_vita_fast_painter_select(unsigned option, int mode);
int twv_vita_fast_painter_mode(unsigned option);
// patches/aurora/0020: read once when the GX worker starts.
int twv_gx_fast_wake_mode(void) noexcept;
// patches/aurora/0021: read at the first display list call by reference.
int twv_gx_fast_static_dl_mode(void) noexcept;
// patches/aurora/0023: read at the GX worker's first genMode / numChans / numTexGens write.
int twv_gx_fast_gen_mode(void) noexcept;
// patches/aurora/0025: read at the GX worker's first register write.
int twv_gx_fast_reg_repeats(void) noexcept;
// patches/aurora/0026: read at the GX worker's first draw.
int twv_gx_fast_draw_runs(void) noexcept;
// patches/aurora/0037: read at the GX worker's first commands.
int twv_gx_fast_lazy_regs(void) noexcept;
// patches/dusklight/0066 (d_drawlist.cpp): the shadow-lists mode, and a count per shadow volume
// drawn: 0 joined list drawn, 1 the game's list drawn because no joined list could be made,
// 2 verify found a joined list of an unexpected size.
int twv_vita_fast_shadow_lists(void);
void twv_vita_shadow_list_note(int what);
// patches/dusklight/0052: 1 when the map's path is to be left out of this painter. Since 0073, asked
// for the minimap's pass only; each pass whose path is sent is counted (minimap_passes_sent).
int twv_vita_unseen_map_skip(void);
// The settings page's Minimap entry (ui/settings_screen.cpp). main_vita.cpp makes it choosable when
// the play profile chose unseen-map (args.txt did not). select: 1 sends the minimap's path
// (unseen-map off), 0 gives back the profile's mode (on); 0 returned when not choosable. Game paused
// or game thread.
void twv_vita_minimap_choosable_set(int choosable);
int twv_vita_minimap_choosable(void);
int twv_vita_minimap_select(int on);
// The end of a minimap pass whose path was not left out (d_map.cpp, after twv_vita_unseen_map_skip
// returned 0): its game-thread time is counted (minimap_game_thread).
void twv_vita_minimap_sent(void);
// patches/dusklight/0090, game thread: begin returns 0 when map-cache is off; then each value the
// path depends on (part: runtime/map_key.hpp MapKeyPart), then end, which returns a MapCacheAction.
// mark: the debug marker to put in the stream for a MapMark ('k', 'u' or 'v') of that pass.
int twv_vita_map_cache_begin(void);
void twv_vita_map_cache_add(unsigned part, uint32_t word);
int twv_vita_map_cache_end(void);
const char* twv_vita_map_cache_mark(int mark);
// GX worker: a MapCacheNote.
void twv_vita_map_cache_note(int what);
// After every painter (actor_profile.cpp): receipts once in ReceiptFrames painted frames.
void twv_vita_fast_painter_frame(void);
}
