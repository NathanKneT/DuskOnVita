#pragma once
// Execution counts of a TWV_PGO=GENERATE build (tools/vita_pgo.sh): how often every branch ran, for
// the compiler to use in a TWV_PGO=USE build. Not in any other build.
namespace twv::vita {
// Writes every translation unit's counts so far to `path` as one gcov stream. False when the file
// cannot be written whole.
bool profileCountsWrite(const char* path);
}
