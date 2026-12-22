#pragma once
// The few names of the SDK's psp2/perf.h that runtime/cpu_counters.cpp uses (same values).
#include <cstdint>
using SceUID = int;
using SceUInt32 = unsigned int;
using SceUInt8 = unsigned char;
#define SCE_PERF_ARM_PMON_THREAD_ID_SELF 0
enum {
    SCE_PERF_ARM_PMON_ICACHE_MISS = 0x01,
    SCE_PERF_ARM_PMON_DCACHE_MISS = 0x03,
    SCE_PERF_ARM_PMON_DCACHE_ACCESS = 0x04,
    SCE_PERF_ARM_PMON_DTLB_MISS = 0x05,
    SCE_PERF_ARM_PMON_BRANCH_MISPREDICT = 0x10,
    SCE_PERF_ARM_PMON_ICACHE_STALL = 0x60,
    SCE_PERF_ARM_PMON_DCACHE_STALL = 0x61,
    SCE_PERF_ARM_PMON_MAINTLB_STALL = 0x62,
    SCE_PERF_ARM_PMON_ISSUE_NO_DISPATCH = 0x66,
    SCE_PERF_ARM_PMON_ISSUE_EMPTY = 0x67,
    SCE_PERF_ARM_PMON_INST_RENAME = 0x68,
    SCE_PERF_ARM_PMON_MAIN_PIPE = 0x70,
    SCE_PERF_ARM_PMON_SECOND_PIPE = 0x71,
    SCE_PERF_ARM_PMON_LS_PIPE = 0x72,
    SCE_PERF_ARM_PMON_FPU_RENAME = 0x73,
    SCE_PERF_ARM_PMON_NEON_RENAME = 0x74,
    SCE_PERF_ARM_PMON_WRITE_STALL = 0x81,
    SCE_PERF_ARM_PMON_DMB_STALL = 0x86,
};
extern "C" {
int scePerfArmPmonReset(SceUID thid);
int scePerfArmPmonSelectEvent(SceUID thid, SceUInt32 counter, SceUInt8 event_code);
int scePerfArmPmonStart(SceUID thid);
int scePerfArmPmonStop(SceUID thid);
int scePerfArmPmonGetCounterValue(SceUID thid, SceUInt32 counter, SceUInt32* value);
}
