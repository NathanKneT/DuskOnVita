// gfx_gxm/gxm_stage_pack.hpp: one file with all the compiled stages. What was added is found again with the same
// bytes, in this session's file and in the next ones; a file cut anywhere, with any byte changed, from another
// program or too large gives only what is right in it, and the next save mends it.
#include "gfx_gxm/gxm_stage_pack.hpp"
#include <algorithm>
#include <cassert>
#include <csignal>
#include <cstdio>
#include <string>
#include <sys/resource.h>
#include <vector>
using namespace twv::gxm;
namespace {
using Bytes=std::vector<unsigned char>;
struct Made {uint32_t stage;uint64_t key,source;Bytes gxp;};
Made made(unsigned n) {
    Made m{n%2?StageVertex:StageFragment,0x9e3779b97f4a7c15ull*(n+1),0xc2b2ae3d27d4eb4full*(n+7),{}};
    for(unsigned i=0;i<40+n*13%300;++i)m.gxp.push_back((unsigned char)(i*7+n*31));
    return m;
}
bool has(const StagePack& pack,const Made& m) {
    uint32_t size=0;const auto* gxp=pack.find(m.stage,m.key,m.source,size);
    if(!gxp)return false;
    assert(Bytes(gxp,gxp+size)==m.gxp);
    return true;
}
Bytes get(const std::string& path) {
    Bytes b;if(FILE* f=std::fopen(path.c_str(),"rb")){int c;while((c=std::fgetc(f))!=EOF)b.push_back((unsigned char)c);std::fclose(f);}
    return b;
}
void set(const std::string& path,const Bytes& b) {
    FILE* f=std::fopen(path.c_str(),"wb");assert(f);
    assert(b.empty() || std::fwrite(b.data(),1,b.size(),f)==b.size());std::fclose(f);
}
}
int main(int argc,char** argv) {
    assert(argc==2);
    const std::string path=std::string(argv[1])+"/stages.bin",gone=std::string(argv[1])+"/none/stages.bin";
    ::unlink(path.c_str());
    // Nothing on the card: nothing found, and the first save writes a file.
    StagePack first;
    assert(!first.load(path.c_str()) && !first.records() && !first.unsaved() && !has(first,made(0)));
    for(unsigned n=0;n<5;++n){const auto m=made(n);first.add(m.stage,m.key,m.source,m.gxp);}
    first.add(StageVertex,1,1,{}); // no program: not kept
    assert(first.unsaved()==5 && first.save(path.c_str()) && !first.unsaved());
    // The same session goes on: added at the end.
    const auto five=get(path);
    for(unsigned n=5;n<8;++n){const auto m=made(n);first.add(m.stage,m.key,m.source,m.gxp);}
    assert(first.save(path.c_str()));
    const auto eight=get(path);
    assert(eight.size()>five.size() && Bytes(eight.begin(),eight.begin()+long(five.size()))==five);
    // The next session: all there, and only for the source and the stage they were made from.
    StagePack second;
    assert(second.load(path.c_str()) && second.records()==8 && second.bytes()==eight.size());
    for(unsigned n=0;n<8;++n)assert(has(second,made(n)));
    uint32_t size=0;const auto m0=made(0);
    assert(!has(second,made(8)) && !second.find(m0.stage,m0.key,m0.source+1,size) &&
           !second.find(m0.stage==StageVertex?StageFragment:StageVertex,m0.key,m0.source,size) && !size);
    // Nothing new to write leaves the file as it is; what is new goes at its end.
    assert(second.save(path.c_str()) && get(path)==eight);
    const auto m8=made(8);second.add(m8.stage,m8.key,m8.source,m8.gxp);
    assert(second.save(path.c_str()));
    const auto nine=get(path);
    assert(Bytes(nine.begin(),nine.begin()+long(eight.size()))==eight);
    StagePack third;assert(third.load(path.c_str()) && third.records()==9 && has(third,m8));
    // Cut at any length: what is whole is found, nothing else; the next save mends the file.
    unsigned lastRecords=0;
    for(size_t cut=0;cut<nine.size();++cut) {
        set(path,Bytes(nine.begin(),nine.begin()+long(cut)));
        StagePack pack;pack.load(path.c_str());
        assert(pack.records()<9 && pack.records()>=lastRecords);lastRecords=unsigned(pack.records());
        for(unsigned n=0;n<9;++n)assert(has(pack,made(n))==(n<pack.records()));
        if(cut%7)continue;
        assert(!pack.unsaved() && pack.whole()==(pack.bytes() && pack.bytes()!=cut));
        const auto m=made(20);pack.add(m.stage,m.key,m.source,m.gxp);
        const auto before=pack.records();
        assert(pack.save(path.c_str()) && !pack.whole());
        StagePack again;assert(again.load(path.c_str()) && again.records()==before+1 && has(again,m));
        for(unsigned n=0;n<before;++n)assert(has(again,made(n)));
    }
    assert(lastRecords==8);
    // Any byte changed: the record it is in and those after it are not used, those before are.
    for(size_t at=0;at<nine.size();++at) {
        auto bad=nine;bad[at]^=0x41;set(path,bad);
        StagePack pack;pack.load(path.c_str());
        assert(pack.records()<9);
        unsigned found=0;for(unsigned n=0;n<9;++n)found+=has(pack,made(n));
        assert(found==pack.records());
    }
    // The file changed or went away since this session read it: written whole, with what was read.
    set(path,nine);StagePack fourth;assert(fourth.load(path.c_str()));
    const auto m21=made(21);fourth.add(m21.stage,m21.key,m21.source,m21.gxp);
    ::unlink(path.c_str());assert(fourth.save(path.c_str()));
    StagePack fifth;assert(fifth.load(path.c_str()) && fifth.records()==10 && has(fifth,m21) && has(fifth,m8));
    set(path,{1,2,3});const auto m22=made(22);fifth.add(m22.stage,m22.key,m22.source,m22.gxp);
    assert(fifth.save(path.c_str()));
    StagePack sixth;assert(sixth.load(path.c_str()) && sixth.records()==11 && has(sixth,m22) && has(sixth,m21));
    // Too large, or no folder for it: as if there were none.
    {Bytes large(StagePack::MostBytes+1);std::memcpy(large.data(),PackMagic,sizeof PackMagic);set(path,large);}
    StagePack seventh;assert(!seventh.load(path.c_str()) && !seventh.records());
    seventh.add(m8.stage,m8.key,m8.source,m8.gxp);
    assert(!seventh.save(gone.c_str()) && seventh.unsaved()==1 && seventh.save(path.c_str()) && !seventh.unsaved());
    StagePack eighth;assert(eighth.load(path.c_str()) && eighth.records()==1 && has(eighth,m8));
    // A card with no room left, in the middle of a record: what was there before it stays good, and the next save
    // writes all of it.
    eighth.add(m21.stage,m21.key,m21.source,m21.gxp);
    std::signal(SIGXFSZ,SIG_IGN);
    rlimit room{};assert(!getrlimit(RLIMIT_FSIZE,&room));
    const auto usual=room.rlim_cur;
    room.rlim_cur=eighth.bytes()+50;assert(!setrlimit(RLIMIT_FSIZE,&room));
    assert(!eighth.save(path.c_str()) && eighth.unsaved()==1);
    {StagePack cut;assert(cut.load(path.c_str()) && cut.records()==1 && has(cut,m8) && !has(cut,m21));}
    room.rlim_cur=usual;assert(!setrlimit(RLIMIT_FSIZE,&room));
    assert(eighth.save(path.c_str()));
    StagePack ninth;assert(ninth.load(path.c_str()) && ninth.records()==2 && has(ninth,m8) && has(ninth,m21));
    // When to save: nothing while there is nothing new; at an area change; and once nothing new has come for a while.
    PackClock clock;
    for(uint32_t frame=0;frame<1000;++frame)assert(!clock.due(frame/100,0));
    assert(!clock.due(9,1) && clock.due(10,1) && !clock.due(10,0));
    unsigned saves=0,last=0;
    for(uint32_t frame=0;frame<400;++frame) { // a new one every ten frames up to 200, then none
        const uint32_t unsaved=last?0:1+std::min(frame,200u)/10;
        if(clock.due(10,unsaved)){++saves;last=frame;}
    }
    assert(saves==1 && last==200+PackClock::QuietFrames);
    // The whole file again: at an area change only.
    PackClock mend;mend.due(3,2,true);
    for(uint32_t frame=0;frame<1000;++frame)assert(!mend.due(3,2,true));
    assert(mend.due(4,2,true));
    std::puts("gxm_stage_pack_test: same bytes in later sessions, cut and changed files, mended, too large, no room, when to save passed");
}
