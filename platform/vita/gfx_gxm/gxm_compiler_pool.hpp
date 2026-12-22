#pragma once
// SDK-free: a pool for the shader compiler's blocks (gxm_backend.cpp compiler_malloc, compiler_free,
// with --vita-shader-compiler-heap=pool). Host test: tests/compiler_pool_test.cpp.
//
// One compile asks for 10,000 to 216,000 blocks (console, 27-28 Nov: 84,000 for a vertex shader and
// 33,000 for a fragment shader, in the middle) and gives nearly all of them back, each time through
// newlib's lock and its lists. Here a block given back goes first on the list of its size, and the next
// request of that size takes it from there: a few instructions and no lock (one compile at a time,
// compileMutex, and all its requests from one thread: gxm_compiler_other_threads checks that), on
// memory that is still in the cache. The lists get their memory from newlib in
// chunks and keep it: the next compile asks for the same sizes again. Blocks are 8-byte aligned, as
// newlib's are; large ones come from newlib one by one.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <malloc.h>

namespace twv::gxm {
struct NewlibMemory {
    static void* get(size_t bytes) {return std::malloc(bytes);}
    static void put(void* p) {std::free(p);}
    static size_t usable(void* p) {return malloc_usable_size(p);}
};
template<class Memory>
class CompilerPoolOf {
public:
    static constexpr uint32_t Step=8,SmallBytes=1024,ChunkBytes=64u<<10,HeaderBytes=8;
    // Sets `held` to what the block holds; null (and held 0) when newlib has no room.
    void* allocate(uint32_t size,uint32_t& held) {
        if(size>SmallBytes)return alone(size,held);
        const uint32_t of=size?(size+Step-1)/Step:1;
        Block* block=lists[of];
        if(block)lists[of]=block->next;
        else if(!(block=carve(of*Step))){held=0;return nullptr;}
        block->bytes=held=of*Step;block->mark=Used;
        return payload(block);
    }
    // A block straight from newlib (every block of the comparison's other side).
    void* alone(uint32_t size,uint32_t& held) {
        held=0;
        if(size>UINT32_MAX/2)return nullptr;
        auto* block=static_cast<Block*>(Memory::get(size+HeaderBytes));
        if(!block)return nullptr;
        block->bytes=0;block->mark=Used;
        held=uint32_t(Memory::usable(block))-HeaderBytes;
        return payload(block);
    }
    // What the block held; 0 for one this pool did not give, or gave back already: left alone.
    uint32_t release(void* p) {
        auto* block=reinterpret_cast<Block*>(static_cast<unsigned char*>(p)-HeaderBytes);
        if(block->mark!=Used)return 0;
        block->mark=Free;
        const uint32_t bytes=block->bytes;
        if(!bytes) {
            const uint32_t held=uint32_t(Memory::usable(block))-HeaderBytes;
            Memory::put(block);
            return held;
        }
        block->next=lists[bytes/Step];lists[bytes/Step]=block;
        return bytes;
    }
    uint64_t chunk_bytes() const {return chunkBytes;}
private:
    // `next` lies in the block's own bytes: only a free block has it.
    struct Block {uint32_t bytes,mark;Block* next;};
    static_assert(offsetof(Block,next)==HeaderBytes);
    static constexpr uint32_t Used=0x5457564Du,Free=0x46524545u;
    static void* payload(Block* block) {return reinterpret_cast<unsigned char*>(block)+HeaderBytes;}
    Block* carve(uint32_t bytes) {
        const uint32_t whole=bytes+HeaderBytes;
        if(uint32_t(end-at)<whole) {
            // What is left of the chunk goes on the list it fits.
            if(const uint32_t rest=uint32_t(end-at);rest>=HeaderBytes+Step) {
                auto* block=reinterpret_cast<Block*>(at);
                block->bytes=rest-HeaderBytes;block->mark=Free;
                block->next=lists[block->bytes/Step];lists[block->bytes/Step]=block;
            }
            at=end=nullptr;
            if(auto* chunk=static_cast<unsigned char*>(Memory::get(ChunkBytes))) {
                at=chunk;end=chunk+ChunkBytes;chunkBytes+=ChunkBytes;
            } else { // no room for a chunk: perhaps for this block
                auto* block=static_cast<Block*>(Memory::get(whole));
                if(block)chunkBytes+=whole;
                return block;
            }
        }
        auto* block=reinterpret_cast<Block*>(at);
        at+=whole;
        return block;
    }
    Block* lists[SmallBytes/Step+1]{};
    unsigned char *at=nullptr,*end=nullptr;
    uint64_t chunkBytes=0;
};
using CompilerPool=CompilerPoolOf<NewlibMemory>;
}
