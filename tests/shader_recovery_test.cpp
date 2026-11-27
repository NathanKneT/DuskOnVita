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
    assert(internal_error("fatal internal error") && internal_error("internal error: out of memory"));
    assert(!internal_error("syntax error, unexpected ';'") && !internal_error(nullptr) && !internal_error(""));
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
    // Every compile with N=1, forced reloads count toward the cap: 16, then none.
    CompilerReloads every;every.forceEvery=1;
    uint32_t n=0;
    for(int i=0;i<40;++i)if(every.before_compile()==CompilerReloads::Forced){++n;every.attempted();}
    assert(n==MaxCompilerReloads && every.realCompiles==40);
}

static void program_retries() {
    // Never failed: due at once, whatever the frame and the stored retry frame.
    assert(program_retry_due(0,0,0) && program_retry_due(0,123,5) && program_retry_due(0,0,4000000000u));
    // 30 frames after the first failure, then 60, 120, 240, 480, 960, then 1920 for ever.
    uint16_t failures=0;uint32_t frame=1000;
    std::vector<uint32_t> waits;
    for(int i=0;i<9;++i) {
        const uint32_t next=program_retry_frame(failures,frame);
        assert(!program_retry_due(failures,next,frame) && !program_retry_due(failures,next,next-1));
        assert(program_retry_due(failures,next,next) && program_retry_due(failures,next,next+5));
        waits.push_back(next-frame);frame=next;
    }
    assert((waits==std::vector<uint32_t>{30,60,120,240,480,960,1920,1920,1920}) && failures==9);
    // Saturating count, and wrap-safe against the frame counter.
    uint16_t many=UINT16_MAX;
    assert(program_retry_frame(many,7)==7+1920 && many==UINT16_MAX);
    uint16_t late=0;
    const uint32_t wrapped=program_retry_frame(late,UINT32_MAX-10);
    assert(wrapped==19 && !program_retry_due(late,wrapped,UINT32_MAX) && program_retry_due(late,wrapped,19));
}

int main() {
    verdicts();
    reloads();
    program_retries();
    std::puts("shader_recovery_test: compile verdicts, reload cap and forced reloads, program retry back-off passed");
    return 0;
}
