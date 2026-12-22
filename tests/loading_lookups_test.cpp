// The two searches of patches/dusklight/0105 give what the game's own searches give.
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "runtime/name_index.hpp"

using s32=int32_t;using u32=uint32_t;using u64=uint64_t;

struct Entry {char name[8];int16_t procname;};
static Entry table[]={
#include "loading_names.inc"
};
static constexpr unsigned Count=sizeof table/sizeof table[0];
static Entry* walk(const char* name) {
    for(Entry& e:table)if(!std::strcmp(e.name,name))return &e;
    return nullptr;
}

// Aurora's list of the disc's files (lib/dolphin/dvd), and its search.
using FstIndex=s32;
struct FstEntry {std::string name;bool isDir=false;u32 parent=0;u32 nextOrLength=0;s32 origEntryNum=0;};
static std::vector<FstEntry> s_fstEntries;static std::mutex s_fstLock;static bool s_initialized=true;static FstIndex s_currentDir=0;
static bool isValidFstIndex(FstIndex i) {return i>=0 && size_t(i)<s_fstEntries.size();}
#include "loading_paths.inc"

// JKRArchive's look for a mod's file, before the patch and after it: the game's own function, in a class with its fields.
struct SDIFileEntry {u32 index;};
struct SDIDirEntry {u32 name_offset;};
struct Archive {
    static std::atomic<u64> sArcOverlayGeneration;
    const char* mStringTable="archive";SDIDirEntry mNodes[1]={};std::vector<std::string> files;mutable unsigned written=0;
#include "loading_overlay_fields.inc"
    bool buildArcOverlaysPath() const {return !mArcOverlaysPath.empty();} // empty: the archive is not a file of the disc
    void buildIndexToPathMap(u32,const std::string& root) const {
        ++written;for(u32 i=0;i<files.size();++i)mIdxToPathMap[i]=root+files[i];
    }
};
std::atomic<u64> Archive::sArcOverlayGeneration{0};
static unsigned searches=0;
static void (*meanwhile)()=nullptr; // what another thread does while the disc's list is being searched
static s32 counted(const char* path) {
    ++searches;const s32 found=DVDConvertPathToEntrynum(path);
    if(meanwhile) {meanwhile();meanwhile=nullptr;}
    return found;
}
#define DVDConvertPathToEntrynum counted
namespace was {
struct JKRArchive : Archive {bool getOverlayPath(SDIFileEntry*,std::string&) const;};
#include "loading_overlay_was.inc"
}
namespace now {
struct JKRArchive : Archive {bool getOverlayPath(SDIFileEntry*,std::string&) const;};
#include "loading_overlay_now.inc"
}
#undef DVDConvertPathToEntrynum
// What the archive's callers get: the disc's file of that path, or none (DVDOpen fails).
template<class A> static s32 mods_file(const A& archive,u32 index) {
    SDIFileEntry entry{index};std::string path;
    return archive.getOverlayPath(&entry,path) ? DVDConvertPathToEntrynum(path.c_str()) : -1;
}
struct Dir { // the disc's files, and its list of them
    std::map<std::string,Dir> dirs;std::set<std::string> files;
    void add(const std::string& path) {
        const size_t at=path.find('/');
        if(at==std::string::npos)files.insert(path);else dirs[path.substr(0,at)].add(path.substr(at+1));
    }
    void list(const std::string& name="",u32 parent=0) const {
        const u32 at=u32(s_fstEntries.size());s_fstEntries.push_back({name,true,parent,0,s32(at)});
        for(const std::string& f:files)s_fstEntries.push_back({f,false,at,0,s32(s_fstEntries.size())});
        for(const auto& [n,dir]:dirs)dir.list(n,at);
        s_fstEntries[at].nextOrLength=u32(s_fstEntries.size());
    }
};

