// --vita-gxm-shared-scales: the real vertex shader generator, with the powers of two of the model's
// integer attributes written in the text (off) and read from the attr_scale uniform (on).
//   1. With the values the backend sends put back in the text of "on", it is the text of "off",
//      character for character: same operations on the same numbers.
//   2. The text of "on" does not depend on the formats and shifts of the arrays, that of "off" does.
//   3. The values themselves are 2^-frac exactly, each in a component of its own.
//   4. Both texts are the same program for the draw digest (--vita-gpu-digest).
// No Cg is compiled here; the emulator runs compile both and compare the pictures.
#define TARGET_PC 1
#include <dolphin/types.h>
#include <dolphin/gx/GXEnum.h>
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-copy"
#include <aurora/math.hpp>
#pragma GCC diagnostic pop
#include "gfx_vgl/gpu_api.h"
#include "gfx_vgl/vertex_contract.hpp"
#include "gfx_vgl/draw_digest.hpp"
#include <fmt/format.h>
#include <array>
#include <bit>
#include <bitset>
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>
#define CHECK(condition,...) assert(condition)
#define DEFAULT_FATAL(...) default:std::abort()
#define ZoneScoped ((void)0)
struct TestLog {template<class... T> void fatal(const char*,T...)const {std::abort();}};
const TestLog Log;
namespace GX {constexpr u8 MaxLights=8;}
namespace aurora::gfx {
using PipelineRef=uint32_t;using BindGroupRef=uint32_t;
struct Range {uint32_t offset=0,size=0;bool operator==(const Range&)const=default;};
uint32_t align_uniform(uint32_t);
}
#include "pipeline_info_types.inc"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#include "pipeline_info_builder.inc"
#pragma GCC diagnostic pop
namespace twv::vgl {
#include "fragment_pipeline.inc"
std::string gpu_vertex_shader(const Pipeline&,unsigned);
}
uint32_t features=0;
extern "C" uint32_t twv_gpu_features(void) {return features;}
#include "gpu_vertex_shader.cpp.inc"
using namespace aurora::gx;
using twv::vgl::Pipeline;

std::mt19937 rng(20261222);
unsigned pick(unsigned n) {return unsigned(rng()%n);}

