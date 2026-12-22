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
// failures: ProgramRetryNever for a variant that is not asked for again. With ProgramWaitingBit its shaders are being
// compiled while the game plays on (--vita-shader-wait), and the retry frame is the backend's ticket for them.
constexpr uint16_t ProgramWaitingBit=0x8000,ProgramRetryNever=0x7FFF;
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
// The backend gave a ticket instead of the program: asked for again once ready(ticket). The failures before stay counted.
inline void program_waits(uint16_t& failures,uint32_t& retryFrame,uint32_t ticket) {
    failures|=ProgramWaitingBit;retryFrame=ticket;
}
// Whether a draw without its program asks for it now. waited: its shaders have been compiled since it did, or the game
// waits for them from now on.
template<class Ready>
bool program_due(uint16_t& failures,uint32_t retryFrame,uint32_t frame,bool& waited,Ready&& ready) {
    waited=(failures&ProgramWaitingBit)!=0;
    if(!waited)return program_retry_due(failures,retryFrame,frame);
    if(!ready(retryFrame))return false;
    failures&=uint16_t(~ProgramWaitingBit);
    return true;
}
// The variant that stands in for one without its program, or -1. A pipeline's variants differ by their number of lights:
// one for more gives the same picture (light_masks is sent whole, and is 0 for the lights a draw does not have), the
// nearest for fewer leaves out the last lights until the right one is there.
template<unsigned N>
int program_stand_in(const uint32_t (&programs)[N],unsigned variant) {
    for(unsigned v=variant+1;v<N;++v)if(programs[v])return int(v);
    for(unsigned v=variant;v--;)if(programs[v])return int(v);
    return -1;
}
}
