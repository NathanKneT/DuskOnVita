// --vita-disc-reads=direct (platform/vita/disc/disc_file.cpp): a file read by one call per read gives the bytes that
// are in it at any place and length, and after an error the file is opened anew and read again. Then
// through the disc reader (disc/gcm_nod.cpp) Aurora calls, with the counts the area changes write.
//
//   tools/host_tests.sh   (builds with the host compiler and runs)
#include "disc/disc_file.hpp"
#include <nod.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include <fcntl.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { std::printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

static void put32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + size_t(i)] = uint8_t(v >> (24 - 8 * i));
}

int main() {
    std::mt19937 rng(20261223);
    const std::string path = (std::filesystem::temp_directory_path() / ("twv-disc-file-" + std::to_string(getpid()))).string();
    // A GameCube image with one file in it, and more bytes after it.
    std::vector<uint8_t> image(3000000);
    for (auto& b : image) b = uint8_t(rng());
    std::memset(image.data(), 0, 0x3000);
    std::memcpy(image.data(), "GZ2P01", 6);
    put32(image, 0x1C, 0xC2339F3D);
    put32(image, 0x420, 0x2500), put32(image, 0x424, 0x2800), put32(image, 0x428, 26), put32(image, 0x42C, 26);
    put32(image, 0x2800, 0x01000000), put32(image, 0x2808, 2);
    put32(image, 0x280C, 0), put32(image, 0x2810, 0x10004), put32(image, 0x2814, 1000000);
    image[0x2818] = 'a';
    const auto save = [&] {
        std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(image.data()), std::streamsize(image.size()));
    };
    save();

    NodDiscStream s{};
    twv_vita_disc_reads_select(0);
    CHECK(!twv_disc_stream_open(path.c_str(), &s)); // the option off: SDL's
    twv_vita_disc_reads_select(1);
    CHECK(!twv_disc_stream_open((path + "-none").c_str(), &s) && !twv_disc_stream_open(nullptr, &s));
    const int fd = open("/dev/null", O_RDONLY); // the number the next file gets
    close(fd);
    CHECK(twv_disc_stream_open(path.c_str(), &s) && s.stream_len(s.user_data) == int64_t(image.size()));
    std::vector<uint8_t> out(400000);
    const auto same = [&](uint64_t at, size_t len) {
        const size_t there = at >= image.size() ? 0 : std::min<size_t>(len, image.size() - size_t(at));
        std::fill(out.begin(), out.end(), uint8_t(0xEE));
        CHECK(s.read_at(s.user_data, at, out.data(), len) == int64_t(there));
        CHECK(std::memcmp(out.data(), image.data() + (there ? at : 0), there) == 0 && (there == out.size() || out[there] == 0xEE));
    };
    uint64_t at = 0;
    for (int i = 0; i < 4000; ++i) {
        const size_t len = rng() % 3 ? rng() % 40000 : rng() % out.size();
        same(at, len);
        at = rng() % 3 ? at + len : rng() % (image.size() + 1000); // on from there two times in three
    }
    // The card gives an error (its descriptor is gone, as after the console slept): the read does not show it.
    close(fd);
    same(5000, 100), same(5100, 70000);
    // An error of the read itself: a folder in the file's place opens, and gives one at the first byte.
    CHECK(dup2(open("/", O_RDONLY), fd) == fd);
    same(9000, 60000), same(69000, 100);
    // Gone altogether: -1 each time, until it is back.
    close(fd);
    std::filesystem::rename(path, path + "-away");
    for (int i = 0; i < 3; ++i) CHECK(s.read_at(s.user_data, 5000, out.data(), 100) == -1);
    std::filesystem::rename(path + "-away", path);
    same(5000, 100), same(70, 5);
    s.close(s.user_data);

    // Through the disc reader, as Aurora.
    CHECK(twv_disc_stream_open(path.c_str(), &s));
    NodHandle *disc = nullptr, *partition = nullptr, *file = nullptr;
    CHECK(nod_disc_open_stream(&s, nullptr, &disc) == NOD_RESULT_OK);
    CHECK(nod_disc_open_partition_kind(disc, NOD_PARTITION_KIND_DATA, nullptr, &partition) == NOD_RESULT_OK);
    CHECK(nod_partition_open_file(partition, 1, &file) == NOD_RESULT_OK);
    TwvDiscReads reads{};
    twv_disc_reads_take(&reads);
    CHECK(reads.calls == 0 && reads.bytes == 0);
    CHECK(nod_read(file, out.data(), 16384) == 16384 && std::memcmp(out.data(), image.data() + 0x10004, 16384) == 0);
    CHECK(nod_seek(file, 999990, 0) == 999990 && nod_read(file, out.data(), 32) == 10);
    CHECK(std::memcmp(out.data(), image.data() + 0x10004 + 999990, 10) == 0);
    twv_disc_reads_take(&reads);
    CHECK(reads.calls == 2 && reads.bytes == 16394 && reads.micros >= reads.longest_us);
    twv_disc_reads_take(&reads);
    CHECK(reads.calls == 0 && reads.bytes == 0 && reads.micros == 0 && reads.longest_us == 0);
    nod_free(file), nod_free(partition), nod_free(disc);
    std::filesystem::remove(path);
    std::printf("disc_file_test: all checks passed\n");
}
