// --vita-gxm-light-loop: the real vertex shader generator, with one block per light in the text (off) and one
// loop over light_row (on).
//   1. The loop written out for each light, with the names of the values the backend packs in light_row put
//      back, is the text of "off", character for character: the same operations on the same numbers, in the
//      same order.
//   2. With one lit channel the loop does not ask whether a light is for it: the plan keeps no other light.
//   3. The text of "on" does not depend on the number of lights, that of "off" does.
//   4. With no option at all, the texts are those of the public 0.9.2.
//   5. The lights added for a program with more of them than the draw (--vita-shader-wait) are for no channel, and
//      add nothing and divide by nothing whatever their channel.
// No Cg is compiled here; the emulator runs compile both and compare the pictures.
#include "vertex_text_rig.hpp"
#include <algorithm>
#include <cctype>
#include <cstring>

using twv::vgl::LightRowsOne;
using twv::vgl::LightRowsSeveral;

// A draw's lights with a different number in each place, and the name the text of "off" has for each.
struct Named {
 TwvVitaDrawState state{};
 std::map<float,std::string> names;
 explicit Named(unsigned count) {
  state.light_count=count;
  float next=1.f;
  const auto fill=[&](float (&values)[32],const char* name) {
   for(unsigned i=0;i<8;++i)for(unsigned k=0;k<4;++k) {
    values[i*4+k]=next;names[next]=fmt::format("light_{}[{}].{}",name,i,"xyzw"[k]);next+=1.f;
   }
  };
  fill(state.light_pos,"pos");fill(state.light_dir,"dir");fill(state.light_color,"color");
  fill(state.light_cos,"cos");fill(state.light_dist,"dist");
  for(unsigned ch=0;ch<4;++ch)for(unsigned i=0;i<8;++i) {
   state.light_masks[ch*8+i]=next;names[next]=fmt::format("light_masks[{}].{}",ch*2+i/4,"xyzw"[i%4]);next+=1.f;
  }
 }
};
unsigned rowsRead=0;
// "rK.SWIZZLE", row K of the light whose rows begin at `first`, as the text of "off" names it.
std::string named(const Named& n,const float* rows,unsigned first,unsigned row,const std::string& swizzle) {
 std::string base,parts;
 for(const char c:swizzle) {
  const auto k=std::string_view("xyzwrgba").find(c);assert(k!=std::string_view::npos);
  const auto found=n.names.find(rows[(first+row)*4+k%4]);assert(found!=n.names.end());
  const std::string& name=found->second;
  const auto dot=name.find('.');
  assert(base.empty() || base==name.substr(0,dot));
  base=name.substr(0,dot);
  parts+=k<4?name[dot+1]:"rgba"[std::string_view("xyzw").find(name[dot+1])];
 }
 ++rowsRead;
 return base+"."+parts;
}
// The text of "on" as "off" writes it for this many lights.
std::string written_out(std::string s,const Pipeline& p,unsigned count) {
 const unsigned lit=twv::vgl::lit_channels(p),rows=twv::vgl::light_rows(lit);
 assert((rows==LightRowsOne)==(std::popcount(lit)==1));
 const std::string declared=fmt::format(",uniform float4 light_total,uniform float4 light_row[{}]",8*rows);
 const auto at=s.find(declared);assert(at!=std::string::npos);
 s.replace(at,declared.size(),fmt::format(",uniform float4 light_pos[{0}],uniform float4 light_dir[{0}],uniform float4 light_color[{0}],"
     "uniform float4 light_cos[{0}],uniform float4 light_dist[{0}],uniform float4 light_masks[8]",count));
 const std::string total="short rows=short(light_total.x);\n";
 const auto t=s.find(total);assert(t!=std::string::npos);s.erase(t,total.size());
 const Named n(count);
 float values[8*LightRowsSeveral*4];std::fill(std::begin(values),std::end(values),-1.f);
 twv::vgl::pack_light_rows(values,n.state,rows);
 for(unsigned i=count*rows*4;i<std::size(values);++i)assert(values[i]==-1.f);
 std::string head=fmt::format("for(short l=0;l<rows;l+={}) {{\nfloat4 r0=light_row[l]",rows);
 for(unsigned k=1;k<rows;++k)head+=fmt::format(",r{0}=light_row[l+{0}]",k);
 head+=";\n";
 unsigned loops=0;
 for(size_t from;(from=s.find(head))!=std::string::npos;++loops) {
  // The loop ends at the first line that is only its bracket.
  const size_t body=from+head.size(),end=s.find("\n}\n",body);assert(end!=std::string::npos);
  const std::string block=s.substr(body,end+1-body);
  std::string out;
  for(unsigned i=0;i<count;++i) {
   std::string one;
   for(size_t k=0;k<block.size();) {
    const bool name=block[k]=='r' && k+2<block.size() && block[k+1]>='0' && block[k+1]<='9' && block[k+2]=='.' &&
        (!k || !std::isalnum(static_cast<unsigned char>(block[k-1])));
    if(!name){one+=block[k++];continue;}
    const unsigned row=unsigned(block[k+1]-'0');assert(row<rows);
    k+=3;
    std::string swizzle;
    while(k<block.size() && std::string_view("xyzwrgba").find(block[k])!=std::string_view::npos)swizzle+=block[k++];
    one+=named(n,values,i*rows,row,swizzle);
   }
   if(rows==LightRowsOne) { // the test "off" makes, always true (plans())
    assert(one.compare(0,2,"{\n")==0);
    const unsigned ch=unsigned(std::countr_zero(lit));
    one.replace(0,2,fmt::format("if(light_masks[{}].{}>0.0) {{\n",ch*2+i/4,"xyzw"[i%4]));
   }
   out+=one;
  }
  s.replace(from,end+3-from,out);
 }
 assert(loops>=1 && loops<=2 && s.find("light_row")==std::string::npos);
 return s;
}
void plans() {
 for(unsigned round=0;round<20000;++round) {
  uint32_t masks[4];for(auto& m:masks)m=pick(256);
  const unsigned enabled=pick(16);
  const auto plan=twv::vgl::compact_light_plan(masks,enabled);
  for(unsigned ch=0;ch<4;++ch)if(enabled==1u<<ch)assert(plan.masks[ch]==(1u<<plan.count)-1);
 }
}
// The shaders on a player's card are found by their text: with another one, every place already seen compiles its
// vertex shaders again, half a second each. `pinned` is the hash of 0.9.2's own generator over the same materials.
void texts_of_0_9_2() {
 constexpr uint64_t pinned=0x1debc57c87141a58ull;
 rng.seed(92);
 uint64_t hash=1469598103934665603ull;
 for(unsigned round=0;round<3000;++round) {
  const auto p=material();
  for(unsigned count=0;count<=(p.info.lightingEnabled?8u:0u);++count)
   for(const char c:text(p,count,0))hash=(hash^uint8_t(c))*1099511628211ull;
 }
 if(hash!=pinned)std::fprintf(stderr,"the default vertex texts changed: %016llx\n",(unsigned long long)hash);
 assert(hash==pinned);
 rng.seed(20261222);
}
void lights_of_a_stand_in() {
 for(unsigned round=0;round<2000;++round) {
  uint32_t masks[4];for(auto& m:masks)m=pick(256);
  const auto plan=twv::vgl::compact_light_plan(masks,pick(16));
  TwvVitaDrawState s{};s.light_count=plan.count;
  const auto fill=[&](float (&values)[32]) {for(unsigned i=0;i<plan.count*4;++i)values[i]=float(int(pick(2001))-1000)/7.f;};
  fill(s.light_pos);fill(s.light_dir);fill(s.light_color);fill(s.light_cos);fill(s.light_dist);
  for(unsigned ch=0;ch<4;++ch)twv::vgl::pack_light_mask(s.light_masks+ch*8,plan.masks[ch]);
  const auto before=s;
  const unsigned blocks=pick(9);
  twv::vgl::pad_lights(s,blocks);
  assert(s.light_count==std::max(plan.count,blocks));
  for(unsigned i=plan.count;i<blocks;++i) {
   const auto row=[&](const float* values) {return std::array<float,4>{values[i*4],values[i*4+1],values[i*4+2],values[i*4+3]};};
   const std::array<float,4> none{},one{1.f,0.f,0.f,0.f};
   assert(row(s.light_color)==none && row(s.light_pos)==none && row(s.light_dir)==none);
   assert(row(s.light_cos)==one && row(s.light_dist)==one); // attenuation 1/1
   for(unsigned ch=0;ch<4;++ch)assert(s.light_masks[ch*8+i]==0.f);
   for(auto* values:{s.light_cos,s.light_dist})values[i*4]=0.f; // back to what it was
  }
  s.light_count=before.light_count;
  assert(!std::memcmp(&s,&before,sizeof s));
 }
}
int main() {
 texts_of_0_9_2();
 lights_of_a_stand_in();
 plans();
 constexpr uint32_t on=TwvGpuFeatureLightLoop;
 std::set<std::string> offTexts,onTexts;
 unsigned lit=0,one=0,dark=0;
 for(unsigned round=0;round<4000;++round) {
  const auto p=material();
  const uint32_t scales=pick(2)?TwvGpuFeatureSharedScales:0;
  if(!p.info.lightingEnabled) { // no light in the text: nothing changes
   assert(text(p,0,scales)==text(p,0,scales|on));++dark;continue;
  }
  assert(text(p,0,scales)==text(p,0,scales|on)); // lit, but by no light
  if(!twv::vgl::lit_channels(p))continue; // no channel the material reads is lit: its plan has no light
  const auto loop=text(p,8,scales|on);
  for(unsigned count=1;count<=8;++count) {
   const auto a=text(p,count,scales);
   assert(a.find("light_row")==std::string::npos && written_out(loop,p,count)==a);
   offTexts.insert(a);
  }
  onTexts.insert(loop);++lit;one+=twv::vgl::light_rows(twv::vgl::lit_channels(p))==LightRowsOne;
 }
 assert(lit>1000 && one>100 && one<lit && dark>500 && rowsRead>100000);
 assert(offTexts.size()==onTexts.size()*8);
 std::printf("light_loop_test: %u lit materials, %u with one lit channel, %zu texts become %zu\n",lit,one,
             offTexts.size(),onTexts.size());
}
