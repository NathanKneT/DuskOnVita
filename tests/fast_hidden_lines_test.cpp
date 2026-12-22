// patches/dusklight/0094 (--vita-fast-hidden-lines): the game's own line materials (the patched m_Do_ext.cpp),
// off, on and in verify over the same made-up days. Ropes and hair of both kinds, one width or one per point,
// are updated in ticks that another tick follows or not, once or twice, with more points or fewer, from a
// camera that moves; some are painted without a new update (and, after one with fewer points, show the end of
// an older ribbon); actors go away without a word and others are born in the same memory. The painter has to
// get the same bytes. Then what verify is there for: a ribbon that is not what the points give.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <random>
#include <vector>
#include "d/d_com_inf_game.h"
#include "dusk/game_clock.h"
#include "dusk/interp/frame_interpolation.h"
#include "dusk/interp/line.h"
#include "m_Do/m_Do_ext.h"

namespace {
int mode = 0;
bool successor = false, interpolated = false;
unsigned long left = 0, late = 0, verified = 0, wrong = 0;
view_class view;
std::mt19937 rng;
int below(int n) {return int(rng() % unsigned(n));}
float real(float range) {return std::uniform_real_distribution<float>(-range, range)(rng);}
struct Hash {
    std::uint64_t value = 14695981039346656037ull;
    void add(const void* data, std::size_t bytes) {
        for (std::size_t i = 0; i < bytes; ++i) value = (value ^ static_cast<const unsigned char*>(data)[i]) * 1099511628211ull;
    }
} painted;
const void* arrays[32];
unsigned sizes[32];
}
view_class* dComIfGd_getView() {return &view;}
extern "C" int twv_vita_fast_actor_mode(int which) {assert(which == 20); return mode;}
extern "C" void twv_vita_fast_actor_count(int which, int fast, int mismatch) {
    assert(which == 20 && mode != 0);
    left += fast == 1, late += fast == 2;
    if (mismatch >= 0) ++verified, wrong += unsigned(mismatch);
}
bool dusk::game_clock::vita_tick_has_successor() {return successor;}
bool dusk::interp::is_enabled() {return interpolated;}
void dusk::interp::line::reset(const void*) {}
void dKy_Global_amb_set(dKy_tevstr_c*) {}

// The painter: what the vertex indices of each strip read from the arrays set for it.
extern "C" {
void GXSetArray(GXAttr attr, const void* data, u32 size, u8, bool) {arrays[attr] = data, sizes[attr] = size;}
void GXBegin(GXPrimitive, GXVtxFmt, u16 vertices) {
    painted.add(&vertices, sizeof vertices);
    for (const GXAttr attr : {GX_VA_POS, GX_VA_NRM, GX_VA_TEX0}) if (arrays[attr]) painted.add(arrays[attr], sizes[attr]);
}
void GXPosition1x16(u16) {}
void GXNormal1x16(u16) {}
void GXTexCoord1x16(u16) {}
void GXEnd() {}
void GXSetTevColor(GXTevRegID, GXColor color) {painted.add(&color, sizeof color);}
void GXLoadTexObj(GXTexObj*, GXTexMapID) {}
void GXSetTexCoordScaleManually(GXTexCoordID, GXBool, u16, u16) {}
u16 GXGetTexObjWidth(const GXTexObj*) {return 8;}
u16 GXGetTexObjHeight(const GXTexObj*) {return 8;}
void GXInitTexObj(GXTexObj*, const void*, u16, u16, GXTexFmt, GXTexWrapMode, GXTexWrapMode, GXBool) {}
void GXInitTexObjLOD(GXTexObj*, GXTexFilter, GXTexFilter, f32, f32, f32, GXBool, GXBool, GXAnisotropy) {}
void DCStoreRangeNoSync(void*, u32) {}
}
// The game's heap: only its arrays are asked for. They stay until the end of the program.
namespace {
std::vector<std::unique_ptr<char[]>>& blocks = *new std::vector<std::unique_ptr<char[]>>;
void* taken(std::size_t size) {
    blocks.emplace_back(new char[size]);
    std::memset(blocks.back().get(), 0x5a, size); // as the game's: what was there before
    return blocks.back().get();
}
}
void* operator new(size_t size, JKRHeapToken) noexcept {return taken(size);}
void* operator new(size_t size, JKRHeapToken, int) noexcept {return taken(size);}
void* operator new(size_t size, JKRHeapToken, JKRHeap*, int) noexcept {return taken(size);}

