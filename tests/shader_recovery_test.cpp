// Shader compiler recovery: what a compile's result means and when the compiler module is reloaded
// (gfx_gxm/gxm_compiler_policy.hpp, used by gxm_backend.cpp compile_gxp), and when a failed pipeline
// variant is asked for again (gfx_vgl/program_retry.hpp, used by backend.cpp push_draw_command).
#include "gfx_gxm/gxm_compiler_policy.hpp"
#include "gfx_vgl/program_retry.hpp"
#include <cassert>
#include <cstdio>
#include <vector>

using namespace twv::gxm;
using namespace twv::vgl;

static void verdicts() {
    // The console's message, and the kind libshacccg gives a NULL from the allocator.
    assert(internal_error("fatal internal error",0) && internal_error("internal error: out of memory",12));
    // Any error at line 0 (or without a location) is the compiler's; a located ordinary one is the source's.
    assert(internal_error("syntax error",0) && internal_error(nullptr,0) && internal_error("",0));
    assert(!internal_error("syntax error, unexpected ';'",3) && !internal_error(nullptr,1) && !internal_error("",7));
    // output, program, source error, internal error, allocator NULL
    assert(compile_verdict(true,true,false,false,false)==CompileVerdict::Program);
    assert(compile_verdict(true,false,true,false,false)==CompileVerdict::SourceError);
    // No output, an internal error, a NULL, or no program without an error: the compiler failed.
    assert(compile_verdict(false,false,false,false,false)==CompileVerdict::CompilerFailure);
    assert(compile_verdict(true,false,false,true,false)==CompileVerdict::CompilerFailure);
    assert(compile_verdict(true,false,true,true,false)==CompileVerdict::CompilerFailure);
    assert(compile_verdict(true,false,false,false,false)==CompileVerdict::CompilerFailure);
    // A program built while an allocation failed is not trusted.
    assert(compile_verdict(true,true,false,false,true)==CompileVerdict::CompilerFailure);
    assert(compile_verdict(true,false,true,false,true)==CompileVerdict::CompilerFailure);
}

static void reloads() {
    // Off: no reload before a compile until one is pending.
    CompilerReloads r;
    for(int i=0;i<100;++i)assert(r.before_compile()==CompilerReloads::None);
    assert(r.realCompiles==100 && r.available());
    r.pending=true;
    assert(r.before_compile()==CompilerReloads::Pending);
    r.attempted();
    assert(!r.pending && r.done==1 && r.before_compile()==CompilerReloads::None);
    // The cap: past MaxCompilerReloads attempts nothing is reloaded, pending or not.
    for(uint32_t i=1;i<MaxCompilerReloads;++i)r.attempted();
    assert(r.done==MaxCompilerReloads && !r.available());
    r.pending=true;
    assert(r.before_compile()==CompilerReloads::None);
    // Forced (test switch) before every Nth real compile: 3rd, 6th, 9th...; pending wins.
    CompilerReloads f;f.forceEvery=3;
    std::vector<int> forced;
    for(int i=1;i<=9;++i)if(f.before_compile()==CompilerReloads::Forced){forced.push_back(i);f.attempted();}
    assert((forced==std::vector<int>{3,6,9}) && f.done==3);
    f.pending=true;
    assert(f.before_compile()==CompilerReloads::Pending); // 10th: pending
    f.attempted();
    assert(f.before_compile()==CompilerReloads::None && f.before_compile()==CompilerReloads::Forced); // 11th, 12th
    // Once off (an unload failed), a forced reload does not bring the compiler back, nor a pending one.
    f.off=true;f.pending=true;
    assert(!f.available());
    for(int i=0;i<6;++i)assert(f.before_compile()==CompilerReloads::None);
    // Every compile with N=1, forced reloads count toward the cap: 16, then none.
    CompilerReloads every;every.forceEvery=1;
    uint32_t n=0;
    for(int i=0;i<40;++i)if(every.before_compile()==CompilerReloads::Forced){++n;every.attempted();}
    assert(n==MaxCompilerReloads && every.realCompiles==40);
}

