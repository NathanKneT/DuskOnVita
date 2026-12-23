// The map screens' pictures: the off-screen pass of d_map_path.cpp, drawn on the CPU.
//
// The game draws a map into a frame buffer of its own (GXCreateFrameBuffer), in flat colours whose
// red byte is a palette index, copies it to an 8-bit texture (GXCopyTex, GX_CTF_R8) and shows that
// texture through its palette. The renderer has no off-screen frame buffer and no copy, so this
// one pass is followed here from end to end:
//   - the pass begins (map_pass_begin);
//   - its first draw tells whether it is a map: the game's "back quad", four vertices in one flat
//     colour with no texture, no blending and no depth test (map_pass_draw). Any other pass
//     (shadows, bloom, depth of field) is left to the caller, which drops it as before;
//   - each following flat polygon and line is drawn into an 8-bit picture (map_raster.hpp);
//   - the copy keeps that picture inside the copy's own texture (map_pass_resolve): Aurora may ask
//     for the palette conversion again later without a new copy;
//   - the conversion turns indices into colours and uploads them to the texture the game samples
//     (map_palette_convert).
// A pass that sent only its back quad keeps nothing: that is the minimap while
// --vita-fast-unseen-map leaves its path out (patches/dusklight/0052 and 0073), and its picture
// stays undrawn as before.
//
// The textured squares (dungeon doors, minimap icons) are drawn too, from the icon's own I4 texels
// and the game's two-stage "intensity to palette index" rule. Not drawn: the round line ends
// (GX_POINTS) of the field map's decoration lines.
//
// The minimap's path (its outline and rooms) is the same picture for as long as Link stays in a
// place: with --vita-fast-map-cache (runtime/fast_painter.hpp) the game marks it in the stream
// (map_pass_marker), it is kept here and the next passes start from it (map_cache.hpp MapDrawing).
// The conversion then only colours the rows that changed, in their indices or in a colour they use
// (the border lines pulse), and leaves the texture alone when none did (MapShown; the map screens
// gain from it too). In play that is every row of every frame: Aurora makes a new texture for the
// conversion each time a colour changes, and a border pulses everywhere. With --vita-gxm-map-palette
// the texture holds the indices and the colours, and the GPU looks the colours up.
//
// Everything here runs where Aurora processes the GX stream (the GX worker thread in the play
// profile), in stream order: no lock.
//
// Cost receipt (map_pass_report, every 60 frames from backend.cpp end_frame, with the counters):
// gfx_map_pass_window, only for a window in which a pass had a path (the map screens, or the
// minimap with the settings page's Minimap on): the frames, those passes, the draws they took
// after the back quad (path, icons, not drawn), the most in one pass, the size of the pass with the
// most draws, and the passes' span: the clock time from the back quad to the copy (two clock reads
// per pass), plus the palette conversions. The span holds Aurora's decode of the path and its
// drawing here, but also the GX worker's waits for the game thread writing the path (the worker
// sleeps when it has caught up; without the worker it is all game-thread time): a rough guide, not
// the worker's own time. The frame times with the minimap on and off (prof_frame_*) give the real
// cost. A pass without a path (the minimap left out) is not counted. With the map cache a second
// line, gfx_map_cache_window: paths kept, passes started from the kept path, pictures put on screen
// without a write, rows coloured again out of the rows shown.
#include "internal.hpp"
#include "map_cache.hpp"
#include "runtime/fast_painter.hpp"
#include "runtime/telemetry.hpp"
#include <array>
#include <cmath>
#include <cstdio>

// runtime/fast_painter.cpp, absent from a build of the renderer alone.
extern "C" int twv_vita_fast_painter_mode(unsigned option) __attribute__((weak));
extern "C" void twv_vita_map_cache_note(int what) __attribute__((weak));
// gfx_gxm/gxm_backend.cpp: texture writes given up because the pool was full.
extern "C" uint32_t twv_gxm_texture_writes_lost(void) __attribute__((weak));

