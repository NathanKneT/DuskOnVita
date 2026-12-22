#pragma once
// --vita-cpu-counters=on (test only): where the main thread's and the GX worker's time goes, read from
// the processor's own event counters (psp2/perf.h). Plain C types only: the game side calls in here.
extern "C" {
// On the main thread, once, before the game starts. 0, or the system's refusal (also in the log); the
// game runs the same either way.
int twv_vita_cpu_counters_start(void);
// Nonzero while they count; runtime/actor_profile.cpp looks at it before each call below.
extern int twv_vita_cpu_counters_on;
// Where profile_hooks.cpp reads the clock anyway: phase 0 the tick's execute, 1 its draw, 2 the
// painter; end 0: the phase begins.
void twv_vita_cpu_counters_phase(unsigned phase, unsigned long long start, unsigned long long end);
}
