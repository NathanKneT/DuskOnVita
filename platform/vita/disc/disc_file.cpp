#include "disc/disc_file.hpp"
#include <fcntl.h>
#include <nod.h>
#include <new>
#include <string>
#include <sys/types.h>
#include <unistd.h>

namespace {
bool sDirect = false;
unsigned sOpened = 0;

struct DiscFile {
    std::string path;
    int fd = -1;
    std::uint64_t at = 0; // where the next read goes on without a seek
};
constexpr std::uint64_t Nowhere = ~std::uint64_t(0);

// Fills `len` bytes unless the file ends first; bytes read, or -1.
std::int64_t fill(DiscFile& file, std::uint64_t offset, std::uint8_t* to, std::size_t len) {
    std::size_t total = 0;
    bool good = file.at == offset || lseek(file.fd, off_t(offset), SEEK_SET) == off_t(offset);
    while (good && total < len) {
        const ssize_t n = read(file.fd, to + total, len - total);
        if (n == 0) break;
        good = n > 0;
        if (good) total += std::size_t(n);
    }
    file.at = good ? offset + total : Nowhere;
    return good ? std::int64_t(total) : -1;
}

// After an error the file is opened anew and read once more before the game hears of it: its loaders ask again until
// a read works, as for a scratched disc, but its music stops at the first error and stays silent. One caller at a time
// (gcm_nod.cpp's lock).
std::int64_t read_at(void* user, std::uint64_t offset, void* out, std::size_t len) {
    DiscFile& file = *static_cast<DiscFile*>(user);
    for (int tries = 0; tries < 2; ++tries) {
        if (file.fd < 0) file.fd = open(file.path.c_str(), O_RDONLY), file.at = Nowhere;
        if (file.fd < 0) continue;
        const std::int64_t n = fill(file, offset, static_cast<std::uint8_t*>(out), len);
        if (n >= 0) return n;
        close(file.fd);
        file.fd = -1;
    }
    return -1;
}

std::int64_t length(void* user) {
    DiscFile& file = *static_cast<DiscFile*>(user);
    file.at = Nowhere;
    return std::int64_t(lseek(file.fd, 0, SEEK_END));
}

void shut(void* user) {
    DiscFile* const file = static_cast<DiscFile*>(user);
    if (file->fd >= 0) close(file->fd);
    delete file;
}
}

extern "C" {
void twv_vita_disc_reads_select(int direct) { sDirect = direct != 0; }
unsigned twv_disc_streams_opened(void) { return sOpened; }

bool twv_disc_stream_open(const char* path, NodDiscStream* out) {
    if (!sDirect || !path) return false;
    const int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    auto* const file = new (std::nothrow) DiscFile;
    if (!file) {
        close(fd);
        return false;
    }
    file->path = path;
    file->fd = fd;
    ++sOpened;
    out->user_data = file;
    out->read_at = read_at;
    out->stream_len = length;
    out->close = shut;
    return true;
}
}
