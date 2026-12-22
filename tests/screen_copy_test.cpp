// --vita-gxm-screen-copy (gfx_vgl/screen_copy.hpp): which copies of the screen are made, what the copy's
// texture holds afterwards, and that no storage is lost, over the frames of a menu and of an area change.
// Argument: the game's patch, which must announce its two copies with the marker the renderer knows.
#include "gfx_vgl/screen_copy.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <set>
#include <string>

namespace {
struct Texture {
    uint32_t gpu = 0;
    bool efbCopy = true;  // as textures.cpp makes them
};
struct Gpu {
    std::set<uint32_t>& live;
    uint32_t& next;
    bool& full;
    int& copies;
    uint32_t copy() const {
        if (full) return 0;
        ++copies;
        live.insert(++next);
        return next;
    }
    void release(uint32_t id) const { assert(live.erase(id) == 1); }
};
}  // namespace

int main(int argc, char** argv) {
    using twv::vgl::ScreenCopy;
    std::set<uint32_t> live;
    uint32_t next = 0;
    bool full = false;
    int copies = 0;
    const Gpu gpu{live, next, full, copies};
    ScreenCopy screen;
    Texture small, whole;  // the texture the water and the menus share, and the area change's own

    // Play: the water's copies are not made, however many there are.
    for (int i = 0; i < 12; ++i) assert(!screen.resolve(small, gpu) && !small.gpu && small.efbCopy);
    assert(copies == 0 && live.empty());

    // The item wheel opens: the scene, the water's copies, then the one to keep.
    assert(!screen.resolve(small, gpu));
    screen.marker("twv screen");
    assert(screen.resolve(small, gpu) && small.gpu && !small.efbCopy && copies == 1 && live.size() == 1);
    // While it is open nothing is copied; a second menu opens over the first and takes its own picture.
    screen.marker("twv screen");
    const uint32_t first = small.gpu;
    assert(screen.resolve(small, gpu) && small.gpu != first && copies == 2 && live.size() == 1);
    // It closes: a copy of the scene in play gives the storage back, and the water never shows the old picture.
    assert(!screen.resolve(small, gpu) && !small.gpu && small.efbCopy && live.empty());

    // An area change keeps its picture in its own texture while the new area's water copies go on.
    screen.marker("twv screen");
    assert(screen.resolve(whole, gpu) && live.size() == 1);
    for (int i = 0; i < 3; ++i) assert(!screen.resolve(small, gpu));
    assert(whole.gpu && !whole.efbCopy && live.count(whole.gpu));

    // No room, or a copy the GPU refuses: left out as before the option, and the next one works.
    full = true;
    screen.marker("twv screen");
    assert(!screen.resolve(whole, gpu) && !whole.gpu && whole.efbCopy && live.empty());
    full = false;
    screen.marker("twv screen");
    assert(screen.resolve(whole, gpu) && whole.gpu && !whole.efbCopy);

    // The marker counts for the next copy only, and only when it is this one, right before the copy.
    screen.marker("twv screen");
    screen.marker("TWMu1");
    assert(!screen.resolve(small, gpu));
    screen.marker(nullptr);
    assert(!screen.resolve(small, gpu));
    screen.marker("twv screens");
    assert(!screen.resolve(small, gpu));

    // The game's patch adds two markers, each right before the copy it announces.
    assert(argc == 2);
    std::ifstream in(argv[1]);
    assert(in);
    const std::string call = std::string("GXInsertDebugMarker(\"") + twv::vgl::ScreenCopyMarker + "\");";
    int markers = 0, left = 0;  // left: lines in which the announced copy still has to come
    for (std::string line; std::getline(in, line);) {
        if (line.find(call) != std::string::npos) {
            assert(line[0] == '+' && left == 0);
            ++markers;
            left = 3;
        } else if (left && line.find("GXCopyTex(") != std::string::npos) {
            left = 0;
        } else if (left) {
            --left;
            assert(left);
        }
    }
    assert(markers == 2 && left == 0);
    std::printf("screen_copy_test: %d copies, all accounted for\n", copies);
    return 0;
}
