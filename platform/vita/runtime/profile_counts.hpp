#pragma once
// Execution counts of a TWV_PGO=GENERATE build (tools/vita_pgo.sh): how often every branch ran, for
// the compiler to use in a TWV_PGO=USE build. Not in any other build.
namespace twv::vita {
// At start-up. The counts go to profile_counts.bin in the data folder, a test sequence's run N (from 1)
// to profile_counts-N.bin. The one an earlier run left is deleted: a run that ends early leaves none.
void profileCountsBegin(unsigned sequenceRun);
// Writes every translation unit's counts so far as one gcov stream, then an end mark that
// tools/vita_pgo.sh looks for. Once: at the input script's end, or at the run's when that comes first.
void profileCountsWrite();
}
