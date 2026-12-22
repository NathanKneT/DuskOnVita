// --vita-fast-<name> (runtime/fast_painter.hpp): option parsing, mode selection, play defaults and the
// gx-wake receipts (patches/aurora/0020 feeds the counts; the mechanism is checked on the target by
// its verify mode).
#include "runtime/fast_painter.hpp"
#include <cassert>
#include <cstdio>
#include <map>
#include <string>

std::map<std::string, long long> events;
std::map<std::string, std::string> texts;
unsigned receiptGroups = 0;
namespace twv::vita {
void telemetryText(const char* name, const char* text) { texts[name] = text; }
void telemetryEvent(const char* name, long long value) {
    if (std::string(name) == "fast_gx_wake_mode") ++receiptGroups;
    events[name] = value;
}
}
#include "runtime/fast_painter.cpp"
// patches/aurora/0020's counts, after the file's weak declaration (as in the real link).
uint32_t fakeCounts[5] = {}, fakeStatic[4] = {};
extern "C" int twv_gx_fast_wake_stats(uint32_t* counts, unsigned n) noexcept {
    for (unsigned i = 0; i < n && i < 5; ++i) counts[i] = fakeCounts[i];
    return twv_gx_fast_wake_mode();
}
extern "C" int twv_gx_fast_static_dl_stats(uint32_t* counts, unsigned n) noexcept {
    for (unsigned i = 0; i < n && i < 4; ++i) counts[i] = fakeStatic[i];
    return twv_gx_fast_static_dl_mode();
}
// gfx_vgl/backend.cpp: 1 while the backend drops off-screen draws (always, today).
int fakeDropped = 1;
extern "C" int twv_vita_offscreen_draws_dropped(void) { return fakeDropped; }

// gfx_vgl/gpu_common.cpp's clock.
uint64_t fakeUs = 1000;
extern "C" uint64_t twv_vgl_time_us(void) { return fakeUs; }

