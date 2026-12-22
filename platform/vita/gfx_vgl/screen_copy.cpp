// The screen's copies the game keeps, in the renderer (screen_copy.hpp). GX worker only.
#include "internal.hpp"
#include "screen_copy.hpp"

namespace twv::vgl {
namespace {
ScreenCopy screen;
struct Gpu {
    uint32_t copy() const noexcept { return allocate_screen_copy(); }
    void release(uint32_t id) const noexcept { twv_vgl_texture_delete(id); }
};
bool on() noexcept { return (twv_gpu_features() & TwvGpuFeatureScreenCopy) != 0; }
}  // namespace

void screen_copy_marker(const char* label) noexcept {
    if (on()) screen.marker(label);
}
bool screen_copy_resolve(Texture& into) noexcept {
    if (!on() || !screen.resolve(into, Gpu{})) return false;
    count("screen_pictures_kept");
    return true;
}
}  // namespace twv::vgl
// Asked by the game (patches/dusklight/0102): whether the frame that takes an area change's copy matters.
extern "C" int twv_vita_screen_copy_on(void) { return twv::vgl::on(); }
