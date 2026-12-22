// The minimap's kept path (patches/dusklight/0090, --vita-fast-map-cache) against a full redraw.
//
// The game's own code draws here: d_map.cpp, d_map_path.cpp and d_map_path_dmap.cpp with the
// port's patches, built for the host by tools/host_tests.sh. This file gives them a small world
// (rooms with random map data, switches, visited rooms, items, doors, icons, Link) and a GX that
// draws into the renderer's 8-bit picture (gfx_vgl/map_raster.hpp, map_cache.hpp). The switch and
// the key are the real ones too (runtime/fast_painter.cpp, runtime/map_key.hpp).
//
// Every frame something may change; the minimap is then drawn with the switch on, off and in
// verify, and the three pictures must be the same. Then the test is turned on itself: with any one
// value left out of the key, the pictures must come out different at least once, so a value the
// path reads and the key lacks would be seen.
#include "d/dolzel.h"
#include "d/d_map.h"
#include "d/actor/d_a_player.h"
#include "d/d_com_inf_game.h"
#include "d/d_meter_HIO.h"
#include "JSystem/JUtility/JUTVideo.h"
#include "SSystem/SComponent/c_counter.h"
#include "dusk/game_clock.h"
#include "dusk/hq_minimap.hpp"
#include "dusk/interp/frame_interpolation.h"
#include "dusk/settings.h"
#include "m_Do/m_Do_graphic.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <new>
#include <random>
#include <string>
#include <vector>

