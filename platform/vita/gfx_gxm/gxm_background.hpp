#pragma once
// SDK-free: shader stages compiled while the game plays on (--vita-shader-wait=entry|never; the thread is
// in gxm_backend.cpp). The renderer asks for a stage, leaves out what needs it and comes back for it; one
// thread compiles them, in the order asked. Host test: tests/background_compile_test.cpp.
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace twv::gxm {
struct StageJob {
    uint64_t key=0;
    uint32_t stage=0;
    std::string source;
    uint64_t asked=0;               // when, in microseconds
    std::vector<unsigned char> gxp; // once done; empty: the compile failed,
    bool remember=false;            // and is not to be run again (compile_gxp)
};
class StageJobs {
public:
    enum class State:uint8_t {None,Queued,Running,Done};
    // --- the renderer ---
    State state(uint64_t key) {
        std::lock_guard<std::mutex> lock(mutex);
        const auto found=jobs.find(key);
        return found==jobs.end()?State::None:found->second.state;
    }
    void ask(uint64_t key,uint32_t stage,const char* source,uint64_t now) {
        auto job=std::make_unique<StageJob>();
        job->key=key;job->stage=stage;job->source=source;job->asked=now;
        std::lock_guard<std::mutex> lock(mutex);
        if(jobs.emplace(key,Entry{State::Queued,std::move(job)}).second)queue.push_back(key);
    }
    // A job that is done; null for any other.
    std::unique_ptr<StageJob> take(uint64_t key) {
        std::lock_guard<std::mutex> lock(mutex);
        const auto found=jobs.find(key);
        if(found==jobs.end() || found->second.state!=State::Done)return nullptr;
        auto job=std::move(found->second.job);
        jobs.erase(found);
        return job;
    }
    // Forgets a job nobody has begun; false when it is running or done.
    bool withdraw(uint64_t key) {
        std::lock_guard<std::mutex> lock(mutex);
        const auto found=jobs.find(key);
        if(found==jobs.end() || found->second.state!=State::Queued)return false;
        jobs.erase(found); // its place in the queue stays: begin() passes over it, unless it is asked for again
        return true;
    }
    // An area change: forgets every job nobody has begun (how many), so that the new place does not stand behind the
    // one left. What is still wanted is asked for again.
    uint32_t withdraw_all() {
        std::lock_guard<std::mutex> lock(mutex);
        uint32_t n=0;
        for(auto it=jobs.begin();it!=jobs.end();)
            if(it->second.state==State::Queued){it=jobs.erase(it);++n;}
            else ++it;
        queue.clear();
        return n;
    }
    // Held: no job begins. The one that runs goes on.
    void hold(bool on) {std::lock_guard<std::mutex> lock(mutex);held=on;}
    // waiting: jobs that are not done. untaken: done, and what needed them was not drawn since.
    struct Left {uint32_t waiting=0,untaken=0;};
    Left left() {
        std::lock_guard<std::mutex> lock(mutex);
        Left n;
        for(const auto& [key,entry]:jobs)++(entry.state==State::Done?n.untaken:n.waiting);
        return n;
    }
    // --- the compiler's thread ---
    // The oldest job asked for, now running; null when there is none, or while held.
    StageJob* begin() {
        std::lock_guard<std::mutex> lock(mutex);
        while(!held && !queue.empty()) {
            const auto found=jobs.find(queue.front());
            queue.pop_front();
            if(found==jobs.end() || found->second.state!=State::Queued)continue;
            found->second.state=State::Running;
            return found->second.job.get(); // the map never moves or drops a running job
        }
        return nullptr;
    }
    void finish(StageJob* job) {
        std::lock_guard<std::mutex> lock(mutex);
        jobs.find(job->key)->second.state=State::Done;
    }
private:
    struct Entry {State state;std::unique_ptr<StageJob> job;};
    std::mutex mutex;
    std::unordered_map<uint64_t,Entry> jobs;
    std::deque<uint64_t> queue;
    bool held=false;
};

// Whether the game waits for a shader it meets for the first time.
//   Always  as every version so far.
//   Entry   at the start, and from an area change until the place is there and SettledFrames frames in a row
//           needed no new one: a place is not shown half empty when it opens. After that the game plays on.
//   Never   what needs the shader is left out until it is there.
class ShaderWait {
public:
    enum class Mode:uint8_t {Always,Entry,Never};
    static constexpr uint32_t SettledFrames=30;
    // The frames drawn while a place loads need no new shader. One that has not said it is there after so many (it
    // may have no Link) is taken to be; if it says so later, the game waits again.
    static constexpr uint32_t LoadingFrames=300;
    Mode mode=Mode::Always;
    // A frame begins; areas: how many area changes the game has made so far, open: the last one whose place is there
    // (runtime/loading_watch.hpp). True at a new one.
    bool frame(uint32_t areas,uint32_t open) {
        started=true;
        const bool change=areas!=seen,opens=open!=opened;
        if(open==areas)loading=0;
        else if(change)loading=LoadingFrames;
        else if(loading)--loading;
        if(change || opens || loading || compiled)left=SettledFrames; // opens: also when that took longer
        else if(left)--left;
        seen=areas;opened=open;compiled=false;
        return change;
    }
    // The game has just waited for a compile.
    void waited() {compiled=true;}
    bool must() const {return mode==Mode::Always || !started || (mode==Mode::Entry && left);}
private:
    uint32_t left=SettledFrames,loading=0,seen=0,opened=0;
    bool started=false,compiled=false; // started: before the first frame the start-up screen shows the progress
};
}
