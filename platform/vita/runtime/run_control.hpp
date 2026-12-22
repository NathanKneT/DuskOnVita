#pragma once
// End-of-run control for console measurement runs (--vita-exit-after). The
// process exits cleanly N seconds after the player first appears, or N + 240 s
// after boot if the player never appears. Receipts are drained first.
namespace twv::vita {
// seconds: 0 for a run without a limit (it can still end by runControlEnd).
// next: the application starts again instead, for the sequence's next run
// (run_sequence.hpp, "chain"); if the system refuses, it exits as without it.
void runControlExitAfter(unsigned seconds, bool next);
// Any thread: the run ends at the next presented frame, whatever its --vita-exit-after.
void runControlEnd();
// Once per presented frame, on the render thread.
void runControlFrame();
// The application starts again from one of its executables ("app0:eboot.bin"). Receipts are written
// first. Comes back only when the system refuses, with its answer.
int runControlStart(const char* executable);
// Whether the scene probe has seen the player (any thread).
bool runControlPlayerSeen();
}
// Game side (scene probe), plain int across the enum-ABI boundary.
extern "C" void twv_vita_run_player_seen(int present);
