// --vita-fast-unpack (platform/vita/runtime/fast_unpack.hpp, patches/dusklight/0103): Yaz0 streams made here, with
// every distance and length a copy can have, read in pieces of many sizes: the bytes must be the ones the stream
// says, none written past the output's end, and none taken from past what was read. A stream that ends too early is
// left to the game's own loop, and so is a file that is none.
#include "runtime/fast_unpack.hpp"
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
namespace unpack = twv::unpack;
using Bytes = std::vector<std::uint8_t>;

struct Stream { Bytes packed, plain; };

// `plainShare` items in 256 are plain bytes; `nearShare` copies in 256 start less than 20 bytes back.
static Stream make(std::mt19937& rng, std::uint32_t size, int plainShare, int nearShare) {
    Stream s;
    s.packed = {'Y', 'a', 'z', '0', std::uint8_t(size >> 24), std::uint8_t(size >> 16), std::uint8_t(size >> 8),
                std::uint8_t(size), 0, 0, 0, 0, 0, 0, 0, 0};
    while (s.plain.size() < size) {
        const std::size_t code = s.packed.size();
        s.packed.push_back(0);
        for (int bit = 7; bit >= 0 && s.plain.size() < size; --bit) {
            if (s.plain.empty() || int(rng() & 255) < plainShare) {
                s.packed[code] |= std::uint8_t(1 << bit);
                s.packed.push_back(std::uint8_t(rng()));
                s.plain.push_back(s.packed.back());
                continue;
            }
            const std::uint32_t there = std::min<std::size_t>(s.plain.size(), 4096);
            const std::uint32_t back = 1 + rng() % (int(rng() & 255) < nearShare ? std::min(there, 20u) : there);
            const std::uint32_t n = rng() & 3 ? 3 + rng() % 15 : 3 + rng() % 271;
            if (n < 18) {
                s.packed.push_back(std::uint8_t((n - 2) << 4 | (back - 1) >> 8));
                s.packed.push_back(std::uint8_t(back - 1));
            } else {
                s.packed.push_back(std::uint8_t((back - 1) >> 8));
                s.packed.push_back(std::uint8_t(back - 1));
                s.packed.push_back(std::uint8_t(n - 0x12));
            }
            // The last copy may say more than the size leaves: the game stops at the size.
            for (std::uint32_t i = 0; i < n && s.plain.size() < size; ++i) s.plain.push_back(s.plain[s.plain.size() - back]);
        }
    }
    s.packed.resize((s.packed.size() + 31) & ~std::size_t(31)); // the game reads a file's size rounded up to 32
    return s;
}

static std::uint32_t firstRead = 0; // of the last run
static std::int64_t run(const Stream& s, std::uint32_t most, std::uint32_t pieceBytes, Bytes& out, int failAt = -1) {
    std::unique_ptr<std::uint8_t[]> room(new std::uint8_t[unpack::RoomBytes]);
    int reads = 0;
    return unpack::file(room.get(), std::uint32_t(s.packed.size()), out.data(), most,
                        [&](std::uint8_t* to, std::uint32_t n, std::uint32_t at) {
                            CHECK(n && n <= pieceBytes && at + n <= s.packed.size());
                            if (!at) firstRead = n;
                            // What was read before is gone, but for the front the unpacker keeps it in.
                            std::memset(to, 0xEE, room.get() + unpack::RoomBytes - to);
                            if (reads++ == failAt) return false;
                            std::memcpy(to, s.packed.data() + at, n);
                            return true;
                        }, pieceBytes);
}

