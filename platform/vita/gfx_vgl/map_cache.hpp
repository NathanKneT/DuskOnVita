#pragma once
// The minimap's picture from one frame to the next (--vita-fast-map-cache, runtime/fast_painter.hpp).
//
// Two savings, both on the GX worker, with the same pixels as drawing and colouring everything:
//   - MapDrawing: the path (outline and rooms) is kept as 8-bit pixels when it is drawn; a pass
//     whose path is the same (runtime/map_key.hpp decides, on the game thread) starts from those
//     pixels, and only what lies over the path is drawn: doors, icons, cursors.
//   - MapShown: what the texture on screen was coloured from is kept too. A picture is compared with
//     it row by row and only the rows that differ are coloured again; when nothing differs, pixels
//     or colours in use, the texture is left alone.
//
// SDK-free: tests/map_cache_test.cpp.
#include "map_raster.hpp"
#include "runtime/map_key.hpp"
#include <array>

namespace twv::vgl {
// The picture of one pass. `draws` counts the path draws: with none there is no picture at all (a
// pass that sent only its back quad), and icons do not start one.
class MapDrawing {
public:
    MapPicture picture;
    unsigned draws = 0;

    // A pass starts: its back quad came.
    void begin(uint32_t w, uint32_t h, uint8_t back) noexcept {
        w_ = w;
        h_ = h;
        back_ = back;
        draws = 0;
        lost_ = checking_ = false;
    }
    // Before each path draw.
    void path_draw() {
        if (!draws) picture.begin(w_, h_, back_);
        ++draws;
    }
    // A mark of the game's in the stream. False: the kept path was asked for and is not here.
    bool mark(vita::MapMark what, uint32_t id) {
        if (what == vita::MapMarkKeep) {
            kept_.id = id;
            kept_.w = w_;
            kept_.h = h_;
            kept_.back = back_;
            kept_.draws = draws;
            if (draws) kept_.px = picture.px;
        } else if (what == vita::MapMarkUse) {
            if (!id || kept_.id != id || kept_.w != w_ || kept_.h != h_ || kept_.back != back_ || draws) {
                lost_ = true;
                return false;
            }
            draws = kept_.draws;
            if (draws) {
                picture.w = w_;
                picture.h = h_;
                picture.px = kept_.px;
            }
        } else if (what == vita::MapMarkCheck) {
            // verify: put the picture made from the kept path aside and start again.
            checking_ = !lost_;
            checkDraws_ = draws;
            if (draws) check_.swap(picture.px);
            draws = 0;
            lost_ = false;
        }
        return true;
    }
    // The pass asked for a kept path that is not here: what was drawn since is not the picture.
    bool lost() const noexcept { return lost_; }
    // verify, at the copy: 1 the full pass gave the same picture, 0 another one, -1 nothing to compare.
    int checked() const noexcept {
        if (!checking_) return -1;
        return (checkDraws_ != 0) == (draws != 0) && (!draws || check_ == picture.px);
    }

private:
    struct Kept {
        uint32_t id = 0, w = 0, h = 0; // id 0: nothing kept
        uint8_t back = 0;
        unsigned draws = 0;
        std::vector<uint8_t> px;
    };
    Kept kept_;
    std::vector<uint8_t> check_;
    uint32_t w_ = 0, h_ = 0;
    unsigned checkDraws_ = 0;
    uint8_t back_ = 0;
    bool lost_ = false, checking_ = false;
};

// The colours of the last picture put on screen, and what they were made from.
class MapShown {
public:
    std::vector<uint8_t> rgba;
    // Makes `rgba` the picture `px` (w x h indices) in `palette`'s colours, the same bytes as
    // map_colours, and returns how many rows were coloured again. `current`: the texture to be
    // written still holds the last result, so 0 means that it needs no write.
    uint32_t colour(bool current, const uint8_t* px, uint32_t w, uint32_t h, const uint8_t* palette, size_t entries) {
        const size_t pixels = size_t(w) * h;
        std::array<uint32_t, 256> table{};
        std::memcpy(table.data(), palette, std::min<size_t>(entries, 256) * 4);
        bool all = !current || w != w_ || h != h_ || px_.size() != pixels;
        for (unsigned i = 0; !all && i < 256; ++i) all = used_[i] && table[i] != table_[i];
        if (all) {
            px_.resize(pixels);
            rgba.resize(pixels * 4);
            used_.fill(0);
            w_ = w;
            h_ = h;
        }
        table_ = table;
        uint32_t rows = 0;
        for (uint32_t y = 0; y < h; ++y) {
            const uint8_t* from = px + size_t(y) * w;
            uint8_t* kept = px_.data() + size_t(y) * w;
            if (!all && std::memcmp(from, kept, w) == 0) continue;
            std::memcpy(kept, from, w);
            uint8_t* out = rgba.data() + size_t(y) * w * 4;
            for (uint32_t x = 0; x < w; ++x) {
                const uint8_t index = from[x];
                used_[index] = 1; // never taken back by a partial update: at worst a needless full one
                std::memcpy(out + size_t(x) * 4, &table[index], 4);
            }
            ++rows;
        }
        return rows;
    }

private:
    std::vector<uint8_t> px_;
    std::array<uint32_t, 256> table_{};
    std::array<uint8_t, 256> used_{};
    uint32_t w_ = 0, h_ = 0;
};
}
