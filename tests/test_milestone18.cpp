#include <cassert>
#include <cmath>
#include <cstdio>
#include "gx/texture_binding.h"
static uint32_t EncCol(float a,float b,int scale2){
  auto s11=[](float x){ int v=(int)std::lround(x*1024); return (uint32_t)(v&0x7ff); };
  return s11(a)|(s11(b)<<11)|((uint32_t)scale2<<22);
}
int main(){
  using namespace bkr; uint32_t bp[256]={};
  // Matrix0 [[0.5,-0.25,0],[0,1,-0.5]], scale_exp 2 -> s=19=0b010011
  bp[0x06]=EncCol(0.5f,0.0f,19&3); bp[0x07]=EncCol(-0.25f,1.0f,(19>>2)&3); bp[0x08]=EncCol(0.0f,-0.5f,(19>>4)&3);
  auto mx=DecodeIndirectMatrixBp(bp,0);
  assert(mx.valid&&mx.scale_exp==2&&mx.m[0][0]==0.5f&&mx.m[0][1]==-0.25f&&mx.m[1][2]==-0.5f);
  // TEV indirect stage0: ind1, fmt5bit, bias ST, matrix1, add_prev
  bp[0x10]=1|(1u<<2)|(3u<<4)|(1u<<9)|(1u<<20);
  auto ti=DecodeTevIndirectBp(bp,0);
  assert(ti.valid&&ti.ind_stage==1&&ti.format==1&&ti.bias==3&&ti.matrix==1&&ti.add_prev);
  // IREF ind1: texcoord3 texmap5; SS ind1 scale_s 2^1 scale_t 2^0
  bp[0x27]=((3u|(5u<<3))<<6); bp[0x25]=(1u<<8);
  auto ref=DecodeIndirectRefBp(bp,1);
  assert(ref.valid&&ref.texcoord==3&&ref.texmap==5&&ref.scale_s==2.0f&&ref.scale_t==1.0f);
  IndirectStage is; assert(IndirectStageFromBp(bp,0,is));
  assert(is.has_matrix&&is.texmap==5&&is.texcoord==3&&is.scale_exp==2);
  assert(TruncateIndirect(0.999f,1)==31.0f/32.0f);
  assert(TruncateIndirect(0.5f,3)==0.5f);
  // Lighting attenuation+specular
  gx_lighting_config c{}; c.enabled=1; c.light_mask=1; c.diffuse_function=2;
  c.material[0]=c.material[1]=c.material[2]=1;
  c.lights[0].color[0]=1; c.lights[0].position[2]=2;
  c.lights[0].distance_attenuation[0]=1; c.lights[0].distance_attenuation[1]=0.5f; // da=2 at dist2
  float n[3]={0,0,1},pos[3]={0,0,0},view[3]={0,0,1},vc[4]={0,0,0,1},out[4]={};
  LightingExStats st;
  assert(EvaluateLightingEx(c,n,pos,view,0,vc,out,st));
  assert(std::fabs(out[0]-0.5f)<1e-6 && st.attenuated==1);
  assert(EvaluateLightingEx(c,n,pos,view,8,vc,out,st));
  assert(out[0]>0.99f && st.specular>=1); // (1+1)/2
  std::printf("milestone18 ok\n"); return 0;
}
