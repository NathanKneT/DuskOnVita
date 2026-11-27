#pragma once
// SDK-free: what one SceShaccCg compile's result means, and when gxm_backend.cpp unloads and
// reloads the compiler module (compile_gxp). Host test: tests/shader_recovery_test.cpp.
//
// Console (Vita 1000, 27 Nov): after 16 minutes of play one compile reported "line 0: fatal
// internal error" and so did every compile after it, until the process ended; the areas entered
// afterwards drew grey. In another run the first compile of the session, after 6.6 minutes on the
// GXP cache, failed the same way. A fresh launch compiled the same stages, and Vita3K never failed.
// The allocator's alignment is the likely cause (compiler_malloc); this is the safety net.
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
// Reload attempts per process. Each one leaves what the broken compiler held unreturned: TuizaVita
// freed it after the unload until a build died in malloc with a corrupt heap, then only forgot it.
// About 1.3 MB here at the failure (2.7 MB peak), so 16 reloads cost at most a few tens of MB.
constexpr uint32_t MaxCompilerReloads=16;
struct CompilerReloads {
    uint32_t done=0;         // reload attempts (unload and load) so far, forced ones included
    uint32_t forceEvery=0;   // --vita-shader-compiler-reload=N (test only): 0 off
    uint32_t failEvery=0;    // --vita-shader-compiler-reload=fail:N (test only): 0 off
    uint64_t realCompiles=0; // compiles that ran the compiler (GXP cache misses)
    uint32_t injected=0;     // compiles given an injected failure so far (fail:N)
    bool pending=false;      // reload before the next compile: it failed again after a reload, a
                             // load failed or loaded it differently, or an allocation returned NULL
    bool off=false;          // given up (an unload failed, or a failure with no reload left): for good
    bool available() const {return !off && done<MaxCompilerReloads;}
    // Before each real compile: Pending to reload first, Forced on every forceEvery-th compile (test
    // switch), else None. Never past the cap, never once off: a forced reload does not bring back a
    // compiler that was given up.
    enum Before {None,Pending,Forced};
    Before before_compile() {
        ++realCompiles;
        const bool forced=forceEvery && realCompiles%forceEvery==0;
        if(!available())return None;
        return pending?Pending:forced?Forced:None;
    }
    void attempted() {++done;pending=false;}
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
