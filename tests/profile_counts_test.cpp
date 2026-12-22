// The file a counting build leaves (runtime/profile_counts.cpp), with three made-up units and a stand-in for GCC's
// part: its name, the older one deleted at start, one writing per run, the end mark. tests/pgo_merge_test.sh then
// gives that file to tools/vita_pgo.sh.
//   profile_counts_test FOLDER
#include "runtime/profile_counts.hpp"
#include "runtime/telemetry.hpp"

#include <psp2/io/fcntl.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

#define check(x) do { if (!(x)) { std::fprintf(stderr, "%d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

struct gcov_info {
    const char* name;
};
extern "C" {
// A unit's name on a line, then nothing.
void __gcov_info_to_gcda(const gcov_info* info, void (*filename)(const char*, void*),
                         void (*)(const void*, unsigned, void*), void* (*)(unsigned, void*), void* arg) {
    filename(info->name, arg);
}
void __gcov_filename_to_gcfn(const char* name, void (*dump)(const void*, unsigned, void*), void* arg) {
    dump(name, static_cast<unsigned>(std::strlen(name)), arg);
    dump("\n", 1, arg);
}
}
static const gcov_info one{"one"}, two{"two"}, three{"three"};
__attribute__((section("twv_gcov"), used)) static const gcov_info* const units[] = {&one, &two, &three};

static std::filesystem::path folder;
static bool full = false;
static std::map<std::string, long long> events;
static std::string here(const char* path) { return folder / std::filesystem::path(path).filename(); }
static std::FILE* open_ = nullptr;
SceUID sceIoOpen(const char* path, int flags, int) {
    check(std::strncmp(path, "ux0:data/twilight-vita/", 23) == 0 && flags == (SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC));
    open_ = std::fopen(here(path).c_str(), "wb");
    return open_ ? 5 : -1;
}
int sceIoWrite(SceUID, const void* data, unsigned size) { return full ? -1 : int(std::fwrite(data, 1, size, open_)); }
int sceIoClose(SceUID) { return std::fclose(open_); }
int sceIoRemove(const char* path) { return std::remove(here(path).c_str()); }
namespace twv::vita {
void telemetryEvent(const char* name, long long value) { events[name] = value; }
void telemetryText(const char*, const char*) {}
void telemetryFlush() {}
}

int main(int, char** argv) {
    folder = argv[1];
    std::filesystem::create_directories(folder);
    const auto file = folder / "profile_counts.bin", third = folder / "profile_counts-3.bin";
    for (const auto& old : {file, third}) std::ofstream(old) << "an older run's";
    twv::vita::profileCountsWrite(); // before the start: nothing to write to
    check(events.empty());
    twv::vita::profileCountsBegin(3);
    check(std::filesystem::exists(file) && !std::filesystem::exists(third));
    twv::vita::profileCountsBegin(0);
    check(!std::filesystem::exists(file));
    twv::vita::profileCountsWrite();
    std::ifstream in(file, std::ios::binary);
    const std::string text(std::istreambuf_iterator<char>(in), {});
    const std::string body = "one\ntwo\nthree\n";
    std::uint32_t said[2];
    check(text.size() == body.size() + 16 && text.compare(0, body.size(), body) == 0);
    check(text.compare(body.size(), 8, "TWVCOUNT") == 0);
    std::memcpy(said, text.data() + body.size() + 8, 8);
    check(said[0] == 3 && said[1] == body.size());
    check(events["profile_counts_written"] == 1 && events["profile_counts_units"] == 3);
    // Once a run: the end of the script first, the end of the run after it.
    std::filesystem::remove(file);
    twv::vita::profileCountsWrite();
    check(!std::filesystem::exists(file));
    std::ofstream(file, std::ios::binary) << text;
    std::puts("profile_counts_test: one file per run, the older one deleted, whole with its end mark");
}
