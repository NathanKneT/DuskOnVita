#pragma once
// SDK-free: one file with the compiled stages of this console (--vita-shader-cache=pack). Every stage also has
// its own file in gxp_cache/, which takes 7 to 9 ms to open at its first use in a session (console, 15 Dec: up
// to half a second at the arrival in a place); this one is read once, at the start. The single files stay the
// reference: a stage missing here is taken from its own file and added, and a pack that does not hold together is
// used up to the first record that is wrong, then written anew.
// File: PackMagic, then for each stage the header of its own file (gxm_shader_cache.hpp), its last word being the
// record's checksum, and the GXP. Host test: tests/gxm_stage_pack_test.cpp.
#include "gxm_shader_cache.hpp"
#include <cstddef>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace twv::gxm {
constexpr char PackMagic[8]={'T','W','V','G','X','P','K','1'};
class StagePack {
public:
    static constexpr size_t MostBytes=8u<<20;     // a larger file is begun again
    static constexpr uint32_t MostGxp=1u<<20;
    // At the start, once. False: no file, or nothing of it can be used.
    bool load(const char* path) {
        file.clear();at.clear();fresh.clear();onCard=0;freshRecords=0;
        const int fd=::open(path,O_RDONLY);
        if(fd<0)return false;
        const off_t size=::lseek(fd,0,SEEK_END);
        if(size>=off_t(sizeof PackMagic) && size<=off_t(MostBytes) && ::lseek(fd,0,SEEK_SET)==0) {
            file.resize(size_t(size));
            size_t have=0;
            for(ssize_t n;have<file.size() && (n=::read(fd,file.data()+have,file.size()-have))>0;)have+=size_t(n);
            file.resize(have);
        }
        ::close(fd);
        if(file.size()<sizeof PackMagic || std::memcmp(file.data(),PackMagic,sizeof PackMagic)){file.clear();return false;}
        size_t good=sizeof PackMagic;
        while(const size_t bytes=record(good)) {
            CacheHeader h;std::memcpy(&h,file.data()+good,sizeof h);
            at[h.key]=uint32_t(good);good+=bytes;
        }
        if(good==file.size())onCard=good;
        else file.resize(good);
        return !at.empty();
    }
    size_t records() const {return at.size();}
    size_t bytes() const {return file.size();}
    // The GXP of a stage, null when the pack has none for this source.
    const unsigned char* find(uint32_t stage,uint64_t key,uint64_t sourceHash,uint32_t& gxpBytes) const {
        const auto found=at.find(key);
        if(found==at.end())return nullptr;
        CacheHeader h;std::memcpy(&h,file.data()+found->second,sizeof h);
        if(h.stage!=stage || h.sourceHash!=sourceHash)return nullptr;
        gxpBytes=h.gxpBytes;
        return file.data()+found->second+sizeof h;
    }
    // A stage the pack did not have: kept for the next save.
    void add(uint32_t stage,uint64_t key,uint64_t sourceHash,const std::vector<unsigned char>& gxp) {
        if(gxp.empty() || gxp.size()>MostGxp)return;
        auto h=make_header(stage,key,sourceHash,uint32_t(gxp.size()));
        h.reserved=checksum(h,gxp.data());
        const auto* head=reinterpret_cast<const unsigned char*>(&h);
        fresh.insert(fresh.end(),head,head+sizeof h);
        fresh.insert(fresh.end(),gxp.begin(),gxp.end());
        ++freshRecords;
    }
    uint32_t unsaved() const {return freshRecords;}
    // The next save writes what the start read as well: the file is not there, or was cut.
    bool whole() const {return !onCard && !file.empty();}
    // Adds them at the end of the file; writes the whole of it when it is not there, or not as this session left it.
    // False: it could not be written (a full card). The records before the cut one stay good. A stage lost here
    // still has its own file.
    bool save(const char* path) {
        int fd=onCard?::open(path,O_WRONLY):-1;
        if(fd>=0 && ::lseek(fd,0,SEEK_END)!=off_t(onCard)){::close(fd);fd=-1;onCard=0;}
        if(fd<0) {
            onCard=0;
            fd=::open(path,O_WRONLY|O_CREAT|O_TRUNC,0666);
            if(fd<0)return false;
        }
        bool written=true;
        if(!onCard) {
            written=file.empty()?put(fd,PackMagic,sizeof PackMagic):put(fd,file.data(),file.size());
            onCard=file.empty()?sizeof PackMagic:file.size();
        }
        written=written && put(fd,fresh.data(),fresh.size());
        if(::close(fd)!=0 || !written){onCard=0;return false;}
        onCard+=fresh.size();
        fresh.clear();freshRecords=0;
        return true;
    }
private:
    static uint32_t checksum(CacheHeader h,const unsigned char* gxp) {
        h.reserved=0;
        return uint32_t(XXH3_64bits_withSeed(gxp,h.gxpBytes,XXH3_64bits(&h,sizeof h)));
    }
    // Bytes of the record at an offset of the file, 0 when it is cut or wrong.
    size_t record(size_t offset) const {
        CacheHeader h;
        if(file.size()-offset<sizeof h)return 0;
        std::memcpy(&h,file.data()+offset,sizeof h);
        if(std::memcmp(h.magic,CacheMagic,sizeof CacheMagic) || h.version!=CacheVersion || !h.gxpBytes ||
           h.gxpBytes>MostGxp || h.gxpBytes>file.size()-offset-sizeof h ||
           h.reserved!=checksum(h,file.data()+offset+sizeof h))return 0;
        return sizeof h+h.gxpBytes;
    }
    static bool put(int fd,const void* data,size_t size) {
        const auto* from=static_cast<const unsigned char*>(data);
        while(size) {
            const ssize_t n=::write(fd,from,size);
            if(n<=0)return false;
            from+=n;size-=size_t(n);
        }
        return true;
    }
    std::vector<unsigned char> file,fresh;    // what was read at the start and holds together; what is to be saved
    std::unordered_map<uint64_t,uint32_t> at; // key: offset of its record in "file"
    size_t onCard=0;                          // the file's size as this session knows it, 0: to be written whole
    uint32_t freshRecords=0;
};
// When what is new is saved: at an area change, while the picture is dark and the game waits for the disc, and once
// nothing new has come for QuietFrames, since a session on the console ends without a last save. Writing the whole
// file again (up to 1.5 MiB) waits for an area change.
class PackClock {
public:
    static constexpr uint32_t QuietFrames=150;
    // A frame begins; areas: the area changes so far.
    bool due(uint32_t areas,uint32_t unsaved,bool whole=false) {
        const bool change=areas!=seen;
        quiet=unsaved==records?quiet+1:0;
        seen=areas;records=unsaved;
        return unsaved && (change || (quiet>=QuietFrames && !whole));
    }
private:
    uint32_t seen=0,records=0,quiet=0;
};
}
