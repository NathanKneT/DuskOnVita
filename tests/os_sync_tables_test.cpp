// Dusklight's OS side tables (src/dusk/OSMutex.cpp, src/dusk/stubs.cpp) with patch
// dusklight/0079: OSForgetSyncObjects erases the entries whose guest object lies in [begin, end)
// and nothing else, OSCountSyncObjects counts the live ones, an erased object gets a new entry on
// its next use, and erasing ranges on one thread never touches an entry another thread is using
// (run under AddressSanitizer). With patch 0080 (src/dusk/OSThread.cpp): OSCountThreadObjects
// counts the thread tables, and OSJoinThread erases a joined thread's join queue, never a detached
// thread's. The functions are the patched files' own, extracted by tools/host_tests.sh into
// os_sync_tables.inc and os_thread_tables.inc; the guest types are stand-ins of the game's sizes.
#include <atomic>
#include <cassert>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>

#define TARGET_VITA 1
struct OSMutex {uint32_t words[6];};         // 0x18 bytes
struct OSCond {uint32_t words[2];};          // 0x08
struct OSMessageQueue {uint32_t words[8];};  // 0x20
#include "os_sync_tables.inc"

// What OSJoinThread and PCThreadData use.
namespace dusk {bool IsShuttingDown=false;}
typedef int32_t s32;
typedef int BOOL;
struct OSThread;
struct OSThreadQueue {OSThread* head;OSThread* tail;};
struct OSThread {uint16_t state,attr;void* val;uint32_t words[8];OSThreadQueue queueJoin;};
constexpr uint16_t OS_THREAD_ATTR_DETACH=1,OS_THREAD_STATE_MORIBUND=8;
static std::atomic<s32> sActiveThreadCount{0};
#include "os_thread_tables.inc"

