// --vita-fast-<name> (fast_actors.hpp). The selection happens before game_main, and every count comes from
// the game thread, but for sound-mix, counted by the sound thread alone, and unpack, by one loading thread
// at a time: these leave their totals to the game thread's window (twv_vita_fast_actor_publish).
#include "runtime/fast_actors.hpp"
#include "runtime/telemetry.hpp"
#include <cstdio>

// patches/aurora/0022 (lib/dolphin/mtx/mtx.c): the mtx switch's mode, read on every product.
extern "C" int twv_fast_mtx_mode __attribute__((weak));
// patches/dusklight/0040 (c_math.cpp): the rnd switch's mode, read on every random number.
extern "C" int twv_fast_rnd_mode __attribute__((weak));
// patches/dusklight/0095 (J3DJoint.cpp): the joints switch's mode, read by every joint.
extern "C" int twv_fast_joints_mode __attribute__((weak));

namespace {
int sMode[twv::vita::FastActorSwitchCount] = {};
twv::vita::FastActorStats sStats[twv::vita::FastActorSwitchCount];

void receipts(int which) {
    const twv::vita::FastActorStats& s = sStats[which];
    char name[64];
    const char* base = twv::vita::FastActorSwitchNames[which];
    std::snprintf(name, sizeof name, "fast_%s_calls", base);
    twv::vita::telemetryEvent(name, (long long)s.calls);
    std::snprintf(name, sizeof name, "fast_%s_fast", base);
    twv::vita::telemetryEvent(name, (long long)s.fast);
    std::snprintf(name, sizeof name, "fast_%s_walks", base);
    twv::vita::telemetryEvent(name, (long long)s.walks);
    std::snprintf(name, sizeof name, "fast_%s_verified", base);
    twv::vita::telemetryEvent(name, (long long)s.verified);
    std::snprintf(name, sizeof name, "fast_%s_mismatches", base);
    twv::vita::telemetryEvent(name, (long long)s.mismatches);
}
}

namespace twv::vita {
FastActorStats fastActorStats(int which) {
    return which >= 0 && which < FastActorSwitchCount ? sStats[which] : FastActorStats{};
}
}

// runtime/actor_profile.cpp, once per receipt window (full receipts only): every switch's totals,
// so short runs report uses that never reach the periodic count.
extern "C" void twv_vita_fast_actor_publish(void) {
    for (int which = 0; which < twv::vita::FastActorSwitchCount; ++which)
        if (sStats[which].calls) receipts(which);
}

extern "C" int twv_vita_fast_actor_select(int which, int mode) {
    if (which < 0 || which >= twv::vita::FastActorSwitchCount) return 0;
    if (mode < twv::vita::FastActorOff || mode > twv::vita::FastActorVerify) return 0;
    sMode[which] = mode;
    if (which == twv::vita::FastRnd && &twv_fast_rnd_mode) twv_fast_rnd_mode = mode;
    if (which == twv::vita::FastJoints && &twv_fast_joints_mode) twv_fast_joints_mode = mode;
    if (which == twv::vita::FastMtx) {
        if (&twv_fast_mtx_mode) twv_fast_mtx_mode = mode;
#if defined(__arm__)
        // NEON flushes subnormals to zero; the VFP does too when FPSCR.FZ (bit 24) is set. With FZ
        // set the fast product equals the C one for every input (tests/fast_joints_test.cpp).
        unsigned fpscr;
        asm volatile("vmrs %0, fpscr" : "=r"(fpscr));
        twv::vita::telemetryEvent("fast_mtx_fpscr", (long long)fpscr);
#endif
    }
    return 1;
}

extern "C" int twv_vita_fast_actor_mode(int which) {
    return which >= 0 && which < twv::vita::FastActorSwitchCount ? sMode[which] : 0;
}

extern "C" void twv_vita_fast_actor_count(int which, int fast, int mismatch) {
    if (which < 0 || which >= twv::vita::FastActorSwitchCount) return;
    twv::vita::FastActorStats& s = sStats[which];
    ++s.calls;
    s.fast += fast != 0;
    s.walks += fast == 2;
    // Seconds apart at dozens to hundreds of uses per tick; anim-keys counts every animated joint.
    bool now = which != twv::vita::FastSoundMix && which != twv::vita::FastUnpack &&
               (s.calls & (which == twv::vita::FastAnimKeys ? 0x7FFFFu : 8191u)) == 0;
    if (mismatch >= 0) {
        ++s.verified;
        if (mismatch) {
            ++s.mismatches;
            now = now || s.mismatches <= 4;
        }
    }
    if (now) receipts(which);
}
