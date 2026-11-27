// Dusklight's OS side tables (src/dusk/OSMutex.cpp, src/dusk/stubs.cpp) with patch
// dusklight/0079: OSForgetSyncObjects erases the entries whose guest object lies in [begin, end)
// and nothing else, OSCountSyncObjects counts the live ones, an erased object gets a new entry on
// its next use (with an erased entry's object from the pool, up to 256 kept per table), the test
// switch's count and off modes, and erasing ranges on one thread never touches an entry another
// thread is using (run under AddressSanitizer). With patch 0080 (src/dusk/OSThread.cpp): OSCountThreadObjects
// counts the thread tables, and OSJoinThread erases a joined thread's join queue, never a detached
// thread's. The functions are the patched files' own, extracted by tools/host_tests.sh into
// os_sync_tables.inc and os_thread_tables.inc; the guest types are stand-ins of the game's sizes.
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>

#define TARGET_VITA 1
struct OSMutex {uint32_t words[6];};         // 0x18 bytes
struct OSCond {uint32_t words[2];};          // 0x08
struct OSMessageQueue {uint32_t words[8];};  // 0x20
#include "dusk/os_side_table.hpp"            // the patched tree's, beside OSMutex.cpp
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

// The range lookup at the console's sizes: 650 mutexes and 57 queues at addresses spread over a
// 64 MiB arena (keys only, never dereferenced). 200 random ranges erase exactly what a reference set
// says; the counters count calls, calls skipped without a lock, and entries erased. Then the cost
// per call with nothing to erase (k=0): a range between two keys (bounds met: locks and binary
// searches), one beyond every key (skipped), and the first version's walk of every node.
uint32_t lcg = 12345;
uintptr_t next_key(uintptr_t arena) {
    lcg = lcg * 1664525u + 1013904223u;
    return arena + (lcg % (64u << 20)) / 16 * 16;
}
void fill(std::set<uintptr_t>& mutexes, std::set<uintptr_t>& queues, uintptr_t arena) {
    while (mutexes.size() < 650) {const uintptr_t k = next_key(arena);mutexes.insert(k);GetMutexData(reinterpret_cast<OSMutex*>(k));}
    while (queues.size() < 57) {
        const uintptr_t k = next_key(arena) + 8; // never a mutex's address
        queues.insert(k);GetMsgQueueData(reinterpret_cast<OSMessageQueue*>(k));
    }
}
unsigned old_walk(uintptr_t lo, uintptr_t hi) { // patch 0079's first version, for the comparison
    unsigned erased = 0;
    auto walk = [&](auto& map, std::mutex& mtx) {
        std::lock_guard<std::mutex> lock(mtx);
        for (auto it = map.begin(); it != map.end();) {
            const uintptr_t key = reinterpret_cast<uintptr_t>(it->first);
            if (key >= lo && key < hi) {it = map.erase(it);++erased;} else ++it;
        }
    };
    walk(GetMutexMap(), GetMutexMapMutex());walk(GetCondMap(), GetCondMapMutex());
    walk(GetMsgQueueMap(), GetMsgQueueMapMutex());
    return erased;
}
template <typename F> double ns_per_call(int calls, F&& f) {
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < calls; ++i) f();
    return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / calls;
}
size_t erase_range(std::set<uintptr_t>& keys, uintptr_t lo, uintptr_t hi) {
    const auto first = keys.lower_bound(lo), last = keys.lower_bound(hi);
    const size_t n = size_t(std::distance(first, last));
    keys.erase(first, last);
    return n;
}
// OSTakeSyncForgetStats's values, in its order.
struct Forget {unsigned mode, calls, skipped, erased, hits, misses, destroyed, us, destroyUs;};
Forget take() {
    unsigned v[9] = {};
    OSTakeSyncForgetStats(v, 9);
    return {v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8]};
}

