// --vita-gxm-texgen=all: the texture coordinates the GPU computes against those of the CPU. The text of the vertex
// shader is run as C++ (tools/texgen_all_fixture.py writes it as that) on the values the vertex decoder gives, with the
// uniforms the backend sends. The reference is VertexStage::texgen, which computes the coordinates of the materials
// that stay on the CPU: bit for bit, or within a rounding where the coordinate is normalized (the shader divides by
// the length, the CPU multiplies by its inverse).
// Run twice: without TWV_TEXGEN_TEXTS it writes the texts, then it is compiled with them.
#define TWV_VITA_GPU_TEXGEN 1
#define TWV_VITA_LAZY_VERTEX_PLAN 1
#define TWV_VITA_PLANNED_FETCH 0
#define TWV_VITA_FAST_FIXED_SCALE 1
#define TWV_VITA_ATTR_DISPATCH 1
#include "vertex_text_rig.hpp"
#include "gfx_vgl/attribute_stream.hpp"
#include "gfx_vgl/bundle_options.h"
#include "gfx_vgl/geometry_cache.hpp"
#include "gfx_vgl/vertex_decoder_control.hpp"
#include <cstring>
#include <memory>
#include <optional>

namespace aurora::gx {
struct TestPnMtx {Mat3x4<float> pos,nrm;};
struct TestChannel {Vec4<float> matColor,ambColor;std::bitset<8> lightMask;};
struct {
 std::array<TestPnMtx,10> pnMtx;std::array<Mat3x4<float>,10> texMtxs;std::array<Mat3x4<float>,20> ptTexMtxs;
 std::array<Light,8> lights;std::array<TestChannel,4> colorChannelState;
} g_gxState;
}
namespace twv::vgl {
using aurora::gx::AttrConfig;using aurora::gx::g_gxState;
static int twv_vita_bundle_feature(uint32_t) {return 1;} // two components for a texture coordinate, as the play profile
static VertexDecoderControl lazyVertexPlanControl{true};
template<class T> void count(T,uint32_t=1) {}
#include "texgen_all_vertex.inc"
}
#include <sys/mman.h>
using twv::vgl::VertexStage;

const uint32_t All=TwvGpuFeatureTexgenAll;
constexpr unsigned Materials=480;
float real() {return float(int(rng()%4001)-2000)/float(1u<<pick(9));}
aurora::Mat3x4<float> matrix() {
 aurora::Mat3x4<float> m;
 for(unsigned k=0;k<4;++k){m.m0[k]=real();m.m1[k]=real();m.m2[k]=real();}
 return m;
}
void matrices() {
 for(auto& m:g_gxState.pnMtx){m.pos=matrix();m.nrm=matrix();}
 for(auto& m:g_gxState.texMtxs)m=matrix();
 for(auto& m:g_gxState.ptTexMtxs)m=matrix();
}
struct Material {Pipeline p;aurora::gx::DrawData draw;std::vector<uint8_t> image;unsigned further[8];};