// A material the GPU path takes: random texture coordinates, channels and lighting.
Pipeline material() {
 Pipeline p{};p.config.dstAlpha=UINT32_MAX;
 auto& cfg=p.config.shaderConfig;
 cfg.tevStageCount=1+pick(4);
 cfg.alphaCompare.comp0=cfg.alphaCompare.comp1=GX_ALWAYS;
 for(unsigned tc=0;tc<8;++tc) {
  auto& g=cfg.tcgs[tc];
  static constexpr GXTexGenType types[]={GX_TG_MTX2x4,GX_TG_MTX3x4,GX_TG_SRTG};
  static constexpr GXTexGenSrc others[]={GX_TG_POS,GX_TG_NRM,GX_TG_COLOR0};
  g.type=types[pick(3)];g.src=pick(3)?GXTexGenSrc(GX_TG_TEX0+tc):others[pick(3)];
  g.mtx=GX_IDENTITY;g.postMtx=GX_PTIDENTITY;g.normalize=pick(4)==0;
 }
 for(unsigned i=0;i<cfg.tevStageCount;++i) {
  auto& stage=cfg.tevStages[i];
  stage.texMapId=GXTexMapID(i);stage.texCoordId=GXTexCoordID(pick(8));
  stage.channelId=pick(2)?GX_COLOR0A0:GX_COLOR1A1;
  stage.colorPass={GX_CC_ZERO,GX_CC_TEXC,GX_CC_RASC,GX_CC_ZERO};
  stage.alphaPass={GX_CA_ZERO,GX_CA_TEXA,GX_CA_RASA,GX_CA_ZERO};
  stage.colorOp.clamp=stage.alphaOp.clamp=true;
 }
 const bool lit=pick(2);
 for(auto& ch:cfg.colorChannels) {
  static constexpr GXAttnFn attn[]={GX_AF_SPOT,GX_AF_SPEC,GX_AF_NONE};
  static constexpr GXDiffuseFn diff[]={GX_DF_NONE,GX_DF_SIGN,GX_DF_CLAMP};
  ch.lightingEnabled=lit && pick(3);ch.attnFn=attn[pick(3)];ch.diffFn=diff[pick(3)];
  ch.matSrc=pick(2)?GX_SRC_VTX:GX_SRC_REG;ch.ambSrc=pick(2)?GX_SRC_VTX:GX_SRC_REG;
 }
 p.info=build_shader_info_original(cfg);
 p.gpuVertex=true;p.gpuTexgen=pick(5)!=0;
 for(unsigned tc=0;tc<8;++tc) {
  p.texgenRows[tc]=p.postRows[tc]=-1;
  if(!p.gpuTexgen || !p.info.sampledTexCoords.test(tc))continue;
  if(cfg.tcgs[tc].type!=GX_TG_SRTG && pick(2)){p.texgenRows[tc]=int(p.texgenVectors);p.texgenVectors+=3;}
  if(pick(4)==0){p.postRows[tc]=int(p.texgenVectors);p.texgenVectors+=3;}
 }
 return p;
}
// The formats and shifts an array of integers can have (vertex.cpp configure_packed_formats).
void arrays(Pipeline& p) {
 p.packed={};
 if(pick(6)==0)return; // every attribute as floats
 const auto numeric=[&](unsigned slot,unsigned count) {
  if(pick(4)==0)return;
  p.packed.format[slot]=uint8_t(TwvFormatS16+pick(4));p.packed.count[slot]=uint8_t(count);
  p.packed.frac[slot]=int8_t(pick(3)?pick(32):0);
 };
 numeric(0,2+pick(2));numeric(11,3);
 if(p.gpuTexgen)for(unsigned tc=0;tc<8;++tc)if(p.info.sampledTexCoords.test(tc))numeric(3+tc,1+pick(2));
 p.packed.format[12]=TwvFormatU8;p.packed.count[12]=1;
 for(unsigned ch=0;ch<2;++ch)if(pick(2)){p.packed.format[1+ch]=TwvFormatU8N;p.packed.count[1+ch]=4;}
}
std::string text(const Pipeline& p,unsigned lights,uint32_t f) {
 features=f;auto s=twv::vgl::gpu_vertex_shader(p,lights);features=0;return s;
}
// Takes one "/*G2{*/...". Returns what is between the marks.
std::string cut(std::string& s,size_t from,size_t& at) {
 at=s.find("/*G2{*/",from);
 if(at==std::string::npos)return {};
 const size_t end=s.find("/*}G2*/",at);assert(end!=std::string::npos);
 const std::string inside=s.substr(at+7,end-at-7);
 s.erase(at,end+7-at);
 return inside;
}
// Without its marked sections: the scales (G2) and the uniform buffers of the split (G3).
std::string strip(std::string s) {
 for(const std::string kind:{"G2","G3"})
  for(size_t at;(at=s.find("/*"+kind+"{*/"))!=std::string::npos;) {
   const size_t end=s.find("/*}"+kind+"*/",at);assert(end!=std::string::npos);
   s.erase(at,end+7-at);
  }
 return s;
}
// What the draw digest makes of a draw whose program has this vertex shader.
uint64_t digest(const std::string& vertex) {
 static TwvVitaDrawState state{};
 state.program=1;
 twv::gpu::DrawDigest d;
 d.program_created(1,vertex.c_str(),"");
 return d.draw(state,nullptr,0,nullptr,0);
}
unsigned statements=0,constants=0;
// The text of "on" with the backend's values written in it.
std::string written(std::string s,const Pipeline& p) {
 size_t at=0;
 const std::string declared=cut(s,0,at);
 unsigned vectors=0;
 assert(std::sscanf(declared.c_str(),",uniform float4 attr_scale[%u]",&vectors)==1);
 assert(declared==fmt::format(",uniform float4 attr_scale[{}]",vectors) && vectors>=1 && vectors<=twv::vgl::AttrScaleVectors);
 float values[twv::vgl::AttrScaleVectors*4];
 std::fill(std::begin(values),std::end(values),-1.f);
 twv::vgl::attr_scales(values,p.packed.frac.data(),vectors);
 std::string block=cut(s,at,at),out;
 assert(!block.empty());
 std::set<std::string> names;
 for(size_t from=0;from<block.size();) {
  const size_t end=block.find(';',from);assert(end!=std::string::npos);
  const std::string one=block.substr(from,end-from);from=end+1;++statements;
  char name[16],again[16],c;unsigned v;
  assert(std::sscanf(one.c_str(),"%15[a-z0-9]=%15[a-z0-9]*attr_scale[%u].%c",name,again,&v,&c)==4);
  const auto part=std::string_view("xyzw").find(c);
  assert(part!=std::string_view::npos && std::string_view(name)==again && v<vectors);
  assert(one==fmt::format("{0}={0}*attr_scale[{1}].{2}",name,v,c) && names.insert(name).second);
  const float value=values[v*4+part];
  if(value==1.f)continue; // "off" writes nothing for these
  out+=fmt::format("{0}={0}*{1:.17g};",name,double(value));++constants;
 }
 assert(names.contains("position") && names.contains("normal"));
 for(unsigned tc=0;tc<8;++tc)assert(names.contains(fmt::format("tc{}",tc))==p.info.sampledTexCoords.test(tc));
 assert(s.find("attr_scale")==std::string::npos && s.find("/*G2{*/")==std::string::npos);
 if(!out.empty())s.insert(at,"/*G2{*/"+out+"/*}G2*/");
 return s;
}
void values() {
 std::set<unsigned> used;
 for(unsigned i=0;i<std::size(twv::vgl::AttrScaleSlots);++i) {
  assert(twv::vgl::attr_scale_index(twv::vgl::AttrScaleSlots[i])==i && i<twv::vgl::AttrScaleVectors*4);
  used.insert(twv::vgl::AttrScaleSlots[i]);
 }
 assert(used.size()==10 && !used.contains(1) && !used.contains(2) && !used.contains(12)); // colours, matrix index
 for(uint32_t mask=0;mask<256;++mask) {
  const unsigned n=twv::vgl::attr_scale_vectors(mask);
  assert(n>=1 && n<=twv::vgl::AttrScaleVectors);
  for(unsigned tc=0;tc<8;++tc)if(mask&(1u<<tc))assert(twv::vgl::attr_scale_index(3+tc)/4<n);
 }
 for(int frac=-128;frac<=126;++frac)for(unsigned slot=0;slot<TwvVertexAttributeCount;++slot)for(unsigned n=1;n<=3;++n) {
  int8_t fracs[TwvVertexAttributeCount]={};fracs[slot]=int8_t(frac);
  float out[13];std::fill(std::begin(out),std::end(out),-7.f);
  twv::vgl::attr_scales(out,fracs,n);
  for(unsigned i=0;i<13;++i) {
   const bool own=i<10 && twv::vgl::AttrScaleSlots[i]==slot;
   const float expected=i>=n*4?-7.f:own && frac>0?float(std::ldexp(1.0,-frac)):1.f;
   assert(std::bit_cast<uint32_t>(out[i])==std::bit_cast<uint32_t>(expected));
  }
 }
}
int main() {
 values();
 constexpr uint32_t on=TwvGpuFeatureSharedScales;
 std::set<std::string> offTexts,onTexts;
 std::map<uint64_t,std::string> digests; // one per text without its marked sections
 for(unsigned round=0;round<4000;++round) {
  auto p=material();
  const unsigned lights=p.info.lightingEnabled?pick(9):0;
  const uint32_t split=pick(2)?TwvGpuFeatureUniformSplit:0;
  std::string first;
  for(unsigned k=0;k<6;++k) {
   arrays(p);
   const auto a=text(p,lights,split),b=text(p,lights,split|on);
   assert(a.find("attr_scale")==std::string::npos);
   assert(written(b,p)==a);
   const auto bare=strip(a);
   assert(bare==strip(b) && digest(a)==digest(b));
   assert(digests.try_emplace(digest(a),bare).first->second==bare);
   if(k==0)first=b;else assert(b==first);
   offTexts.insert(a);onTexts.insert(b);
  }
 }
 assert(onTexts.size()<=4000 && offTexts.size()>onTexts.size()*3);
 std::set<std::string> bare;
 for(const auto& [value,s]:digests)bare.insert(s);
 assert(digests.size()==bare.size() && bare.size()>1000);
 assert(statements>48000 && constants>statements/4);
 std::printf("shared_scales_test: %u scale statements, %u constants put back, %zu texts become %zu\n",
             statements,constants,offTexts.size(),onTexts.size());
}
