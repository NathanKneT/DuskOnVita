// --vita-fast-map-cache without the game: the key (runtime/map_key.hpp), the marks in the stream,
// the kept path and the colours on screen (gfx_vgl/map_cache.hpp). tests/map_key_test.cpp runs the
// same classes under the game's own map code.
#include "gfx_vgl/map_cache.hpp"
#include <cassert>
#include <cstdio>
#include <memory>
#include <random>

using namespace twv::vita;
using twv::vgl::MapDrawing;
using twv::vgl::MapShown;

static void key() {
    auto k = std::make_unique<MapKey>();
    const auto ask = [&](std::initializer_list<std::pair<MapKeyPart, uint32_t>> words, bool lost = false) {
        k->begin();
        for (const auto& [part, word] : words) k->add(part, word);
        return k->end(lost);
    };
    auto a = ask({{MapKeyData, 1}, {MapKeyView, 2}, {MapKeyRooms, 3}, {MapKeySwitches, 4}});
    assert(!a.same && a.miss == MapMissFirst && a.id == 1);
    a = ask({{MapKeyData, 1}, {MapKeyView, 2}, {MapKeyRooms, 3}, {MapKeySwitches, 4}});
    assert(a.same && a.id == 1);
    // The first difference gives the reason; a longer or shorter key is another key.
    a = ask({{MapKeyData, 9}, {MapKeyView, 2}, {MapKeyRooms, 3}, {MapKeySwitches, 4}});
    assert(!a.same && a.miss == MapMiss(MapKeyData) && a.id == 2);
    a = ask({{MapKeyData, 9}, {MapKeyView, 0}, {MapKeyRooms, 3}, {MapKeySwitches, 4}});
    assert(!a.same && a.miss == MapMiss(MapKeyView) && a.id == 3);
    a = ask({{MapKeyData, 9}, {MapKeyView, 0}, {MapKeyRooms, 3}, {MapKeySwitches, 5}});
    assert(!a.same && a.miss == MapMiss(MapKeySwitches) && a.id == 4);
    a = ask({{MapKeyData, 9}, {MapKeyView, 0}, {MapKeyRooms, 3}, {MapKeySwitches, 5}, {MapKeyRooms, 6}});
    assert(!a.same && a.miss == MapMiss(MapKeyRooms) && a.id == 5);
    a = ask({{MapKeyData, 9}, {MapKeyView, 0}, {MapKeyRooms, 3}, {MapKeySwitches, 5}});
    assert(!a.same && a.miss == MapMiss(MapKeyRooms) && a.id == 6);
    // The same word said of something else is another key.
    a = ask({{MapKeyData, 9}, {MapKeyView, 0}, {MapKeySwitches, 3}, {MapKeySwitches, 5}});
    assert(!a.same && a.id == 7);
    // Lost by the renderer: sent again under a new number, then kept as before.
    a = ask({{MapKeyData, 9}, {MapKeyView, 0}, {MapKeySwitches, 3}, {MapKeySwitches, 5}}, true);
    assert(!a.same && a.miss == MapMissLost && a.id == 8);
    a = ask({{MapKeyData, 9}, {MapKeyView, 0}, {MapKeySwitches, 3}, {MapKeySwitches, 5}});
    assert(a.same && a.id == 8);
    // The largest key is kept; one word more is sent every time and never kept.
    for (unsigned extra = 0; extra < 2; ++extra)
        for (unsigned turn = 0; turn < 2; ++turn) {
            k->begin();
            for (unsigned i = 0; i < MapKey::MaxWords + extra; ++i) k->add(MapKeyRooms, i);
            a = k->end(false);
            if (extra) assert(!a.same && a.miss == MapMissSize && a.id == 0);
            else assert(a.same == (turn == 1) && a.id == 9);
        }
    a = ask({{MapKeyData, 1}});
    assert(!a.same && a.miss == MapMissFirst && a.id == 10);
    std::puts("map_cache_test: the key keeps the last path and says what changed");
}