namespace {
struct Counts {unsigned mutexes=0,conds=0,queues=0;};
Counts counts() {Counts c;OSCountSyncObjects(&c.mutexes,&c.conds,&c.queues);return c;}

// JKRDvdFile's sync members, in its order: two mutexes, then two queues with their messages.
struct DvdFile {
    uint32_t head[7];
    OSMutex mutex1,mutex2;
    uint32_t middle[26];
    OSMessageQueue queue1;void* message1;OSMessageQueue queue2;void* message2;
};

void ranges() {
    const Counts base=counts();
    OSMutex mutexes[8],keep;OSCond conds[4];OSMessageQueue queues[4];
    for(auto& m:mutexes)GetMutexData(&m);
    for(auto& c:conds)GetCondData(&c);
    for(auto& q:queues)GetMsgQueueData(&q);
    PCMutexData* kept=&GetMutexData(&keep);
    PCMutexData* first=&GetMutexData(&mutexes[1]);
    Counts c=counts();
    assert(c.mutexes==base.mutexes+9 && c.conds==base.conds+4 && c.queues==base.queues+4);
    // [mutexes+2, mutexes+5): the object at begin goes, the one at end stays.
    OSForgetSyncObjects(&mutexes[2],&mutexes[5]);
    c=counts();
    assert(c.mutexes==base.mutexes+6 && c.conds==base.conds+4 && c.queues==base.queues+4);
    // The others are where they were (the maps hold unique_ptrs); a reference taken before is good.
    assert(&GetMutexData(&mutexes[1])==first && &GetMutexData(&keep)==kept);
    first->nativeMutex.lock();first->nativeMutex.unlock();
    assert(counts().mutexes==base.mutexes+6); // looking up kept ones made nothing
    // Empty and inverted ranges erase nothing.
    OSForgetSyncObjects(&mutexes[0],&mutexes[0]);
    OSForgetSyncObjects(&mutexes[8],&mutexes[0]);
    OSForgetSyncObjects(nullptr,nullptr);
    assert(counts().mutexes==base.mutexes+6);
    // One byte is enough for the object that starts there.
    OSForgetSyncObjects(&mutexes[6],reinterpret_cast<const char*>(&mutexes[6])+1);
    assert(counts().mutexes==base.mutexes+5);
    // An object used again at an erased address gets a new entry, as on first use, and works.
    PCMutexData& again=GetMutexData(&mutexes[3]);
    assert(counts().mutexes==base.mutexes+6);
    again.nativeMutex.lock();again.nativeMutex.lock();again.nativeMutex.unlock();again.nativeMutex.unlock();
    // Conds and queues by range too; mutexes outside it stay.
    OSForgetSyncObjects(&conds[1],&conds[3]);
    OSForgetSyncObjects(&queues[0],&queues[4]);
    c=counts();
    assert(c.mutexes==base.mutexes+6 && c.conds==base.conds+2 && c.queues==base.queues);
    // A whole object ([this, this + 1), as ~JKRDvdFile): its four entries, nothing beside it.
    DvdFile file,next;
    GetMutexData(&file.mutex1);GetMutexData(&file.mutex2);
    GetMsgQueueData(&file.queue1);GetMsgQueueData(&file.queue2);
    GetMutexData(&next.mutex1);GetMsgQueueData(&next.queue1);
    OSForgetSyncObjects(&file,&file+1);
    c=counts();
    assert(c.mutexes==base.mutexes+7 && c.queues==base.queues+1);
    // A heap's memory: everything in it, its own mutex (before the range) kept until asked.
    struct Heap {OSMutex mutex;unsigned char memory[512];} heap;
    GetMutexData(&heap.mutex);
    auto* inside=reinterpret_cast<OSMutex*>(heap.memory+64);
    auto* queue=reinterpret_cast<OSMessageQueue*>(heap.memory+256);
    GetMutexData(inside);GetMsgQueueData(queue);
    OSForgetSyncObjects(heap.memory,heap.memory+sizeof heap.memory);
    c=counts();
    assert(c.mutexes==base.mutexes+8 && c.queues==base.queues+1);
    OSForgetSyncObjects(&heap.mutex,&heap.mutex+1);
    assert(counts().mutexes==base.mutexes+7);
    // Leave the tables as found.
    OSForgetSyncObjects(&mutexes[0],&mutexes[8]);
    OSForgetSyncObjects(&keep,&keep+1);
    OSForgetSyncObjects(&conds[0],&conds[4]);
    OSForgetSyncObjects(&next,&next+1);
    c=counts();
    assert(c.mutexes==base.mutexes && c.conds==base.conds && c.queues==base.queues);
}

// One thread uses a mutex, a cond and a queue's lock and conds outside the ranges another thread
// fills and erases again and again: the user's entries are never touched (AddressSanitizer would
// report a use after free) and the tables end where they began.
void threads() {
    const Counts base=counts();
    static OSMutex used;static OSCond usedCond;static OSMessageQueue usedQueue;
    static OSMutex scratch[64];static OSMessageQueue scratchQueues[16];static OSCond scratchConds[8];
    std::atomic<bool> done{false};
    std::thread user([&] {
        unsigned rounds=0;
        while(!done.load(std::memory_order_acquire) || rounds<2000) {
            PCMutexData& m=GetMutexData(&used);
            m.nativeMutex.lock();
            GetCondData(&usedCond).cv.notify_all();
            m.nativeMutex.unlock();
            PCMessageQueueData& q=GetMsgQueueData(&usedQueue);
            {std::lock_guard<std::mutex> lock(q.mtx);q.cvReceive.notify_one();q.cvSend.notify_one();}
            ++rounds;
        }
    });
    for(int round=0;round<500;++round) {
        for(auto& m:scratch)GetMutexData(&m).nativeMutex.lock();
        for(auto& m:scratch)GetMutexData(&m).nativeMutex.unlock();
        for(auto& q:scratchQueues)GetMsgQueueData(&q);
        for(auto& cond:scratchConds)GetCondData(&cond);
        OSForgetSyncObjects(scratch,scratch+64);
        OSForgetSyncObjects(scratchQueues,scratchQueues+16);
        OSForgetSyncObjects(scratchConds,scratchConds+8);
    }
    done.store(true,std::memory_order_release);
    user.join();
    Counts c=counts();
    assert(c.mutexes==base.mutexes+1 && c.conds==base.conds+1 && c.queues==base.queues+1);
    OSForgetSyncObjects(&used,&used+1);OSForgetSyncObjects(&usedCond,&usedCond+1);
    OSForgetSyncObjects(&usedQueue,&usedQueue+1);
    c=counts();
    assert(c.mutexes==base.mutexes && c.conds==base.conds && c.queues==base.queues);
}

// The thread tables: counted; a joined thread's two entries go (its data, as upstream, and its join
// queue's condition variable, made when OSExitThread woke it); a detached thread's join queue stays
// (no native join, so its wake-up may still be running); other queues stay.
void thread_tables() {
    unsigned queues0=0,threads0=0,queues=0,threads=0;
    OSCountThreadObjects(&queues0,&threads0);
    OSThread joined{},detached{};
    OSThreadQueue other{};
    GetQueueCV(&other); // a task thread's queue: kept
    {
        std::lock_guard<std::mutex> lock(GetThreadDataMutex());
        GetThreadDataMap()[&joined]=std::make_unique<PCThreadData>();
        GetThreadDataMap()[&detached]=std::make_unique<PCThreadData>();
    }
    GetThreadData(&joined)->nativeThread=std::thread([&joined] {
        GetQueueCV(&joined.queueJoin).notify_all(); // OSExitThread's wake-up
        joined.state=OS_THREAD_STATE_MORIBUND;
    });
    detached.attr=OS_THREAD_ATTR_DETACH;detached.state=OS_THREAD_STATE_MORIBUND;
    GetQueueCV(&detached.queueJoin);
    sActiveThreadCount+=2;
    // Before the join, the joined thread's queue may or may not exist yet; after it, it is gone.
    assert(OSJoinThread(&joined,nullptr)==1 && joined.state==0);
    OSCountThreadObjects(&queues,&threads);
    assert(queues==queues0+2 && threads==threads0+1); // other and detached's queue; detached's data
    assert(OSJoinThread(&detached,nullptr)==1);
    OSCountThreadObjects(&queues,&threads);
    assert(queues==queues0+2 && threads==threads0 && sActiveThreadCount==0);
    {
        std::lock_guard<std::mutex> lock(GetQueueCvMutex());
        assert(GetQueueCvMap().count(&other) && GetQueueCvMap().count(&detached.queueJoin));
        assert(!GetQueueCvMap().count(&joined.queueJoin));
        GetQueueCvMap().erase(&other);GetQueueCvMap().erase(&detached.queueJoin);
    }
    OSCountThreadObjects(&queues,&threads);
    assert(queues==queues0 && threads==threads0);
}

// OSResetSystem's clears still empty their maps (the mutex map has none).
void clears() {
    OSCond cond;OSMessageQueue queue;
    GetCondData(&cond);GetMsgQueueData(&queue);
    ClearCondMap();ClearMsgQueueMap();
    const Counts c=counts();
    assert(c.conds==0 && c.queues==0);
}
}

int main() {
    ranges();
    threads();
    thread_tables();
    clears();
    std::puts("os_sync_tables_test: OSForgetSyncObjects erases [begin, end) and nothing else (objects, heaps, "
              "JKRDvdFile), counts, new entries after an erase, erases beside a thread in use, thread tables "
              "counted and a joined thread's join queue erased (not a detached one's), clears passed");
    return 0;
}
