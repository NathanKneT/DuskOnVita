// Shader compiler recovery: what a compile's result means and when the compiler module is reloaded
// (gfx_gxm/gxm_compiler_policy.hpp, used by gxm_backend.cpp compile_gxp), the compiler's allocations
// (gfx_gxm/gxm_compiler_heap.hpp: the test switch's private heap, its sizes, range and room, and
// the gxm_compiler_heap receipt), and when a failed pipeline variant is asked for again
// (gfx_vgl/program_retry.hpp, used by backend.cpp push_draw_command).
#include "gfx_gxm/gxm_compiler_heap.hpp"
#include "gfx_gxm/gxm_compiler_policy.hpp"
#include "gfx_vgl/program_retry.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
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

static void heap_reloads() {
    // A nearly full private heap reloads before the compile, and never counts toward the failure cap.
    CompilerReloads r;
    assert(r.before_compile(false)==CompilerReloads::None);
    assert(r.before_compile(true)==CompilerReloads::HeapFull);
    r.heap_attempted();
    assert(r.heapReloads==1 && r.done==0 && r.available() && r.before_compile(false)==CompilerReloads::None);
    // Pending and forced reloads come first (they make a new heap too), while the failure cap lasts.
    r.pending=true;
    assert(r.before_compile(true)==CompilerReloads::Pending);
    r.attempted();
    CompilerReloads f;f.forceEvery=2;
    assert(f.before_compile(true)==CompilerReloads::HeapFull);f.heap_attempted();
    assert(f.before_compile(true)==CompilerReloads::Forced);f.attempted();
    assert(f.done==1 && f.heapReloads==1);
    // With the failure reloads used up, a heap reload still runs, also for the NULL that set pending
    // (it gives the new heap the NULL asked for), and clears pending.
    CompilerReloads spent;spent.done=MaxCompilerReloads;spent.pending=true;
    assert(!spent.available() && spent.before_compile(false)==CompilerReloads::None);
    assert(spent.before_compile(true)==CompilerReloads::HeapFull);
    spent.heap_attempted();
    assert(!spent.pending && spent.done==MaxCompilerReloads);
    // Their own cap, so nothing reloads without end; never once off.
    CompilerReloads many;
    uint32_t n=0;
    for(int i=0;i<200;++i)if(many.before_compile(true)==CompilerReloads::HeapFull){++n;many.heap_attempted();}
    assert(n==MaxHeapReloads && !many.heap_reload_available() && many.done==0 && many.available());
    CompilerReloads off;off.off=true;
    assert(off.before_compile(true)==CompilerReloads::None);
    // Injections are unaffected by heap reloads: the failure cap alone decides.
    CompilerReloads inj;inj.failEvery=1;inj.heapReloads=MaxHeapReloads;
    inj.before_compile(true);
    assert(inj.injection()!=CompilerReloads::NoInjection);
}

