#pragma once
// The disc image read with the system's own calls (--vita-disc-reads=direct). Aurora opens it through SDL, SDL
// through the C library's stdio, and that library fills a buffer of 1 KiB and copies it whatever the size asked:
// sixteen system calls and copies for each 16 KiB the game reads while a place loads. Here a read is one call,
// straight into the game's memory. POSIX only, so tests/disc_file_test.cpp runs the same code.
#include <cstddef>
#include <cstdint>

struct NodDiscStream;

// What the game read from the disc since the last take, for the receipts at an area change (disc/gcm_nod.cpp).
struct TwvDiscReads {
    unsigned calls;
    unsigned longest_us;
    unsigned long long bytes, micros;
};

extern "C" {
// main_vita.cpp, before the disc is opened: 1 direct, 0 through SDL.
void twv_vita_disc_reads_select(int direct);
// patches/aurora/0038 (dvd.cpp, aurora_dvd_open) and the read-speed test (disc_locate.cpp): the stream over the
// file at `path`, or false: use SDL's (the test: the C library's).
bool twv_disc_stream_open(const char* path, NodDiscStream* out);
unsigned twv_disc_streams_opened(void); // so far: 0 when every image went through SDL
void twv_disc_reads_take(TwvDiscReads* out);
}
