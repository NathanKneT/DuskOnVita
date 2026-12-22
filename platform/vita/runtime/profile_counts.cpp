// Run-time half of a TWV_PGO=GENERATE build (profile_counts.hpp).
//
// GCC's instrumented code counts branches itself but calls small helpers for the value counts (the
// usual callee of an indirect call, the usual divisor, the usual size of a copy). The SDK's libgcov
// is built without a C library and has none of them, so they are here, with the counter layouts of
// GCC's gcov-io.h and libgcov.h (GCC 15). __gcov_info_to_gcda, which it does have, turns one unit's
// counters into its .gcda file; all of them go to one stream that gcov-tool merge-stream splits.
//
// Counts are not atomic: two threads in the same function may lose a few, which
// -fprofile-correction accepts. This file is compiled without instrumentation.
#include "runtime/profile_counts.hpp"
#include "runtime/telemetry.hpp"

#include <psp2/io/fcntl.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

struct gcov_info;

extern "C" {
using gcov_type = long long;

void __gcov_info_to_gcda(const gcov_info*, void (*filename)(const char*, void*),
                         void (*dump)(const void*, unsigned, void*), void* (*allocate)(unsigned, void*), void*);
void __gcov_filename_to_gcfn(const char*, void (*dump)(const void*, unsigned, void*), void*);
// -fprofile-info-section=twv_gcov: one pointer per translation unit.
extern const gcov_info* const __start_twv_gcov[];
extern const gcov_info* const __stop_twv_gcov[];

struct gcov_kvp {
    gcov_type value, count;
    gcov_kvp* next;
};
struct indirect_call_tuple {
    void* callee;
    gcov_type* counters;
};
indirect_call_tuple __gcov_indirect_call;
gcov_type __gcov_time_profiler_counter = 0;
}

namespace {
// The values a "most common values" counter has seen: at most 32 each (GCOV_TOPN_MAXIMUM_TRACKED_VALUES).
constexpr gcov_type MaxValues = 32;
constexpr unsigned PoolSize = 160 * 1024;
gcov_kvp pool[PoolSize];
unsigned poolUsed = 0;

gcov_kvp* newNode() {
    const unsigned at = __atomic_fetch_add(&poolUsed, 1u, __ATOMIC_RELAXED);
    return at < PoolSize ? &pool[at] : nullptr;
}

// counters: [0] uses, [1] how many values are kept, [2] the first of them.
void addValue(gcov_type* counters, gcov_type value) {
    if (counters[0] < 0) return;
    ++counters[0];
    gcov_kvp *last = nullptr, *least = nullptr;
    for (auto* node = reinterpret_cast<gcov_kvp*>(static_cast<std::uintptr_t>(counters[2])); node; node = node->next) {
        if (node->value == value) {
            ++node->count;
            return;
        }
        if (!least || node->count < least->count) least = node;
        last = node;
    }
    if (counters[1] >= MaxValues) {
        if (--least->count < 1) {
            least->value = value;
            least->count = 1;
        }
        return;
    }
    gcov_kvp* node = newNode();
    if (!node) return;
    node->value = value;
    node->count = 1;
    if (last)
        last->next = node;
    else
        counters[2] = static_cast<gcov_type>(reinterpret_cast<std::uintptr_t>(node));
    ++counters[1];
}

struct Stream {
    SceUID file = -1;
    unsigned used = 0;
    long long bytes = 0;
    bool ok = true;
};
alignas(64) unsigned char buffer[64 * 1024];

void flush(Stream& s) {
    if (s.used && sceIoWrite(s.file, buffer, s.used) != static_cast<int>(s.used)) s.ok = false;
    s.bytes += s.used;
    s.used = 0;
}

void dump(const void* data, unsigned size, void* arg) {
    Stream& s = *static_cast<Stream*>(arg);
    auto* from = static_cast<const unsigned char*>(data);
    while (size) {
        const unsigned n = size < sizeof buffer - s.used ? size : static_cast<unsigned>(sizeof buffer) - s.used;
        std::memcpy(buffer + s.used, from, n);
        s.used += n;
        from += n;
        size -= n;
        if (s.used == sizeof buffer) flush(s);
    }
}

void filename(const char* name, void* arg) { __gcov_filename_to_gcfn(name, dump, arg); }

// One list of sizes, asked for once (libgcov's write_topn_counters keeps it): 16384 counters is far
// more than any function has.
void* allocate(unsigned size, void*) {
    alignas(8) static unsigned char room[64 * 1024];
    return size <= sizeof room ? room : nullptr;
}
}

extern "C" {
void __gcov_topn_values_profiler(gcov_type* counters, gcov_type value) { addValue(counters, value); }
void __gcov_indirect_call_profiler_v4(gcov_type value, void* function) {
    if (function == __gcov_indirect_call.callee) addValue(__gcov_indirect_call.counters, value);
    __gcov_indirect_call.callee = nullptr;
}
void __gcov_interval_profiler(gcov_type* counters, gcov_type value, int start, unsigned steps) {
    const gcov_type delta = value - start;
    ++counters[delta < 0 ? steps + 1 : delta >= static_cast<gcov_type>(steps) ? steps : static_cast<unsigned>(delta)];
}
void __gcov_pow2_profiler(gcov_type* counters, gcov_type value) { ++counters[value && !(value & (value - 1))]; }
void __gcov_average_profiler(gcov_type* counters, gcov_type value) {
    counters[0] += value;
    ++counters[1];
}
void __gcov_ior_profiler(gcov_type* counters, gcov_type value) { *counters |= value; }
// Only their addresses are taken: the counts are merged on the PC.
void __gcov_merge_add(gcov_type*, unsigned) {}
void __gcov_merge_topn(gcov_type*, unsigned) {}
void __gcov_merge_ior(gcov_type*, unsigned) {}
void __gcov_merge_time_profile(gcov_type*, unsigned) {}
}

namespace {
char path[64] = "";
std::atomic<bool> begun{false};
}

namespace twv::vita {
void profileCountsBegin(unsigned sequenceRun) {
    if (sequenceRun)
        std::snprintf(path, sizeof path, "ux0:data/twilight-vita/profile_counts-%u.bin", sequenceRun);
    else
        std::snprintf(path, sizeof path, "ux0:data/twilight-vita/profile_counts.bin");
    sceIoRemove(path);
}

void profileCountsWrite() {
    if (!path[0] || begun.exchange(true)) return;
    Stream s;
    s.file = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (s.file < 0) {
        telemetryEvent("profile_counts_written", s.file);
        return;
    }
    unsigned units = 0;
    for (auto* info = __start_twv_gcov; info != __stop_twv_gcov; ++info, ++units)
        __gcov_info_to_gcda(*info, filename, dump, allocate, &s);
    // The end mark: a file without it, or of another size, was cut short.
    const struct {
        char name[8];
        std::uint32_t units, bytes;
    } end = {{'T', 'W', 'V', 'C', 'O', 'U', 'N', 'T'}, units, static_cast<std::uint32_t>(s.bytes + s.used)};
    dump(&end, sizeof end, &s);
    flush(s);
    if (sceIoClose(s.file) < 0) s.ok = false;
    telemetryEvent("profile_counts_units", units);
    telemetryEvent("profile_counts_bytes", s.bytes);
    telemetryEvent("profile_counts_values", poolUsed);
    telemetryEvent("profile_counts_written", s.ok);
    telemetryFlush();
}
}
