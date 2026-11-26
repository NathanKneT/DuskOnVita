// Area changes, for the memory receipts and the texture pool (gfx_vgl/textures.cpp). Built with the
// original game's int-enum ABI; game thread only, at each frame end (aurora/aurora_vita.cpp), in
// every build. Reads the place the game started from; changes nothing.
#include "d/d_com_inf_game.h"
#include "telemetry.hpp"
#include <cstdio>
#include <cstring>

// gfx_vgl/textures.cpp: the GX worker writes the memory receipts at its next frame end and lets go
// of the textures no frame drew since (absent in a build without that renderer).
extern "C" void twv_vgl_area_changed(void) __attribute__((weak));

// A new place the game started from (stage, room, spawn point, layer) is an area change: one
// receipt here, then the texture pool's on the GX worker (texture_pool, texture_holders, ...).
extern "C" void twv_vita_area_probe(unsigned frame) {
    static char lastStage[8] = {};
    static int lastRoom = -1000, lastPoint = -1000, lastLayer = -1000;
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
    if (twv_vgl_area_changed) twv_vgl_area_changed();
}
