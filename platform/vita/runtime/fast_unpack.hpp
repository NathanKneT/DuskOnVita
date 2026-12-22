#pragma once
// --vita-fast-unpack (patches/dusklight/0103): the archives on the disc are Yaz0 streams, which the game unpacks one
// byte at a time with its counters in memory. This writes the same bytes, eight or sixteen at a time.
//
// A stream is a header of 16 bytes and groups: a code byte, then eight items from its highest bit down, 1 for a byte
// as it is, 0 for a copy of 3 to 273 bytes from 1 to 4096 bytes back in the output. The copies here write and read
// a little further than asked; what is past the end of an item is written again by the next one, and the last
// GroupRoom bytes of the output are written byte by byte, so nothing outside it changes.
// No SDK or game header: tests/fast_unpack_test.cpp runs it on streams it makes. The game's own loop stays, for
// a file this one leaves to it (NotDone) and to compare with (--vita-fast-unpack=verify).
#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace twv::unpack {
constexpr std::uint32_t HeaderBytes = 16;
constexpr std::uint32_t GroupBytes = 1 + 8 * 3;      // the most a group takes from the stream
constexpr std::uint32_t ReadPast = 8;                // what a copy of plain bytes may read past them
constexpr std::uint32_t GroupRoom = 8 * 273 + 16;    // the most a group writes, and what its copies write past it
constexpr std::uint32_t PieceBytes = 128 * 1024;     // read from the disc at once (the game: 16 KiB)

inline void copy8(std::uint8_t* to, const std::uint8_t* from) {
#if defined(__ARM_NEON)
    vst1_u8(to, vld1_u8(from));
#else
    std::uint8_t kept[8];
    std::memcpy(kept, from, 8);
    std::memcpy(to, kept, 8);
#endif
}
inline void copy16(std::uint8_t* to, const std::uint8_t* from) {
#if defined(__ARM_NEON)
    vst1q_u8(to, vld1q_u8(from));
#else
    std::uint8_t kept[16];
    std::memcpy(kept, from, 16);
    std::memcpy(to, kept, 16);
#endif
}

// `n` bytes from `back` bytes before `to`, as if one by one. Writes up to 15 bytes past them.
inline std::uint8_t* repeat(std::uint8_t* to, std::uint32_t back, std::uint32_t n) {
    std::uint8_t* const stop = to + n;
    if (back < 8) {
        // Bytes that repeat every `back` also repeat every multiple of it: once a multiple of 8 or more is
        // written, copies of eight read only bytes that are there.
        std::uint32_t far = back;
        while (far < 8) far += back;
        for (std::uint32_t i = far - back; i; --i, ++to) *to = *(to - back);
        if (to >= stop) return stop;
        back = far;
    }
    if (back >= 16) {
        do copy16(to, to - back), to += 16;
        while (to < stop);
    } else {
        do copy8(to, to - back), to += 8;
        while (to < stop);
    }
    return stop;
}

