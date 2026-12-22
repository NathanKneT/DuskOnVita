#pragma once
// The minimap's key (--vita-fast-map-cache, fast_painter.hpp; patches/dusklight/0090).
//
// The minimap's pass draws, every painted frame, the outline and the rooms of the map (its path:
// up to a few hundred polygons and lines), then the doors, icons and cursors over it. The path only
// depends on a few values: this class holds those values for the last path the GX worker kept
// (gfx_vgl/map_cache.hpp), and says whether the path about to be drawn is the same one.
//
// The key is the values themselves, not a hash of them: two different paths never look alike.
// Game thread only, no allocation (the game's heaps come and go with the areas), no SDK or game
// types: tests/map_key_test.cpp builds it with the game's own path code.
#include <cstdint>
#include <cstring>

namespace twv::vita {
// What a word of the key describes, and so why a path had to be drawn again. Also the numbers the
// game's patch passes to twv_vita_map_cache_add.
enum MapKeyPart : uint8_t {
    MapKeyData,     // the rooms' map data was loaded, replaced or dropped
    MapKeyView,     // centre, scale, size, floor, mirror, outline and line widths
    MapKeyRooms,    // the rooms drawn, and each one's colours and line widths (here, visited, not)
    MapKeySwitches, // a part of a room that a game switch shows or hides
    MapKeyPartCount
};
// Why a path was sent again; the first four are MapKeyPart.
enum MapMiss : uint8_t {
    MapMissFirst = MapKeyPartCount, // no kept path yet
    MapMissLost,                    // the GX worker did not have it any more
    MapMissSize,                    // more values than the key holds: sent, not kept
    MapMissCount
};
constexpr const char* MapMissNames[MapMissCount] = {"data", "view", "rooms", "switches", "first", "lost", "size"};

class MapKey {
public:
    static constexpr unsigned MaxWords = 1024;

    void begin() noexcept {
        count_ = 0;
        overflow_ = false;
    }
    void add(unsigned part, uint32_t word) noexcept {
        if (count_ == MaxWords || part >= MapKeyPartCount) {
            overflow_ = true;
            return;
        }
        Side& s = sides_[current_];
        s.words[count_] = word;
        s.parts[count_++] = uint8_t(part);
    }
    struct Answer {
        bool same = false;            // the kept path is this one
        uint32_t id = 0;              // the kept path's number; 0: do not keep this one
        MapMiss miss = MapMissFirst;  // when not the same
    };
    // `lost`: the GX worker reported that the kept path is gone.
    Answer end(bool lost) noexcept {
        Answer a;
        if (overflow_) {
            valid_ = false;
            a.miss = MapMissSize;
            return a;
        }
        Side& s = sides_[current_];
        const Side& kept = sides_[current_ ^ 1u];
        if (!valid_) a.miss = MapMissFirst;
        else if (lost) a.miss = MapMissLost;
        else {
            const unsigned both = count_ < keptCount_ ? count_ : keptCount_;
            unsigned i = 0;
            while (i < both && s.words[i] == kept.words[i] && s.parts[i] == kept.parts[i]) ++i;
            if (i == count_ && i == keptCount_) {
                a.same = true;
                a.id = id_;
                return a;
            }
            a.miss = MapMiss(i < count_ ? s.parts[i] : kept.parts[i]);
        }
        // This key becomes the kept one, under a new number (never 0).
        if (++id_ == 0) id_ = 1;
        keptCount_ = count_;
        valid_ = true;
        current_ ^= 1u;
        a.id = id_;
        return a;
    }

private:
    struct Side {
        uint32_t words[MaxWords];
        uint8_t parts[MaxWords];
    };
    Side sides_[2] = {};
    unsigned current_ = 0, count_ = 0, keptCount_ = 0;
    uint32_t id_ = 0;
    bool overflow_ = false, valid_ = false;
};

// The marks the game puts in the GX stream around the path (GXInsertDebugMarker), read back by
// gfx_vgl/map_pass.cpp in stream order: "TWM" + what + the path's number in hexadecimal.
enum MapMark : char {
    MapMarkNone = 0,
    MapMarkKeep = 'k',  // the path has just been drawn: keep the picture as it is now
    MapMarkUse = 'u',   // the path is not sent: take the kept picture
    MapMarkCheck = 'v'  // verify: the pass was drawn from the kept picture; it now starts again in full
};
constexpr unsigned MapMarkBytes = 13; // with the final zero: fits std::string's own storage
inline void mapMarkWrite(char (&out)[MapMarkBytes], MapMark mark, uint32_t id) noexcept {
    std::memcpy(out, "TWM", 3);
    out[3] = mark;
    for (unsigned i = 0; i < 8; ++i) out[4 + i] = "0123456789abcdef"[id >> (28 - 4 * i) & 15u];
    out[12] = 0;
}
inline MapMark mapMarkRead(const char* label, uint32_t& id) noexcept {
    if (!label || std::strncmp(label, "TWM", 3) != 0) return MapMarkNone;
    const char mark = label[3];
    if (mark != MapMarkKeep && mark != MapMarkUse && mark != MapMarkCheck) return MapMarkNone;
    uint32_t value = 0;
    for (unsigned i = 4; i < 12; ++i) {
        const char c = label[i];
        const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (digit < 0) return MapMarkNone; // also a label that ends too early
        value = value << 4 | uint32_t(digit);
    }
    if (label[12]) return MapMarkNone;
    id = value;
    return MapMark(mark);
}
}  // namespace twv::vita
