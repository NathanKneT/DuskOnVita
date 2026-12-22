// Game/Aurora domain only. Link wrappers observe original calls, unchanged order
// and return values. Inclusive timers overlap graphics stage timers: do not sum.
#include "gx/command_processor.hpp"
#include "profile_scope.hpp"
#include "runtime/simulation_probe.hpp"
#include "runtime/telemetry.hpp"
#if TWV_VITA_DECODE_PROBE
#include "decode_probe.hpp"
#include "register_census.hpp"
#include "gfx/recording.hpp"
#include "gx/gx.hpp"
#include "gx/pipeline.hpp"
#include "runtime/telemetry.hpp"
#include <bit>
#include <cstdio>
#include <span>
#include <string>
#include <utility>
namespace {
twv::vgl::DecodeProbe sDecode;
// register_census.hpp: counted on the frame halfway between two timed frames (never a timed one).
twv::vgl::RegisterCensus sCensus;
bool sCensusFrame=false,sCensusBegun=false;
// FIFO-driven calls only: RmlUi also pushes vertices, from the game thread between frames.
inline void decode_mark(twv::vgl::DecodeClass c) noexcept {
    if(!sDecode.inFifo)return;
    ++sDecode.calls[c];
    if(sDecode.wants(c))sDecode.mark_at(c,twv_vgl_time_us());
}
}
#endif