// The pools: an erased entry's object goes to its table's pool and comes back for the next new
// entry (a hit), the pool keeps 256 and destroys the rest (counted), and each kind has its own.
// The modes: count finds and counts without erasing, off does nothing but count the call, and an
// unknown mode is refused.
void pools() {
    GetMutexPool().free.clear();GetCondPool().free.clear();GetMsgQueuePool().free.clear();
    take();
    const Counts base = counts();
    static OSMutex first[10], second[10], many[300];
    std::set<PCMutexData*> objects;
    for (auto& m : first) objects.insert(&GetMutexData(&m));
    Forget f = take();
    assert(f.misses == 10 && f.hits == 0);
    OSForgetSyncObjects(first, first + 10);
    f = take();
    assert(f.erased == 10 && f.destroyed == 0 && GetMutexPool().free.size() == 10 && counts().mutexes == base.mutexes);
    for (auto& m : second) {
        PCMutexData& data = GetMutexData(&m);
        assert(objects.count(&data)); // one of the erased ones, as good as new
        data.nativeMutex.lock();data.nativeMutex.lock();data.nativeMutex.unlock();data.nativeMutex.unlock();
    }
    f = take();
    assert(f.hits == 10 && f.misses == 0 && GetMutexPool().free.empty());
    // Past 256 the rest is destroyed, after the lock.
    for (auto& m : many) GetMutexData(&m);
    OSForgetSyncObjects(many, many + 300);
    f = take();
    assert(f.misses == 300 && f.erased == 300 && f.destroyed == 300 - 256 && GetMutexPool().free.size() == 256);
    // Conds and queues: their own pools.
    static OSCond cond, cond2;static OSMessageQueue queue, queue2;
    PCCondData* condData = &GetCondData(&cond);
    PCMessageQueueData* queueData = &GetMsgQueueData(&queue);
    OSForgetSyncObjects(&cond, &cond + 1);OSForgetSyncObjects(&queue, &queue + 1);
    assert(GetCondPool().free.size() == 1 && GetMsgQueuePool().free.size() == 1 && GetMutexPool().free.size() == 256);
    assert(&GetCondData(&cond2) == condData && &GetMsgQueueData(&queue2) == queueData);
    // count: found and counted, nothing erased or pooled; off: the call counted, nothing else.
    take();
    assert(OSSetSyncForgetMode(1) == 1);
    OSForgetSyncObjects(second, second + 10);
    f = take();
    assert(f.mode == 1 && f.calls == 1 && f.erased == 10 && f.destroyed == 0 && counts().mutexes == base.mutexes + 10);
    assert(GetMutexPool().free.size() == 256);
    assert(OSSetSyncForgetMode(2) == 1);
    OSForgetSyncObjects(second, second + 10);
    f = take();
    assert(f.mode == 2 && f.calls == 1 && f.erased == 0 && f.skipped == 0 && counts().mutexes == base.mutexes + 10);
    assert(OSSetSyncForgetMode(3) == 0 && OSSetSyncForgetMode(-1) == 0 && take().mode == 2);
    assert(OSSetSyncForgetMode(0) == 1);
    OSForgetSyncObjects(second, second + 10);
    OSForgetSyncObjects(&cond2, &cond2 + 1);OSForgetSyncObjects(&queue2, &queue2 + 1);
    f = take();
    assert(f.mode == 0 && f.erased == 12 && f.destroyed == 10); // the mutex pool was full
    const Counts c = counts();
    assert(c.mutexes == base.mutexes && c.conds == base.conds && c.queues == base.queues);
}

// The index and a map disagreeing (a key without its entry, which the tables never make: a key is
// added only after its entry): the key is skipped, never dereferenced, and leaves the index; the
// real entry beside it is erased as usual.
void disagreement() {
    take();
    const Counts base = counts();
    static OSMutex pair[2];
    GetMutexData(&pair[1]);
    {
        std::lock_guard<std::mutex> lock(GetMutexMapMutex());
        GetMutexIndex().add(reinterpret_cast<uintptr_t>(&pair[0])); // no entry for it
    }
    OSForgetSyncObjects(pair, pair + 2);
    const Forget f = take();
    assert(f.erased == 1 && counts().mutexes == base.mutexes);
    std::lock_guard<std::mutex> lock(GetMutexMapMutex());
    assert(GetMutexIndex().count(reinterpret_cast<uintptr_t>(pair), reinterpret_cast<uintptr_t>(pair + 2)) == 0);
}

