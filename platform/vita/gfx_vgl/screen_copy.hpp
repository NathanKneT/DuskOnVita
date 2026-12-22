#pragma once
// The picture the game leaves on the screen while it stops drawing the scene (--vita-gxm-screen-copy):
// behind the item wheel and the menus, and while the next area loads.
//
// The game copies the screen into a texture at that moment (GXCopyTex), then draws that texture in place
// of the scene until the menu closes or the area is there. It also copies the screen several times in
// each frame of play, for water, heat haze and motion blur. Those copies are still not made, as they
// would cost GPU time in every frame, so the game tells which copy it is about to keep: a marker in the
// stream just before it (patches/dusklight/0102).
//
// GX worker only, no SDK types: tests/screen_copy_test.cpp.
#include <cstdint>
#include <cstring>

namespace twv::vgl {
constexpr const char* ScreenCopyMarker = "twv screen";

class ScreenCopy {
public:
    void marker(const char* label) noexcept { announced_ = label && std::strcmp(label, ScreenCopyMarker) == 0; }

    // A copy of the screen into `into` (the renderer's Texture: `gpu`, its storage, and `efbCopy`, nothing to
    // show, so that a draw which samples it is left out). True when `into` now holds the screen.
    // Gpu: uint32_t copy(), the screen as drawn so far in a new texture, 0 when it could not;
    //      void release(uint32_t).
    template <class Texture, class Gpu>
    bool resolve(Texture& into, Gpu&& gpu) noexcept {
        const bool keep = announced_;
        announced_ = false;
        // The picture it held is over: the game draws the scene again, or keeps a new picture. Its storage
        // goes back to the pool instead of showing an old screen in the water.
        if (into.gpu) {
            gpu.release(into.gpu);
            into.gpu = 0;
        }
        into.efbCopy = true;
        if (!keep) return false;
        into.gpu = gpu.copy();
        into.efbCopy = into.gpu == 0;
        return !into.efbCopy;
    }

private:
    bool announced_ = false;
};
}  // namespace twv::vgl
