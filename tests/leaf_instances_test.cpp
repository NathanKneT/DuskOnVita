// --vita-gxm-leaf-instances (patches/aurora/0041): the vertex shader of an instanced draw against the plain one. Both
// texts are run as C++ (tools/texgen_all_fixture.py): a vertex of the model with an instance gives what the plain
// text gives for the same vertex once the CPU has multiplied its position by the instance's matrix and put the
// instance's colour in, bit for bit: place, colours and texture coordinates.
// Then the pipeline such a draw gets (instanced_pipeline, cut out of gfx_vgl/backend.cpp).
// Run twice: without TWV_SHADER_TEXTS it writes the texts, then it is compiled with them.
#include "vertex_text_rig.hpp"
#include <cstring>

namespace twv::vgl {std::vector<Pipeline> pipelines;}
#include "instanced_pipeline.inc"

constexpr unsigned Materials=150;
float real(float range=40.f) {return (float(rng()%2000001)/1000000.f-1.f)*range;}
#ifdef TWV_SHADER_TEXTS
#include TWV_SHADER_TEXTS
unsigned long compared=0;
void equal(const float* a,const float* b,unsigned n) {
 for(unsigned i=0;i<n;++i) {
  assert(std::bit_cast<uint32_t>(a[i])==std::bit_cast<uint32_t>(b[i]));++compared;
 }
}
void compare(const Pipeline& p,unsigned index,unsigned color) {
 static TwvVitaDrawState s;
 for(auto* rows:{&s.projection[0],&s.pn_pos[0],&s.channel_mat[0],&s.channel_amb[0],&s.texgen_rows[0]}) {
  const size_t n=rows==s.projection?std::size(s.projection):rows==s.pn_pos?std::size(s.pn_pos):
      rows==s.channel_mat?std::size(s.channel_mat):rows==s.channel_amb?std::size(s.channel_amb):std::size(s.texgen_rows);
  for(size_t i=0;i<n;++i)rows[i]=real(2.f);
 }
 for(unsigned v=0;v<20;++v) {
  In model{};
  model.position={real(),real(),real()};model.normal={real(1.f),real(1.f),real(1.f)};model.pn_index=float(pick(10));
  for(auto& c:model.color)c={float(pick(256))/255.f,float(pick(256))/255.f,float(pick(256))/255.f,float(pick(256))/255.f};
  for(auto& tc:model.tc)tc={real(4.f),real(4.f),1.f};
  In moved=model;
  float m[3][4],c[4];
  for(auto& row:m){for(float& x:row)x=real(2.f);row[3]=real(20000.f);}
  for(float& x:c)x=float(pick(256))/255.f;
  model.inst_x={m[0][0],m[0][1],m[0][2],m[0][3]};model.inst_y={m[1][0],m[1][1],m[1][2],m[1][3]};
  model.inst_z={m[2][0],m[2][1],m[2][2],m[2][3]};model.inst_color={c[0],c[1],c[2],c[3]};
  // The CPU's product (C_MTXMultVec, runtime/fast_leaves.hpp).
  const auto& at=model.position;float to[3];
  for(unsigned r=0;r<3;++r)to[r]=m[r][3]+((m[r][2]*at.z)+((m[r][0]*at.x)+(m[r][1]*at.y)));
  moved.position={to[0],to[1],to[2]};
  if(color==TwvInstanceRgb0)moved.color[0]={c[0],c[1],c[2],model.color[0].w};
  else moved.color[1]={c[0],c[1],c[2],c[3]};
  const float nothing=std::nanf(""); // the plain text reads no instance, and the other colour is the vertex's
  moved.inst_x=moved.inst_y=moved.inst_z=moved.inst_color={nothing,nothing,nothing,nothing};
  Result a{},b{};
  run(index*3,moved,s,a);run(index*3+1+color,model,s,b);
  equal(&a.pos.x,&b.pos.x,4);equal(&a.color[0].x,&b.color[0].x,4);equal(&a.color[1].x,&b.color[1].x,4);
  for(unsigned tc=0;tc<8;++tc)if(p.info.sampledTexCoords.test(tc))equal(&a.tc[tc].x,&b.tc[tc].x,3);
 }
}
#endif
int main(int argc,char** argv) {
 std::FILE* texts=argc>1?std::fopen(argv[1],"w"):nullptr;
 auto& pipelines=twv::vgl::pipelines;
 unsigned made=0;
 for(unsigned index=0;index<Materials;++index) {
  Pipeline p=material();
  p.config.shaderConfig.vtxStride=uint8_t(1+index%200);
  p.packed.format[0]=TwvFormatS16;p.packedConfigured=index%2;p.drawn=true;p.vertexTraced=true;
  for(unsigned i=0;i<std::size(p.programs);++i){p.programs[i]=100+i;p.programFailures[i]=uint8_t(i);p.programRetryFrame[i]=i;}
  const auto own=uint32_t(pipelines.size());
  pipelines.push_back(p);
  // Its two instanced ones: made at the first draw, the same after it, with its state and nothing of its programs.
  const unsigned first=pick(2);
  uint32_t twin[2]{};
  for(unsigned k=0;k<2;++k) {
   const unsigned color=k?1-first:first;
   twin[color]=instanced_pipeline(own,color);
   assert(twin[color]==own+1+k && pipelines.size()==own+2+k && ++made);
  }
  assert(instanced_pipeline(own,0)==twin[0] && instanced_pipeline(own,1)==twin[1] && pipelines.size()==own+3);
  assert(pipelines[own].instanceColor==0 && pipelines[own].drawn && pipelines[own].programs[3]==103);
  for(unsigned color=0;color<2;++color) {
   const Pipeline& t=pipelines[twin[color]];
   assert(t.instanceColor==1+color && !t.instanced[0] && !t.instanced[1] && !t.drawn && !t.vertexTraced);
   for(unsigned i=0;i<std::size(t.programs);++i)assert(!t.programs[i] && !t.programFailures[i] && !t.programRetryFrame[i]);
   assert(std::memcmp(&t.config,&p.config,sizeof p.config)==0 && std::memcmp(&t.vertexLayout,&p.vertexLayout,sizeof p.vertexLayout)==0);
   assert(t.gpuVertex==p.gpuVertex && t.gpuTexgen==p.gpuTexgen && t.texgenVectors==p.texgenVectors);
   assert(t.packedConfigured==p.packedConfigured && t.packed.format[0]==TwvFormatS16);
  }
  // The texts: the plain one says nothing of instances, and the others are it with two things put in.
  p=pipelines[own];p.packed={};
  const std::string plain=text(p,0,TwvGpuFeatureTexgenAll);
  assert(plain.find("inst")==std::string::npos);
  if(texts)std::fprintf(texts,"@@ %u\n%s\n",index*3,plain.c_str());
  for(unsigned color=0;color<2;++color) {
   Pipeline t=pipelines[twin[color]];t.packed={};
   std::string with=text(t,0,TwvGpuFeatureTexgenAll);
   if(texts)std::fprintf(texts,"@@ %u\n%s\n",index*3+1+color,with.c_str());
   for(const auto& [from,to]:{std::pair{",float4 inst_x","inst_color"},std::pair{"float4 at=",";\n"}}) {
    const size_t start=with.find(from),end=with.find(to,start);
    assert(start!=std::string::npos && end!=std::string::npos);
    with.erase(start,end+std::strlen(to)-start);
   }
   assert(with==plain);
#ifdef TWV_SHADER_TEXTS
   compare(p,index,color);
#endif
  }
 }
 if(texts)assert(std::fclose(texts)==0);
#ifdef TWV_SHADER_TEXTS
 assert(compared>100000);
 std::printf("leaf_instances_test: %lu numbers of %u materials equal bit for bit, %u pipelines\n",compared,Materials,made);
#endif
}
