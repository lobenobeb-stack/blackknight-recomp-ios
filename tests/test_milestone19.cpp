// M19 FIFO per-set texcoords: tex0/1/2 direct f32 distinct values
// through Gabe gx_fifo -> gx_metal transform -> vertex_loader.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include "gx/vertex_loader.h"
static void put32(std::vector<uint8_t>& s, uint32_t v){
  s.push_back(v>>24); s.push_back(v>>16); s.push_back(v>>8); s.push_back(v);}
static void putf(std::vector<uint8_t>& s, float f){
  uint32_t v; std::memcpy(&v,&f,4); put32(s,v);}
static void cp(std::vector<uint8_t>& s, uint8_t reg, uint32_t v){
  s.push_back(0x08); s.push_back(reg); put32(s,v);}
int main(){
  std::vector<uint8_t> s;
  cp(s,0x50,1u<<9);            // VCD_LO pos direct
  cp(s,0x60,0x15);             // VCD_HI tex0/1/2 direct
  cp(s,0x70,9u|(9u<<21));      // VAT A pos f32x3, tex0 f32x2
  cp(s,0x80,9u|(9u<<9));       // VAT B tex1, tex2 f32x2
  s.push_back(0x61); put32(s,(0x28u<<24)|((2u<<3)|(1u<<6))); // stage0 coord2
  s.push_back(0x90); s.push_back(0); s.push_back(3); // triangles, 3 verts
  const float uv[3][3][2]={{{0.1f,0.2f},{0.3f,0.4f},{0.5f,0.6f}},
                           {{0.7f,0.8f},{0.9f,1.0f},{0.11f,0.22f}},
                           {{0.33f,0.44f},{0.55f,0.66f},{0.77f,0.88f}}};
  for(int i=0;i<3;i++){
    putf(s,i-1.0f); putf(s,0); putf(s,-0.5f);
    for(int n=0;n<3;n++){ putf(s,uv[i][n][0]); putf(s,uv[i][n][1]); }
  }
  gx_fifo_state st; gx_fifo_state_init(&st);
  gx_vertex verts[3];
  auto r=gx_fifo_process(&st,s.data(),s.size(),verts,3);
  assert(r.status==GX_FIFO_OK && r.vertices==3 && r.draws==1);
  for(int i=0;i<3;i++){
    assert(verts[i].has_uv && verts[i].has_uv_mask==0x7);
    for(int n=0;n<3;n++){
      assert(verts[i].uvs[n][0]==uv[i][n][0]);
      assert(verts[i].uvs[n][1]==uv[i][n][1]);
    }
    assert(verts[i].u==uv[i][0][0] && verts[i].v==uv[i][0][1]);
    assert(verts[i].tex_matrix_index[2]==60); // identity default
  }
  gx_metal_vertex mv[3];
  gx_transform_vertices(verts,3,nullptr,nullptr,mv);
  assert(mv[1].has_uv_mask==0x7 && mv[1].uvs[2][0]==0.11f);
  gx_draw_record rec{}; rec.vertex_count=3;
  rec.state.bp[0x28]=(2u<<3)|(1u<<6);
  bkr::DrawQueue q; bkr::VertexLoaderStats vs;
  assert(bkr::LoadDraws(&rec,1,mv,3,q,vs)==1);
  assert(q.cmds()[0].vertices[2].uvs[2][0]==0.77f);
  assert(q.cmds()[0].vertices[2].uvs[1][1]==0.66f);
  assert(vs.tev_texcoord_aliased==0); // real set, no alias
  gx_fifo_state_free(&st);
  puts("milestone19 ok"); return 0;
}
