#pragma once
// SDK-free: the shader compiler's allocations (gxm_backend.cpp compiler_malloc, compiler_free).
// Host test: tests/shader_recovery_test.cpp.
//
// The default is 0.9.0's: plain newlib malloc and free, no rounding, no header, with the live and
// peak usable sizes counted. Console (Vita 1000): 183 and 252 compiles from a cold GXP cache at full
// speed in two 0.9.0 runs, and the x3 run (27 Nov) averaged 508 ms a compile, 1.3 s at most.
//
// The private heap (an SceClibMspace in one memory block, destroyed and made again at each reload)
// is a test option only, --vita-shader-compiler-heap=MIB. It was the default in 0.9.1's release
// candidates 3 to 7, made for two causes that turned out wrong: the "fatal internal error" failures
// came from the process running out of kernel objects (patch dusklight/0079), not from 8-byte
// alignment, and the slowdown of an earlier memalign(16) build came from memalign on the game's
// heap. Measured on the console, compiles were 3 to 6 times slower on it, and it grew worse as it
// filled: 12 MiB, average 3072 ms (rc3), 2117 ms (rc4), 1662 ms (rc7), up to 8.8 s for one
// compile and a 44 s frame on a cold cache; 4 MiB made again every 35 compiles, 649 ms.
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace twv::gxm {
// The private heap's reference size (the release candidates' default), for the test switch's
// reserve arithmetic. The compiler keeps memory from compile to compile: on the console
// gxm_compiler_live_bytes was 5.5 MB after 183 compiles (about 30 KB more per compile), and one
// compile needs about 2.7 MB more while it runs, so 12 MiB holds what about 280 compiles keep with
// CompilerHeapReserveBytes still free.
constexpr uint32_t CompilerHeapBytes=12u<<20;
// The room one compile needs: its 2.7 MB transient peak, half as much again for the mspace's chunk
// headers and for free space split between the blocks the compiler keeps.
constexpr uint32_t CompilerHeapReserveBytes=4u<<20;
// --vita-shader-compiler-heap=MIB (test only): a private heap of MIB MiB instead of newlib's malloc.
constexpr uint32_t CompilerHeapMinMib=4,CompilerHeapMaxMib=64;
inline bool compiler_heap_size_ok(uint32_t mib) {return mib>=CompilerHeapMinMib && mib<=CompilerHeapMaxMib;}
// The reserve for a heap of `capacity` bytes: CompilerHeapReserveBytes, but never more than the heap
// less CompilerHeapKeepBytes, so that a small test heap still leaves room for what compiles keep and
// reloads after some compiles, not before every one. From 4 MiB up the reserve stays 3 MiB or more,
// above one compile's 2.7 MB, so no compile runs short there either.
constexpr uint32_t CompilerHeapKeepBytes=1u<<20;
inline uint32_t compiler_heap_reserve(uint32_t capacity) {
    if(capacity<=CompilerHeapKeepBytes)return 0;
    const uint32_t most=capacity-CompilerHeapKeepBytes;
    return most<CompilerHeapReserveBytes?most:CompilerHeapReserveBytes;
}
// Before a compile, on the private heap: reload first (a "heap full" reload, gxm_compiler_policy.hpp)
// when less than `reserve` is left after inUse (the higher of the usable sizes the compiler holds and
// the mspace's own count), once at least one compile ran on this heap: a heap that cannot hold even
// one compile fails that compile instead (an allocator NULL), rather than reloading before every one.
inline bool compiler_heap_low(uint32_t capacity,uint64_t inUse,uint32_t compilesOnHeap,
                              uint32_t reserve=CompilerHeapReserveBytes) {
    return compilesOnHeap && (inUse>=capacity || capacity-inUse<reserve);
}
// The heap's free room in KiB, for the reload receipt.
inline uint32_t compiler_heap_free_kib(uint32_t capacity,uint64_t inUse) {
    return inUse>=capacity?0u:uint32_t((capacity-inUse)/1024);
}
// On the private heap only: 16-byte aligned blocks (sceClibMspaceMemalign), every size rounded up to
// 16 and 0 asking for 16. shader_compiler_allocs counts the blocks that are not 16-aligned in every
// mode, so with newlib's malloc (8-byte aligned) that count is not 0, as in 0.9.0.
constexpr uint32_t CompilerAlignment=16;
inline bool compiler_request_bytes(uint32_t size,uint32_t& rounded) {
    if(size>UINT32_MAX-(CompilerAlignment-1))return false;
    rounded=size?(size+CompilerAlignment-1)&~(CompilerAlignment-1):CompilerAlignment;
    return true;
}
// Does p lie in the heap [base, base+bytes)? compiler_free leaves alone (and counts) a pointer the
// private heap never gave.
inline bool in_heap(const void* p,const void* base,uint32_t bytes) {
    if(!p || !base)return false;
    const uintptr_t at=reinterpret_cast<uintptr_t>(p),start=reinterpret_cast<uintptr_t>(base);
    return at>=start && at-start<bytes;
}

// The gxm_compiler_heap receipt: "newlib malloc" by default (bytes 0: no private heap asked for),
// "private <KiB> KiB" with the test switch, or "newlib fallback <why>" when the switch's heap could
// not be made.
inline void compiler_heap_receipt(char* out,size_t size,bool privateHeap,uint32_t bytes,const char* why) {
    if(privateHeap)std::snprintf(out,size,"private %u KiB",unsigned(bytes/1024));
    else if(!bytes)std::snprintf(out,size,"newlib malloc");
    else std::snprintf(out,size,"newlib fallback %s",why && *why?why:"?");
}
}
