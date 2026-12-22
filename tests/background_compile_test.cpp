// --vita-shader-wait: which shaders the game waits for (ShaderWait), when a new place is there (LoadingWatch), the ones a
// thread compiles while the game plays on (StageJobs), with a real thread in the compiler's place, and the four with
// the renderer's own questions about a missing program (program_retry.hpp): places that open, and what they show.
#include "gfx_gxm/gxm_background.hpp"
#include "gfx_vgl/program_retry.hpp"
#include "runtime/loading_watch.hpp"
#undef NDEBUG
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <map>
#include <random>
#include <set>
#include <thread>
#include <vector>
using namespace twv::gxm;
using twv::vita::LoadingWatch;
using State=StageJobs::State;

static void one_thread() {
    StageJobs jobs;
    assert(jobs.state(1)==State::None && !jobs.begin() && !jobs.take(1) && !jobs.withdraw(1) && !jobs.left().waiting);
    jobs.ask(1,7,"one",100);jobs.ask(2,8,"two",101);jobs.ask(3,7,"three",102);
    jobs.ask(1,7,"one again",103); // asked for already: the first one stays
    assert(jobs.left().waiting==3 && jobs.state(1)==State::Queued);
    StageJob* a=jobs.begin();
    assert(a && a->key==1 && a->stage==7 && a->source=="one" && a->asked==100 && jobs.state(1)==State::Running);
    assert(!jobs.withdraw(1) && !jobs.take(1)); // the thread has it
    assert(jobs.withdraw(2) && jobs.state(2)==State::None && !jobs.withdraw(2)); // nobody had begun it
    a->gxp={1,2,3};jobs.finish(a);
    assert(jobs.state(1)==State::Done && jobs.left().waiting==1);
    // Held: what runs goes on, nothing begins; its place in the queue stays.
    jobs.hold(true);assert(!jobs.begin());
    jobs.ask(2,8,"two, later",104);assert(!jobs.begin());
    jobs.hold(false);
    StageJob* b=jobs.begin();assert(b && b->key==2 && b->source=="two, later"); // asked again: at its first place
    StageJob* c=jobs.begin();assert(c && c->key==3);
    assert(!jobs.begin()); // the second place of 2 is passed over
    c->remember=true;jobs.finish(c);jobs.finish(b); // both failed
    const auto done=jobs.take(1);
    assert(done && done->gxp.size()==3 && !done->remember && jobs.state(1)==State::None && !jobs.take(1));
    const auto failed=jobs.take(3);assert(failed && failed->gxp.empty() && failed->remember);
    assert(jobs.take(2) && !jobs.left().waiting);
    // Withdrawn, then asked for again while its old place is still in the queue: it runs once.
    jobs.ask(5,7,"five",0);assert(jobs.withdraw(5));jobs.ask(5,7,"five",0);
    StageJob* five=jobs.begin();assert(five && five->key==5 && !jobs.begin());
    jobs.finish(five);assert(jobs.take(5));
    // An area change: what nobody has begun goes, the one that runs and the one that is done stay.
    for(uint64_t key=10;key<16;++key)jobs.ask(key,7,"place",0);
    StageJob* done10=jobs.begin();jobs.finish(done10);
    StageJob* runs=jobs.begin();assert(runs->key==11);
    assert(jobs.left().untaken==1 && jobs.left().waiting==5 && jobs.withdraw_all()==4 && jobs.left().waiting==1 && !jobs.begin());
    assert(jobs.state(10)==State::Done && jobs.state(11)==State::Running && jobs.state(12)==State::None);
    jobs.ask(20,7,"new place",0);jobs.ask(12,7,"both places",0);
    assert(jobs.begin()->key==20 && jobs.begin()->key==12 && !jobs.begin());
    jobs.finish(runs);assert(jobs.take(10) && jobs.take(11) && !jobs.left().untaken);
}
static void two_threads() {
    StageJobs jobs;
    std::atomic<bool> stop{false};
    std::atomic<unsigned> compiled{0};
    std::thread compiler([&] {
        while(!stop.load()) {
            while(StageJob* job=jobs.begin()) {
                for(const char ch:job->source)job->gxp.push_back(static_cast<unsigned char>(ch^0x5a));
                job->remember=job->key%7==0;
                if(job->key%7==0)job->gxp.clear();
                ++compiled;
                jobs.finish(job);
            }
            std::this_thread::yield();
        }
    });
    std::mt19937 rng(1);
    std::map<uint64_t,std::string> asked;
    std::set<uint64_t> taken,withdrawn;
    constexpr uint64_t Count=4000;
    uint64_t next=1;
    while(taken.size()+withdrawn.size()<Count) {
        for(unsigned i=0;i<4 && next<=Count;++i,++next) {
            const auto text="shader "+std::to_string(next*31);
            jobs.ask(next,uint32_t(next%2),text.c_str(),next);asked[next]=text;
        }
        if(rng()%64==0){jobs.hold(true);std::this_thread::yield();jobs.hold(false);}
        for(auto it=asked.begin();it!=asked.end();) {
            const uint64_t key=it->first;
            if(rng()%200==0 && jobs.withdraw(key)){withdrawn.insert(key);it=asked.erase(it);continue;}
            if(jobs.state(key)!=State::Done){++it;continue;}
            const auto job=jobs.take(key);
            assert(job && job->key==key && job->stage==key%2 && job->source==it->second);
            assert(job->remember==(key%7==0) && job->gxp.size()==(key%7==0?0:it->second.size()));
            for(size_t i=0;i<job->gxp.size();++i)assert(job->gxp[i]==(static_cast<unsigned char>(it->second[i])^0x5a));
            assert(taken.insert(key).second);
            it=asked.erase(it);
        }
    }
    stop=true;compiler.join();
    assert(!jobs.left().waiting && compiled==taken.size() && !taken.empty());
}
static void what_to_wait_for() {
    ShaderWait wait;
    for(unsigned i=0;i<100;++i){assert(wait.must());wait.frame(i,i);}
    ShaderWait never;never.mode=ShaderWait::Mode::Never;
    assert(never.must()); // the start-up screen
    never.frame(0,0);assert(!never.must());never.waited();never.frame(1,0);assert(!never.must());
    ShaderWait entry;entry.mode=ShaderWait::Mode::Entry;
    unsigned frames=0;
    while(entry.must()){entry.frame(0,0);++frames;assert(frames<100);}
    assert(frames==ShaderWait::SettledFrames);
    for(unsigned i=0;i<1000;++i){assert(!entry.frame(0,0));assert(!entry.must());}
    // An area change: from its first frame, however long the place takes to load without a compile, and then until as
    // many frames in a row have compiled nothing.
    assert(entry.frame(1,0));
    for(unsigned i=0;i<200;++i){assert(entry.must() && !entry.frame(1,0));}
    entry.frame(1,1);
    for(unsigned i=0;i<20;++i){assert(entry.must());entry.frame(1,1);}
    entry.waited();entry.frame(1,1);
    for(unsigned i=0;i<ShaderWait::SettledFrames;++i){assert(entry.must());entry.frame(1,1);}
    assert(!entry.must());
    // A second one before the first is there.
    entry.frame(2,1);entry.frame(2,1);assert(entry.frame(3,1));
    for(unsigned i=0;i<100;++i){assert(entry.must());entry.frame(3,1);}
    entry.frame(3,3);
    for(unsigned i=0;i<ShaderWait::SettledFrames;++i){assert(entry.must());entry.frame(3,3);}
    assert(!entry.must());
    // One that says so late: the game waits again when it does, whether it had gone on or not.
    for(uint32_t late=1,area=4;late<500;late+=7,++area) {
        entry.frame(area,area-1);
        for(uint32_t i=1;i<late;++i)entry.frame(area,area-1);
        for(unsigned i=0;i<ShaderWait::SettledFrames;++i){entry.frame(area,area);assert(entry.must());}
        entry.frame(area,area);assert(!entry.must());
    }
    entry=ShaderWait{};entry.mode=ShaderWait::Mode::Entry;
    for(unsigned i=0;i<100;++i)entry.frame(3,3);
    // One that never says it is there.
    entry.frame(4,3);frames=0;
    while(entry.must()){entry.frame(4,3);++frames;assert(frames<1000);}
    assert(frames==ShaderWait::LoadingFrames+ShaderWait::SettledFrames-1);
}
static void when_a_place_is_there() {
    LoadingWatch watch;
    for(unsigned f=0;f<10;++f)assert(!watch.step(f,true,0) && !watch.link_here()); // nothing began
    // The old Link is still there, then none, then the new one while the rest is being made.
    watch.begin(100);
    for(unsigned f=100;f<140;++f)assert(!watch.step(f,true,0) && !watch.link_here());
    for(unsigned f=140;f<180;++f)assert(!watch.step(f,false,f<150?0:9) && !watch.link_here());
    for(unsigned f=180;f<200;++f)assert(!watch.step(f,true,5) && watch.link_here());
    assert(watch.step(200,true,0) && watch.frames(200)==100);
    for(unsigned f=201;f<300;++f)assert(!watch.step(f,true,f%3)); // once
    // Everything is made in the frame Link comes; and a request that never ends.
    watch.begin(300);assert(!watch.link_here() && !watch.step(300,false,0) && watch.step(301,true,0) && watch.link_here());
    watch.begin(400);watch.step(400,false,0);
    unsigned f=401;
    while(!watch.step(f,true,1))++f;
    assert(f==401+LoadingWatch::PatienceFrames);
    // A second area change before the first place was there.
    watch.begin(2000);watch.step(2000,false,3);watch.step(2001,true,3);
    watch.begin(2002);assert(!watch.link_here() && !watch.step(2002,true,0) && !watch.step(2003,false,0));
    assert(watch.step(2004,true,0) && watch.frames(2004)==2);
}
// The renderer's half of a draw (backend.cpp push_draw_command with acquire_stage of gxm_backend.cpp) and a compiler that
// needs `Slow` frames for a shader, over places that load, open and are left again.
struct Renderer {
    static constexpr unsigned Slow=7,Lights=9;
    struct Pipeline {uint32_t programs[Lights]{};uint16_t failures[Lights]{};uint32_t retryFrame[Lights]{};};
    ShaderWait wait;
    StageJobs jobs;
    std::map<uint64_t,Pipeline> pipelines;
    std::set<uint64_t> compiled; // the shaders on hand
    std::map<uint32_t,uint64_t> tickets;
    uint32_t lastTicket=0,frame=0,waits=0,asked=0,taken=0,dropped=0;
    StageJob* running=nullptr;
    unsigned left=0;

