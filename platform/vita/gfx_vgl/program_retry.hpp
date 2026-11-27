#pragma once
// SDK-free: when push_draw_command (backend.cpp) asks the backend again for a pipeline variant's
// program after it failed. Host test: tests/shader_recovery_test.cpp.
//
// Before, a variant was tried once: a stage the compiler failed on left its surfaces undrawn until
// the game was restarted (console, 27 Nov: walls and floors missing, a grey screen). The stage
// caches below keep no failed stage, so asking again compiles it again.
#include <cstdint>

namespace twv::vgl {
// The first retry 30 frames after the failure, then twice as long each time, at most 1920 frames
// (about a minute at 30 FPS). A stage the compiler failed on comes back within a second once the
// compiler works again (gxm_backend.cpp reloads it); one with a source error, which the GXM backend
// remembers and fails without compiling, costs a shader source build once a minute.
constexpr uint32_t ProgramRetryFirstFrames=30,ProgramRetryMaxShift=6;
// failures: the variant's failures so far (0: never failed, so due); retryFrame: when the next
// attempt may run. Wrap-safe against the frame counter.
inline bool program_retry_due(uint16_t failures,uint32_t retryFrame,uint32_t frame) {
    return !failures || int32_t(frame-retryFrame)>=0;
}
// After a failure at `frame`: counts it (saturating) and returns the frame of the next attempt.
inline uint32_t program_retry_frame(uint16_t& failures,uint32_t frame) {
    if(failures<UINT16_MAX)++failures;
    const uint32_t shift=failures-1u<ProgramRetryMaxShift?failures-1u:ProgramRetryMaxShift;
    return frame+(ProgramRetryFirstFrames<<shift);
}
}