static void marks() {
    char label[MapMarkBytes];
    for (const uint32_t id : {1u, 0x9au, 0xdeadbeefu, 0xffffffffu})
        for (const MapMark mark : {MapMarkKeep, MapMarkUse, MapMarkCheck}) {
            mapMarkWrite(label, mark, id);
            assert(std::strlen(label) == MapMarkBytes - 1);
            uint32_t back = 0;
            assert(mapMarkRead(label, back) == mark && back == id);
        }
    uint32_t id = 7;
    for (const char* other : {"", "T", "TWM", "TWMk", "TWMk0000000", "TWMk000000001", "TWMx00000001", "TWMk0000000G",
                              "twmk00000001", "renderingDAmap_c::draw"})
        assert(mapMarkRead(other, id) == MapMarkNone && id == 7);
    assert(mapMarkRead(nullptr, id) == MapMarkNone);
    std::puts("map_cache_test: marks read back; other debug markers are not marks");
}

static void path(MapDrawing& d, uint8_t index, int x) {
    const float xy[] = {float(x), 2, float(x + 6), 2, float(x), 9};
    d.path_draw();
    twv::vgl::map_draw(d.picture, twv::vgl::MapShape::Triangles, xy, 3, nullptr, 0, index, 1.f);
}

static void drawing() {
    MapDrawing d, full;
    d.begin(16, 12, 4);
    path(d, 9, 1);
    assert(d.mark(MapMarkKeep, 5));
    path(d, 120, 4); // the cursor, over the kept path
    const auto first = d.picture.px;
    // The next pass from the kept path: the old cursor is gone, the new one drawn.
    d.begin(16, 12, 4);
    assert(d.mark(MapMarkUse, 5) && !d.lost() && d.draws == 1);
    path(d, 120, 8);
    full.begin(16, 12, 4);
    path(full, 9, 1);
    path(full, 120, 8);
    assert(d.picture.px == full.picture.px && d.picture.px != first && d.draws == full.draws);
    assert(d.checked() == -1);
    // Another number, size or back colour, or a mark that comes too late, is refused.
    const auto refused = [&](uint32_t id, uint32_t w, uint32_t h, uint8_t back, bool late) {
        d.begin(w, h, back);
        if (late) path(d, 1, 0);
        const bool lost = !d.mark(MapMarkUse, id) && d.lost();
        d.begin(16, 12, 4);
        return lost && !d.lost();
    };
    assert(refused(6, 16, 12, 4, false) && refused(0, 16, 12, 4, false) && refused(5, 17, 12, 4, false) &&
           refused(5, 16, 11, 4, false) && refused(5, 16, 12, 3, false) && refused(5, 16, 12, 4, true));
    assert(d.mark(MapMarkUse, 5) && !d.lost()); // still kept after all that
    // An empty path is kept as such: no picture, so icons do not start one.
    d.begin(16, 12, 4);
    assert(d.mark(MapMarkKeep, 6));
    d.begin(16, 12, 4);
    assert(d.mark(MapMarkUse, 6) && d.draws == 0);
    // verify: the kept pass is put aside, then compared with the full one.
    const auto check = [&](uint8_t fullIndex, bool cursor) {
        d.begin(16, 12, 4);
        path(d, 9, 1);
        d.mark(MapMarkKeep, 7);
        d.begin(16, 12, 4);
        assert(d.mark(MapMarkUse, 7));
        if (cursor) path(d, 120, 3);
        assert(d.mark(MapMarkCheck, 7));
        path(d, fullIndex, 1);
        if (cursor) path(d, 120, 3);
        return d.checked();
    };
    assert(check(9, true) == 1 && check(10, true) == 0 && check(9, false) == 1);
    d.begin(16, 12, 4);
    assert(d.mark(MapMarkUse, 7) && d.mark(MapMarkCheck, 7) && d.checked() == 0); // the full pass drew nothing
    d.begin(16, 12, 4);
    assert(d.mark(MapMarkKeep, 8)); // an empty path, checked: the same nothing
    d.begin(16, 12, 4);
    assert(d.mark(MapMarkUse, 8) && d.mark(MapMarkCheck, 8) && d.checked() == 1);
    d.begin(16, 12, 4);
    assert(!d.mark(MapMarkUse, 99) && d.mark(MapMarkCheck, 99) && !d.lost() && d.checked() == -1);
    std::puts("map_cache_test: a pass from the kept path is the full pass; a wrong path is refused");
}