    void begin_frame(uint32_t areas,uint32_t open) {
        ++frame;
        const bool change=wait.frame(areas,open);
        if(change)dropped+=jobs.withdraw_all();
        jobs.hold(wait.must());
        if(running && !--left){running->gxp={1};jobs.finish(running);running=nullptr;}
        if(!running && (running=jobs.begin()))left=Slow;
    }
    bool ready(uint32_t ticket) {
        const auto found=tickets.find(ticket);
        assert(found!=tickets.end());
        if(!wait.must()) {
            const auto state=jobs.state(found->second);
            if(state==State::Queued || state==State::Running)return false;
        }
        tickets.erase(found);
        return true;
    }
    // The program, or 0 with a ticket.
    uint32_t program(uint64_t key,uint32_t& ticket) {
        ticket=0;
        if(compiled.count(key))return 1;
        auto state=jobs.state(key);
        if((state==State::Queued || state==State::Running) && !wait.must()){tickets[ticket=++lastTicket]=key;return 0;}
        if(state==State::Queued){assert(jobs.withdraw(key));++dropped;state=State::None;}
        if(state==State::Running){running->gxp={1};jobs.finish(running);running=nullptr;wait.waited();state=State::Done;}
        if(state==State::Done){assert(jobs.take(key));++taken;compiled.insert(key);return 1;}
        if(wait.must()){++waits;wait.waited();compiled.insert(key);return 1;}
        jobs.ask(key,0,"shader",frame);++asked;tickets[ticket=++lastTicket]=key;
        return 0;
    }
    // The variant it is drawn with, -1: left out.
    int draw(uint64_t model,unsigned lights) {
        auto& p=pipelines[model];
        if(p.programs[lights])return int(lights);
        bool waited;
        if(twv::vgl::program_due(p.failures[lights],p.retryFrame[lights],frame,waited,[&](uint32_t t){return ready(t);})) {
            uint32_t ticket;
            p.programs[lights]=program(model*Lights+lights,ticket);
            if(ticket)twv::vgl::program_waits(p.failures[lights],p.retryFrame[lights],ticket);
        }
        return p.programs[lights]?int(lights):twv::vgl::program_stand_in(p.programs,lights);
    }
};
static void places(ShaderWait::Mode mode) {
    Renderer r;r.wait.mode=mode;
    std::mt19937 rng(7);
    LoadingWatch watch;
    uint32_t areas=0,open=0,leftOut=0,openLeftOut=0,stoodIn=0;
    unsigned frame=0;
    for(uint32_t place=1;place<=12;++place) {
        ++areas;watch.begin(frame);
        const unsigned loading=40+rng()%200,stay=300+rng()%300;
        std::map<uint64_t,unsigned> seen; // the variant each model had in the frame before
        for(unsigned f=0;f<loading+stay;++f,++frame) {
            const bool link=f<20 || f>=loading/2;
            if(watch.step(frame,link,f<loading?3:0))open=areas;
            r.begin_frame(areas,open);
            if(f<loading)continue; // the screen is black
            std::map<uint64_t,unsigned> now;
            for(unsigned m=0;m<30;++m) {
                if(m>=20 && f<loading+60+m*7)continue;          // models that come in while playing
                const uint64_t model=m%5?place*100+m:m;         // some are in every place
                const unsigned lights=(f/90+m)%4;               // and the lights that reach them change
                const int with=r.draw(model,lights);
                if(with<0){++leftOut;openLeftOut+=f<loading+ShaderWait::SettledFrames;}
                else stoodIn+=unsigned(with)!=lights;
                // What was in the picture stays in it.
                assert(with>=0 || !seen.count(model));
                if(with>=0)now[model]=unsigned(with);
            }
            seen=std::move(now);
        }
        assert(open==areas);
    }
    assert(r.asked==r.taken+r.dropped+r.jobs.left().waiting+r.jobs.left().untaken);
    // A ticket is kept only by a variant that has not been asked for again since.
    size_t kept=0;
    for(const auto& [model,p]:r.pipelines)for(unsigned v=0;v<Renderer::Lights;++v)kept+=(p.failures[v]&twv::vgl::ProgramWaitingBit)!=0;
    assert(kept==r.tickets.size());
    switch(mode) {
    case ShaderWait::Mode::Always:assert(!r.asked && !leftOut && !stoodIn);break;
    case ShaderWait::Mode::Entry:assert(r.waits && r.asked && !openLeftOut && leftOut && stoodIn);break;
    case ShaderWait::Mode::Never:assert(!r.waits && r.asked && openLeftOut && stoodIn);break;
    }
}
int main() {
    one_thread();
    two_threads();
    what_to_wait_for();
    when_a_place_is_there();
    for(const auto mode:{ShaderWait::Mode::Always,ShaderWait::Mode::Entry,ShaderWait::Mode::Never})places(mode);
    std::puts("background_compile_test: the queue on one thread and on two, when a place is there, when the game waits, "
              "and twelve places with what they leave out");
}
