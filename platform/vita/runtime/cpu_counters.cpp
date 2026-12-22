// The processor's event counters (cpu_counters.hpp): instructions, stalls and cache misses of the main
// thread over the tick's execute, its draw and the painter, and of the GX worker per painted frame.
//
// The Cortex-A9 counts six events at a time, so three sets take turns, WindowFrames painted frames each;
// every window writes one line per phase with the sums. The counters belong to a thread (the system
// saves them when it switches), and reading six of them is six system calls: about sixty per frame, so
// only a run that measures them turns this on. The Perf module may be refused on a retail console, and
// so may another thread's counters: the results are in the log, and what is refused is left out.
#include "cpu_counters.hpp"
#include "telemetry.hpp"

#include <psp2/kernel/threadmgr.h>
#include <psp2/perf.h>
#include <psp2/sysmodule.h>

#include <cstdint>
#include <cstdio>

extern "C" int twv_vita_gx_worker_thread(void); // runtime/gx_thread.cpp: 0 until the worker runs
int twv_vita_cpu_counters_on = 0;

namespace {
using twv::vita::telemetryEvent;
using twv::vita::telemetryText;
constexpr unsigned Counters = 6, Sets = 3, WindowFrames = 150;
struct Event {
    std::uint8_t code;
    const char* name;
};
constexpr Event events[Sets][Counters] = {
    // Cycles lost, and to what.
    {{SCE_PERF_ARM_PMON_INST_RENAME, "instructions"},
     {SCE_PERF_ARM_PMON_ICACHE_STALL, "icache_stall"},
     {SCE_PERF_ARM_PMON_DCACHE_STALL, "dcache_stall"},
     {SCE_PERF_ARM_PMON_MAINTLB_STALL, "tlb_stall"},
     {SCE_PERF_ARM_PMON_ISSUE_NO_DISPATCH, "no_dispatch"},
     {SCE_PERF_ARM_PMON_BRANCH_MISPREDICT, "mispredicts"}},
    // Memory.
    {{SCE_PERF_ARM_PMON_DCACHE_ACCESS, "dcache_access"},
     {SCE_PERF_ARM_PMON_DCACHE_MISS, "dcache_miss"},
     {SCE_PERF_ARM_PMON_ICACHE_MISS, "icache_miss"},
     {SCE_PERF_ARM_PMON_DTLB_MISS, "dtlb_miss"},
     {SCE_PERF_ARM_PMON_WRITE_STALL, "write_stall"},
     {SCE_PERF_ARM_PMON_DMB_STALL, "dmb_stall"}},
    // Kinds of instructions.
    {{SCE_PERF_ARM_PMON_MAIN_PIPE, "main_pipe"},
     {SCE_PERF_ARM_PMON_SECOND_PIPE, "second_pipe"},
     {SCE_PERF_ARM_PMON_LS_PIPE, "load_store"},
     {SCE_PERF_ARM_PMON_FPU_RENAME, "vfp"},
     {SCE_PERF_ARM_PMON_NEON_RENAME, "neon"},
     {SCE_PERF_ARM_PMON_ISSUE_EMPTY, "issue_empty"}},
};
enum : unsigned { Painter = 2, Worker = 3, Places = 4 };
constexpr const char* placeNames[Places] = {"cpu_counters_execute", "cpu_counters_draw", "cpu_counters_painter",
                                            "cpu_counters_gx_worker"};
struct Reading {
    SceUInt32 value[Counters] = {};
};
struct Sum {
    std::uint64_t us = 0, events[Counters] = {};
    unsigned calls = 0;
};
constexpr SceUID Self = SCE_PERF_ARM_PMON_THREAD_ID_SELF;
Sum sums[Places];
Reading begun, workerLast;
bool open = false, workerRefused = false, workerSelected = false;
unsigned openPhase = 0, set = 0, frames = 0;
unsigned long long workerLastUs = 0;

int select(SceUID thread) {
    scePerfArmPmonStop(thread); // running with the set before, or not yet: refused then
    int result = scePerfArmPmonReset(thread);
    for (unsigned i = 0; i < Counters && result >= 0; ++i) result = scePerfArmPmonSelectEvent(thread, i, events[set][i].code);
    return result < 0 ? result : scePerfArmPmonStart(thread);
}
int read(SceUID thread, Reading& r) {
    int result = 0;
    for (unsigned i = 0; i < Counters && result >= 0; ++i) result = scePerfArmPmonGetCounterValue(thread, i, &r.value[i]);
    return result;
}
// The counters are 32 bits wide and go round: the difference is right as long as a phase stays under
// 4 G events, which is 4.8 s at two instructions per cycle.
void add(Sum& sum, const Reading& from, const Reading& to, unsigned long long us) {
    sum.us += us;
    ++sum.calls;
    for (unsigned i = 0; i < Counters; ++i) sum.events[i] += static_cast<SceUInt32>(to.value[i] - from.value[i]);
}
void stop(const char* event, int result) {
    telemetryEvent(event, result);
    twv_vita_cpu_counters_on = 0;
    scePerfArmPmonStop(Self);
}
void report() {
    for (unsigned place = 0; place < Places; ++place) {
        const Sum& s = sums[place];
        if (!s.calls) continue;
        char text[256];
        int used = std::snprintf(text, sizeof text, "set=%u frames=%u calls=%u us=%llu", set, frames, s.calls,
                                 static_cast<unsigned long long>(s.us));
        for (unsigned i = 0; i < Counters && used > 0 && used < int(sizeof text); ++i)
            used += std::snprintf(text + used, sizeof text - used, " %s=%llu", events[set][i].name,
                                  static_cast<unsigned long long>(s.events[i]));
        telemetryText(placeNames[place], text);
    }
    for (Sum& s : sums) s = Sum{};
}
// The worker, once per painted frame: everything it did since the last one.
void worker(unsigned long long now) {
    const SceUID thread = twv_vita_gx_worker_thread();
    if (workerRefused || thread <= 0) return;
    int result;
    Reading reading;
    if (!workerSelected) {
        result = select(thread);
        if (result >= 0) result = read(thread, workerLast);
        workerSelected = result >= 0;
        workerLastUs = now;
    } else {
        result = read(thread, reading);
        if (result >= 0) {
            add(sums[Worker], workerLast, reading, now - workerLastUs);
            workerLast = reading;
            workerLastUs = now;
        }
    }
    if (result < 0) {
        telemetryEvent("cpu_counters_worker_result", result);
        workerRefused = true;
    }
}
void frameEnd(unsigned long long now) {
    worker(now);
    if (++frames < WindowFrames) return;
    report();
    frames = 0;
    set = (set + 1) % Sets;
    if (const int result = select(Self); result < 0) stop("cpu_counters_select_result", result);
    workerSelected = false; // the new set from the next frame on
}
}

int twv_vita_cpu_counters_start(void) {
    int result = sceSysmoduleLoadModule(SCE_SYSMODULE_PERF);
    telemetryEvent("cpu_counters_module_result", result);
    if (result < 0) return result;
    result = select(Self);
    telemetryEvent("cpu_counters_select_result", result);
    if (result < 0) return result;
    twv_vita_cpu_counters_on = 1;
    return 0;
}

void twv_vita_cpu_counters_phase(unsigned phase, unsigned long long start, unsigned long long end) {
    if (phase > Painter) return;
    if (!end) {
        if (open) return; // inside another phase: its events stay with that one
        open = true;
        openPhase = phase;
        if (const int result = read(Self, begun); result < 0) stop("cpu_counters_read_result", result);
        return;
    }
    if (!open || openPhase != phase) return;
    open = false;
    Reading now;
    if (const int result = read(Self, now); result < 0) {
        stop("cpu_counters_read_result", result);
        return;
    }
    add(sums[phase], begun, now, end - start);
    if (phase == Painter) frameEnd(end);
}
