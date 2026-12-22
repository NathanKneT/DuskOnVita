// How a test run ends: the real input script and run control, frame by frame. "quit", the time limit and the
// script's own end, with one or two game ticks per picture; the next run of a chained sequence; and, in a counting
// build (TWV_PGO_COUNTS), the counts written before the process goes.
//   run_end_test FOLDER
#include "d/d_com_inf_game.h"
#include "runtime/profile_counts.hpp"
#include "runtime/run_control.hpp"
#include "runtime/telemetry.hpp"

#include <dolphin/pad.h>
#include <psp2/appmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

extern "C" int twv_vita_input_script_load(const char* path);
extern "C" void twv_vita_benchmark_pad(PADStatus* status);

namespace {
struct Ended {};
std::string story; // what happened, in order
std::uint64_t nowUs = 0;
bool refused = false; // the system does not start the application again
}

namespace twv::vita {
void telemetryEvent(const char*, long long) {}
void telemetryText(const char*, const char*) {}
void telemetryFlush() {}
void telemetrySync() {}
std::uint64_t processTimeUs() { return nowUs; }
void profileCountsWrite() { // once a run, as the real one (tests/profile_counts_test.cpp)
    if (story.find("counts") == std::string::npos) story += "counts ";
}
}
int sceAppMgrLoadExec(const char* path, char* const*, const void*) {
    story += std::string("starts ") + path + " ";
    if (refused) return -1;
    throw Ended{};
}
int sceKernelExitProcess(int) {
    story += "exits ";
    throw Ended{};
}
int sceKernelDelayThread(unsigned) { return 0; }
extern "C" int twv_vita_confirm_circle(void) { return 0; }
const char* dComIfGp_getStartStageName() { return "F_SP103"; }
int dComIfGp_getStartStageRoomNo() { return 0; }
int dComIfGp_getStartStageLayer() { return 0; }
int dComIfGp_event_runCheck() { return 0; }
int dComIfGs_getLife() { return 12; }
int dComIfGs_getRupee() { return 0; }
void dComIfGp_setNextStage(const char*, s16, s8, s8, f32, u32, int, s8, s16, int, int) {}
void dComIfGs_onDarkClearLV(int) {}
void dComIfGs_setTransformStatus(u8) {}
void dComIfGs_onEventBit(u16) {}
void dComIfGs_setSelectEquipClothes(u8) {}
void dComIfGs_setSelectItemIndex(int, u8) {}
fopAc_ac_c* dComIfGp_getPlayer(int) { return nullptr; }
void execItemGet(u8) {}

// One run in a process of its own; false when it did not go as `expected`, or ended later than at its script's end
// or its time limit.
static bool run(const char* folder, const char* script, unsigned limit, bool next, bool refuse, const char* expected) {
    const bool quits = std::string(script).find("quit") != std::string::npos;
    bool right = true;
    for (int ticks = 1; ticks <= 2; ++ticks) {
        const pid_t child = fork();
        if (child == 0) {
            const std::string path = std::string(folder) + "/script.txt";
            std::ofstream(path) << script;
            if (!twv_vita_input_script_load(path.c_str())) {
                std::fprintf(stderr, "not a script:\n%s\n", script);
                std::_Exit(2);
            }
            refused = refuse;
            twv::vita::runControlExitAfter(limit, next);
            twv_vita_run_player_seen(1);
            int frame = 0;
            try {
                for (; frame < 3000; ++frame) {
                    for (int t = 0; t < ticks; ++t) {
                        PADStatus pad[4]{};
                        twv_vita_benchmark_pad(pad);
                    }
                    nowUs += 33333;
                    twv::vita::runControlFrame();
                }
                story += "goes on ";
            } catch (const Ended&) {
            }
            const int last = quits ? 32 : limit ? int(limit) * 30 + 2 : 3000;
            if (story != expected || frame > last) {
                std::fprintf(stderr, "%d tick(s), limit %u, next %d: \"%s\" at frame %d instead of \"%s\" by %d\n%s\n",
                             ticks, limit, next, story.c_str(), frame, expected, last, script);
                std::_Exit(1);
            }
            std::_Exit(0);
        }
        int status = 0;
        waitpid(child, &status, 0);
        right = right && status == 0;
    }
    return right;
}

int main(int, char** argv) {
    bool ok = true;
    // "quit" needs no time limit, and hands over to the next run of a chain.
    ok &= run(argv[1], "wait 31\nquit\n", 0, false, false, "counts exits ");
    ok &= run(argv[1], "wait 31\nquit\n", 0, true, false, "counts starts app0:eboot.bin ");
    ok &= run(argv[1], "wait 30\nquit\n", 60, true, false, "counts starts app0:eboot.bin ");
    ok &= run(argv[1], "wait 31\nquit\n", 0, true, true, "counts starts app0:eboot.bin exits ");
    // A script that never ends, or is not over at the limit.
    ok &= run(argv[1], "hold A 2\nwait 3\nloop\n", 20, false, false, "counts exits ");
    ok &= run(argv[1], "wait 9000\n", 20, true, false, "counts starts app0:eboot.bin ");
    // Its own end, then the limit.
    ok &= run(argv[1], "wait 31\n", 20, false, false, "counts exits ");
    ok &= run(argv[1], "wait 31\n", 0, true, false, "counts goes on ");
    if (!ok) return 1;
    std::puts("run_end_test: quit, time limit and script end, alone and in a chain; the counts are written first");
}
