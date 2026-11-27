#pragma once
// SDK-free: when push_draw_command (backend.cpp) asks the backend again for a pipeline variant's
// program after it failed. Host test: tests/shader_recovery_test.cpp.
//
// Before, a variant was tried once: a stage the compiler failed on left its surfaces undrawn until
// the game was restarted (console, 27 Nov: walls and floors missing, a grey screen). The GXM stage
// cache keeps no stage that failed in the compiler, so asking again compiles it again.
#include <cstdint>

namespace twv::vgl {
// Only a failure the backend says may go away is retried (twv_gxm_program_retryable: the GXM
// compiler failed and is reloaded); a source error, or any failure on the vitaGL backend, is tried
// once, as before. The first retry 30 frames after the failure, then twice as long each time, at
// most 1920 frames: at the console's 7-20 FPS, 1.5-4 s at first and 1.5-4.5 min at most.
constexpr uint32_t ProgramRetryFirstFrames=30,ProgramRetryMaxShift=6;
// failures: ProgramRetryNever for a variant that is not asked for again.
constexpr uint16_t ProgramRetryNever=UINT16_MAX;
// Failures of one frame (an area entered while the compiler is down) are not all retried in one
// frame either, each a compile of hundreds of ms: the k-th failure of a frame waits k*3 frames more.
constexpr uint32_t ProgramRetryStaggerFrames=3;
struct ProgramRetryStagger {
    uint32_t frame=0,count=0;
    uint32_t extra(uint32_t now) {
        if(now!=frame){frame=now;count=0;}
        return ProgramRetryStaggerFrames*count++;
    }
};
// failures: the variant's failures so far (0: never failed, so due); retryFrame: when the next
// attempt may run. Wrap-safe against the frame counter.
inline bool program_retry_due(uint16_t failures,uint32_t retryFrame,uint32_t frame) {
    return !failures || (failures!=ProgramRetryNever && int32_t(frame-retryFrame)>=0);
}
// After a failure at `frame`: counts it (saturating below ProgramRetryNever) and returns the frame
// of the next attempt; a failure that asking again cannot help (retryable false) ends the retries.
inline uint32_t program_retry_frame(uint16_t& failures,uint32_t frame,bool retryable,ProgramRetryStagger& stagger) {
    if(!retryable){failures=ProgramRetryNever;return frame;}
    if(failures<ProgramRetryNever-1)++failures;
    const uint32_t shift=failures-1u<ProgramRetryMaxShift?failures-1u:ProgramRetryMaxShift;
    return frame+(ProgramRetryFirstFrames<<shift)+stagger.extra(frame);
}
}