int main() {
    static twv::vita::NameIndex<Entry,Count> index;
    std::mt19937 rng(105);unsigned found=0,missing=0,twice=0;
    const auto check=[&](const char* name) {
        Entry* a=walk(name);Entry* b=index.find(table,name);
        if(a!=b) {std::fprintf(stderr,"%s: entry %d instead of %d\n",name,b?int(b-table):-1,a?int(a-table):-1);std::abort();}
        ++(a ? found : missing);
    };
    for(const Entry& e:table) {
        twice+=walk(e.name)!=&e;check(e.name);
        char s[24];
        // What follows the end of the name in the room's data must not count.
        std::memset(s,0x5a,sizeof s);std::strcpy(s,e.name);check(s);
        const std::string own=e.name;
        check((own+"_").c_str());check((own+" and more").c_str());check(own.substr(0,own.size()-1).c_str());
        std::string other=own;other[0]^=0x20;check(other.c_str());
    }
    check("");check("1234567");check("12345678");check("\x83\x8a\x83\x93\x83\x4e");
    for(unsigned i=0;i<200000;++i) {
        char s[10]={};const unsigned n=rng()%9;
        for(unsigned k=0;k<n;++k)s[k]=char(1+rng()%255);
        check(s);
    }

    // A path whose directory is not there is not there either: JKRArchive::getOverlayPath asks for the directory only.
    unsigned with=0,without=0;
    const auto word=[&] {std::string s;for(unsigned n=1+rng()%2;n;--n)s+="abAB."[rng()%5];return s;};
    for(unsigned tree=0;tree<400;++tree) {
        s_fstEntries.assign(1,FstEntry{"",true,0,0,0});
        const auto fill=[&](auto&& self,u32 dir,unsigned depth)->void {
            for(unsigned n=rng()%6;n;--n) {
                const u32 at=u32(s_fstEntries.size());const bool sub=depth<4 && rng()%2;
                s_fstEntries.push_back({word(),sub,dir,0,s32(at)});
                if(sub)self(self,at,depth+1);
            }
            s_fstEntries[dir].nextOrLength=u32(s_fstEntries.size());
        };
        fill(fill,0,0);
        for(unsigned i=0;i<500;++i) {
            std::string dir="/";for(unsigned n=1+rng()%3;n;--n)dir+=word()+"/";
            std::string rest;for(unsigned n=1+rng()%3;n;--n)rest+=(rest.empty() ? "" : "/")+word();
            const bool there=DVDConvertPathToEntrynum(dir.c_str())>=0,file=DVDConvertPathToEntrynum((dir+rest).c_str())>=0;
            assert(there || !file);
            ++(there ? with : without);
        }
    }
    // A mod's file of an archive, while mods come and go: as before the patch, which searched for every resource.
    unsigned given=0,none=0,before=0,after=0,written=0;
    for(unsigned world=0;world<300;++world) {
        const char* const dirs[]={"","/res/Object/Always/","/res/Object/alAnm/","/res/Stage/R00/","/res/Object/Al/"};
        was::JKRArchive old[5];now::JKRArchive own[5];
        for(unsigned a=0;a<5;++a) {
            for(unsigned n=2+rng()%5;n;--n)old[a].files.push_back("bmd/"+word());
            old[a].mArcOverlaysPath=own[a].mArcOverlaysPath=dirs[a];own[a].files=old[a].files;
        }
        for(unsigned round=0;round<6;++round) {
            // The disc's own files, then the mods' of this round; the list is made anew before the archives hear of it.
            Dir disc;
            for(const char* f:{"res/Object/Always.arc","res/Object/alAnm.arc","res/Object/Al.arc","res/Stage/R00.arc"})disc.add(f);
            for(unsigned n=rng()%3;n;--n) {
                const unsigned a=1+rng()%4;const std::string& file=old[a].files[rng()%old[a].files.size()];
                disc.add(std::string(dirs[a]+1)+"archive/"+(rng()%4 ? file : file+"x"));
            }
            s_fstEntries.clear();disc.list();
            if(round)Archive::sArcOverlayGeneration.fetch_add(1);
            for(unsigned i=0;i<40;++i) {
                const unsigned a=rng()%5;const u32 file=rng()%(old[a].files.size()+1); // one too many: a directory's entry
                searches=0;const s32 x=mods_file(old[a],file);before+=x<0;
                const s32 y=mods_file(own[a],file);after+=searches;
                if(x!=y) {std::fprintf(stderr,"world %u, round %u, %s %u: %d instead of %d\n",world,round,dirs[a],file,y,x);std::abort();}
                ++(x<0 ? none : given);
            }
        }
        for(const auto& a:own)written+=a.written;
    }
    assert(given>2000 && none>20000 && after<before/4 && written<1000); // of 1200 archives; the others' paths are not written out
    // A mod that comes while an archive is asked for is seen at the next question.
    static Dir disc;disc.add("res/Object/Always.arc");s_fstEntries.clear();disc.list();
    now::JKRArchive asked;asked.mArcOverlaysPath="/res/Object/Always/";asked.files={"bmd/a"};
    meanwhile=[] {
        disc.add("res/Object/Always/archive/bmd/a");s_fstEntries.clear();disc.list();Archive::sArcOverlayGeneration.fetch_add(1);
    };
    const s32 early=mods_file(asked,0),next=mods_file(asked,0);
    assert(early<0 && next>=0);
    std::printf("loading_lookups_test: %u mods' files found and %u missing as before, %u searches for directories\n",given,none,after);
    assert(twice && found>=2*Count && missing>2*Count && with>1000 && without>1000);
    std::printf("loading_lookups_test: %u names, %u of them listed before; %u found and %u missing as by the walk; "
                "%u directories there, %u not\n",Count,twice,found,missing,with,without);
}
