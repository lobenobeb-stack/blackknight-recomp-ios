#include <cassert>
#include <cstdio>
#include "gx/vertex_loader.h"
int main(){
  using namespace bkr;
  GxVertex g; g.SetUv(0,0.25f,0.5f); g.SetUv(3,0.75f,0.125f);
  assert(g.uv[0]==0.25f && g.uvs[0][1]==0.5f && g.uvs[3][0]==0.75f);
  assert(sizeof(GxVertex)==120);
  // Loader: stage texcoord 2 -> texcoord_count 3, sets populated.
  gx_draw_record rec{}; rec.vertex_count=3;
  gx_metal_vertex verts[3]={};
  for(auto&v:verts){v.position[3]=1;v.color[3]=1;v.uv[0]=0.3f;v.uv[1]=0.6f;v.normal[2]=1;}
  // BP gen-mode stage count + TEV order stage0 texcoord2 enable.
  rec.state.bp[0x00]=(0u<<10); // 1 stage (check field via snapshot)
  rec.state.bp[0x28]=(2u<<3)|(1u<<6);
  DrawQueue q; VertexLoaderStats st;
  assert(LoadDraws(&rec,1,verts,3,q,st)==1);
  const DrawCmd& c=q.cmds()[0];
  assert(c.vs.texcoord_count==3);
  assert(c.vertices[0].uvs[2][0]==0.3f && c.vertices[0].normal[2]==1);
  std::printf("milestone17 ok tc=%u\n",c.vs.texcoord_count); return 0;
}