// Random pictures and palettes: always map_colours' bytes, and 0 rows only when nothing changed.
static void colours() {
    std::mt19937 r(5);
    MapShown shown;
    uint32_t w = 40, h = 30;
    std::vector<uint8_t> px(size_t(w) * h, 4), palette(204 * 4), want, texture, oldPx, oldPalette;
    for (auto& c : palette) c = uint8_t(r());
    const auto entry = [](const std::vector<uint8_t>& p, uint8_t index) {
        uint32_t c = 0;
        if (size_t(index) * 4 < p.size()) std::memcpy(&c, &p[size_t(index) * 4], 4);
        return c;
    };
    unsigned none = 0, some = 0, all = 0;
    bool current = false;
    uint32_t oldW = 0, oldH = 0;
    for (unsigned frame = 0; frame < 6000; ++frame) {
        switch (r() % 8) {
        case 0: case 1: case 2: // the cursor moves
            for (unsigned i = 0; i < 6; ++i) px[r() % px.size()] = uint8_t(r() % 210); // some past the palette's end
            break;
        case 3: // a colour changes, in use or not; now and then the ground's (4), which is on every row
            palette[r() % 5 == 0 ? 4 * 4 + r() % 4 : r() % palette.size()] ^= uint8_t(1 + r() % 255);
            break;
        case 4:
            if (r() % 40 == 0) {
                w = 20 + r() % 40;
                h = 10 + r() % 40;
                px.assign(size_t(w) * h, 4);
            }
            break;
        case 5: if (r() % 40 == 0) current = false; break; // another texture
        default: break;
        }
        // The rows that have to be coloured again: another index, or an index whose colour changed.
        uint32_t needed = h;
        if (current && oldW == w && oldH == h) {
            needed = 0;
            for (uint32_t y = 0; y < h; ++y) {
                bool differs = false;
                for (size_t i = size_t(y) * w; i < size_t(y + 1) * w; ++i)
                    differs |= px[i] != oldPx[i] || entry(palette, px[i]) != entry(oldPalette, px[i]);
                needed += differs;
            }
        }
        const uint32_t rows = shown.colour(current, px.data(), w, h, palette.data(), palette.size() / 4);
        oldPx = px;
        oldW = w;
        oldH = h;
        oldPalette = palette;
        want.resize(px.size() * 4);
        twv::vgl::map_colours(px.data(), px.size(), palette.data(), palette.size() / 4, want.data());
        assert(shown.rgba == want);
        assert(rows == needed);
        if (rows) texture = shown.rgba; // the write that 0 rows leaves out
        assert(texture == want);
        current = true;
        ++(rows == 0 ? none : rows == h ? all : some);
    }
    assert(none > 1000 && some > 1000 && all > 100);
    std::printf("map_cache_test: colours as a full pass; unchanged %u, some rows %u, all rows %u\n", none, some, all);
    // A border line that pulses on four rows: those four, every time.
    w = 40;
    h = 30;
    px.assign(size_t(w) * h, 4);
    for (uint32_t y = 7; y < 11; ++y) px[size_t(y) * w + 3 + y] = 0x2D;
    shown.colour(false, px.data(), w, h, palette.data(), palette.size() / 4);
    for (unsigned frame = 0; frame < 60; ++frame) {
        ++palette[0x2D * 4 + 1];
        assert(shown.colour(true, px.data(), w, h, palette.data(), palette.size() / 4) == 4);
        want.resize(px.size() * 4);
        twv::vgl::map_colours(px.data(), px.size(), palette.data(), palette.size() / 4, want.data());
        assert(shown.rgba == want);
    }
    // As many pixels in another shape: every row is new, and the line is then found on its new rows.
    const uint32_t w2 = 4, h2 = uint32_t(px.size()) / 4;
    px.assign(size_t(w2) * h2, 4);
    px[size_t(h2 - 1) * w2] = 0x2D;
    assert(shown.colour(true, px.data(), w2, h2, palette.data(), palette.size() / 4) == h2);
    ++palette[0x2D * 4 + 1];
    assert(shown.colour(true, px.data(), w2, h2, palette.data(), palette.size() / 4) == 1);
    want.resize(px.size() * 4);
    twv::vgl::map_colours(px.data(), px.size(), palette.data(), palette.size() / 4, want.data());
    assert(shown.rgba == want);
}

int main() {
    key();
    marks();
    drawing();
    colours();
}
