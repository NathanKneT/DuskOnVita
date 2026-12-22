// The shader compiler's pool (gfx_gxm/gxm_compiler_pool.hpp): blocks never overlap and keep what is
// written in them, are 8-byte aligned, come back for the next request of their size, and a refusal
// from newlib is a null pointer, not a broken list.
#include "gfx_gxm/gxm_compiler_pool.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <set>
#include <vector>

static size_t given=0,limit=SIZE_MAX,live=0;
static std::set<void*> kept; // what newlib gave and has not got back: the pools' chunks, at the end
struct Memory {
    static void* get(size_t bytes) {
        if(given+bytes>limit)return nullptr;
        given+=bytes;++live;
        void* p=std::malloc(bytes);
        std::memset(p,0xCD,bytes);
        kept.insert(p);
        return p;
    }
    static void put(void* p) {assert(kept.erase(p));--live;std::free(p);}
    static size_t usable(void* p) {return malloc_usable_size(p);}
};
using Pool=twv::gxm::CompilerPoolOf<Memory>;

struct Held {unsigned char* p;uint32_t size,held;unsigned char fill;};
static void check(const Held& h) {for(uint32_t i=0;i<h.size;++i)assert(h.p[i]==h.fill);}

int main() {
    // A free block is used again first, for any size that rounds to its own.
    {
        Pool pool;uint32_t held=0;
        void* a=pool.allocate(20,held);assert(a && held==24);
        void* b=pool.allocate(24,held);assert(b && b!=a && held==24);
        assert(pool.release(a)==24 && pool.allocate(17,held)==a && held==24);
        assert(pool.release(a)==24 && pool.release(b)==24);
        assert(pool.allocate(24,held)==b && pool.allocate(24,held)==a); // the last one back goes first
        assert(pool.allocate(0,held) && held==8);
        void* small=pool.allocate(1024,held);assert(small && held==1024);
        const size_t before=live;
        void* large=pool.allocate(1025,held);assert(large && held>=1025 && live==before+1);
        const uint32_t was=held;
        assert(pool.release(large)==was && live==before && pool.release(small)==1024);
        assert(!pool.allocate(UINT32_MAX,held) && !held);
        // Given back twice: refused, and the list stays whole.
        assert(!pool.release(small) && pool.allocate(1024,held)==small && pool.allocate(1024,held)!=small);
    }
    std::mt19937 rng(20261222);
    uint64_t done=0,peak=0;
    for(int round=0;round<6;++round) {
        Pool pool;
        std::vector<Held> blocks;std::map<unsigned char*,uint32_t> ranges;
        uint64_t bytes=0;
        for(int step=0;step<120000;++step) {
            const bool grow=blocks.empty() || rng()%1000<(step/20000%2?400u:600u);
            if(grow) {
                // As the compiler's: mostly small, a few large.
                const uint32_t kind=rng()%100;
                const uint32_t size=kind<70?rng()%65:kind<95?rng()%513:kind<99?rng()%1100:rng()%20000;
                Held h{nullptr,size,0,static_cast<unsigned char>(rng())};
                h.p=static_cast<unsigned char*>(round%2 && kind==3?pool.alone(size,h.held):pool.allocate(size,h.held));
                assert(h.p && h.held>=size && reinterpret_cast<uintptr_t>(h.p)%8==0);
                const auto after=ranges.lower_bound(h.p);
                assert(after==ranges.end() || h.p+h.held<=after->first);
                assert(after==ranges.begin() || std::prev(after)->first+std::prev(after)->second<=h.p);
                ranges.emplace(h.p,h.held);
                std::memset(h.p,h.fill,size);
                bytes+=h.held;if(bytes>peak)peak=bytes;
                blocks.push_back(h);
            } else {
                const size_t i=rng()%4?blocks.size()-1-rng()%(blocks.size()<8?blocks.size():8):rng()%blocks.size();
                const Held h=blocks[i];
                check(h);
                assert(pool.release(h.p)==h.held);
                ranges.erase(h.p);bytes-=h.held;
                blocks[i]=blocks.back();blocks.pop_back();
            }
            ++done;
        }
        for(const auto& h:blocks){check(h);assert(pool.release(h.p)==h.held);}
        assert(pool.chunk_bytes()<peak*2+Pool::ChunkBytes);
    }
    // Newlib runs out: null, held 0, and what was given stays whole; with room again it goes on.
    {
        Pool pool;
        given=0;limit=3*Pool::ChunkBytes+4000;
        std::vector<Held> blocks;
        unsigned refused=0;
        for(int i=0;i<30000 && refused<200;++i) {
            Held h{nullptr,uint32_t(rng()%300),0,static_cast<unsigned char>(i)};
            h.p=static_cast<unsigned char*>(pool.allocate(h.size,h.held));
            if(!h.p){assert(!h.held);++refused;continue;}
            std::memset(h.p,h.fill,h.size);blocks.push_back(h);
        }
        assert(refused==200 && blocks.size()>1000);
        // Past the last chunk single blocks still came, all counted (no large block was asked for here).
        assert(given>3*Pool::ChunkBytes && pool.chunk_bytes()==given);
        uint32_t none=1;assert(!pool.alone(5000,none) && !none);
        none=1;assert(!pool.allocate(1024,none) && !none);
        for(const auto& h:blocks)check(h);
        const Held last=blocks.back();
        assert(pool.release(last.p)==last.held);
        uint32_t held=0;assert(pool.allocate(last.size,held)==last.p && held==last.held);
        limit=SIZE_MAX;
        assert(pool.allocate(1024,held) && held==1024);
    }
    for(void* p:kept)std::free(p); // a pool lives as long as the game
    std::printf("compiler_pool_test ok: %llu requests, %llu KiB at most in use\n",
                static_cast<unsigned long long>(done),static_cast<unsigned long long>(peak/1024));
}