void index_and_cost() {
    take(); // from zero
    const Counts base = counts();
    const uintptr_t arena = uintptr_t(0x81000000u);
    std::set<uintptr_t> mutexes, queues;
    fill(mutexes, queues, arena);
    assert(counts().mutexes == base.mutexes + 650 && counts().queues == base.queues + 57);
    size_t expected = 0;
    for (int i = 0; i < 200; ++i) {
        const uintptr_t a = next_key(arena), b = a + (lcg % (256u << 10)); // up to 256 KiB, an actor heap
        expected += erase_range(mutexes, a, b) + erase_range(queues, a, b);
        OSForgetSyncObjects(reinterpret_cast<const void*>(a), reinterpret_cast<const void*>(b));
        const Counts c = counts();
        assert(c.mutexes == base.mutexes + mutexes.size() && c.queues == base.queues + queues.size());
    }
    // Below and above every key: no lock taken.
    OSForgetSyncObjects(reinterpret_cast<const void*>(arena - 4096), reinterpret_cast<const void*>(arena));
    OSForgetSyncObjects(reinterpret_cast<const void*>(arena + (65u << 20)), reinterpret_cast<const void*>(arena + (66u << 20)));
    Forget f = take();
    assert(f.calls == 202 && f.skipped >= 2 && f.erased == expected && expected > 0 && f.mode == 0);
    assert(f.hits + f.misses == 650 + 57); // fill's new entries
    f = take();
    assert(f.calls == 0 && f.skipped == 0 && f.erased == 0 && f.us == 0 && f.hits == 0 && f.destroyed == 0); // reset
    // The cost, back at 650 and 57.
    fill(mutexes, queues, arena);
    uintptr_t gapLo = 0, gapHi = 0; // a gap between two mutex keys with no queue in it
    for (auto it = mutexes.begin(); std::next(it) != mutexes.end(); ++it) {
        const uintptr_t lo = *it + 16, hi = *std::next(it);
        if (hi - lo >= 64 && queues.lower_bound(lo) == queues.lower_bound(hi)) {gapLo = lo;gapHi = hi;break;}
    }
    assert(gapHi);
    const void* lo = reinterpret_cast<const void*>(gapLo);
    const void* hi = reinterpret_cast<const void*>(gapHi);
    const void* above = reinterpret_cast<const void*>(arena + (65u << 20));
    const void* aboveEnd = reinterpret_cast<const void*>(arena + (66u << 20));
    const double indexed = ns_per_call(200000, [&] {OSForgetSyncObjects(lo, hi);});
    const double rejected = ns_per_call(200000, [&] {OSForgetSyncObjects(above, aboveEnd);});
    const double walked = ns_per_call(2000, [&] {(void)old_walk(gapLo, gapHi);});
    assert(counts().mutexes == base.mutexes + 650 && counts().queues == base.queues + 57); // k=0 indeed
    std::printf("os_sync_tables_test: forget cost on this host, %zu mutexes + %zu queues, k=0: %.0f ns indexed, "
                "%.0f ns skipped by the bounds, %.0f ns the first version's walk\n",
                mutexes.size(), queues.size(), indexed, rejected, walked);
    OSForgetSyncObjects(reinterpret_cast<const void*>(arena), reinterpret_cast<const void*>(arena + (65u << 20)));
    take();
    const Counts c = counts();
    assert(c.mutexes == base.mutexes && c.queues == base.queues);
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
    pools();
    disagreement();
    index_and_cost();
    clears();
    std::puts("os_sync_tables_test: OSForgetSyncObjects erases [begin, end) and nothing else (objects, heaps, "
              "JKRDvdFile, 200 random ranges at the console's sizes), counts, forget counters, pooled objects "
              "reused and the rest destroyed past 256, count and off modes, an index key without its entry "
              "skipped, new entries after an erase, erases "
              "beside a thread in use, thread tables counted and a joined thread's join queue erased (not a "
              "detached one's), clears passed");
    return 0;
}