static void allocator_nulls() {
    // On the private heap a NULL is a full heap: a heap reload before the next compile, not a failure
    // reload, and nothing remembered when the heap had compiled before.
    CompilerReloads r;
    assert(r.after_failure(false,true,true)==CompilerReloads::AllocatorNull);
    assert(!r.allocator_null(false) && r.heapPending && !r.pending);
    assert(r.before_compile(false)==CompilerReloads::HeapFull);
    r.heap_attempted();
    assert(!r.heapPending && r.heapReloads==1 && r.done==0 && r.before_compile(false)==CompilerReloads::None);
    // On a fresh heap the stage cannot fit: remembered, so its pipeline does not spend reloads on it;
    // the module is still reloaded once (a NULL may leave libshacccg broken).
    CompilerReloads fresh;
    assert(fresh.allocator_null(true) && fresh.heapPending);
    assert(fresh.before_compile(false)==CompilerReloads::HeapFull);
    // On newlib's malloc (the default) a NULL means the game's heap is exhausted: a real failure, no
    // reload (loading the module again there risks the abort the real-failure path avoids), the stage
    // remembered by the caller, counted toward three in a row.
    CompilerReloads newlib;
    assert(newlib.after_failure(false,true,false)==CompilerReloads::Real);
    assert(!newlib.real_failure() && !newlib.pending && !newlib.heapPending && !newlib.off);
    assert(newlib.before_compile(false)==CompilerReloads::None && newlib.done==0);
    assert(!newlib.real_failure() && newlib.real_failure() && newlib.off && newlib.realInRow==MaxRealFailuresInRow);
    assert(newlib.done==0 && newlib.heapReloads==0);
    // Many NULLs on the private heap never use up the failure reloads, and stop at their own cap;
    // past it, a NULL takes the failure reloads while they last, then nothing.
    CompilerReloads many;
    uint32_t heap=0,failure=0;
    for(int i=0;i<200;++i) {
        switch(many.before_compile(false)) {
        case CompilerReloads::HeapFull:++heap;many.heap_attempted();break;
        case CompilerReloads::Pending:++failure;many.attempted();break;
        default:break;
        }
        many.allocator_null(false);
    }
    assert(heap==MaxHeapReloads && failure==MaxCompilerReloads && many.done==MaxCompilerReloads);
    assert(many.heapPending && many.before_compile(false)==CompilerReloads::None && !many.off);
    // A pending failure reload comes first, and clears the heap reload too (it makes a new heap).
    CompilerReloads both;both.heapPending=true;both.pending=true;
    assert(both.before_compile(false)==CompilerReloads::Pending);
    both.attempted();
    assert(!both.heapPending && both.before_compile(false)==CompilerReloads::None);
    // A heap reload kept the module (its unload failed): heapPending tries again, never once off.
    CompilerReloads kept;kept.heapPending=true;
    assert(kept.before_compile(false)==CompilerReloads::HeapFull);
    kept.off=true;
    assert(kept.before_compile(true)==CompilerReloads::None);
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

static void real_failures() {
    // A real failure (not injected, no allocator NULL): never a reload. A NULL in a real compile goes
    // to allocator_null on the private heap, and is a real failure on newlib's malloc, on either
    // heap kind; an injected failure reloads while reloads remain.
    CompilerReloads r;
    assert(r.after_failure(false,false,true)==CompilerReloads::Real && r.after_failure(false,false,false)==CompilerReloads::Real);
    assert(r.after_failure(false,true,true)==CompilerReloads::AllocatorNull);
    assert(r.after_failure(false,true,false)==CompilerReloads::Real);
    assert(r.after_failure(true,true,false)==CompilerReloads::Reload); // injected: as before
    assert(r.after_failure(true,false,true)==CompilerReloads::Reload && r.after_failure(true,true,true)==CompilerReloads::Reload);
    r.done=MaxCompilerReloads;
    assert(r.after_failure(true,false,true)==CompilerReloads::UsedUp && r.after_failure(false,false,true)==CompilerReloads::Real);
    // One or two real failures keep the compiler on, with nothing pending changed; a program ends the
    // run; the third in a row turns it off.
    CompilerReloads k;k.pending=true;
    assert(!k.real_failure() && !k.off && k.pending && k.realInRow==1);
    assert(!k.real_failure() && !k.off && k.realInRow==2);
    k.program();
    assert(k.realInRow==0 && k.realFailures==2);
    assert(!k.real_failure() && !k.real_failure() && k.realInRow==2 && !k.off);
    assert(k.real_failure() && k.off && k.realInRow==MaxRealFailuresInRow && k.realFailures==5);
    // Once off nothing reloads again: not pending, forced, heap full or injected.
    assert(!k.pending && !k.heapPending && !k.available());
    k.forceEvery=1;k.failEvery=1;
    for(int i=0;i<10;++i) {
        assert(k.before_compile(true)==CompilerReloads::None);
        assert(k.injection()==CompilerReloads::NoInjection);
    }
    assert(k.after_failure(true,false,true)==CompilerReloads::UsedUp);
    // Once the semaphore probe has failed (out of kernel objects), the first real failure turns it off.
    CompilerReloads probe;probe.kernelShort=true;probe.heapPending=true;
    assert(probe.real_failure() && probe.off && probe.realInRow==1 && !probe.heapPending);
    // Real failures spread between programs never turn it off.
    CompilerReloads spread;
    for(int i=0;i<50;++i){assert(!spread.real_failure() && !spread.real_failure());spread.program();}
    assert(!spread.off && spread.realFailures==100 && spread.available());
    // fail:2 as a console run spends it, with three real failures among good compiles: the injections
    // reload as before, each real failure is remembered without a reload, and with programs between
    // them the compiler stays on to the end.
    CompilerReloads run;run.failEvery=2;
    uint32_t reloads=0;
    for(int i=1;i<=60;++i) {
        if(run.before_compile()!=CompilerReloads::None){run.attempted();++reloads;}
        const auto inj=run.injection();
        if(i==21 || i==25 || i==29) { // odd compiles: never injected with fail:2
            assert(inj==CompilerReloads::NoInjection && run.after_failure(false,false,true)==CompilerReloads::Real);
            assert(!run.real_failure());
            continue;
        }
        if(inj==CompilerReloads::NoInjection){run.program();continue;}
        assert(run.after_failure(true,false,true)==CompilerReloads::Reload);
        run.attempted();++reloads;
        if(inj==CompilerReloads::InjectBoth)run.pending=true; // failed again: reload before the next
        else run.program();                                   // InjectFirst: the retry compiled
    }
    assert(!run.off && run.realFailures==3 && run.realInRow==0 && reloads==run.done && run.done<=MaxCompilerReloads);
    // The same three in a row, no program between: off at the third, and nothing compiles after it.
    CompilerReloads row;
    for(uint32_t i=1;i<=MaxRealFailuresInRow;++i) {
        assert(row.before_compile()==CompilerReloads::None);
        assert(row.after_failure(false,false,true)==CompilerReloads::Real);
        assert(row.real_failure()==(i==MaxRealFailuresInRow));
    }
    assert(row.off && row.done==0 && !row.available());
    // InjectFirst whose compile run once more fails for real: a real failure like any other.
    CompilerReloads first;first.failEvery=1;
    first.before_compile();
    assert(first.injection()==CompilerReloads::InjectFirst);
    assert(first.after_failure(true,false,true)==CompilerReloads::Reload);
    first.attempted();
    assert(first.after_failure(false,false,true)==CompilerReloads::Real);
    assert(!first.real_failure() && !first.off && first.done==1);
    // A NULL in that compile run once more: allocator_null, a heap reload on the private heap.
    CompilerReloads null;
    assert(null.after_failure(false,true,true)==CompilerReloads::AllocatorNull);
    assert(!null.allocator_null(false) && null.heapPending && !null.off);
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
    // Saturating count below ProgramRetryNever, and wrap-safe against the frame counter.
    uint16_t many=ProgramRetryNever-1;
    assert(program_retry_frame(many,7,true,stagger)==7+1920 && many==ProgramRetryNever-1 && program_retry_due(many,1927,1927));
    uint16_t late=0;
    const uint32_t wrapped=program_retry_frame(late,UINT32_MAX-10,true,stagger);
    assert(wrapped==19 && !program_retry_due(late,wrapped,UINT32_MAX) && program_retry_due(late,wrapped,19));
}

// --vita-shader-wait: a ticket instead of the program, and the variant drawn meanwhile.
static void program_tickets() {
    ProgramRetryStagger stagger;
    unsigned asked=0;bool there=false,waited=false;
    const auto ready=[&](uint32_t ticket){assert(ticket==77);++asked;return there;};
    uint16_t failures=0;uint32_t retryFrame=0;
    assert(program_due(failures,retryFrame,5,waited,ready) && !waited && !asked);
    program_waits(failures,retryFrame,77);
    for(uint32_t frame=6;frame<9;++frame)assert(!program_due(failures,retryFrame,frame,waited,ready) && waited);
    there=true;
    assert(program_due(failures,retryFrame,9,waited,ready) && waited && asked==4 && !failures);
    // It failed all the same: a failure like any other, counted, and asked for again at its frame.
    retryFrame=program_retry_frame(failures,9,true,stagger);
    assert(failures==1 && retryFrame==39 && !program_due(failures,retryFrame,38,waited,ready) && !waited && asked==4);
    assert(program_due(failures,retryFrame,39,waited,ready));
    // The next attempt gets a ticket too: the failure before it still counts, so the one after waits twice as long.
    program_waits(failures,retryFrame,77);
    assert(program_due(failures,retryFrame,40,waited,ready) && waited && failures==1);
    retryFrame=program_retry_frame(failures,40,true,stagger);
    assert(failures==2 && retryFrame==100);
    // Not asked for again: no ticket changes that.
    program_retry_frame(failures,100,false,stagger);
    assert(!program_due(failures,retryFrame,4000,waited,ready) && !waited);
    // The stand-in: the next one with more lights, else the nearest with fewer.
    uint32_t programs[9]{};
    for(unsigned v=0;v<9;++v)assert(program_stand_in(programs,v)==-1);
    programs[2]=5;programs[6]=6;programs[8]=7;
    constexpr int expected[9]={2,2,6,6,6,6,8,8,6};
    for(unsigned v=0;v<9;++v)assert(program_stand_in(programs,v)==expected[v]);
    // --vita-gxm-light-loop has two: none, or up to eight.
    uint32_t loop[9]{};loop[0]=1;assert(program_stand_in(loop,8)==0);
    loop[0]=0;loop[8]=1;assert(program_stand_in(loop,0)==8);
}

static void compiler_heap() {
    // Sizes: rounded up to 16, 0 asks for 16, and the largest that still rounds is the last one taken.
    uint32_t rounded=0;
    assert(compiler_request_bytes(0,rounded) && rounded==16);
    assert(compiler_request_bytes(1,rounded) && rounded==16);
    assert(compiler_request_bytes(16,rounded) && rounded==16);
    assert(compiler_request_bytes(17,rounded) && rounded==32);
    assert(compiler_request_bytes(UINT32_MAX-15,rounded) && rounded==UINT32_MAX-15);
    assert(!compiler_request_bytes(UINT32_MAX-14,rounded) && !compiler_request_bytes(UINT32_MAX,rounded));
    // The private heap's range: [base, base+bytes).
    std::vector<unsigned char> block(64);
    const unsigned char* base=block.data()+16;
    assert(in_heap(base,base,32) && in_heap(base+31,base,32));
    assert(!in_heap(base+32,base,32) && !in_heap(base-1,base,32) && !in_heap(nullptr,base,32) && !in_heap(base,nullptr,32));
    assert(!in_heap(base,base,0));
    // The gxm_compiler_heap receipt: newlib's malloc by default (no private heap asked for, whatever
    // the why), the test switch's private heap, or newlib's malloc when that heap could not be made.
    char text[64];
    compiler_heap_receipt(text,sizeof text,false,0,nullptr);
    assert(std::string(text)=="newlib malloc");
    compiler_heap_receipt(text,sizeof text,false,0,"block 0x80020400");
    assert(std::string(text)=="newlib malloc");
    compiler_heap_receipt(text,sizeof text,true,6u<<20,nullptr);
    assert(std::string(text)=="private 6144 KiB");
    compiler_heap_receipt(text,sizeof text,false,6u<<20,"block 0x80020400");
    assert(std::string(text)=="newlib fallback block 0x80020400");
    compiler_heap_receipt(text,sizeof text,false,4u<<20,"");
    assert(std::string(text)=="newlib fallback ?");
    // Heap full: less than the reserve left, once a compile ran on the heap.
    constexpr uint32_t cap=CompilerHeapBytes,reserve=CompilerHeapReserveBytes;
    assert(!compiler_heap_low(cap,0,1) && !compiler_heap_low(cap,cap-reserve,1));
    assert(compiler_heap_low(cap,cap-reserve+1,1) && compiler_heap_low(cap,cap,1) && compiler_heap_low(cap,uint64_t(cap)*2,1));
    assert(!compiler_heap_low(cap,cap,0)); // a fresh heap: that compile fails instead (allocator NULL)
    assert(compiler_heap_low(1024,600,3,512) && !compiler_heap_low(1024,512,3,512));
    // The console's numbers: 5.5 MB kept after 183 compiles leaves room; about 280 compiles' worth
    // (30 KB each) does not.
    assert(!compiler_heap_low(cap,5520000,183) && compiler_heap_low(cap,280ull*30*1024+200000,280));
    // Free room in KiB for the reload receipt.
    assert(compiler_heap_free_kib(cap,0)==12288 && compiler_heap_free_kib(cap,cap-4096)==4);
    assert(compiler_heap_free_kib(cap,cap)==0 && compiler_heap_free_kib(cap,uint64_t(cap)+1)==0);
    // The budget: whole 4 KiB pages for the memory block; the reserve holds the measured 2.7 MB peak
    // of one compile with half as much again to spare, and what 183 compiles kept (5.52 MB) fits
    // beside it.
    static_assert(CompilerHeapBytes%4096==0 && CompilerHeapReserveBytes>=2700000u*3/2);
    static_assert(CompilerHeapBytes-CompilerHeapReserveBytes>=5520000u);
    // --vita-shader-compiler-heap=MIB: 4..64, the default's reserve untouched, a small heap's clamped
    // to the heap less 1 MiB (4 MiB: 3 MiB reserve, a reload after about 35 compiles' worth of 30 KB),
    // and at every size the reserve still above one compile's 2.7 MB with 1 MiB left to keep.
    assert(!compiler_heap_size_ok(3) && compiler_heap_size_ok(4) && compiler_heap_size_ok(64) && !compiler_heap_size_ok(65));
    assert(compiler_heap_size_ok(CompilerHeapBytes>>20) && compiler_heap_reserve(CompilerHeapBytes)==CompilerHeapReserveBytes);
    assert(compiler_heap_reserve(6u<<20)==4u<<20 && compiler_heap_reserve(5u<<20)==4u<<20);
    assert(compiler_heap_reserve(4u<<20)==3u<<20 && compiler_heap_reserve(1u<<20)==0 && compiler_heap_reserve(0)==0);
    for(uint32_t mib=CompilerHeapMinMib;mib<=CompilerHeapMaxMib;++mib) {
        const uint32_t bytes=mib<<20,reserved=compiler_heap_reserve(bytes),keep=bytes-reserved;
        assert(reserved>2700000u && keep>=CompilerHeapKeepBytes);
        // What compiles keep up to `keep`: no reload yet; past it, one.
        assert(!compiler_heap_low(bytes,keep,1,reserved) && compiler_heap_low(bytes,keep+1,1,reserved));
    }
    // 6 MiB, a console run's size: a reload once about 2 MiB is kept (about 65 compiles at 30 KB).
    assert(!compiler_heap_low(6u<<20,64u*30*1024,64,compiler_heap_reserve(6u<<20)));
    assert(compiler_heap_low(6u<<20,72u*30*1024,72,compiler_heap_reserve(6u<<20)));
}

int main() {
    verdicts();
    reloads();
    heap_reloads();
    allocator_nulls();
    injections();
    real_failures();
    compiler_heap();
    program_retries();
    program_tickets();
    std::puts("shader_recovery_test: compile verdicts, reload cap, forced and injected failures, real failures "
              "remembered without a reload and off at three in a row or after a failed semaphore probe, off for good, "
              "heap full reloads and their own cap, allocator NULLs on the private heap, compiler heap sizes, range, room and receipt, "
              "program retry back-off, stagger and lasting failures, tickets and stand-ins passed");
    return 0;
}
