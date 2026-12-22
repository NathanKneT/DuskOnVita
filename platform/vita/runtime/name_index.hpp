#pragma once
// The first entry of a table that has a given name, as a walk of the table with strcmp finds it, without the walk
// (patches/dusklight/0105). Entry has `char name[8]`, a name of at most seven characters and its end.
#include <cstdint>
#include <cstring>

namespace twv::vita {
template<class Entry,unsigned Count> class NameIndex {
    static constexpr unsigned bits() {unsigned b=1;while((1u<<b)<2*Count)++b;return b;}
    static constexpr unsigned Bits=bits(),Slots=1u<<Bits;
    static_assert(Count>0 && Count<0xffff && sizeof(Entry::name)==8);
public:
    Entry* find(Entry* table,const char* name) noexcept {
        if(!built_)build(table);
        uint32_t key[2];
        if(!read(name,key))return nullptr;  // longer than any name of the table
        for(unsigned at=slot(key);slots_[at];at=(at+1)&(Slots-1)) {
            Entry* entry=table+(slots_[at]-1);
            if(same(entry->name,key))return entry;
        }
        return nullptr;
    }
private:
    // The characters up to the end of the name, zeros after it: what follows a name is not part of it.
    static bool read(const char* name,uint32_t (&key)[2]) noexcept {
        unsigned char bytes[8]={};
        for(unsigned i=0;name[i];++i) {
            if(i==7)return false;
            bytes[i]=static_cast<unsigned char>(name[i]);
        }
        std::memcpy(key,bytes,8);return true;
    }
    static bool same(const char* name,const uint32_t (&key)[2]) noexcept {
        uint32_t own[2];return read(name,own) && own[0]==key[0] && own[1]==key[1];
    }
    static unsigned slot(const uint32_t (&key)[2]) noexcept {
        return ((key[0]*0x9e3779b1u)^(key[1]*0x85ebca77u))*0x9e3779b1u>>(32-Bits);
    }
    void build(Entry* table) noexcept {
        for(unsigned i=0;i<Count;++i) {
            uint32_t key[2];
            if(!read(table[i].name,key))continue;
            unsigned at=slot(key);
            while(slots_[at] && !same(table[slots_[at]-1].name,key))at=(at+1)&(Slots-1);
            if(!slots_[at])slots_[at]=static_cast<uint16_t>(i+1);  // a name listed twice: the walk stops at the first
        }
        built_=true;
    }
    uint16_t slots_[Slots]={};
    bool built_=false;
};
}
