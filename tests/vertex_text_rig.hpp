#pragma once
// For the tests of the vertex shader's text (shared_scales_test.cpp, light_loop_test.cpp): the real generator
// (gfx_vgl/gpu_vertex_shader.cpp) and random materials of the kind the GPU path takes. No Cg is compiled.
#define TARGET_PC 1
#include <dolphin/types.h>
#include <dolphin/gx/GXEnum.h>
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-copy"
#include <aurora/math.hpp>
#pragma GCC diagnostic pop
#include "gfx_vgl/gpu_api.h"
#include "gfx_vgl/vertex_contract.hpp"
#include "gfx_vgl/light_plan.hpp"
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
std::string text(const Pipeline& p,unsigned lights,uint32_t f) {
 features=f;auto s=twv::vgl::gpu_vertex_shader(p,lights);features=0;return s;
}
