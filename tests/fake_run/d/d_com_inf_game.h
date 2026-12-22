#pragma once
// What runtime/input_script.cpp uses of the game, for tests/run_end_test.cpp.
#include <dolphin/types.h>
struct Position {
    float x, y, z;
    void set(float a, float b, float c) { x = a, y = b, z = c; }
};
struct fopAc_ac_c {
    struct {
        Position pos;
    } current, old;
};
const char* dComIfGp_getStartStageName();
int dComIfGp_getStartStageRoomNo();
int dComIfGp_getStartStageLayer();
int dComIfGp_event_runCheck();
int dComIfGs_getLife();
int dComIfGs_getRupee();
void dComIfGp_setNextStage(const char*, s16, s8, s8, f32, u32, int, s8, s16, int, int);
void dComIfGs_onDarkClearLV(int);
void dComIfGs_setTransformStatus(u8);
void dComIfGs_onEventBit(u16);
void dComIfGs_setSelectEquipClothes(u8);
void dComIfGs_setSelectItemIndex(int, u8);
fopAc_ac_c* dComIfGp_getPlayer(int);
