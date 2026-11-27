#pragma once
// SDK-free: the shader compiler's allocations (gxm_backend.cpp compiler_malloc, compiler_free).
// Host test: tests/shader_recovery_test.cpp.
//
// Console (Vita 1000, 27 Nov): libshacccg makes about 163,000 allocations per compile
// (shader_compiler_allocs). With memalign(16) on the game's newlib heap, after a session with a cold
// GXP cache (about 180 compiles) the whole game ran about twice as slow for the rest of the session,
// also in windows with no compile at all (the game thread's CPU time per frame rose, clocks and draws
// did not), and the newlib heap had more free space scattered inside its arena. The build before it
// (plain malloc, 8-byte aligned) compiled 183 stages from a cold cache and kept full speed: memalign
// on the shared heap was the cause. So the compiler gets a heap of its own (an SceClibMspace in one
// memory block, destroyed and made again at each reload), aligned there; newlib's malloc is only the
// fallback when the block or the mspace cannot be made, aligned by a header here, never by memalign.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace twv::gxm {
// The private heap's size. The compiler keeps memory from compile to compile: on the console
// gxm_compiler_live_bytes was 5.5 MB after 183 compiles (about 30 KB more per compile), and one
// compile needs about 2.7 MB more while it runs. 12 MiB holds what about 280 compiles keep with
// CompilerHeapReserveBytes still free, more than a whole cold-cache warm-up (183); past that the
// module is reloaded with a new heap before a compile (compiler_heap_low), which the console did 15
// times in a row without a fault. The kernel had about 34 MiB of user RAM free during play
// (gfx_system_user_free_kib), so about 22 stay free; 16 MiB would leave 18 for fewer reloads.
constexpr uint32_t CompilerHeapBytes=12u<<20;
// The room one compile needs: its 2.7 MB transient peak, half as much again for the mspace's chunk
// headers and for free space split between the blocks the compiler keeps.
constexpr uint32_t CompilerHeapReserveBytes=4u<<20;
// --vita-shader-compiler-heap=MIB (test only): another heap size, so that a short console run
// reaches a "heap full" reload (at 6 MiB after about 65 compiles, at 4 MiB after about 35).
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
// libshacccg makes 16-byte NEON accesses (TuizaVita's console builds crashed in it right after an
// allocation until they aligned to 16); every size is rounded up to 16 too, and 0 asks for 16.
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

// Newlib fallback: malloc gives 8-byte alignment, so each block is asked for AlignedSlack bytes
// larger, and the 16 bytes right before the aligned address hold the address malloc returned, the
// rounded size and a magic word. compiler_free gives the original address back to free; a pointer
// without the magic (not one of these, or freed already: aligned_forget clears it) is left alone.
struct AlignedHeader {void* raw;uint32_t bytes;uint32_t magic;};
constexpr uint32_t AlignedHeaderBytes=16,AlignedMagic=0x54575643u; // "TWVC"
static_assert(sizeof(AlignedHeader)<=AlignedHeaderBytes);
constexpr uint32_t AlignedSlack=AlignedHeaderBytes+CompilerAlignment-1; // the header, and up to 15 to align
// The bytes to ask malloc for, for a block of `rounded` bytes (compiler_request_bytes).
inline bool aligned_raw_bytes(uint32_t rounded,uint32_t& raw) {
    if(rounded>UINT32_MAX-AlignedSlack)return false;
    raw=rounded+AlignedSlack;
    return true;
}
// raw: what malloc returned for aligned_raw_bytes(rounded); returns the 16-aligned block, 16 to 31
// bytes into it, with its header right before it.
inline void* aligned_place(void* raw,uint32_t rounded) {
    const uintptr_t start=reinterpret_cast<uintptr_t>(raw);
    const uintptr_t at=(start+AlignedHeaderBytes+CompilerAlignment-1)&~uintptr_t(CompilerAlignment-1);
    const AlignedHeader header{raw,rounded,AlignedMagic};
    std::memcpy(reinterpret_cast<void*>(at-AlignedHeaderBytes),&header,sizeof header);
    return reinterpret_cast<void*>(at);
}
// The address malloc returned for p (and its rounded size), or nullptr when p has no header.
inline void* aligned_origin(const void* p,uint32_t* rounded=nullptr) {
    const uintptr_t at=reinterpret_cast<uintptr_t>(p);
    if(!p || at%CompilerAlignment || at<AlignedHeaderBytes)return nullptr;
    AlignedHeader header;
    std::memcpy(&header,static_cast<const unsigned char*>(p)-AlignedHeaderBytes,sizeof header);
    const uintptr_t raw=reinterpret_cast<uintptr_t>(header.raw);
    if(header.magic!=AlignedMagic || raw>at-AlignedHeaderBytes || at-raw>AlignedSlack)return nullptr;
    if(rounded)*rounded=header.bytes;
    return header.raw;
}
// Before free (p from aligned_place): a second free of p, or a stale pointer, then has no header.
inline void aligned_forget(void* p) {
    const uint32_t none=0;
    std::memcpy(static_cast<unsigned char*>(p)-AlignedHeaderBytes+offsetof(AlignedHeader,magic),&none,sizeof none);
}

// The gxm_compiler_heap receipt: "private <KiB> KiB" or "newlib fallback <why>".
inline void compiler_heap_receipt(char* out,size_t size,bool privateHeap,uint32_t bytes,const char* why) {
    if(privateHeap)std::snprintf(out,size,"private %u KiB",unsigned(bytes/1024));
    else std::snprintf(out,size,"newlib fallback %s",why && *why?why:"?");
}
}