namespace twv::vgl {
namespace {
enum class Pass : uint8_t { Unknown, Map, Other };
Pass pass = Pass::Other;
uint32_t passW = 0, passH = 0;
MapDrawing drawing;
MapPicture& picture = drawing.picture;
MapShown shown;
uint32_t shownSerial = 0; // the texture that holds `shown` has this number (Texture::mapShown)
std::vector<float> positions, coordinates;
std::vector<uint8_t> colours;

// The cost receipt's window (see the top of the file) and the pass being drawn.
struct CostWindow {
    uint32_t passes = 0, draws = 0, maxDraws = 0, w = 0, h = 0;
    uint64_t us = 0;
    uint32_t kept = 0, used = 0, unchanged = 0, rows = 0, rowsShown = 0; // the map cache
};
CostWindow window;
uint32_t passDraws = 0; // draws after the back quad in this pass
uint64_t passStart = 0; // when its back quad came

// --vita-fast-map-cache (runtime/fast_painter.hpp; fixed before the game starts).
int cache_mode() noexcept {
    return twv_vita_fast_painter_mode ? twv_vita_fast_painter_mode(twv::vita::FastMapCache) : int(twv::vita::FastOff);
}
uint32_t writes_lost() noexcept { return twv_gxm_texture_writes_lost ? twv_gxm_texture_writes_lost() : 0; }
void cache_note(int what) noexcept {
    if (twv_vita_map_cache_note) twv_vita_map_cache_note(what);
}

bool flat_colour(const Pipeline& p) noexcept { return p.info.sampledTextures.none(); }
// The red byte of a TEV colour register (1 = GX_TEVREG0): the game sets {index, 0, 0, 0}.
uint8_t register_red(unsigned reg) noexcept {
    return uint8_t(std::clamp(std::lround(aurora::gx::g_gxState.colorRegs[reg][0] * 255.f), 0l, 255l));
}
uint8_t palette_index() noexcept { return register_red(1); }

// A door or icon square: quads with a texture coordinate, texture 0 an I4 picture, two TEV stages.
bool icon_squares(const Pipeline& p, const aurora::gx::DrawData& data, float left, float top, float width, float height) noexcept {
    const auto& c = p.config.shaderConfig;
    const auto& object = aurora::gx::g_gxState.textures[0].texObj;
    const auto* texels = static_cast<const uint8_t*>(object.data);
    if (c.lineMode || c.tevStageCount != 2 || !p.info.sampledTextures.test(0) || !texels || object.format() != GX_TF_I4 ||
        !object.width() || !object.height() || data.vtxCount < 4)
        return false;
    positions.resize(size_t(data.vtxCount) * 2);
    coordinates.resize(size_t(data.vtxCount) * 2);
    if (!decode_screen_positions(p, data, left, top, width, height, positions.data(), coordinates.data())) return false;
    const unsigned base = register_red(2), floor = register_red(3); // GX_TEVREG1, GX_TEVREG2
    const uint32_t w = object.width(), h = object.height();
    const auto texel = [&](float u, float v, uint8_t& index) { return map_icon_index(map_i4_texel(texels, w, h, u, v), base, floor, index); };
    const auto tri = [&](uint32_t i, uint32_t j, uint32_t k) {
        if (i < data.vtxCount && j < data.vtxCount && k < data.vtxCount)
            picture.textured(&positions[2 * i], &positions[2 * j], &positions[2 * k], &coordinates[2 * i], &coordinates[2 * j],
                             &coordinates[2 * k], texel);
    };
    if (data.indexCount) {
        const auto* indices = reinterpret_cast<const uint16_t*>(uintptr_t(data.idxRange.offset));
        for (uint32_t i = 0; i + 2 < data.indexCount; i += 3) tri(indices[i], indices[i + 1], indices[i + 2]);
    } else if (data.primitive == GX_QUADS) {
        for (uint32_t i = 0; i + 3 < data.vtxCount; i += 4) {
            tri(i, i + 1, i + 2);
            tri(i, i + 2, i + 3);
        }
    } else {
        return false;
    }
    return true;
}
}

void map_pass_begin(uint32_t w, uint32_t h) noexcept {
    pass = Pass::Unknown;
    passW = w;
    passH = h;
    passDraws = 0;
}

bool map_pass_draw(const Pipeline& p, const aurora::gx::DrawData& data, float left, float top, float width, float height) noexcept {
    const auto& c = p.config;
    if (pass == Pass::Unknown) {
        const bool back = flat_colour(p) && !c.shaderConfig.lineMode && c.shaderConfig.tevStageCount == 1 && data.vtxCount == 4 &&
                          c.blendMode == GX_BM_NONE && !c.depthCompare && passW && passH && passW <= 1024 && passH <= 1024;
        pass = back ? Pass::Map : Pass::Other;
        if (back) {
            drawing.begin(passW, passH, palette_index());
            passStart = twv_vgl_time_us();
        }
        return back; // the back quad covers the whole target: the picture starts filled with it
    }
    if (pass != Pass::Map) return false;
    if (!data.vtxCount) return true;
    ++passDraws;
    if (!flat_colour(p) || c.shaderConfig.lineMode == 3) {
        // A square on a picture that has no path yet would start it: only on one that has.
        if (drawing.draws && icon_squares(p, data, left, top, width, height)) count("map_icons_drawn");
        else count("map_draws_not_drawn");
        return true;
    }
    positions.resize(size_t(data.vtxCount) * 2);
    if (!decode_screen_positions(p, data, left, top, width, height, positions.data())) {
        count("map_draws_not_drawn");
        return true;
    }
    drawing.path_draw();
    const int line = c.shaderConfig.lineMode;
    const MapShape shape = line == 1 ? MapShape::Lines : line == 2 ? MapShape::LineStrip :
        data.primitive == GX_TRIANGLESTRIP ? MapShape::Strip : data.primitive == GX_TRIANGLEFAN ? MapShape::Fan :
        data.primitive == GX_QUADS ? MapShape::Quads : MapShape::Triangles;
    // A line's index list is the quad Aurora's own shader would instance: not the line.
    const auto* indices = line ? nullptr : reinterpret_cast<const uint16_t*>(uintptr_t(data.idxRange.offset));
    // GX line widths are sixths of a pixel.
    map_draw(picture, shape, positions.data(), data.vtxCount, indices, line ? 0 : data.indexCount, palette_index(),
             float(aurora::gx::g_gxState.lineWidth) / 6.f);
    count("map_draws_drawn");
    return true;
}

void map_pass_marker(const char* label) noexcept {
    uint32_t id = 0;
    const auto mark = twv::vita::mapMarkRead(label, id);
    if (mark == twv::vita::MapMarkNone || pass != Pass::Map) return;
    if (!drawing.mark(mark, id)) {
        count("map_kept_paths_lost");
        cache_note(twv::vita::MapCacheLost); // the game sends the path again
        return;
    }
    if (mark == twv::vita::MapMarkKeep) ++window.kept;
    else if (mark == twv::vita::MapMarkUse) ++window.used;
}

bool map_pass_resolve(Texture& into, uint32_t format) noexcept {
    if (format != GX_CTF_R8) return false;
    // verify, before anything returns: a full pass that drew nothing over a kept path that has
    // something is a difference too.
    if (pass == Pass::Map)
        if (const int same = drawing.checked(); same >= 0)
            cache_note(same ? twv::vita::MapCacheChecked : twv::vita::MapCachePictureDiffers);
    // The kept path was not here (counted above): the last picture stays for this frame.
    if (pass == Pass::Map && drawing.lost() && !into.cpu.empty()) return true;
    if (pass != Pass::Map || !drawing.draws || drawing.lost() || into.size.width != picture.w || into.size.height != picture.h) {
        into.cpu.clear(); // no picture this time: a conversion asked for later must not show an old one
        return false;
    }
    into.cpu = picture.px;
    count("map_pictures_copied");
    ++window.passes;
    window.draws += passDraws;
    window.us += twv_vgl_time_us() - passStart;
    if (passDraws >= window.maxDraws) {
        window.maxDraws = passDraws;
        window.w = passW;
        window.h = passH;
    }
    return true;
}

bool map_palette_convert(Texture* source, Texture* target, Texture* palette, bool eightBit) noexcept {
    if (!source || !target || !palette) return false;
    const size_t pixels = size_t(target->size.width) * target->size.height;
    const bool picture = eightBit && source->cpu.size() == pixels && source->size.width == target->size.width &&
                         palette->cpu.size() >= 4;
    // The map cache's verify compares colours made here, so it keeps the other way.
    if (picture && (twv_gpu_features() & TwvGpuFeatureMapPalette) && cache_mode() != twv::vita::FastVerify) {
        const uint64_t start = twv_vgl_time_us();
        std::array<uint32_t, 256> table{}; // an index past the palette's end: transparent black, as map_colours
        std::memcpy(table.data(), palette->cpu.data(), std::min(palette->cpu.size() / 4, table.size()) * 4);
        const uint32_t made = allocate_indexed(target->gpu, target->size.width, target->size.height, source->cpu.data(), table.data());
        if (made) target->gpu = made; // no room: the last picture stays for this frame
        window.us += twv_vgl_time_us() - start;
        target->efbCopy = !target->gpu;
        if (target->gpu) count("map_pictures_shown");
        return target->gpu != 0;
    }
    // A copy's texture has no storage until something writes it (textures.cpp): this is that write.
    if (picture && !target->gpu) target->gpu = allocate_storage(target->size.width, target->size.height, 1);
    if (!picture || !target->gpu) {
        target->efbCopy = true; // nothing to show: draws that sample it are left out, as before
        return false;
    }
    const uint64_t start = twv_vgl_time_us();
    const uint32_t w = target->size.width, h = target->size.height;
    const uint8_t* const table = palette->cpu.data();
    const size_t entries = palette->cpu.size() / 4;
    const int mode = cache_mode();
    uint32_t rows = h;
    if (mode != twv::vita::FastOff) {
        rows = shown.colour(target->mapShown && target->mapShown == shownSerial, source->cpu.data(), w, h, table, entries);
        // One texture at a time holds `shown`: another one written before is no longer current.
        if (rows) target->mapShown = ++shownSerial ? shownSerial : ++shownSerial;
        window.rows += rows;
        window.rowsShown += h;
        window.unchanged += rows == 0;
    }
    if (mode != twv::vita::FastOn) {
        colours.resize(pixels * 4);
        map_colours(source->cpu.data(), pixels, table, entries, colours.data());
        if (mode == twv::vita::FastVerify && colours != shown.rgba) cache_note(twv::vita::MapCacheColoursDiffer);
    }
    // verify writes the full result every time, as off does.
    if (rows || mode == twv::vita::FastVerify) {
        const uint32_t lost = writes_lost();
        twv_vgl_texture_write(target->gpu, 0, w, h, mode == twv::vita::FastOn ? shown.rgba.data() : colours.data());
        if (writes_lost() != lost) target->mapShown = 0; // it still holds an older picture: written again next time
    }
    window.us += twv_vgl_time_us() - start;
    target->efbCopy = false;
    count("map_pictures_shown");
    return true;
}

void map_pass_report(uint32_t frames) noexcept {
    if (window.passes && frames) {
        // Per frame: draws and span over the window's frames (one decimal; ms with two).
        const uint64_t drawsX10 = uint64_t(window.draws) * 10 / frames, us = window.us / frames;
        char text[192];
        std::snprintf(text, sizeof text,
                      "frames=%lu;passes=%lu;draws=%lu;draws_per_frame=%lu.%lu;max_pass_draws=%lu;span_us=%llu;"
                      "span_ms_per_frame=%llu.%02llu;size=%lux%lu",
                      (unsigned long)frames, (unsigned long)window.passes, (unsigned long)window.draws,
                      (unsigned long)(drawsX10 / 10), (unsigned long)(drawsX10 % 10), (unsigned long)window.maxDraws,
                      (unsigned long long)window.us, (unsigned long long)(us / 1000),
                      (unsigned long long)(us % 1000 / 10), (unsigned long)window.w, (unsigned long)window.h);
        twv::vita::telemetryText("gfx_map_pass_window", text);
        if (cache_mode() != twv::vita::FastOff) {
            std::snprintf(text, sizeof text, "kept=%lu;used=%lu;unchanged=%lu;rows=%lu;rows_shown=%lu", (unsigned long)window.kept,
                          (unsigned long)window.used, (unsigned long)window.unchanged, (unsigned long)window.rows,
                          (unsigned long)window.rowsShown);
            twv::vita::telemetryText("gfx_map_cache_window", text);
        }
    }
    window = {};
}
}
