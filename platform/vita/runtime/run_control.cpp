// SDK side of --vita-exit-after (run_control.hpp).
#include "run_control.hpp"
#include "telemetry.hpp"
#if TWV_PGO_COUNTS
#include "profile_counts.hpp"
#endif

#include <psp2/appmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <atomic>
#include <cstdint>

namespace {
unsigned gExitAfterS = 0;
bool gNext = false;
std::atomic<int> gPlayerSeen{0};
std::atomic<bool> gEnd{false};
std::uint64_t gPlayerUs = 0;
constexpr std::uint64_t NoPlayerGraceS = 240;
}

namespace twv::vita {
void runControlExitAfter(unsigned seconds, bool next) {
    gExitAfterS = seconds;
    gNext = next;
}
bool runControlPlayerSeen() { return gPlayerSeen.load(std::memory_order_relaxed) != 0; }

void runControlEnd() { gEnd.store(true, std::memory_order_relaxed); }

int runControlStart(const char* executable) {
    telemetryFlush();
    telemetrySync();
    const int result = sceAppMgrLoadExec(executable, nullptr, nullptr);
    // Accepted: the system ends this process shortly. Still here after five seconds: it did not.
    for (int pass = 0; result >= 0 && pass < 300; ++pass) sceKernelDelayThread(16000);
    return result;
}

void runControlFrame() {
    const bool end = gEnd.load(std::memory_order_relaxed);
    if (!gExitAfterS && !end) return;
    const std::uint64_t now = processTimeUs();
    if (!gPlayerUs && gPlayerSeen.load(std::memory_order_relaxed)) {
        gPlayerUs = now ? now : 1;
        telemetryEvent("run_player_first_us", static_cast<long long>(gPlayerUs));
    }
    const std::uint64_t limit = std::uint64_t(gExitAfterS) * 1000000ull;
    const bool due = gPlayerUs ? now - gPlayerUs >= limit : now >= limit + NoPlayerGraceS * 1000000ull;
    if (!due && !end) return;
    telemetryEvent("run_exit_after_s", gExitAfterS);
    telemetryEvent("run_exit_player_seen", gPlayerUs != 0);
    telemetryEvent("run_exit_us", static_cast<long long>(now));
    telemetryEvent("run_exit_next", gNext);
#if TWV_PGO_COUNTS
    profileCountsWrite(); // unless the input script's end did
#endif
    telemetrySync();
    if (gNext) {
        telemetryEvent("run_next_failed", runControlStart("app0:eboot.bin"));
        telemetrySync();
    }
    sceKernelExitProcess(0);
}
}

extern "C" void twv_vita_run_player_seen(int present) {
    if (present) gPlayerSeen.store(1, std::memory_order_relaxed);
}