// The stream from `src`, a code byte, into [dest, end). A group starts with all its bytes there up to `limit`; past it
// `more(src, limit)` brings what follows and returns where it goes on, or null when nothing does. Where the stream was
// left, or null then. `bad`: null because a copy begins before the output, which no good stream has.
template <typename More>
const std::uint8_t* groups(const std::uint8_t* src, const std::uint8_t* limit, std::uint8_t* dest, std::uint8_t* const end,
                           bool& bad, More&& more) {
    const std::uint8_t* const start = dest;
    while (dest < end) {
        if (src > limit) {
            src = more(src, limit);
            if (!src) return nullptr;
        }
        if (std::size_t(end - dest) >= GroupRoom) {
            std::uint32_t code = std::uint32_t(*src++) << 24;
            for (int left = 8; left;) {
                if (const int plain = __builtin_clz(~code)) {
                    copy8(dest, src);
                    dest += plain, src += plain, left -= plain;
                    if (!left) break;
                    code <<= plain;
                }
                const std::uint32_t a = src[0], b = src[1];
                src += 2;
                const std::uint32_t n = a >> 4 ? (a >> 4) + 2 : *src++ + 0x12u, back = ((a & 15) << 8 | b) + 1;
                if (back > std::size_t(dest - start)) return bad = true, nullptr;
                dest = repeat(dest, back, n);
                code <<= 1, --left;
            }
            continue;
        }
        std::uint32_t code = *src++;
        for (int item = 0; item < 8; ++item, code <<= 1) {
            if (code & 0x80) {
                *dest++ = *src++;
                if (dest == end) return src;
                continue;
            }
            const std::uint32_t a = src[0], b = src[1];
            src += 2;
            const std::uint32_t back = ((a & 15) << 8 | b) + 1;
            if (back > std::size_t(dest - start)) return bad = true, nullptr;
            const std::uint8_t* from = dest - back;
            for (std::uint32_t n = a >> 4 ? (a >> 4) + 2 : *src++ + 0x12u; n; --n) {
                *dest++ = *from++;
                if (dest == end) return src;
            }
        }
    }
    return src;
}

// A whole file read in pieces by `read(to, bytes, offset)` (false: it gave up) into `room`, RoomBytes long and aligned
// to 64, and unpacked to [dest, dest + most) at the most. `bytes`: the stream's, header included. Bytes written, Failed
// when a read gave up, or NotDone: no Yaz0 stream, nothing to write, or a damaged one.
constexpr std::int64_t Failed = -1, NotDone = -2;
constexpr std::uint32_t Front = 64;                  // before a piece: the end of the one before
constexpr std::uint32_t RoomBytes = Front + PieceBytes + 64;
static_assert(Front > GroupBytes && ReadPast <= 64);
template <typename Read>
std::int64_t file(std::uint8_t* room, std::uint32_t bytes, std::uint8_t* dest, std::uint32_t most, Read&& read,
                  std::uint32_t pieceBytes = PieceBytes) {
    if (bytes <= HeaderBytes || !most) return NotDone;
    // For the first bytes of a file (its header, one entry) no whole piece: the most so many can take from a stream.
    const std::uint64_t enough = (std::uint64_t(HeaderBytes) + most + most / 8 + GroupBytes + 32) & ~std::uint64_t(31);
    if (enough < pieceBytes) pieceBytes = std::uint32_t(enough);
    std::uint8_t* const piece = room + Front;
    std::uint32_t done = bytes < pieceBytes ? bytes : pieceBytes;
    if (!read(piece, done, 0u)) return Failed;
    std::uint32_t size = std::uint32_t(piece[4]) << 24 | std::uint32_t(piece[5]) << 16 | std::uint32_t(piece[6]) << 8 | piece[7];
    if (std::memcmp(piece, "Yaz0", 4) != 0 || !size) return NotDone;
    if (size > most) size = most;
    // With nothing left to read, a group starts as long as there is a byte: the last one is shorter than GroupBytes.
    // What it could take past the end is still in the room.
    const std::uint8_t* have = piece + done;
    const auto last = [&] { return done < bytes ? have - GroupBytes : have - 1; };
    bool bad = false;
    const std::uint8_t* const stop = groups(piece + HeaderBytes, last(), dest, dest + size, bad,
                             [&](const std::uint8_t* src, const std::uint8_t*& limit) -> const std::uint8_t* {
                                 if (done == bytes) return bad = true, nullptr; // it ends too early
                                 const std::uint32_t kept = std::uint32_t(have - src);
                                 std::memcpy(piece - kept, src, kept);
                                 const std::uint32_t left = bytes - done, n = left < pieceBytes ? left : pieceBytes;
                                 if (!read(piece, n, done)) return nullptr;
                                 done += n;
                                 have = piece + n;
                                 limit = last();
                                 return piece - kept;
                             });
    if (!stop) return bad ? NotDone : Failed;
    return stop > have ? NotDone : std::int64_t(size);
}
}