namespace {
constexpr int Places = 90, MostLines = 6, MostPoints = 24;
struct Place {
    alignas(16) unsigned char memory[256];
    int lines, points;
    bool alive, textured, sized, updated;
    mDoExt_3DlineMat0_c* plain() {return reinterpret_cast<mDoExt_3DlineMat0_c*>(memory);}
    mDoExt_3DlineMat1_c* textures() {return reinterpret_cast<mDoExt_3DlineMat1_c*>(memory);}
    cXyz* pos(int i) {return textured ? textures()->getPos(i) : plain()->getPos(i);}
    f32* size(int i) {return textured ? textures()->getSize(i) : plain()->getSize(i);}
};
static_assert(sizeof(mDoExt_3DlineMat0_c) <= 256 && sizeof(mDoExt_3DlineMat1_c) <= 256);
std::vector<Place> heap;

void birth(Place& p) {
    p.lines = 1 + below(MostLines), p.points = 3 + below(MostPoints - 2);
    p.textured = below(2), p.sized = below(2), p.alive = true, p.updated = false;
    static ResTIMG image;
    int ready;
    if (p.textured) {
        new (p.memory) mDoExt_3DlineMat1_c;
        ready = p.textures()->init(u16(p.lines), u16(p.points), &image, p.sized);
    } else {
        new (p.memory) mDoExt_3DlineMat0_c;
        ready = p.plain()->init(u16(p.lines), u16(p.points), p.sized);
    }
    assert(ready);
}
void move(Place& p) {
    for (int i = 0; i < p.lines; ++i) {
        cXyz at(real(500), real(200), real(500));
        for (int k = 0; k < p.points; ++k) {
            if (below(12)) at.x += real(9), at.y += real(9), at.z += real(9); // two points in one place, now and then
            p.pos(i)[k] = at;
            if (p.sized) p.size(i)[k] = std::fabs(real(4));
        }
    }
}
bool tooFew = true; // now and then, no ribbon at all
void update(Place& p) {
    alignas(16) static unsigned char light[sizeof(dKy_tevstr_c)]; // only its address is used
    dKy_tevstr_c* const tev = reinterpret_cast<dKy_tevstr_c*>(light);
    GXColor color = {u8(rng()), u8(rng()), u8(rng()), 255};
    // All the points, or fewer, or a number the material corrects (negative or too large: all of them), or too few
    // for a ribbon.
    const int number = tooFew && below(8) == 0 ? below(3) : below(3) ? p.points : below(3) ? 2 + below(p.points - 1) : below(2) ? -1 : 200;
    const u16 taper = u16(below(3) ? 0 : 1 + below(5));
    const float width = below(2) ? 1.0f + std::fabs(real(4)) : 9.0f + std::fabs(real(9));
    if (p.sized) {
        if (p.textured) p.textures()->update(number, color, tev);
        else p.plain()->update(number, color, tev);
    } else if (p.textured) {
        p.textures()->update(number, width, color, taper, tev);
    } else {
        p.plain()->update(number, width, color, taper, tev);
    }
    p.updated = true;
}
void draw(Place& p) {
    std::memset(arrays, 0, sizeof arrays);
    if (p.textured) p.textures()->draw();
    else p.plain()->draw();
}

std::uint64_t play(unsigned seed, int which, int days, int crowd) {
    mode = which, left = late = verified = wrong = 0;
    rng.seed(seed);
    painted = Hash{};
    heap.assign(Places, Place{});
    for (int frame = 0; frame < days; ++frame) {
        const int ticks = 1 + below(3);
        for (int tick = 0; tick < ticks; ++tick) {
            successor = tick + 1 < ticks;
            if (below(30) == 0) // a change of place: everything goes, half of it written over
                for (Place& p : heap) {
                    p.alive = false;
                    if (below(2)) for (unsigned char& c : p.memory) c = u8(rng());
                }
            for (int n = 0; n < crowd; ++n) {
                Place& p = heap[below(Places)];
                if (!p.alive || below(30) == 0) birth(p);
            }
            view.lookat.eye.x = real(800), view.lookat.eye.y = real(300), view.lookat.eye.z = real(800);
            for (Place& p : heap) {
                if (!p.alive || below(10) == 0) continue;
                if (below(25) == 0) { // the same object, initialised again
                    static ResTIMG image;
                    if (p.textured) p.textures()->init(u16(p.lines), u16(p.points), &image, p.sized);
                    else p.plain()->init(u16(p.lines), u16(p.points), p.sized);
                }
                move(p);
                update(p);
                if (below(9) == 0) update(p);
                if (below(5) == 0) move(p); // the points of the next tick, the ribbons of this one
            }
        }
        successor = false;
        view.lookat.eye.x = real(800);
        const cXyz eye = view.lookat.eye;
        for (Place& p : heap) for (int times = below(4) == 0 ? 0 : 1 + (below(5) == 0); p.alive && p.updated && times; --times) draw(p);
        assert(eye.x == view.lookat.eye.x && eye.y == view.lookat.eye.y && eye.z == view.lookat.eye.z);
    }
    return painted.value;
}
}

int main() {
    unsigned long allLeft = 0, allLate = 0, allVerified = 0;
    for (unsigned seed = 0; seed < 4; ++seed) {
        // A village's ropes, and more than there is room for: the rest is made at once.
        for (const int crowd : {3, 40}) {
            const std::uint64_t off = play(seed, 0, 60, crowd);
            assert(!left && !late && !verified);
            const std::uint64_t on = play(seed, 1, 60, crowd);
            assert(on == off && left > 300 && late > 20 && late < left / 2 && !verified);
            allLeft += left, allLate += late;
            const std::uint64_t checked = play(seed, 2, 60, crowd);
            assert(checked == off && !left && !late && verified > 300 && !wrong);
            allVerified += verified;
        }
    }
    // Verify finds a ribbon that somebody wrote without an update, whichever array it is in.
    mode = 2, tooFew = false;
    for (const int defect : {0, 1, 2, 3}) {
        heap.assign(Places, Place{});
        do birth(heap[0]); while (!heap[0].textured);
        verified = wrong = 0;
        move(heap[0]);
        successor = true;
        update(heap[0]);
        mDoExt_3Dline_c& line = heap[0].textures()->mpLines[0];
        const int at = heap[0].textures()->mIsDrawn;
        if (defect == 1) line.field_0x8[at][1].y += 0.5f;
        if (defect == 2) line.field_0x10[at][1].z ^= 1;
        if (defect == 3) line.field_0x18[at][1].y += 0.5f;
        successor = false;
        update(heap[0]);
        assert(verified == 1 && wrong == (defect != 0));
    }
    std::printf("fast_hidden_lines_test ok: %lu updates left out, %lu of them made for the painter, the same ribbons; "
                "%lu verified, 0 wrong\n", allLeft, allLate, allVerified);
    std::fflush(stdout);
    std::_Exit(0); // the game's file also has globals whose destructors are not here
}