static void injections() {
    // fail:N: every Nth real compile, first-result-only and both-results in turn.
    CompilerReloads r;r.failEvery=4;
    std::vector<int> kinds;
    for(int i=1;i<=12;++i) {
        assert(r.before_compile()==CompilerReloads::None);
        const auto k=r.injection();
        if(i%4)assert(k==CompilerReloads::NoInjection);
        else kinds.push_back(k);
    }
    assert((kinds==std::vector<int>{CompilerReloads::InjectFirst,CompilerReloads::InjectBoth,CompilerReloads::InjectFirst}));
    // Never with fewer than the two reloads an injection may cost, so it never uses up the cap.
    CompilerReloads low;low.failEvery=1;low.done=MaxCompilerReloads-2;
    low.before_compile();
    assert(low.injection()!=CompilerReloads::NoInjection);
    low.done=MaxCompilerReloads-1;low.before_compile();
    assert(low.injection()==CompilerReloads::NoInjection);
    CompilerReloads off;off.failEvery=1;off.off=true;off.before_compile();
    assert(off.injection()==CompilerReloads::NoInjection);
    // fail:1 as a console run spends it: an injection costs 1 (first) or 2 (both) reloads, so they end
    // with reloads to spare and every later compile is real.
    CompilerReloads run;run.failEvery=1;
    uint32_t injected=0;
    for(int i=0;i<100;++i) {
        if(run.before_compile()!=CompilerReloads::None)run.attempted(); // the pending reload
        const auto k=run.injection();
        if(k==CompilerReloads::NoInjection)continue;
        ++injected;run.attempted();                       // the reload after the failure
        if(k==CompilerReloads::InjectBoth)run.pending=true; // failed again: reload before the next
    }
    assert(injected==run.injected && injected>=8 && run.done<=MaxCompilerReloads && run.available());
}

static void program_retries() {
    ProgramRetryStagger stagger;
    // Never failed: due at once, whatever the frame and the stored retry frame.
    assert(program_retry_due(0,0,0) && program_retry_due(0,123,5) && program_retry_due(0,0,4000000000u));
    // 30 frames after the first failure, then 60, 120, 240, 480, 960, then 1920 for ever (one
    // failure per frame here: no stagger).
    uint16_t failures=0;uint32_t frame=1000;
    std::vector<uint32_t> waits;
    for(int i=0;i<9;++i) {
        const uint32_t next=program_retry_frame(failures,frame,true,stagger);
        assert(!program_retry_due(failures,next,frame) && !program_retry_due(failures,next,next-1));
        assert(program_retry_due(failures,next,next) && program_retry_due(failures,next,next+5));
        waits.push_back(next-frame);frame=next;
    }
    assert((waits==std::vector<uint32_t>{30,60,120,240,480,960,1920,1920,1920}) && failures==9);
    // A failure asking again cannot help (a source error, the vitaGL backend): never again.
    uint16_t source=0;
    program_retry_frame(source,50,false,stagger);
    assert(source==ProgramRetryNever && !program_retry_due(source,50,50) && !program_retry_due(source,0,4000000000u));
    uint16_t later=3; // retried twice, then a lasting failure
    program_retry_frame(later,60,false,stagger);
    assert(later==ProgramRetryNever && !program_retry_due(later,0,1000000));
    // Failures of one frame are spread: 0, 3, 6 ... frames more; a new frame starts again at 0.
    ProgramRetryStagger burst;
    std::vector<uint32_t> at;
    for(int i=0;i<4;++i){uint16_t f=0;at.push_back(program_retry_frame(f,500,true,burst));}
    assert((at==std::vector<uint32_t>{530,533,536,539}));
    uint16_t next=0;
    assert(program_retry_frame(next,501,true,burst)==531);
    // Saturating count below Never, and wrap-safe against the frame counter.
    uint16_t many=ProgramRetryNever-1;
    assert(program_retry_frame(many,7,true,stagger)==7+1920 && many==ProgramRetryNever-1 && program_retry_due(many,1927,1927));
    uint16_t late=0;
    const uint32_t wrapped=program_retry_frame(late,UINT32_MAX-10,true,stagger);
    assert(wrapped==19 && !program_retry_due(late,wrapped,UINT32_MAX) && program_retry_due(late,wrapped,19));
}

int main() {
    verdicts();
    reloads();
    injections();
    program_retries();
    std::puts("shader_recovery_test: compile verdicts, reload cap, forced and injected failures, off for good, "
              "program retry back-off, stagger and lasting failures passed");
    return 0;
}
