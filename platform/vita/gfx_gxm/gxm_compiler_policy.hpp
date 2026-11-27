#pragma once
// SDK-free: what one SceShaccCg compile's result means, and when gxm_backend.cpp unloads and
// reloads the compiler module (compile_gxp). Host test: tests/shader_recovery_test.cpp.
//
// Console (Vita 1000, 27 Nov): after 16 minutes of play one compile reported "line 0: fatal
// internal error" and so did every compile after it, until the process ended; the areas entered
// afterwards drew grey. In another run the first compile of the session, after 6.6 minutes on the
// GXP cache, failed the same way. A fresh launch compiled the same stages, and Vita3K never failed.
// The cause (console, 27 Nov, a build that counted kernel objects): the process had run out of
// them. Dusklight's OS side tables leaked hundreds of semaphores per area change (fixed by patch
// dusklight/0079), and around the 24th the compiler could not make what it needed; loading it again
// then aborted the process in the module's own start (its sceKernelCreateLwMutex failed). So a real
// compiler failure is never followed by a reload (after_failure, real_failure): its stage is
// remembered as failed and the compiler kept, since that it stays broken was seen only in a process
// out of kernel objects; it goes off for the session after MaxRealFailuresInRow in a row, or at one
// once the area-change semaphore probe has failed. The compiler allocates with newlib's malloc, as
// in 0.9.0; the private heap (gxm_compiler_heap.hpp), with its heap-full reloads, is a test option
// only, since it made compiles 3 to 6 times slower. The injected-failure reloads below are test
// switches too, kept as proven on the console.
// TuizaVita (a 3DS emulator on the Vita, same libshacccg) saw the compiler stay broken after one
// internal error, and recovers by unloading and reloading the module.
#include <cstdint>
#include <cstring>

