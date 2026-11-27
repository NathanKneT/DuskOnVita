// Area changes, for the memory receipts and the texture pool (gfx_vgl/textures.cpp). Built with the
// original game's int-enum ABI; game thread only, at each frame end (aurora/aurora_vita.cpp), in
// every build. Reads the place the game started from; changes nothing.
#include "d/d_com_inf_game.h"
#include "telemetry.hpp"
#include <cstdio>
#include <cstring>

// gfx_vgl/textures.cpp: the memory receipts at the next frame end, and the textures no frame drew
// since let go a few frames later (absent in a build without that renderer).
extern "C" void twv_vgl_area_changed(void) __attribute__((weak));
// patches/dusklight/0079 (src/dusk/stubs.cpp): the live entries of Dusklight's OSMutex, OSCond and
// OSMessageQueue side tables, each a host object with a kernel semaphore.
extern "C" void OSCountSyncObjects(unsigned* mutexes, unsigned* conds, unsigned* queues);
// patches/dusklight/0079: what releasing entries cost since the last call (which resets it), in
// this order: mode (0 on, 1 count, 2 off: --vita-os-forget), calls, calls skipped without a lock,
// entries erased (count mode: found), pool hits, pool misses, objects destroyed, microseconds in the
// calls not skipped (destroys included), microseconds in the destroys.
extern "C" void OSTakeSyncForgetStats(unsigned* values, unsigned count);
// patches/dusklight/0080 (src/dusk/OSThread.cpp): the same for the thread tables, a condition
// variable per thread queue and the native data per thread (counted, not cleaned).
extern "C" void OSCountThreadObjects(unsigned* queues, unsigned* threads);
// runtime/system_probe.cpp (SDK side): one kernel semaphore made and deleted.
extern "C" int twv_vita_semaphore_probe(int* deleteResult);
// gfx_gxm/gxm_backend.cpp: told when the probe could not make one, so that a real shader compiler
// failure from then on turns the compiler off (absent in a build without that backend).
extern "C" void twv_gxm_semaphore_probe_failed(int error) __attribute__((weak));

namespace {
// The side tables' sizes (os_sync_entries), and whether the process can still make a kernel object:
// a receipt only when it cannot (os_sync_probe_failure, with the kernel's error). Before patch 0079
// the tables grew by hundreds of semaphores per area until creation failed, around the 24th area
// change on a PS Vita 1000, and the shader compiler failed with it (the grey areas). Then what
// releasing entries cost since the previous receipt (os_sync_forget: rc4, whose release walked every
// entry, ran 2 to 3 times slower, for a cause not yet measured). A few counters and two system
// calls, twice per area change.
void os_sync_receipts(const char* tag) {
    unsigned mutexes = 0, conds = 0, queues = 0, threadQueues = 0, threadData = 0;
    OSCountSyncObjects(&mutexes, &conds, &queues);
    OSCountThreadObjects(&threadQueues, &threadData);
    char text[200];
    std::snprintf(text, sizeof text, "%s mutex=%u cond=%u mq=%u thread_queues=%u thread_data=%u", tag, mutexes,
                  conds, queues, threadQueues, threadData);
    twv::vita::telemetryText("os_sync_entries", text);
    unsigned f[9] = {};
    OSTakeSyncForgetStats(f, 9);
    static const char* const modes[] = {"on", "count", "off"};
    std::snprintf(text, sizeof text,
                  "%s mode=%s calls=%u skipped=%u erased=%u pool_hits=%u pool_misses=%u destroyed=%u us=%u "
                  "destroy_us=%u", tag, f[0] < 3 ? modes[f[0]] : "?", f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8]);
    twv::vita::telemetryText("os_sync_forget", text);
    int deleted = 0;
    const int created = twv_vita_semaphore_probe(&deleted);
    if (created < 0 || deleted < 0) {
        std::snprintf(text, sizeof text, "%s %s 0x%08x", tag, created < 0 ? "create" : "delete",
                      unsigned(created < 0 ? created : deleted));
        twv::vita::telemetryText("os_sync_probe_failure", text);
        if (created < 0 && twv_gxm_semaphore_probe_failed) twv_gxm_semaphore_probe_failed(created);
    }
}
}

// A new place the game started from (stage, room, spawn point, layer) is an area change: one
// receipt here, the side tables' (os_sync_entries), then the texture pool's at the frame end
// (texture_pool, texture_holders, ...). The side tables' again 300 frames later, tagged settled, as
// the texture pool's.
extern "C" void twv_vita_area_probe(unsigned frame) {
    static char lastStage[8] = {};
    static int lastRoom = -1000, lastPoint = -1000, lastLayer = -1000;
    static unsigned settleFrame = 0;
    if (settleFrame && frame >= settleFrame) {
        settleFrame = 0;
        os_sync_receipts("settled");
    }
    const char* stage = dComIfGp_getStartStageName();
    if (!stage || !stage[0]) return; // before the first stage is chosen
    const int room = dComIfGp_getStartStageRoomNo(), point = dComIfGp_getStartStagePoint(),
              layer = dComIfGp_getStartStageLayer();
    if (std::strncmp(stage, lastStage, sizeof lastStage) == 0 && room == lastRoom && point == lastPoint &&
        layer == lastLayer)
        return;
    std::strncpy(lastStage, stage, sizeof lastStage);
    lastRoom = room, lastPoint = point, lastLayer = layer;
    char text[96];
    std::snprintf(text, sizeof text, "%.8s,%d,%d,%d frame=%u", stage, room, point, layer, frame);
    twv::vita::telemetryText("area_change", text);
    os_sync_receipts("change");
    settleFrame = frame + 300;
    if (twv_vgl_area_changed) twv_vgl_area_changed();
}