int main() {
    std::mt19937 rng(20261223);
    unsigned streams = 0, runs = 0;
    std::uint64_t bytes = 0;
    for (int round = 0; round < 400; ++round) {
        const std::uint32_t size = round < 100 ? 1 + rng() % 400 : 1 + rng() % 60000;
        const Stream s = make(rng, size, int(rng() % 257), int(rng() % 257));
        ++streams;
        for (const std::uint32_t piece : {64u, 96u, 160u, 1024u, 16384u, unpack::PieceBytes}) {
            Bytes out(size);
            CHECK(run(s, size, piece, out) == size && out == s.plain);
            const std::uint32_t most = 1 + rng() % size;
            Bytes part(most);
            CHECK(run(s, most, piece, part) == most && std::equal(part.begin(), part.end(), s.plain.begin()));
            CHECK(firstRead <= std::max(64u, (most + most / 8 + 73) & ~31u)); // for a few bytes, no whole piece
            runs += 2, bytes += size + most;
        }
    }
    // Every distance with every short length, and the longest, each after the same bytes.
    for (std::uint32_t back = 1; back <= 4096; back += back < 40 ? 1 : 97) {
        Stream s;
        const std::uint32_t lengths[] = {3, 4, 5, 7, 8, 9, 15, 16, 17, 18, 33, 272, 273};
        for (std::uint32_t i = 0; i < 4096; ++i) s.plain.push_back(std::uint8_t(rng()));
        for (const std::uint32_t n : lengths)
            for (std::uint32_t i = 0; i < n; ++i) s.plain.push_back(s.plain[s.plain.size() - back]);
        for (int i = 0; i < 3000; ++i) s.plain.push_back(std::uint8_t(i)); // the copies above are not at the end
        const std::uint32_t size = std::uint32_t(s.plain.size());
        s.packed = {'Y', 'a', 'z', '0', 0, std::uint8_t(size >> 16), std::uint8_t(size >> 8), std::uint8_t(size), 0, 0, 0, 0, 0, 0, 0, 0};
        std::vector<std::pair<bool, Bytes>> items;
        for (std::uint32_t i = 0; i < 4096; ++i) items.push_back({true, {s.plain[i]}});
        for (const std::uint32_t n : lengths) {
            Bytes b;
            if (n < 18) b = {std::uint8_t((n - 2) << 4 | (back - 1) >> 8), std::uint8_t(back - 1)};
            else b = {std::uint8_t((back - 1) >> 8), std::uint8_t(back - 1), std::uint8_t(n - 0x12)};
            items.push_back({false, b});
        }
        for (std::uint32_t i = size - 3000; i < size; ++i) items.push_back({true, {s.plain[i]}});
        for (std::size_t i = 0; i < items.size(); i += 8) {
            std::uint8_t code = 0;
            for (std::size_t k = 0; k < 8 && i + k < items.size(); ++k) code |= items[i + k].first ? 0x80 >> k : 0;
            s.packed.push_back(code);
            for (std::size_t k = 0; k < 8 && i + k < items.size(); ++k)
                s.packed.insert(s.packed.end(), items[i + k].second.begin(), items[i + k].second.end());
        }
        s.packed.resize((s.packed.size() + 31) & ~std::size_t(31));
        Bytes out(size);
        CHECK(run(s, size, 4096, out) == size && out == s.plain);
        ++streams, ++runs, bytes += size;
    }
    // A read that gives up, at each piece; and a file that is no such stream.
    const Stream s = make(rng, 30000, 200, 60);
    const int pieces = int((s.packed.size() + 1023) / 1024);
    for (int k = 0; k <= pieces; ++k) {
        Bytes out(30000);
        CHECK(run(s, 30000, 1024, out, k) == (k < pieces ? unpack::Failed : 30000));
    }
    Stream other = s;
    other.packed[3] = '1';
    Bytes out(30000);
    CHECK(run(other, 30000, 1024, out) == unpack::NotDone && run(s, 0, 1024, out) == unpack::NotDone);
    other = s, other.packed[6] = other.packed[7] = 0; // of no size
    CHECK(run(other, 30000, 1024, out) == unpack::NotDone);
    // Cut anywhere: the end is missing, or its size says more than there is. Nothing read or written elsewhere.
    unsigned cuts = 0;
    for (int round = 0; round < 60; ++round) {
        const std::uint32_t size = 300 + rng() % 20000;
        const Stream whole = make(rng, size, int(rng() % 257), int(rng() % 257));
        for (const std::uint32_t piece : {64u, 160u, 4096u, unpack::PieceBytes}) {
            Stream cut = whole;
            cut.packed.resize(rng() % (whole.packed.size() - 32));
            Bytes got(size);
            const std::int64_t n = cut.packed.empty() ? unpack::NotDone : run(cut, size, piece, got);
            CHECK(n == unpack::NotDone);
            cut = whole, cut.packed[4] = 1; // 16 MiB more than the stream makes
            Bytes more(size + 60000);
            const std::int64_t m = run(cut, std::uint32_t(more.size()), piece, more);
            // The zeros that round the file up to 32 may still be read as a few plain bytes or copies.
            CHECK(m == unpack::NotDone && std::equal(whole.plain.begin(), whole.plain.end() - 1, more.begin()));
            cuts += 2;
        }
    }
    std::printf("fast_unpack_test: %u streams, %u runs, %llu bytes: the same; %u cut streams left alone\n", streams, runs,
                (unsigned long long)bytes, cuts);
}