namespace twv::gxm {
enum class CompileVerdict {Program,SourceError,CompilerFailure};
// An error diagnostic that is the compiler's own, not the source's: any error at line 0 (0 also when
// it has no location; the console's was "line 0: fatal internal error"), or one saying "internal error".
inline bool internal_error(const char* message,uint32_t line) {
    return !line || (message && std::strstr(message,"internal error"));
}
// output: the compiler returned an output; program: it holds a GXP that sceGxmProgramCheck accepts;
// sourceError: an error diagnostic that is not an internal error; internalError: one that is;
// allocatorNull: the allocator callback returned NULL during the compile (libshacccg does not
// check, and reports an internal error or crashes). A compiler failure is anything but a program
// or an ordinary source error: no output, an internal error, a NULL, or no program and no error.
inline CompileVerdict compile_verdict(bool output,bool program,bool sourceError,bool internalError,bool allocatorNull) {
    if(!output || internalError || allocatorNull)return CompileVerdict::CompilerFailure;
    if(program)return CompileVerdict::Program;
    return sourceError?CompileVerdict::SourceError:CompileVerdict::CompilerFailure;
}
// Reload attempts per process. With the compiler's private heap (gxm_compiler_heap.hpp) a reload
// destroys it with the old module and makes a new one, so it costs no memory. On newlib's malloc
// each one leaves what the broken compiler held unreturned: TuizaVita freed it after the unload until
// a build died in malloc with a corrupt heap, then only forgot it. About 1.3 MB here at the failure
// (2.7 MB peak), so 16 reloads cost at most a few tens of MB there.
constexpr uint32_t MaxCompilerReloads=16;
// "Heap full" reloads: before a compile, when the private heap has too little room left for one
// (compiler_heap_low; the compiler keeps about 30 KB per compile, so at 12 MiB about one in 280
// compiles), or after an allocation on it returned NULL (allocator_null). A routine renewal, not a
// failure: they never count against MaxCompilerReloads, and are capped on their own only so that
// nothing can reload without end.
constexpr uint32_t MaxHeapReloads=64;
// Real compiler failures in a row (no compile that gave a program in between) after which the
// compiler is off for the session. Before that each one fails its own stage only: one internal
// error on one shader, or a limit reported at line 0, must not grey every later uncached stage.
constexpr uint32_t MaxRealFailuresInRow=3;
struct CompilerReloads {
    uint32_t done=0;         // reload attempts (unload and load) so far, forced ones included
    uint32_t heapReloads=0;  // "heap full" reload attempts so far (not in done)
    uint32_t forceEvery=0;   // --vita-shader-compiler-reload=N (test only): 0 off
    uint32_t failEvery=0;    // --vita-shader-compiler-reload=fail:N (test only): 0 off
    uint64_t realCompiles=0; // compiles that ran the compiler (GXP cache misses)
    uint32_t injected=0;     // compiles given an injected failure so far (fail:N)
    uint32_t realFailures=0; // real compiler failures so far: each one's stage remembered, no reload
    uint32_t realInRow=0;    // real failures since the last compile that gave a program
    bool kernelShort=false;  // the area-change semaphore probe failed (gxm_backend.cpp sets it before
                             // real_failure): the process is out of kernel objects
    bool pending=false;      // reload before the next compile: it failed again after an injected
                             // failure's reload, or a load failed or loaded it differently
    bool heapPending=false;  // heap reload before the next compile: an allocation on the private
                             // heap returned NULL, or a heap reload could not unload the module
    bool off=false;          // given up (real failures, real_failure; an unload that failed; or an
                             // injected failure with no reload left): for good
    bool available() const {return !off && done<MaxCompilerReloads;}
    bool heap_reload_available() const {return !off && heapReloads<MaxHeapReloads;}
    // Before each real compile: Pending to reload first, Forced on every forceEvery-th compile (test
    // switch), else HeapFull when heapLow (compiler_heap_low: the private heap, with at least one
    // compile on it, so a module that works) or heapPending, else None. Pending and Forced never past
    // their cap, nothing once off: a forced or heap reload does not bring back a compiler that was
    // given up. A pending reload past the cap gives way to a heap reload when the heap is low (it
    // makes a new heap too); a heapPending past the heap cap becomes a failure reload while those last.
    enum Before {None,Pending,Forced,HeapFull};
    Before before_compile(bool heapLow=false) {
        ++realCompiles;
        const bool forced=forceEvery && realCompiles%forceEvery==0;
        if(available() && (pending || forced))return pending?Pending:Forced;
        if((heapLow || heapPending) && heap_reload_available())return HeapFull;
        return heapPending && available()?Pending:None;
    }
    void attempted() {++done;pending=false;heapPending=false;}
    void heap_attempted() {++heapReloads;pending=false;heapPending=false;}
    // After a compile whose allocator returned NULL on the private heap (the test switch's; not an
    // injected failure): no compile again at once, the heap is full, not the compiler broken. A heap
    // reload before the next compile (its own cap), and when the heap was fresh (no compile had
    // completed on it) the stage cannot fit at all, so it is remembered as failed for the session
    // (the return value) rather than asked for again by its pipeline, a reload each time.
    bool allocator_null(bool freshHeap) {
        heapPending=true;
        return freshHeap;
    }
    // After a compile that failed in the compiler (CompileVerdict::CompilerFailure), and again after
    // the compile run once more following a reload. injected: this result was replaced by fail:N;
    // allocatorNull: the allocator returned NULL during it; privateHeap: the compile ran on the test
    // switch's private heap. AllocatorNull: a NULL on the private heap, allocator_null decides (a
    // real compile only). Real: any other real failure, never a reload (the console's real failures
    // came from a process out of kernel objects, and loading the module again then aborted it in the
    // module's start); real_failure decides whether the compiler stays on. A NULL from newlib's malloc
    // is one too: the game's heap is exhausted, and loading the module again in a process out of
    // memory risks the same abort. An injected one: Reload (and compile once more), or UsedUp when no
    // reload is left; after the compile run once more, the caller reloads before the next compile
    // instead.
    enum AfterFailure {AllocatorNull,Real,UsedUp,Reload};
    AfterFailure after_failure(bool injected,bool allocatorNull,bool privateHeap) const {
        if(!injected)return allocatorNull && privateHeap?AllocatorNull:Real;
        return available()?Reload:UsedUp;
    }
    // A real failure: the caller remembers its stage as failed for the session. true when the
    // compiler goes off for the session too: the MaxRealFailuresInRow-th in a row, or any once the
    // area-change semaphore probe has failed (kernelShort); else it stays on, nothing pending changed.
    bool real_failure() {
        ++realFailures;++realInRow;
        if(realInRow<MaxRealFailuresInRow && !kernelShort)return false;
        off=true;pending=false;heapPending=false;
        return true;
    }
    // A compile gave a program: a run of real failures ends.
    void program() {realInRow=0;}
    // fail:N, after before_compile: every Nth real compile is reported as an internal error, whatever
    // the compiler gave, in turn on its first result only (InjectFirst: the compile run again after
    // the reload is real, so shader_compiler_retry shows a recovery) and on both results (InjectBoth:
    // the stage fails, its pipeline asks again later: gfx_pipeline_retry, gfx_pipeline_recovered).
    // Only while the reloads an injection costs remain (InjectBoth: the reload and the one before the
    // next compile), so an injection never uses up the cap and never turns the compiler off.
    enum Inject {NoInjection,InjectFirst,InjectBoth};
    Inject injection() {
        if(!failEvery || realCompiles%failEvery || !available() || done+2>MaxCompilerReloads)return NoInjection;
        return ++injected%2?InjectFirst:InjectBoth;
    }
};
}