#define CHECK(x) \
    do { \
        if (!(x)) { \
            std::fprintf(stderr, "map_key_test: %s:%d: %s\n", __FILE__, __LINE__, #x); \
            std::exit(1); \
        } \
    } while (0)

// --- The switch, with one value of the key left out on request ---
namespace twv::vita {
std::map<std::string, long long> events;
std::map<std::string, std::string> texts;
void telemetryText(const char* name, const char* text) { texts[name] = text; }
void telemetryEvent(const char* name, long long value) { events[name] = value; }
}
extern "C" void real_map_cache_add(unsigned part, uint32_t word);
#define twv_vita_map_cache_add real_map_cache_add
#include "runtime/fast_painter.cpp"
#undef twv_vita_map_cache_add
int dropPart = -1, dropWord = -1; // the value left out: which part, and which of its values (-1: all)
int partWords[twv::vita::MapKeyPartCount];
extern "C" void twv_vita_map_cache_add(unsigned part, u32 word) {
    const int n = partWords[part]++;
    if (int(part) == dropPart && (dropWord < 0 || n == dropWord)) word = 0;
    real_map_cache_add(part, word);
}

// --- GX: the pass, drawn as gfx_vgl/map_pass.cpp does ---
#include "gfx_vgl/map_cache.hpp"
namespace {
struct Painter {
    twv::vgl::MapDrawing drawing;
    uint64_t sent = 0; // draws, without the back quads
};
Painter* painter = nullptr;
bool passOpen = false;
float projection[4][4], modelview[3][4];
u32 targetW = 0, targetH = 0;
GXColor registers[4];
u8 lineWidth = 6, stages = 1;
const u8* positions = nullptr;
u32 positionBytes = 0;
GXPrimitive primitive;
bool textured = false, positionIndexed = false;
std::vector<float> screen;

void vertex(float x, float y, float z) {
    float eye[3];
    for (int r = 0; r < 3; ++r) eye[r] = modelview[r][0] * x + modelview[r][1] * y + modelview[r][2] * z + modelview[r][3];
    const float cx = projection[0][0] * eye[0] + projection[0][3], cy = projection[1][1] * eye[1] + projection[1][3];
    screen.push_back((cx + 1.f) * 0.5f * float(targetW));
    screen.push_back((1.f - cy) * 0.5f * float(targetH));
}
}
extern "C" {
void GXCreateFrameBuffer(u32 w, u32 h) { targetW = w; targetH = h; passOpen = false; }
void GXRestoreFrameBuffer(void) {}
void GXSetProjection(const void* m, GXProjectionType) { std::memcpy(projection, m, sizeof projection); }
void GXLoadPosMtxImm(const void* m, u32) { std::memcpy(modelview, m, sizeof modelview); }
void GXSetTevColor(GXTevRegID id, GXColor c) { registers[id] = c; }
void GXSetLineWidth(u8 w, GXTexOffset) { lineWidth = w; }
void GXSetNumTevStages(u8 n) { stages = n; }
void GXSetVtxDesc(GXAttr attr, GXAttrType type) {
    if (attr == GX_VA_POS) positionIndexed = type == GX_INDEX16;
    if (attr == GX_VA_TEX0) textured = type != GX_NONE;
}
void GXClearVtxDesc(void) { textured = false; }
void GXBegin(GXPrimitive p, GXVtxFmt, u16) { primitive = p; screen.clear(); }
void GXPosition3f32(f32 x, f32 y, f32 z) { CHECK(!positionIndexed); vertex(x, y, z); }
void GXPosition2f32(f32 x, f32 y) { CHECK(!positionIndexed); vertex(x, y, 0.f); }
void GXPosition1x16(u16 i) {
    CHECK(positionIndexed && positions && (u32(i) + 1) * 8 <= positionBytes);
    const auto* p = reinterpret_cast<const BE(f32)*>(positions + size_t(i) * 8);
    vertex(p[0], p[1], 0.f);
}
void GXEnd(void) {
    using twv::vgl::MapShape;
    auto& d = painter->drawing;
    if (!passOpen) { // the back quad
        CHECK(primitive == GX_QUADS && screen.size() == 8 && !textured);
        passOpen = true;
        d.begin(targetW, targetH, registers[GX_TEVREG0].r);
        return;
    }
    ++painter->sent;
    if (primitive == GX_POINTS) return; // not drawn by the renderer either
    const u32 count = u32(screen.size() / 2);
    if (textured && stages == 2) { // a door or an icon: its square in one index is enough here
        if (d.draws) twv::vgl::map_draw(d.picture, MapShape::Quads, screen.data(), count, nullptr, 0, registers[GX_TEVREG1].r, 1.f);
        return;
    }
    const MapShape shape = primitive == GX_LINESTRIP ? MapShape::LineStrip : primitive == GX_LINES ? MapShape::Lines :
                           primitive == GX_TRIANGLESTRIP ? MapShape::Strip : MapShape::Triangles;
    CHECK(primitive == GX_LINESTRIP || primitive == GX_TRIANGLESTRIP || primitive == GX_TRIANGLES);
    d.path_draw();
    twv::vgl::map_draw(d.picture, shape, screen.data(), count, nullptr, 0, registers[GX_TEVREG0].r, float(lineWidth) / 6.f);
}
void GXInsertDebugMarker(const char* label) {
    uint32_t id = 0;
    const auto mark = twv::vita::mapMarkRead(label, id);
    CHECK(mark != twv::vita::MapMarkNone);
    if (!painter->drawing.mark(mark, id)) twv_vita_map_cache_note(twv::vita::MapCacheLost);
}
void GXCopyTex(void*, GXBool) {}
void GXTexCoord2f32(f32, f32) {}
void GXTexCoord1x8(u8) {}
void GXSetVtxAttrFmt(GXVtxFmt, GXAttr, GXCompCnt, GXCompType, u8) {}
void GXSetTevColorIn(GXTevStageID, GXTevColorArg, GXTevColorArg, GXTevColorArg, GXTevColorArg) {}
void GXSetTevColorOp(GXTevStageID, GXTevOp, GXTevBias, GXTevScale, GXBool, GXTevRegID) {}
void GXSetTevAlphaIn(GXTevStageID, GXTevAlphaArg, GXTevAlphaArg, GXTevAlphaArg, GXTevAlphaArg) {}
void GXSetTevAlphaOp(GXTevStageID, GXTevOp, GXTevBias, GXTevScale, GXBool, GXTevRegID) {}
void GXSetTevOrder(GXTevStageID, GXTexCoordID, GXTexMapID, GXChannelID) {}
void GXSetTevKColorSel(GXTevStageID, GXTevKColorSel) {}
void GXLoadTexObj(GXTexObj*, GXTexMapID) {}
void GXSetNumChans(u8) {}
void GXSetNumTexGens(u8) {}
void GXSetNumIndStages(u8) {}
void GXSetAlphaCompare(GXCompare, u8, GXAlphaOp, GXCompare, u8) {}
void GXSetMisc(GXMiscToken, u32) {}
void GXSetDither(GXBool) {}
void GXSetClipMode(GXClipMode) {}
void GXInvalidateTexAll() {}
void GXSetZMode(GXBool, GXCompare, GXBool) {}
void GXSetZCompLoc(GXBool) {}
void GXSetViewportRender(f32, f32, f32, f32, f32, f32) {}
void GXSetViewport(f32, f32, f32, f32, f32, f32) {}
void GXSetScissorRender(u32, u32, u32, u32) {}
void GXSetScissor(u32, u32, u32, u32) {}
void GXSetTexCopySrc(u16, u16, u16, u16) {}
void GXSetTexCopyDst(u16, u16, GXTexFmt, GXBool) {}
void GXSetTexCoordGen2(GXTexCoordID, GXTexGenType, GXTexGenSrc, u32, GXBool, u32) {}
void GXSetPointSize(u8, GXTexOffset) {}
void GXSetFog(GXFogType, f32, f32, f32, f32, GXColor) {}
void GXSetCurrentMtx(u32) {}
void GXSetCullMode(GXCullMode) {}
void GXSetCopyFilter(GXBool, u8[12][2], GXBool, u8[7]) {}
void GXSetChanCtrl(GXChannelID, GXBool, GXColorSrc, GXColorSrc, u32, GXDiffuseFn, GXAttnFn) {}
void GXSetBlendMode(GXBlendMode, GXBlendFactor, GXBlendFactor, GXLogicOp) {}
void GXPixModeSync(void) {}
u32 GXGetTexBufferSize(u16 w, u16 h, u32, GXBool, u8) { return u32(w) * h + 64; }
void GXDestroyTexObj(GXTexObj*) {}
void GXDestroyCopyTex(void*) {}
void DCStoreRange(void*, u32) {}
}
void GXSetArray(GXAttr attr, const void* data, u32 size, u8 stride, bool) {
    if (attr != GX_VA_POS) return;
    CHECK(stride == 8);
    positions = static_cast<const u8*>(data);
    positionBytes = size;
}

// --- The world ---
namespace {
struct World {
    int upButton = 5, stayRoom = 0, restartRoom = 0;
    bool hasMap = false, compass = false, bossEnemy = false;
    bool switches[64][256] = {}, visited[64] = {}, tbox[256] = {};
    u32 renderW = 960, renderH = 544;
} world;
alignas(16) unsigned char playerBytes[sizeof(daPy_py_c)];
alignas(16) unsigned char settingsBytes[sizeof(dusk::UserSettings)];
alignas(16) unsigned char videoBytes[sizeof(JUTVideo)];
daPy_py_c& player() { return *reinterpret_cast<daPy_py_c*>(playerBytes); }
dusk::UserSettings& settings() { return *reinterpret_cast<dusk::UserSettings*>(settingsBytes); }
stage_stag_info_class stagInfo = {};
dStage_FileList2_dt_c fileList = {};
dMap_prm_res_s resource = {};
cXyz restartPos;
dStage_KeepDoorInfo doorInfo = {}, noDoors = {};
std::vector<dTres_c::typeGroupData_c> icons[17];

// Objects of the game's of which only virtual getters are called: every entry returns one pointer.
void* give_stag_info() { return &stagInfo; }
void* give_nothing() { return nullptr; }
void* stageTable[512];
void* grafTable[512];
void** stageObject[1024];
void** grafObject[1024];
}
// The rooms' status table, by its linker name: its own type needs the whole stage code.
alignas(16) unsigned char roomStatus[64 * sizeof(dStage_roomStatus_c)] __asm__("_ZN20dStage_roomControl_c7mStatusE");

BOOL dComIfGs_isSwitch(int no, int room) { return world.switches[room & 63][no & 255]; }
BOOL dComIfGs_isVisitedRoom(int room) { return world.visited[room & 63]; }
BOOL dComIfGs_isTbox(int no) { return world.tbox[no & 255]; }
s32 dComIfGs_isDungeonItemMap() { return world.hasMap; }
s32 dComIfGs_isDungeonItemCompass() { return world.compass; }
s32 dComIfGs_isStageBossEnemy() { return world.bossEnemy; }
BOOL dComIfGs_isEventBit(const u16) { return FALSE; }
s8 dComIfGs_getRestartRoomNo() { return s8(world.restartRoom); }
const cXyz& dComIfGs_getRestartRoomPos() { return restartPos; }
s16 dComIfGs_getRestartRoomAngleY() { return 0x1000; }
int dComIfGp_roomControl_getStayNo() { return world.stayRoom; }
fopAc_ac_c* dComIfGp_getPlayer(int) { return &player(); }
stage_stag_info_class* dComIfGp_getStageStagInfo() { return &stagInfo; }
dStage_stageDt_c* dComIfGp_getStage() { return reinterpret_cast<dStage_stageDt_c*>(stageObject); }
bool dComIfGp_isLightDropMapVisible() { return true; }
s8 dComIfGp_getStartStageDarkArea() { return 0; }
J2DGrafContext* dComIfGp_getCurrentGrafPort() { return reinterpret_cast<J2DGrafContext*>(grafObject); }
void dComIfGd_setCopy2D(dDlst_base_c*) {}
void* dComIfG_getObjectRes(const char*, int) { return &resource; }
dStage_KeepDoorInfo* dStage_GetKeepDoorInfo() { return &doorInfo; }
dStage_KeepDoorInfo* dStage_GetRoomKeepDoorInfo() { return &noDoors; }
void cLib_memCpy(void* to, const void* from, u32 size) { std::memcpy(to, from, size); }

dTres_c::type_group_list dTres_c::mTypeGroupListAll[17];
dTres_c::typeGroupData_c* dTres_c::getFirstData(u8 group) { return icons[group].empty() ? NULL : icons[group].data(); }
dTres_c::typeGroupData_c* dTres_c::getNextData(typeGroupData_c* data) { return data->getNextDataPointer(); }
dTres_c::typeGroupData_c* dTres_c::getNextData(const typeGroupData_c* data) { return data->getNextDataPointer(); }
u8 dTres_c::getTypeToTypeGroupNo(u8 type) { return type; }
u16 dSv_event_flag_c::saveBitLabels[822] = {};

JUTVideo* JUTVideo::sManager = reinterpret_cast<JUTVideo*>(videoBytes);
f32 mDoGph_gInf_c::m_widthF = 608.f, mDoGph_gInf_c::m_heightF = 448.f;
GXColor g_clearColor = {};
counter_class g_Counter = {};
alignas(16) unsigned char fmapHio[sizeof(g_fmapHIO)] __asm__("g_fmapHIO");
JMath::TSinCosTable<13, f32> JMath::sincosTable_;
namespace dusk::config { // no files, no subscribers
ConfigVarBase::ConfigVarBase(std::string n, const ConfigImplBase* i)
    : name(std::move(n)), registered(true), layer(ConfigVarLayer::Default), impl(i) {}
ConfigVarBase::~ConfigVarBase() {}
const char* ConfigVarBase::getName() const noexcept { return name.c_str(); }
const ConfigImplBase* ConfigVarBase::getImpl() const noexcept { return impl; }
void ConfigVarBase::markRegistered() {}
void ConfigVarBase::unmarkRegistered() {}
bool ConfigVarBase::has_subscribers() const { return false; }
void ConfigVarBase::notify_changed(const void*) {}
template <> const ConfigImplBase* GetConfigImpl<bool>() { return nullptr; }
template <> const ConfigImplBase* GetConfigImpl<f32>() { return nullptr; }
}
namespace dusk {
UserSettings& getSettings() { return settings(); }
namespace game_clock { FrameTiming g_frameTiming = {}; }
namespace interp {
uint64_t sim_tick_seq() { static uint64_t tick = 0; return ++tick; }
float get_interpolation_step() { return 1.f; }
bool is_enabled() { return false; }
bool should_capture() { return false; }
bool is_presentation_active() { return false; }
}
}
extern "C" void AuroraGetRenderSize(u32* w, u32* h) { *w = world.renderW; *h = world.renderH; }

// The JKR heaps' operators.
void* operator new(size_t size, JKRHeapToken) noexcept { return std::calloc(1, size); }
void* operator new(size_t size, JKRHeapToken, int) noexcept { return std::calloc(1, size); }
void operator delete(void* p, JKRHeapToken) noexcept { std::free(p); }

// Matrices: what the game's code calls, row by row.
Mtx mDoMtx_stack_c::now;
Mtx g_mDoMtx_identity = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
namespace {
void multiply(Mtx a, const float (&b)[3][4]) {
    float r[3][4];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j)
            r[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + (j == 3 ? a[i][3] : 0.f);
    std::memcpy(a, r, sizeof r);
}
float radians(s16 a) { return float(a) * 3.14159265f / 32768.f; }
}
extern "C" {
void C_MTXTrans(Mtx m, f32 x, f32 y, f32 z) {
    const float t[3][4] = {{1, 0, 0, x}, {0, 1, 0, y}, {0, 0, 1, z}};
    std::memcpy(m, t, sizeof t);
}
void C_MTXMultVec(const Mtx m, const Vec* s, Vec* d) {
    const Vec v = *s;
    d->x = m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z + m[0][3];
    d->y = m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z + m[1][3];
    d->z = m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z + m[2][3];
}
void C_MTXMultVecArray(const Mtx m, const Vec* s, Vec* d, u32 n) {
    for (u32 i = 0; i < n; ++i) C_MTXMultVec(m, s + i, d + i);
}
void C_MTXOrtho(Mtx44 m, f32 t, f32 b, f32 l, f32 r, f32 n, f32 f) {
    std::memset(m, 0, sizeof(Mtx44));
    m[0][0] = 2.f / (r - l);
    m[0][3] = -(r + l) / (r - l);
    m[1][1] = 2.f / (t - b);
    m[1][3] = -(t + b) / (t - b);
    m[2][2] = -1.f / (f - n);
    m[2][3] = -f / (f - n);
    m[3][3] = 1.f;
}
f32 PSVECSquareDistance(const Vec* a, const Vec* b) {
    const f32 x = a->x - b->x, y = a->y - b->y, z = a->z - b->z;
    return x * x + y * y + z * z;
}
}
void mDoMtx_YrotM(Mtx m, s16 a) {
    const float c = std::cos(radians(a)), s = std::sin(radians(a));
    multiply(m, {{c, 0, s, 0}, {0, 1, 0, 0}, {-s, 0, c, 0}});
}
void mDoMtx_YrotS(Mtx m, s16 a) {
    C_MTXTrans(m, 0, 0, 0);
    mDoMtx_YrotM(m, a);
}
void mDoMtx_ZrotM(Mtx m, s16 a) {
    const float c = std::cos(radians(a)), s = std::sin(radians(a));
    multiply(m, {{c, -s, 0, 0}, {s, c, 0, 0}, {0, 0, 1, 0}});
}
void mDoMtx_stack_c::scaleM(f32 x, f32 y, f32 z) { multiply(now, {{x, 0, 0, 0}, {0, y, 0, 0}, {0, 0, z, 0}}); }
// The map's camera: above the centre, z forward, up = -y (renderingDAmap_c::preDrawPath).
void mDoMtx_lookAt(Mtx m, const Vec* eye, const Vec*, const Vec*, s16) {
    const float t[3][4] = {{1, 0, 0, -eye->x}, {0, -1, 0, eye->y}, {0, 0, -1, eye->z}};
    std::memcpy(m, t, sizeof t);
}

// --- Room map data, as in a stage file: big endian, offsets from the room, then made pointers ---
namespace {
using Random = std::mt19937;
int pick(Random& r, int low, int high) { return low + int(r() % unsigned(high - low + 1)); }
struct RoomFile {
    alignas(16) u8 bytes[16384];
    size_t used;
    size_t take(size_t n) {
        const size_t at = used = (used + 7) & ~size_t(7);
        used += n;
        CHECK(used <= sizeof bytes);
        return at;
    }
    void offset(size_t field, size_t to) { *reinterpret_cast<BE(s32)*>(bytes + field) = s32(to); }
};
RoomFile roomFiles[2][64];

void set_room(int layer, int no, Random& r) {
    RoomFile& f = roomFiles[layer][no];
    std::memset(f.bytes, 0, sizeof f.bytes);
    f.used = 0;
    f.take(sizeof(dDrawPath_c::room_class));
    const int floors = pick(r, 1, 3), points = pick(r, 6, 30);
    const size_t pointsAt = f.take(size_t(points) * 8);
    for (int i = 0; i < points * 2; ++i)
        reinterpret_cast<BE(f32)*>(f.bytes + pointsAt)[i] = float(pick(r, -4000, 4000));
    auto* room = reinterpret_cast<dDrawPath_c::room_class*>(f.bytes);
    room->mFloorNum = u8(floors);
    // The groups of the first floor follow the points (getRoomPosArraySize).
    int groups[3], total = 0;
    for (int i = 0; i < floors; ++i) total += groups[i] = pick(r, 1, 3);
    const size_t groupsAt = f.take(size_t(total) * sizeof(dDrawPath_c::group_class));
    const size_t floorsAt = f.take(size_t(floors) * sizeof(dDrawPath_c::floor_class));
    f.offset(offsetof(dDrawPath_c::room_class, mpFloor), floorsAt);
    f.offset(offsetof(dDrawPath_c::room_class, mpFloatData), pointsAt);
    const auto indices = [&](size_t field, int n) {
        const size_t at = f.take(size_t(n) * 2);
        for (int i = 0; i < n; ++i) reinterpret_cast<BE(u16)*>(f.bytes + at)[i] = u16(pick(r, 0, points - 1));
        f.offset(field, at);
    };
    int group = 0;
    for (int i = 0; i < floors; ++i) {
        const size_t floorAt = floorsAt + size_t(i) * sizeof(dDrawPath_c::floor_class);
        auto* floor = reinterpret_cast<dDrawPath_c::floor_class*>(f.bytes + floorAt);
        floor->mFloorNo = s8(i);
        floor->mGroupNum = u8(groups[i]);
        f.offset(floorAt + offsetof(dDrawPath_c::floor_class, mpGroup), groupsAt + size_t(group) * sizeof(dDrawPath_c::group_class));
        for (int g = 0; g < groups[i]; ++g, ++group) {
            const size_t at = groupsAt + size_t(group) * sizeof(dDrawPath_c::group_class);
            const int polys = pick(r, 1, 3), lines = pick(r, 1, 4);
            auto* it = reinterpret_cast<dDrawPath_c::group_class*>(f.bytes + at);
            it->mSwbit = pick(r, 0, 2) ? 0xFF : u8(pick(r, 0, 7));
            it->field_0x1 = u8(pick(r, 0, 1));
            it->mPolyNum = u8(polys);
            it->mLineNum = u8(lines);
            const size_t polysAt = f.take(size_t(polys) * sizeof(dDrawPath_c::poly_class));
            f.offset(at + offsetof(dDrawPath_c::group_class, mpPoly), polysAt);
            for (int p = 0; p < polys; ++p) {
                const size_t polyAt = polysAt + size_t(p) * sizeof(dDrawPath_c::poly_class);
                auto* poly = reinterpret_cast<dDrawPath_c::poly_class*>(f.bytes + polyAt);
                poly->field_0x0 = u8(pick(r, 0, 8) | (pick(r, 0, 7) ? 0 : 0x80));
                poly->mDataNum = u8(pick(r, 3, 6));
                indices(polyAt + offsetof(dDrawPath_c::poly_class, mpData), poly->mDataNum);
            }
            const size_t linesAt = f.take(size_t(lines) * sizeof(dDrawPath_c::line_class));
            f.offset(at + offsetof(dDrawPath_c::group_class, mpLine), linesAt);
            for (int l = 0; l < lines; ++l) {
                const size_t lineAt = linesAt + size_t(l) * sizeof(dDrawPath_c::line_class);
                auto* line = reinterpret_cast<dDrawPath_c::line_class*>(f.bytes + lineAt);
                line->field_0x0 = u8(pick(r, 0, 8));
                line->field_0x1 = u8(pick(r, 0, 4));
                line->mDataNum = u8(pick(r, 2, 6));
                indices(lineAt + offsetof(dDrawPath_c::line_class, mpData), line->mDataNum);
            }
        }
    }
    // The stage file's chunk: a count and an offset to the room, here already made a pointer.
    alignas(8) static u8 chunk[sizeof(map_path_class)];
    auto* path = reinterpret_cast<map_path_class*>(chunk);
    path->num = 1;
    const ptrdiff_t diff = f.bytes - reinterpret_cast<u8*>(&path->m_entries);
    CHECK(diff > -0x40000000 && diff < 0x40000000);
    *reinterpret_cast<BE(s32)*>(&path->m_entries) = s32(u32(s32(diff)) | 0x80000000u);
    dMpath_c::setPointer(s8(no), path, layer);
}

constexpr int Rooms = 6;
void set_icons(Random& r) {
    for (int group = 0; group < 17; ++group) {
        auto& list = icons[group];
        list.clear();
        list.resize(size_t(pick(r, 0, 2)));
        for (size_t i = 0; i < list.size(); ++i) {
            auto& it = list[i];
            it = {};
            it.setNo(u8(i));
            it.setRoomNo(s8(pick(r, 0, Rooms - 1)));
            it.setSwBit(0xFF);
            it.setType(u8(group));
            it.setTypeGroupNo(u8(group));
            it.setPos(Vec{float(pick(r, -4000, 4000)), 50.f, float(pick(r, -4000, 4000))});
        }
        for (size_t i = 0; i + 1 < list.size(); ++i) list[i].setNextDataPointer(&list[i + 1]);
        dTres_c::mTypeGroupListAll[group].mNumber = u8(list.size());
    }
}

struct State { // what dMap_c::_move decides
    float x = 0, z = 0, cm = 40;
    int room = 0;
    s8 floor = 0;
} state;

// The settings the map reads, then the map itself (it reads one of them).
dMap_c* new_map() {
    static bool made = false;
    auto& game = settings().game;
    if (!made) {
        new (&game.enableMirrorMode) dusk::ConfigVar<bool>("mirror", false);
        new (&game.enableMapBackground) dusk::ConfigVar<bool>("outline", true);
        new (&game.hudScale) dusk::ConfigVar<float>("hud", 1.0f);
        new (&game.removeQuestMapMarkers) dusk::ConfigVar<bool>("markers", false);
        made = true;
    }
    game.enableMirrorMode.setValue(false);
    game.enableMapBackground.setValue(true);
    return JKR_NEW dMap_c(96, 96, 216, 216);
}
void start(Random& r) {
    world = {};
    state = {};
    std::memset(roomFiles, 0, sizeof roomFiles);
    stagInfo = {};
    stagInfo.field_0x0a = 5;
    stagInfo.mGapLevel = 400;
    fileList = {};
    fileList.mLeftRmX = fileList.mInnerRmZ = -4000.f;
    fileList.mRightRmX = fileList.mFrontRmZ = 4000.f;
    fileList.mMaxFloorNo = 2;
    CHECK(dStage_roomControl_c::getFileList2(Rooms - 1) == &fileList);
    dMap_prm_res_s& res = *dMap_HIO_prm_res_dst_s::m_res;
    res.field_0x1ae = 3;
    res.field_0x1b0 = 30;
    res.field_0x1b2 = 24;
    res.field_0x1b4 = 12;
    res.field_0x1b6 = 8;
    res.field_0x1a8 = 24;
    res.field_0x1a9 = 10;
    res.field_0x1aa = res.field_0x1ac = 60; // the pulse of the border lines' colours (palette only)
    res.cursor_size = 20.f;
    std::memset(static_cast<void*>(&player()), 0, sizeof(daPy_py_c));
    reinterpret_cast<JUTVideo*>(videoBytes)->mRenderHeight = 448;
    dMpath_c::remove(); // a new stage
    for (int i = 0; i < Rooms; ++i) {
        set_room(0, i, r);
        if (pick(r, 0, 2) == 0) set_room(1, i, r);
    }
    doorInfo.mNum = 3;
    for (int i = 0; i < doorInfo.mNum; ++i) {
        stage_tgsc_data_class& door = doorInfo.mDrTgData[i];
        door.base.parameters = u32(pick(r, 0, Rooms - 1)) << 13 | u32(pick(r, 0, Rooms - 1)) << 19;
        door.base.position.x = float(pick(r, -4000, 4000));
        door.base.position.y = 50.f;
        door.base.position.z = float(pick(r, -4000, 4000));
    }
    set_icons(r);
}

// Something that may change between two frames of the game. Most frames, only Link moves.
void change(dMap_c& map, Random& r) {
    player().current.pos.x += float(pick(r, -60, 60));
    player().current.pos.z += float(pick(r, -60, 60));
    player().shape_angle.y += s16(pick(r, -900, 900));
    if (pick(r, 0, 2)) return;
    dMap_prm_res_s& res = *dMap_HIO_prm_res_dst_s::m_res;
    const int room = pick(r, 0, Rooms - 1);
    switch (pick(r, 0, 27)) {
    case 0: state.x += float(pick(r, -400, 400)); break;
    case 1: state.z += float(pick(r, -400, 400)); break;
    case 2: state.cm = float(pick(r, 20, 60)); break;
    case 3: state.room = world.stayRoom = room; break;
    case 4: state.floor = s8(pick(r, 0, 2)); break;
    case 5: case 6: case 7: case 8: {
        bool& it = world.switches[room][pick(r, 0, 7)];
        it = !it;
        break;
    }
    case 9: case 10: world.visited[room] = !world.visited[room]; break;
    case 11: world.hasMap = !world.hasMap; break;
    case 12: stagInfo.field_0x0a = u16(pick(r, 0, 7)); break;
    case 13: set_room(pick(r, 0, 1), room, r); break; // another room's data at the same address
    case 14: case 15: set_icons(r); break;
    case 16: settings().game.enableMirrorMode.setValue(!settings().game.enableMirrorMode.getValue()); break;
    case 17: settings().game.enableMapBackground.setValue(!settings().game.enableMapBackground.getValue()); break;
    case 18: world.renderW = pick(r, 0, 1) ? 960 : 720; break;
    case 19: world.renderH = pick(r, 0, 1) ? 544 : 408; break;
    case 20: reinterpret_cast<JUTVideo*>(videoBytes)->mRenderHeight = pick(r, 0, 1) ? 448 : 544; break;
    case 21: res.field_0x1ae = s16(pick(r, 0, 4)); break;
    case 22: res.field_0x1b0 = s16(pick(r, 0, 40)); break;
    case 23: res.field_0x1b2 = s16(pick(r, 0, 40)); break;
    case 24: (pick(r, 0, 1) ? res.field_0x1b4 : res.field_0x1b6) = s16(pick(r, 0, 40)); break;
    case 25: (pick(r, 0, 1) ? res.field_0x1a8 : res.field_0x1a9) = u8(pick(r, 0, 40)); break;
    case 26: // the scrolls between rooms
        map.field_0x8e = u8(pick(r, 0, 2));
        map.field_0x8f = u8(pick(r, 0, 6));
        map.field_0x80 = pick(r, 0, Rooms - 1);
        map.field_0x84 = pick(r, 0, Rooms - 1);
        map.field_0x88 = pick(r, 0, Rooms - 1);
        break;
    case 27: world.restartRoom = room; break;
    }
}

void draw(dMap_c& map, Painter& to, int mode) {
    using namespace twv::vita;
    painter = &to;
    CHECK(twv_vita_fast_painter_select(FastMapCache, mode));
    std::memset(partWords, 0, sizeof partWords);
    map.entry(state.x, state.z, state.cm, state.room, state.floor);
    map.draw();
}
bool same(const Painter& a, const Painter& b) {
    return a.drawing.draws ? b.drawing.draws && a.drawing.picture.px == b.drawing.picture.px : !b.drawing.draws;
}

struct Outcome {
    unsigned frames = 0, different = 0;
    uint64_t sentFull = 0, sentKept = 0;
};
Outcome play(unsigned seed, unsigned frames, bool stopAtDifference) {
    Random r(seed);
    dMap_c* map = new_map();
    start(r);
    Painter full;
    static Painter kept; // like the renderer's, it lives as long as the key
    const uint64_t sentBefore = kept.sent;
    Outcome out;
    for (; out.frames < frames; ++out.frames) {
        change(*map, r);
        draw(*map, full, twv::vita::FastOff);
        draw(*map, kept, twv::vita::FastOn);
        CHECK(dropPart >= 0 || !kept.drawing.lost());
        // Without the picture's size in the key, the renderer is the one to refuse (another size).
        if (kept.drawing.lost() || !same(full, kept)) {
            ++out.different;
            if (stopAtDifference) break;
        }
    }
    out.sentFull = full.sent;
    out.sentKept = kept.sent - sentBefore;
    JKR_DELETE(map);
    return out;
}

void verify_mode(unsigned seed) {
    using namespace twv::vita;
    Random r(seed);
    dMap_c* map = new_map();
    start(r);
    Painter full, both;
    draw(*map, both, FastOn); // its first pass may ask for the path kept by another painter: start clean
    draw(*map, both, FastOn);
    const uint32_t hits = sMapHits;
    unsigned compared = 0;
    for (unsigned frame = 0; frame < 1500; ++frame) {
        change(*map, r);
        draw(*map, full, FastOff);
        draw(*map, both, FastVerify);
        CHECK(same(full, both)); // what is shown is the full pass
        const int checked = both.drawing.checked();
        CHECK(checked != 0);
        compared += checked == 1;
    }
    CHECK(compared == sMapHits - hits && compared > 700);
    // A kept path that is wrong is seen: a colour table changed behind the key's back.
    dropPart = MapKeyRooms;
    unsigned wrong = 0;
    for (unsigned frame = 0; frame < 1500; ++frame) {
        change(*map, r);
        draw(*map, both, FastVerify);
        wrong += both.drawing.checked() == 0;
    }
    dropPart = -1;
    CHECK(wrong > 0);
    JKR_DELETE(map);
}
}

int main() {
    using namespace twv::vita;
    for (auto& e : stageTable) e = reinterpret_cast<void*>(&give_stag_info);
    for (auto& e : grafTable) e = reinterpret_cast<void*>(&give_nothing);
    for (auto& o : stageObject) o = stageTable;
    for (auto& o : grafObject) o = grafTable;
    for (int i = 0; i < 64; ++i) dStage_roomControl_c::setFileList2(i, &fileList);
    dMpath_c::createWork();
    CHECK(twv_vita_fast_painter_select(FastUnseenMap, FastOff)); // the settings page's Minimap

    Outcome all;
    for (unsigned seed = 1; seed <= 12; ++seed) {
        const Outcome one = play(seed, 1000, false);
        CHECK(!one.different);
        all.frames += one.frames;
        all.sentFull += one.sentFull;
        all.sentKept += one.sentKept;
    }
    uint32_t misses = 0;
    for (uint32_t m : sMapMisses) misses += m;
    CHECK(sMapHits + misses == all.frames && sMapHits > all.frames / 2);
    CHECK(sMapMisses[MapKeyData] && sMapMisses[MapKeyView] && sMapMisses[MapKeyRooms] && sMapMisses[MapKeySwitches]);
    CHECK(!sMapMisses[MapMissLost] && !sMapMisses[MapMissSize]);
    std::printf("map_key_test: %u frames, the same pictures; path kept in %u; draws sent %llu, %llu without\n", all.frames,
                sMapHits, (unsigned long long)all.sentKept, (unsigned long long)all.sentFull);

    // Every value of the key is needed: without it some picture comes out wrong. Not the pass's
    // logical size and one of the two half extents, which here never change on their own.
    struct { int part, word; const char* what; } const values[] = {
        {MapKeyData, -1, "map data"}, {MapKeyView, 0, "picture size"}, {MapKeyView, -1, "whole view"},
        {MapKeyView, 4, "centre x"}, {MapKeyView, 5, "centre z"}, {MapKeyView, 6, "floor, mirror, outline, halved lines"},
        {MapKeyView, 7, "outline count, border widths"}, {MapKeyView, 8, "outline widths 1 and 2"},
        {MapKeyView, 9, "outline widths 3 and 4"}, {MapKeyRooms, -1, "rooms"}, {MapKeySwitches, -1, "switches"}};
    for (const auto& v : values) {
        dropPart = v.part;
        dropWord = v.word;
        bool seen = false;
        for (unsigned seed = 1; !seen && seed <= 24; ++seed) seen = play(seed, 1000, true).different != 0;
        if (!seen) std::fprintf(stderr, "map_key_test: nothing changes without: %s\n", v.what);
        CHECK(seen);
    }
    dropPart = dropWord = -1;
    std::printf("map_key_test: a missing value is seen (%zu tried)\n", sizeof values / sizeof *values);

    verify_mode(77);
    std::puts("map_key_test: verify compares every kept pass and sees a wrong one");
    return 0;
}