using aurora::gx::fifo::ProcessResult;
extern "C" ProcessResult __real__ZN6aurora2gx4fifo7processEPKhj(const uint8_t*,uint32_t) noexcept;
extern "C" ProcessResult __wrap__ZN6aurora2gx4fifo7processEPKhj(const uint8_t* data,uint32_t size) noexcept {
    twv::vgl::ProfileScope timer(TWV_PROFILE_FIFO);
#if TWV_VITA_DECODE_PROBE
    sDecode.inFifo=true; // the outermost call: static lists are processed by an unwrapped inner call
    if(sCensusFrame && !sCensusBegun){sCensus.frame_begin();sCensusBegun=true;}
    if(sDecode.sampled) {
        const uint64_t start=twv_vgl_time_us();
        sDecode.fifo_begin(start);
        const ProcessResult result=__real__ZN6aurora2gx4fifo7processEPKhj(data,size);
        const uint64_t end=twv_vgl_time_us();
        sDecode.fifo_end(end);
        sDecode.fifo(end-start);
        sDecode.inFifo=false;
        return result;
    }
    const ProcessResult result=__real__ZN6aurora2gx4fifo7processEPKhj(data,size);
    sDecode.inFifo=false;
    return result;
#else
    return __real__ZN6aurora2gx4fifo7processEPKhj(data,size);
#endif
}
#if TWV_VITA_DECODE_PROBE
// GX decode breakdown (decode_probe.hpp): every wrap below runs on the FIFO's thread during process().
extern "C" void __real__ZN6aurora3gfx17push_draw_commandINS_2gx8DrawDataEEEvT_(aurora::gx::DrawData);
extern "C" void __wrap__ZN6aurora3gfx17push_draw_commandINS_2gx8DrawDataEEEvT_(aurora::gx::DrawData data) {
    if(!sDecode.timing()) {
        if(sDecode.inFifo)++sDecode.calls[twv::vgl::DecBackend];
        if(sCensusFrame && sDecode.inFifo)sCensus.draw();
        __real__ZN6aurora3gfx17push_draw_commandINS_2gx8DrawDataEEEvT_(std::move(data));
        return;
    }
    ++sDecode.calls[twv::vgl::DecBackend];
    const uint64_t start=twv_vgl_time_us();
    sDecode.mark_at(twv::vgl::DecBackend,start);
    __real__ZN6aurora3gfx17push_draw_commandINS_2gx8DrawDataEEEvT_(std::move(data));
    const uint64_t end=twv_vgl_time_us();
    sDecode.draw(end-start);
    sDecode.mark_at(twv::vgl::DecDrawParse,end); // back in the draw's parsing
}
extern "C" void __real_twv_gfx_static_dl(const uint8_t*,uint32_t,uint32_t) noexcept;
extern "C" void __wrap_twv_gfx_static_dl(const uint8_t* list,uint32_t size,uint32_t id) noexcept {
    const bool timing=sDecode.timing();
    const uint64_t now=timing?twv_vgl_time_us():0;
    if(list) {
        if(sDecode.inFifo)++sDecode.calls[twv::vgl::DecList];
        sDecode.list_enter(size,now);
        if(timing)sDecode.mark_at(twv::vgl::DecList,now);
    } else {
        sDecode.list_leave(now);
        if(timing)sDecode.mark_at(twv::vgl::DecOther,now); // back in the command loop
    }
    __real_twv_gfx_static_dl(list,size,id);
}
extern "C" void __real__ZN6aurora2gx4fifo9handle_bpEj(uint32_t) noexcept;
extern "C" void __wrap__ZN6aurora2gx4fifo9handle_bpEj(uint32_t value) noexcept {
    decode_mark(twv::vgl::DecBp);
    if(sCensusFrame && sDecode.inFifo)sCensus.bp(value);
    __real__ZN6aurora2gx4fifo9handle_bpEj(value);
}
extern "C" void __real__ZN6aurora2gx4fifo9handle_cpEhj(uint8_t,uint32_t) noexcept;
extern "C" void __wrap__ZN6aurora2gx4fifo9handle_cpEhj(uint8_t addr,uint32_t value) noexcept {
    decode_mark(twv::vgl::DecCp);
    if(sCensusFrame && sDecode.inFifo)sCensus.cp(addr,value);
    __real__ZN6aurora2gx4fifo9handle_cpEhj(addr,value);
}
extern "C" void __real__ZN6aurora2gx4fifo9handle_xfEtSt4spanIKhLj4294967295EE(uint16_t,std::span<const uint8_t>) noexcept;
extern "C" void __wrap__ZN6aurora2gx4fifo9handle_xfEtSt4spanIKhLj4294967295EE(uint16_t addr,std::span<const uint8_t> data) noexcept {
    decode_mark(twv::vgl::DecXf);
    if(sCensusFrame && sDecode.inFifo)sCensus.xf(addr,data.data(),data.size());
    __real__ZN6aurora2gx4fifo9handle_xfEtSt4spanIKhLj4294967295EE(addr,data);
}
extern "C" bool __real__ZN6aurora2gx4fifo12copy_xf_dataEjPKhjSt6endian(uint32_t,const uint8_t*,uint32_t,std::endian) noexcept;
extern "C" bool __wrap__ZN6aurora2gx4fifo12copy_xf_dataEjPKhjSt6endian(uint32_t addr,const uint8_t* data,uint32_t len,std::endian e) noexcept {
    decode_mark(twv::vgl::DecXf); // indexed matrix loads (LOAD_INDX); handle_xf's own calls are not wrapped
    if(sCensusFrame && sDecode.inFifo)sCensus.xf_indexed();
    return __real__ZN6aurora2gx4fifo12copy_xf_dataEjPKhjSt6endian(addr,data,len,e);
}
extern "C" void __real_twv_gfx_array_base(uint32_t) noexcept;
extern "C" void __wrap_twv_gfx_array_base(uint32_t attr) noexcept {
    decode_mark(twv::vgl::DecCp);
    __real_twv_gfx_array_base(attr);
}
extern "C" aurora::gfx::Range __real__ZN6aurora3gfx10push_vertsEPKhjj(const uint8_t*,size_t,size_t);
extern "C" aurora::gfx::Range __wrap__ZN6aurora3gfx10push_vertsEPKhjj(const uint8_t* data,size_t size,size_t align) {
    decode_mark(twv::vgl::DecDrawParse);
    return __real__ZN6aurora3gfx10push_vertsEPKhjj(data,size,align);
}
extern "C" aurora::gfx::Range __real__ZN6aurora3gfx12push_indicesEPKhjj(const uint8_t*,size_t,size_t);
extern "C" aurora::gfx::Range __wrap__ZN6aurora3gfx12push_indicesEPKhjj(const uint8_t* data,size_t size,size_t align) {
    decode_mark(twv::vgl::DecDrawParse);
    return __real__ZN6aurora3gfx12push_indicesEPKhjj(data,size,align);
}
// Every draw asks for the bind generation right after its pipeline block: texture resolution, bind
// groups and uniforms follow, up to the backend draw.
extern "C" uint64_t __real__ZN6aurora2gx7texture23current_bind_generationEv() noexcept;
extern "C" uint64_t __wrap__ZN6aurora2gx7texture23current_bind_generationEv() noexcept {
    decode_mark(twv::vgl::DecDrawSetup);
    return __real__ZN6aurora2gx7texture23current_bind_generationEv();
}
// populate_pipeline_config and pipeline_ref are wrapped by pipeline_fast.cpp, which marks them here
// and, on timed frames, also times the two calls themselves.
extern "C" void twv_decode_probe_mark(unsigned kind) noexcept {
    decode_mark(static_cast<twv::vgl::DecodeClass>(kind));
}
extern "C" bool twv_decode_probe_timing() noexcept {return sDecode.timing();}
// patches/aurora/0037: on a counted frame the GX worker calls the handlers wrapped above for every write.
extern "C" bool twv_decode_probe_census() noexcept {return sCensusFrame;}
// Game thread, after the FIFO drain (aurora_vita.cpp end_frame).
extern "C" void twv_decode_probe_frame_end() noexcept {
    sDecode.frame_end();
    sCensusFrame=sDecode.frames%twv::vgl::DecodeProbe::Period==twv::vgl::DecodeProbe::Period/2;sCensusBegun=false;
    if(sDecode.frames%60)return;
    static long long clockNs=-1; // cost of one clock read: each timed class change pays one
    if(clockNs<0) {
        constexpr int Reads=256;
        const uint64_t start=twv_vgl_time_us();
        for(int i=0;i<Reads;++i)(void)twv_vgl_time_us();
        clockNs=(long long)((twv_vgl_time_us()-start)*1000/(Reads+1));
    }
    const std::pair<const char*,uint64_t> receipts[]={
        {"gfx_decode_probe_frames",sDecode.frames},{"gfx_decode_probe_sampled_frames",sDecode.sampledFrames},
        {"gfx_decode_probe_fifo_us",sDecode.fifoUs},{"gfx_decode_probe_draw_us",sDecode.drawUs},
        {"gfx_decode_probe_static_list_us",sDecode.listUs},{"gfx_decode_probe_static_lists",sDecode.lists},
        {"gfx_decode_probe_static_list_bytes",sDecode.listBytes},{"gfx_decode_probe_nested_lists",sDecode.nestedLists},
        {"gfx_decode_probe_switches",sDecode.switches}};
    for(const auto& [name,value]:receipts)twv::vita::telemetryEvent(name,(long long)value);
    twv::vita::telemetryEvent("gfx_decode_probe_clock_ns",clockNs);
    for(unsigned c=0;c<twv::vgl::DecClassCount;++c) {
        const std::string base=std::string("gfx_decode_probe_")+twv::vgl::DecodeClassNames[c];
        twv::vita::telemetryEvent((base+"_us").c_str(),(long long)sDecode.classUs[c]);
        twv::vita::telemetryEvent((base+"_calls").c_str(),(long long)sDecode.calls[c]);
    }
    // register_census.hpp: totals over the counted frames, and the BP registers written most.
    twv::vita::telemetryEvent("gfx_reg_census_frames",(long long)sCensus.frames);
    twv::vita::telemetryEvent("gfx_reg_census_draws",(long long)sCensus.draws);
    twv::vita::telemetryEvent("gfx_reg_census_bp_writes",(long long)sCensus.bp_writes());
    twv::vita::telemetryEvent("gfx_reg_census_bp_needed",(long long)sCensus.bp_needed());
    twv::vita::telemetryEvent("gfx_reg_census_cp_writes",(long long)sCensus.cpWrites);
    twv::vita::telemetryEvent("gfx_reg_census_cp_needed",(long long)sCensus.cpNeeded);
    twv::vita::telemetryEvent("gfx_reg_census_xf_indexed_calls",(long long)sCensus.xfIndexedCalls);
    for(unsigned c=0;c<twv::vgl::RegisterCensus::XfClassCount;++c) {
        const std::string base=std::string("gfx_reg_census_xf_")+twv::vgl::RegisterCensus::XfClassNames[c];
        twv::vita::telemetryEvent((base+"_calls").c_str(),(long long)sCensus.xfCalls[c]);
        twv::vita::telemetryEvent((base+"_words").c_str(),(long long)sCensus.xfWords[c]);
        twv::vita::telemetryEvent((base+"_needed").c_str(),(long long)sCensus.xfNeeded[c]);
    }
    if(sDecode.frames%600==0) {
        bool used[256]={};
        std::string text;
        for(int n=0;n<16;++n) {
            int best=-1;
            for(int r=0;r<256;++r)if(!used[r] && sCensus.bpWrites[r] && (best<0 || sCensus.bpWrites[r]>sCensus.bpWrites[best]))best=r;
            if(best<0)break;
            used[best]=true;
            char item[64];
            std::snprintf(item,sizeof item,"%s%02X=%llu/%llu",n?" ":"",unsigned(best),
                static_cast<unsigned long long>(sCensus.bpWrites[best]),static_cast<unsigned long long>(sCensus.bpNeeded[best]));
            text+=item;
        }
        twv::vita::telemetryText("gfx_reg_census_bp_top",text.c_str());
    }
}
#endif
extern "C" void __real__Z13fapGm_Executev();
extern "C" void __wrap__Z13fapGm_Executev() {
    ++twv::vita::simulationExecuteCalls;
    twv::vgl::ProfileScope timer(TWV_PROFILE_GAME_EXECUTE);
    __real__Z13fapGm_Executev();
}
// Inside the tick (fpcM_Management): actor Execute and Draw handlers, 3D particle calc, real-shadow
// ground polygon collection (cBgS::ShdwDraw, called only by d_drawlist.cpp realPolygonCheck, inside
// actor Draw) and the cutscene update (inside the scene's Execute). Pointer arguments as void*:
// same AAPCS registers and return values as the original declarations.
// The main-thread actor profile (runtime/actor_profile.cpp, game ABI) learns the tick's execute and
// draw phases and the painter from these wrappers, with the times they read anyway (end 0: begin).
extern "C" void twv_actprof_phase(unsigned phase,unsigned long long start,unsigned long long end)
    __attribute__((weak));