int main() {
    using namespace twv::vita;
    int choices[FastPainterOptionCount];
    for (int& c : choices) c = -1;
    assert(fastPainterOption("--stage", choices) == 0);
    assert(fastPainterOption("--vita-fast-shadow-collect=on", choices) == 0);  // another option's prefix
    assert(fastPainterOption("--vita-fast-gx-wakex=on", choices) == 0);
    assert(fastPainterOption("--vita-fast-gx-wake=ON", choices) == -1 && choices[FastGxWake] == -1);
    assert(fastPainterOption("--vita-fast-gx-wake=", choices) == -1 && choices[FastGxWake] == -1);
    for (int mode = 0; mode < 3; ++mode) {
        choices[FastGxWake] = -1;
        const std::string token = std::string("--vita-fast-gx-wake=") + FastModeNames[mode];
        assert(fastPainterOption(token.c_str(), choices) == 1 && choices[FastGxWake] == mode);
        assert(fastPainterOption(token.c_str(), choices) == -1 && choices[FastGxWake] == mode);
    }
    for (int d : FastPainterPlay) assert(d >= FastOff && d <= FastVerify);

    assert(twv_vita_fast_painter_mode(FastGxWake) == FastOff && twv_gx_fast_wake_mode() == FastOff);
    assert(!twv_vita_fast_painter_select(FastPainterOptionCount, FastOn));
    assert(!twv_vita_fast_painter_select(FastGxWake, 3) && !twv_vita_fast_painter_select(FastGxWake, -1));
    assert(twv_vita_fast_painter_select(FastGxWake, FastVerify));
    assert(twv_vita_fast_painter_mode(FastGxWake) == FastVerify && twv_gx_fast_wake_mode() == FastVerify);
    assert(twv_vita_fast_painter_mode(FastPainterOptionCount) == 0);

    // 299 frames: no periodic group; a lost wakeup in verify reports at once, once.
    fakeCounts[0] = 10; fakeCounts[1] = 12;
    for (unsigned i = 0; i < 299; ++i) twv_vita_fast_painter_frame();
    assert(receiptGroups == 0);
    fakeCounts[4] = 1;
    twv_vita_fast_painter_frame();  // frame 300: periodic and lost together, one group
    assert(receiptGroups == 1 && events["fast_gx_wake_lost"] == 1 && events["fast_gx_wake_mode"] == 2);
    twv_vita_fast_painter_frame();
    assert(receiptGroups == 1);
    fakeCounts[4] = 2;
    twv_vita_fast_painter_frame();
    assert(receiptGroups == 2 && events["fast_gx_wake_lost"] == 2);
    assert(events["fast_gx_wake_worker_signals"] == 10 && events["fast_gx_wake_worker_sleeps"] == 12);
    // On: lost wakeups are not looked for between groups.
    assert(twv_vita_fast_painter_select(FastGxWake, FastOn));
    fakeCounts[4] = 3;
    twv_vita_fast_painter_frame();
    assert(receiptGroups == 2);
    // static-dl: parsed like gx-wake, its own mode; a verify mismatch reports at once.
    choices[FastStaticDl] = -1;
    assert(fastPainterOption("--vita-fast-static-dl=verify", choices) == 1 && choices[FastStaticDl] == FastVerify);
    assert(fastPainterOption("--vita-fast-static-dl=on", choices) == -1);
    assert(twv_vita_fast_painter_select(FastStaticDl, FastVerify) && twv_gx_fast_static_dl_mode() == FastVerify);
    assert(twv_gx_fast_wake_mode() == FastOn);
    fakeStatic[0] = 100; fakeStatic[1] = 7; fakeStatic[2] = 7; fakeStatic[3] = 1;
    twv_vita_fast_painter_frame();
    assert(receiptGroups == 3 && events["fast_static_dl_mismatches"] == 1 && events["fast_static_dl_mode"] == 2);
    assert(events["fast_static_dl_cached"] == 100 && events["fast_static_dl_map"] == 7);
    twv_vita_fast_painter_frame();
    assert(receiptGroups == 3);
    // unseen-map and the settings page's Minimap: on leaves the minimap's path out, off sends it;
    // only sent paths are counted, and only then reported.
    assert(twv_vita_fast_painter_select(FastUnseenMap, FastOn));
    assert(twv_vita_unseen_map_skip() == 1 && twv_vita_unseen_map_skip() == 1);
    for (unsigned i = 0; i < 300; ++i) twv_vita_fast_painter_frame();
    assert(events["fast_unseen_map_maps"] == 2 && !events.count("minimap_passes_sent"));
    // No minimap was sent yet: map-cache says nothing with on, and verify still names a map screen's wrong colour,
    // at once and once.
    assert(twv_vita_fast_painter_select(FastMapCache, FastOn));
    for (unsigned i = 0; i < 300; ++i) twv_vita_fast_painter_frame();
    assert(!events.count("fast_map_cache_mode"));
    assert(twv_vita_fast_painter_select(FastMapCache, FastVerify));
    {
        const unsigned before = receiptGroups;
        twv_vita_map_cache_note(MapCacheColoursDiffer);
        twv_vita_fast_painter_frame();
        assert(receiptGroups == before + 1 && events["fast_map_cache_colour_mismatches"] == 1);
        twv_vita_fast_painter_frame();
        assert(receiptGroups == before + 1);
    }
    assert(twv_vita_fast_painter_select(FastMapCache, FastOff));
    for (const char* name : {"mode", "hits", "checked", "picture_mismatches", "colour_mismatches"})
        events.erase(std::string("fast_map_cache_") + name);
    assert(!twv_vita_minimap_choosable() && !twv_vita_minimap_select(1));
    assert(twv_vita_fast_painter_mode(FastUnseenMap) == FastOn); // not choosable: left alone
    twv_vita_minimap_choosable_set(1);
    assert(twv_vita_minimap_choosable() && twv_vita_minimap_select(1));
    assert(twv_vita_fast_painter_mode(FastUnseenMap) == FastOff && twv_vita_unseen_map_skip() == 0);
    assert(twv_vita_minimap_select(0) && twv_vita_fast_painter_mode(FastUnseenMap) == FastOn);
    assert(twv_vita_unseen_map_skip() == 1);
    assert(twv_vita_fast_painter_select(FastUnseenMap, FastVerify) && twv_vita_unseen_map_skip() == 0);
    fakeDropped = 0; // a backend that draws off-screen: never left out
    assert(twv_vita_fast_painter_select(FastUnseenMap, FastOn) && twv_vita_unseen_map_skip() == 0);
    for (unsigned i = 0; i < 300; ++i) twv_vita_fast_painter_frame();
    assert(events["minimap_passes_sent"] == 3 && events["fast_unseen_map_maps"] == 4);
    // The minimap's game-thread time: from the path's turn to the end of the pass, sent passes only.
    fakeDropped = 1;
    assert(twv_vita_fast_painter_select(FastUnseenMap, FastOn) && twv_vita_unseen_map_skip() == 1);
    twv_vita_minimap_sent();
    for (unsigned i = 0; i < 300; ++i) twv_vita_fast_painter_frame();
    assert(!texts.count("minimap_game_thread")); // left out: not counted
    assert(twv_vita_fast_painter_select(FastUnseenMap, FastOff));
    for (unsigned us : {200u, 100u}) {
        assert(twv_vita_unseen_map_skip() == 0);
        fakeUs += us;
        twv_vita_minimap_sent();
        twv_vita_minimap_sent(); // once per pass
    }
    for (unsigned i = 0; i < 300; ++i) twv_vita_fast_painter_frame();
    assert(texts["minimap_game_thread"] == "passes=2;us=300;us_per_pass=150;max_us=200");
    assert(!events.count("fast_map_cache_hits")); // off
    // map-cache: off asks for no key; a first pass is sent and kept, the same key uses it.
    choices[FastMapCache] = -1;
    assert(fastPainterOption("--vita-fast-map-cache=verify", choices) == 1 && choices[FastMapCache] == FastVerify);
    assert(FastPainterPlay[FastMapCache] == FastOn && twv_vita_map_cache_begin() == 0);
    assert(twv_vita_fast_painter_select(FastMapCache, FastOn));
    const auto pass = [](uint32_t centre) {
        assert(twv_vita_map_cache_begin() == 1);
        twv_vita_map_cache_add(MapKeyData, 1);
        twv_vita_map_cache_add(MapKeyView, centre);
        return twv_vita_map_cache_end();
    };
    assert(pass(10) == MapCacheKeep && std::string(twv_vita_map_cache_mark('k')) == "TWMk00000001");
    assert(pass(10) == MapCacheUse && std::string(twv_vita_map_cache_mark('u')) == "TWMu00000001");
    assert(pass(11) == MapCacheKeep && std::string(twv_vita_map_cache_mark('k')) == "TWMk00000002");
    // The renderer lost it: sent once more.
    twv_vita_map_cache_note(MapCacheLost);
    assert(pass(11) == MapCacheKeep && pass(11) == MapCacheUse);
    // A key too long is sent and not kept.
    assert(twv_vita_map_cache_begin() == 1);
    for (unsigned i = 0; i <= MapKey::MaxWords; ++i) twv_vita_map_cache_add(MapKeyRooms, i);
    assert(twv_vita_map_cache_end() == MapCacheSend);
    assert(twv_vita_fast_painter_select(FastMapCache, FastVerify));
    assert(pass(11) == MapCacheKeep && pass(11) == MapCacheUseCheck);
    twv_vita_map_cache_note(MapCacheChecked);
    twv_vita_map_cache_note(-1);
    twv_vita_map_cache_note(MapCacheNoteCount);
    for (unsigned i = 0; i < 300; ++i) twv_vita_fast_painter_frame();
    assert(events["fast_map_cache_mode"] == FastVerify && events["fast_map_cache_hits"] == 3);
    assert(texts["fast_map_cache_misses"] == "data=0;view=1;rooms=0;switches=0;first=2;lost=1;size=1");
    assert(events["fast_map_cache_checked"] == 1 && events["fast_map_cache_picture_mismatches"] == 0);
    // verify: a difference reports at once, once.
    const unsigned groups = receiptGroups;
    twv_vita_map_cache_note(MapCacheColoursDiffer);
    twv_vita_fast_painter_frame();
    assert(receiptGroups == groups + 1 && events["fast_map_cache_colour_mismatches"] == 2);
    twv_vita_fast_painter_frame();
    assert(receiptGroups == groups + 1);
    std::puts("fast_painter_test: ok");
    return 0;
}