// A material of the rig with real matrices, and vertices for it: every attribute in the packet itself. A coordinate's
// matrix is one for the draw or, for some, the one whose number is in the vertex.
Material made(uint8_t* packet) {
 Material m{};m.p=material();
 auto& p=m.p;auto& cfg=p.config.shaderConfig;
 const bool numbers=pick(3)!=0,every=pick(3)==0; // every: a matrix and a post matrix each, more than there is room for
 cfg.attrs={};unsigned at=0;
 const auto direct=[&](unsigned attr,GXCompType type,unsigned count,unsigned frac,unsigned bytes) {
  auto& a=cfg.attrs[attr];
  a.attrType=GX_DIRECT;a.compType=uint8_t(type);a.cnt=uint8_t(count);a.frac=uint8_t(frac);a.offset=uint8_t(at);at+=bytes;
 };
 if(numbers || pick(2))direct(GX_VA_PNMTXIDX,GX_U8,1,0,1);
 for(unsigned tc=0;tc<8;++tc) {
  auto& g=cfg.tcgs[tc];
  if(every && g.type==GX_TG_SRTG)g.type=GX_TG_MTX2x4;
  g.mtx=every || pick(4)?GXTexMtx(3*pick(20)):GX_IDENTITY;
  g.postMtx=every || pick(2)?GXPTTexMtx(GX_PTTEXMTX0+3*pick(20)):GX_PTIDENTITY;
  if(numbers && pick(3)==0) {
   direct(GX_VA_TEX0MTXIDX+tc,GX_U8,1,0,1);
   m.further[tc]=pick(3)?30:0;
  }
 }
 direct(GX_VA_POS,GX_S16,3,pick(12),6);direct(GX_VA_NRM,GX_S8,3,6,3);
 direct(GX_VA_CLR0,GX_RGBA8,4,0,4);direct(GX_VA_CLR1,GX_RGBA8,4,0,4);
 for(unsigned tc=0;tc<8;++tc)direct(GX_VA_TEX0+tc,GX_S16,2,pick(14),4);
 cfg.vtxStride=uint8_t(at);
 m.draw.vtxCount=1+pick(20);m.draw.immediateData.currentPnMtx=pick(10);
 m.draw.immediateData.vtxStart=uint32_t(reinterpret_cast<uintptr_t>(packet));
 m.image.resize(size_t(at)*m.draw.vtxCount);
 for(auto& b:m.image)b=uint8_t(rng()>>9);
 for(unsigned v=0;v<m.draw.vtxCount;++v) {
  auto* x=m.image.data()+size_t(v)*at;
  const unsigned number=3*pick(10);
  if(cfg.attrs[GX_VA_PNMTXIDX].attrType==GX_DIRECT)x[cfg.attrs[GX_VA_PNMTXIDX].offset]=uint8_t(number);
  for(unsigned tc=0;tc<8;++tc)if(const auto& a=cfg.attrs[GX_VA_TEX0MTXIDX+tc];a.attrType==GX_DIRECT)
   x[a.offset]=uint8_t(number+m.further[tc]);
 }
 std::memcpy(packet,m.image.data(),m.image.size());
 return m;
}
void set_up(Material& m,uint32_t f) {
 features=f;
 twv::vgl::configure_gpu_texgen(m.p);
 m.p.vertexLayout=twv::vgl::gpu_vertex_layout(m.p);
 twv::vgl::configure_texgen_index(m.p,m.draw);
 features=0;
}
// What "fit" takes: no matrix number in the vertices, and no more rows than vitaGL has room for.
bool fits(const Pipeline& p) {
 const auto& cfg=p.config.shaderConfig;unsigned rows=0;
 for(unsigned tc=0;tc<8;++tc)if(p.info.sampledTexCoords.test(tc)) {
  const auto& g=cfg.tcgs[tc];
  if(g.type!=GX_TG_SRTG) {
   if(cfg.attrs[GX_VA_TEX0MTXIDX+tc].attrType==GX_DIRECT)return false;
   rows+=g.mtx==GX_IDENTITY?0:3;
  }
  rows+=g.postMtx==GX_PTIDENTITY?0:3;
 }
 return (p.info.lightingEnabled?120u:38u)+rows<=128;
}
#ifdef TWV_TEXGEN_TEXTS
#include TWV_TEXGEN_TEXTS
unsigned exact=0,rounded=0,numbered=0,own=0;
void compare(const Material& m,unsigned index) {
 const auto& p=m.p;const auto& cfg=p.config.shaderConfig;
 const VertexStage stage(p,m.draw,true);
 unsigned slots=1;
 for(unsigned v=0;v<m.draw.vtxCount;++v) {
  twv::vgl::Decoded d{};stage.decode_reference(v,d);
  slots=std::max(slots,d.pnmtx+1);
 }
 // What no draw of the packet sends is not a number: a shader that reads it shows.
 static TwvVitaDrawState s;
 std::fill(std::begin(s.pn_pos),std::end(s.pn_pos),std::nanf(""));
 std::fill(std::begin(s.texgen_rows),std::end(s.texgen_rows),std::nanf(""));
 s.texgen_vectors=0;
 twv::vgl::gpu_vertex_uniforms(s,p,slots,{},0);
 assert(s.texgen_vectors<=p.texgenVectors && p.texgenVectors<=twv::vgl::TexgenRowLimit);
 for(unsigned v=0;v<m.draw.vtxCount;++v) {
  twv::vgl::Decoded d{};stage.decode_reference(v,d);
  In in{};
  in.position={d.pos.x,d.pos.y,d.pos.z};in.normal={d.nrm.x,d.nrm.y,d.nrm.z};in.pn_index=float(d.pnmtx);
  for(unsigned ch=0;ch<2;++ch)in.color[ch]={d.clr[ch].x,d.clr[ch].y,d.clr[ch].z,d.clr[ch].w};
  for(unsigned tc=0;tc<8;++tc) {
   in.tc[tc]={std::nanf(""),std::nanf(""),std::nanf("")};
   if(p.vertexLayout.offsets[3+tc]==TwvVertexAttributeAbsent)continue;
   const auto& uv=d.tex[cfg.tcgs[tc].src-GX_TG_TEX0];
   in.tc[tc]={uv[0],uv[1],1.f};
  }
  if(p.vertexLayout.offsets[11]==TwvVertexAttributeAbsent)in.normal={std::nanf(""),std::nanf(""),std::nanf("")};
  Result out{};
  run(index,in,s,out);
  for(unsigned tc=0;tc<8;++tc)if(p.info.sampledTexCoords.test(tc)) {
   const auto want=stage.texgen(d,{},{},tc);
   const float a[]={want.x,want.y,want.z},b[]={out.tc[tc].x,out.tc[tc].y,out.tc[tc].z};
   for(unsigned k=0;k<3;++k) {
    if(cfg.tcgs[tc].normalize) {
     // The post matrix may subtract what it adds: the bound is on the size of the terms.
     float size=1.f;
     if(p.postRows[tc]>=0)for(unsigned i=0;i<4;++i)size+=std::fabs(s.texgen_rows[(p.postRows[tc]+int(k))*4+int(i)]);
     assert(std::fabs(a[k]-b[k])<=4e-7f*size);++rounded;
    } else {assert(std::bit_cast<uint32_t>(a[k])==std::bit_cast<uint32_t>(b[k]));++exact;}
   }
   if((p.texgenIndexed>>tc)&1)++((p.texgenIndexedPos>>tc)&1?own:numbered);
  }
 }
}
#endif
int main(int argc,char** argv) {
 auto* packet=static_cast<uint8_t*>(mmap(nullptr,65536,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_32BIT,-1,0));
 assert(packet!=MAP_FAILED);
 std::FILE* texts=argc>1?std::fopen(argv[1],"w"):nullptr;
 unsigned taken=0,before=0,refused=0,full=0,mixed=0;
 for(unsigned index=0;index<Materials;++index) {
  matrices();
  auto m=made(packet);
  const auto& cfg=m.p.config.shaderConfig;
  // "fit" is 0.9.2: nothing of the new path shows.
  auto old=m;set_up(old,0);
  assert(old.p.gpuTexgen==fits(m.p) && !old.p.texgenIndexed && old.p.texgenPalette<0 && !old.p.texgenIndexedPos);
  const auto oldText=text(old.p,0,0);
  assert(oldText.find("texgen_rows[m")==std::string::npos);
  before+=old.p.gpuTexgen;
  set_up(m,All);
  const auto& p=m.p;
  if(p.gpuTexgen && old.p.gpuTexgen)assert(text(p,0,All)==oldText); // no new shader where the old one did
  assert(p.gpuTexgen || !old.p.gpuTexgen);
  taken+=p.gpuTexgen;
  if(!p.gpuTexgen) { // only for want of room, or without the position's own number
   unsigned rows=0,numbers=0;
   for(unsigned tc=0;tc<8;++tc)if(p.info.sampledTexCoords.test(tc)) {
    const auto& g=cfg.tcgs[tc];
    const bool number=g.type!=GX_TG_SRTG && cfg.attrs[GX_VA_TEX0MTXIDX+tc].attrType==GX_DIRECT;
    numbers+=number;rows+=(g.type!=GX_TG_SRTG && !number && g.mtx!=GX_IDENTITY?3:0)+(g.postMtx!=GX_PTIDENTITY?3:0);
   }
   assert(numbers && rows+30>48);++full;
  }
  if(p.texgenIndexed) {
   mixed+=p.texgenIndexedPos && p.texgenIndexedPos!=p.texgenIndexed;
   for(unsigned tc=0;tc<8;++tc)if((p.texgenIndexed>>tc)&1)assert(((p.texgenIndexedPos>>tc)&1)==(m.further[tc]==0));
   assert((p.texgenPalette<0)==(p.texgenIndexedPos==p.texgenIndexed));
   assert(twv::vgl::texgen_index_follows(p,m.draw,m.draw.vtxCount));
   // One number that follows nothing, in any vertex: the packet is refused, and the pipeline becomes that of "fit".
   auto odd=m;
   std::vector<unsigned> which;
   for(unsigned tc=0;tc<8;++tc)if((p.texgenIndexed>>tc)&1)which.push_back(tc);
   const unsigned tc=which[pick(unsigned(which.size()))],vertex=pick(m.draw.vtxCount);
   uint8_t& number=packet[size_t(vertex)*cfg.vtxStride+cfg.attrs[GX_VA_TEX0MTXIDX+tc].offset];
   const uint8_t was=number;number=uint8_t(was+1+pick(255));
   assert(!twv::vgl::texgen_index_follows(p,m.draw,m.draw.vtxCount));
   assert(twv::vgl::texgen_index_follows(p,m.draw,vertex));
   number=was;
   for(unsigned i=0;i<9;++i){odd.p.programs[i]=7;odd.p.programFailures[i]=3;odd.p.programRetryFrame[i]=9;}
   odd.p.packed.format[0]=TwvFormatS16;
   features=All;twv::vgl::refuse_gpu_texgen(odd.p);features=0;
   assert(!odd.p.gpuTexgen && odd.p.texgenRefused && !odd.p.texgenIndexed && !odd.p.packed.any());
   assert(std::memcmp(&odd.p.vertexLayout,&old.p.vertexLayout,sizeof old.p.vertexLayout)==0);
   assert(text(odd.p,0,All)==oldText);
   for(unsigned i=0;i<9;++i)assert(!odd.p.programs[i] && !odd.p.programFailures[i] && !odd.p.programRetryFrame[i]);
   ++refused;
  }
  if(!p.gpuTexgen)continue;
  if(texts)std::fprintf(texts,"@@ %u\n%s\n",index,text(p,0,All).c_str());
#ifdef TWV_TEXGEN_TEXTS
  compare(m,index);
#endif
 }
 assert(taken>before+100 && refused>60 && full>2 && mixed>5);
 if(texts)assert(std::fclose(texts)==0);
#ifdef TWV_TEXGEN_TEXTS
 assert(exact>5000 && rounded>1000 && numbered>400 && own>200);
 std::printf("texgen_all_test: %u of %u materials on the GPU instead of %u (%u without room); %u coordinates' numbers equal bit for bit, "
             "%u within a rounding; %u by the texture matrix of their vertex, %u by its position matrix; %u packets refused\n",
             taken,Materials,before,full,exact,rounded,numbered,own,refused);
#endif
}