namespace {
struct PhaseScope {
    PhaseScope(uint32_t category,unsigned phase):category(category),phase(phase),start(twv_vgl_time_us()) {
        if(twv_actprof_phase)twv_actprof_phase(phase,start,0);
    }
    ~PhaseScope() {
        const uint64_t end=twv_vgl_time_us();
        twv_vgl_profile_add(category,end-start);
        if(twv_actprof_phase)twv_actprof_phase(phase,start,end);
    }
    PhaseScope(const PhaseScope&)=delete;
    PhaseScope& operator=(const PhaseScope&)=delete;
    uint32_t category;
    unsigned phase;
    uint64_t start;
};
}
extern "C" void __real__Z13fpcEx_HandlerPFiPvS_E(void*);
extern "C" void __wrap__Z13fpcEx_HandlerPFiPvS_E(void* queueFunc) {
    PhaseScope timer(TWV_PROFILE_TICK_EXECUTE,0);
    __real__Z13fpcEx_HandlerPFiPvS_E(queueFunc);
}
extern "C" int __real__Z13fpcDw_HandlerPFiPFiPvS_EES1_(void*,void*);
extern "C" int __wrap__Z13fpcDw_HandlerPFiPFiPvS_EES1_(void* iterHandler,void* func) {
    PhaseScope timer(TWV_PROFILE_TICK_DRAW,1);
    return __real__Z13fpcDw_HandlerPFiPFiPvS_EES1_(iterHandler,func);
}
extern "C" void __real__ZN13dPa_control_c6calc3DEv(void*);
extern "C" void __wrap__ZN13dPa_control_c6calc3DEv(void* self) {
    twv::vgl::ProfileScope timer(TWV_PROFILE_TICK_PARTICLE3D);
    __real__ZN13dPa_control_c6calc3DEv(self);
}
extern "C" void __real__ZN4cBgS8ShdwDrawEP13cBgS_ShdwDraw(void*,void*);
extern "C" void __wrap__ZN4cBgS8ShdwDrawEP13cBgS_ShdwDraw(void* self,void* shdw) {
    twv_vgl_profile_add(TWV_PROFILE_TICK_SHADOW_CALLS,1000);
    twv::vgl::ProfileScope timer(TWV_PROFILE_TICK_SHADOW_COLLECT);
    __real__ZN4cBgS8ShdwDrawEP13cBgS_ShdwDraw(self,shdw);
}
extern "C" int __real__ZN7dDemo_c6updateEv();
extern "C" int __wrap__ZN7dDemo_c6updateEv() {
    twv::vgl::ProfileScope timer(TWV_PROFILE_TICK_DEMO);
    return __real__ZN7dDemo_c6updateEv();
}
// Collision detail, timed only with full receipts (diagnostic runs): ground and line queries come
// by the hundred per tick, so free play (quiet receipts) pays one flag test per call instead. On the
// actor profile's sub frames the same calls are also charged to the executing process's profile.
extern "C" unsigned char twv_actsub_on __attribute__((weak));
extern "C" unsigned long long twv_actsub_begin(unsigned sub) __attribute__((weak));
extern "C" void twv_actsub_end(unsigned sub,unsigned long long start) __attribute__((weak));
namespace {
// runtime/actor_profile_stats.hpp Sub numbers.
enum : unsigned {SubAcch=3,SubGround=4,SubLine=5};
struct ActSubScope {
    explicit ActSubScope(unsigned s):sub(s),start(&twv_actsub_on&&twv_actsub_on?twv_actsub_begin(s):0) {}
    ~ActSubScope() {if(start)twv_actsub_end(sub,start);}
    ActSubScope(const ActSubScope&)=delete;
    ActSubScope& operator=(const ActSubScope&)=delete;
    unsigned sub;
    unsigned long long start;
};
}
extern "C" void __real__ZN9dBgS_Acch6CrrPosER4dBgS(void*,void*);
extern "C" void __wrap__ZN9dBgS_Acch6CrrPosER4dBgS(void* self,void* bgs) {
    if(twv::vita::telemetryIsQuiet()) {__real__ZN9dBgS_Acch6CrrPosER4dBgS(self,bgs);return;}
    twv::vgl::ProfileScope timer(TWV_PROFILE_TICK_BG_ACCH);
    ActSubScope sub(SubAcch);
    __real__ZN9dBgS_Acch6CrrPosER4dBgS(self,bgs);
}
extern "C" float __real__ZN4cBgS11GroundCrossEP11cBgS_GndChk(void*,void*);
extern "C" float __wrap__ZN4cBgS11GroundCrossEP11cBgS_GndChk(void* self,void* chk) {
    if(twv::vita::telemetryIsQuiet())return __real__ZN4cBgS11GroundCrossEP11cBgS_GndChk(self,chk);
    twv_vgl_profile_add(TWV_PROFILE_TICK_BG_QUERIES,1);
    twv::vgl::ProfileScope timer(TWV_PROFILE_TICK_BG_GROUND);
    ActSubScope sub(SubGround);
    return __real__ZN4cBgS11GroundCrossEP11cBgS_GndChk(self,chk);
}
extern "C" bool __real__ZN4cBgS9LineCrossEP11cBgS_LinChk(void*,void*);
extern "C" bool __wrap__ZN4cBgS9LineCrossEP11cBgS_LinChk(void* self,void* chk) {
    if(twv::vita::telemetryIsQuiet())return __real__ZN4cBgS9LineCrossEP11cBgS_LinChk(self,chk);
    twv_vgl_profile_add(TWV_PROFILE_TICK_BG_QUERIES,1);
    twv::vgl::ProfileScope timer(TWV_PROFILE_TICK_BG_LINE);
    ActSubScope sub(SubLine);
    return __real__ZN4cBgS9LineCrossEP11cBgS_LinChk(self,chk);
}
extern "C" void __real__ZN4dCcS4MoveEv(void*);
extern "C" void __wrap__ZN4dCcS4MoveEv(void* self) {
    twv::vgl::ProfileScope timer(TWV_PROFILE_TICK_CC_MOVE);
    __real__ZN4dCcS4MoveEv(self);
}
extern "C" void __real__Z14mDoAud_Executev();
extern "C" void __wrap__Z14mDoAud_Executev() {
    twv::vgl::ProfileScope timer(TWV_PROFILE_GAME_AUDIO);
    __real__Z14mDoAud_Executev();
}
namespace {bool sInPainter=false;}
extern "C" void __real__Z15cAPIGph_Painterv();
extern "C" void __wrap__Z15cAPIGph_Painterv() {
    PhaseScope timer(TWV_PROFILE_PAINTER,2);
    sInPainter=true;
    __real__Z15cAPIGph_Painterv();
    sInPainter=false;
}
// The game's frame limiter inside the painter (JFWDisplay::beginRender -> waitForTick -> Limiter::
// Sleep, Dusklight's src/dusk/time.h): its sleep is pacing, not painter work. The main loop's own
// limiter (outside the painter) is not counted. Sampled painter frames also get it in the painter
// profile (runtime/painter_profile.cpp, weak).
extern "C" void twv_paintprof_sleep(uint64_t us) __attribute__((weak));
extern "C" void __real_SDL_DelayPrecise(uint64_t);
extern "C" void __wrap_SDL_DelayPrecise(uint64_t ns) {
    if(!sInPainter) { // the main loop's limiter, or the game clock waiting for a tick due soon
        twv::vgl::ProfileScope timer(TWV_PROFILE_LOOP_SLEEP);
        __real_SDL_DelayPrecise(ns);
        return;
    }
    const uint64_t start=twv_vgl_time_us();
    __real_SDL_DelayPrecise(ns);
    const uint64_t us=twv_vgl_time_us()-start;
    twv_vgl_profile_add(TWV_PROFILE_PAINTER_SLEEP,us);
    if(twv_paintprof_sleep)twv_paintprof_sleep(us);
}
// patches/dusklight/0054: the main loop's marks. The time between two marks that follow each other
// in the table goes to its category; any other pair of marks is not counted (ticks and the painter
// have their own timers).
extern "C" void twv_vita_loop_mark(int mark) {
    static uint64_t last=0;
    static int lastMark=-1;
    struct Step {int from,to;uint32_t category;};
    static constexpr Step steps[]={{0,1,TWV_PROFILE_LOOP_HEAD},{10,11,TWV_PROFILE_TICK_INPUT},
        {12,13,TWV_PROFILE_TICK_TAIL},{20,21,TWV_PROFILE_PRESENT_PREP},{21,22,TWV_PROFILE_PRESENT_PASS},
        {23,24,TWV_PROFILE_PRESENT_END},{30,31,TWV_PROFILE_LOOP_TAIL}};
    const uint64_t now=twv_vgl_time_us();
    for(const Step& step:steps)
        if(step.from==lastMark && step.to==mark)twv_vgl_profile_add(step.category,now-last);
    last=now;lastMark=mark;
}
// patches/dusklight/0055: the tick's input step. Step 0 starts it; step n (1 to 8) adds the time
// since step n-1 to its category. A step that does not follow its predecessor (the pad is also
// read outside the tick) is not counted.
extern "C" void twv_vita_input_mark(int step) {
    static uint64_t last=0;
    static int lastStep=-1;
    const uint64_t now=twv_vgl_time_us();
    if(step>=1 && step<=8 && lastStep==step-1)
        twv_vgl_profile_add(TWV_PROFILE_INPUT_SETUP+uint32_t(step-1),now-last);
    last=now;lastStep=step;
}
extern "C" void __real_VIWaitForRetrace();
extern "C" void __wrap_VIWaitForRetrace() {
    twv::vgl::ProfileScope timer(TWV_PROFILE_VI_CALLBACKS);
    __real_VIWaitForRetrace();
}
