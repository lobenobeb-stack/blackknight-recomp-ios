// Milestone 13: BP LOD decode (mode0 bias/aniso/clamp, mode1
// min/max LOD), HW TX_MIN min-filter fix, multi-map encoder
// binding identities. Synthetic only, no game data.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include "gx/texture_execution.h"
#include "gx/vertex_loader.h"
using namespace bkr;
static void SetBpTex(uint32_t bp[256], unsigned map, uint32_t mode0,
                     uint32_t mode1) {
  unsigned base = (map & 3u) + ((map & 4u) ? 0x20u : 0u);
  bp[0x80 + base] = mode0;
  bp[0x84 + base] = mode1;
  bp[0x88 + base] = (64 - 1) | ((64 - 1) << 10) | (6u << 20);  // RGBA8
  bp[0x94 + base] = (0x8000 + map * 0x1000) >> 5;
}
int main() {
  uint32_t bp[256] = {};
  // HW min-filter table: 0 near, 1 near_mip_near, 2 near_mip_lin,
  // 4 linear, 5 lin_mip_near, 6 lin_mip_lin; 3/7 invalid.
  struct Row { unsigned hw; SamplerFilter min, mip; bool mips; };
  const Row rows[] = {
      {0, SamplerFilter::kNearest, SamplerFilter::kNearest, false},
      {1, SamplerFilter::kNearest, SamplerFilter::kNearest, true},
      {2, SamplerFilter::kNearest, SamplerFilter::kLinear, true},
      {4, SamplerFilter::kLinear, SamplerFilter::kNearest, false},
      {5, SamplerFilter::kLinear, SamplerFilter::kNearest, true},
      {6, SamplerFilter::kLinear, SamplerFilter::kLinear, true},
  };
  for (auto& r : rows) {
    SetBpTex(bp, 0, (r.hw << 5), 96 << 8);  // max_lod 6
    auto p = PlanTextureUploadBp(bp, 0);
    assert(p.valid && p.min_filter == r.min && p.mip_filter == r.mip);
    assert(p.mip_levels == (r.mips ? 7u : 1u));
  }
  for (unsigned bad : {3u, 7u}) {
    SetBpTex(bp, 0, (bad << 5), 96 << 8);
    assert(!PlanTextureUploadBp(bp, 0).valid);
  }

  // LOD fields: bias -1.5 (raw -48), aniso 8 (3), clamp, diag;
  // mode1 min 0.5 (8), max 2.25 (36) caps chain at 3 levels.
  uint32_t mode0 = (6u << 5) | (1u << 8) |
                   ((uint32_t)(uint8_t)-48 << 9) | (3u << 19) |
                   (1u << 21);
  SetBpTex(bp, 0, mode0, 8 | (36 << 8));
  auto p = PlanTextureUploadBp(bp, 0);
  assert(p.valid && p.lod_decoded && p.diag_lod && p.lod_clamp);
  assert(std::fabs(p.lod_bias - (-1.5f)) < 1e-6);
  assert(p.max_anisotropy == 8);
  assert(p.lod_min == 0.5f && p.lod_max == 2.25f);
  assert(p.mip_levels == 3);  // floor(2.25)+1, not full 7
  // Positive bias + aniso 1 + no clamp; map 7 uses +0x20 regs.
  SetBpTex(bp, 7, (5u << 5) | (32u << 9), 0 | (160 << 8));
  auto p7 = PlanTextureUploadBp(bp, 7);
  assert(p7.valid && p7.lod_bias == 1.0f && p7.max_anisotropy == 1);
  assert(!p7.lod_clamp && p7.mip_levels == 7);  // max_lod 10 > chain
  // LOD is identity: same texels, different bias -> different id/key.
  SetBpTex(bp, 0, mode0 ^ (1u << 9), 8 | (36 << 8));
  auto p_alt = PlanTextureUploadBp(bp, 0);
  assert(p_alt.texture_id != p.texture_id);
  assert(SamplerKey(p_alt) != SamplerKey(p));

  // Sampler execution command carries LOD window/bias/aniso.
  auto chain = PlanMipChain(p);
  assert(chain.size() == 3);
  std::vector<std::vector<uint8_t>> bufs;
  std::vector<const uint8_t*> ptrs;
  std::vector<size_t> lens;
  for (auto& lv : chain) bufs.emplace_back(lv.rgba_bytes, 0x33);
  for (auto& b : bufs) { ptrs.push_back(b.data()); lens.push_back(b.size()); }
  UploadExecStats ust;
  auto cmds = PlanUploadExecution(p, ptrs.data(), lens.data(), 3, ust);
  assert(cmds.size() == 5 && ust.uploads == 1);
  const auto& smp = cmds.back();
  assert(smp.kind == UploadCmdKind::kMakeSampler);
  assert(smp.lod_min == 0.5f && smp.lod_max == 2.0f);  // capped to chain
  assert(smp.lod_bias == -1.5f && smp.max_anisotropy == 8 && smp.lod_clamp);
  // min > max collapses to max, never inverted for Metal.
  SetBpTex(bp, 0, (6u << 5), 80 | (16 << 8));  // min 5, max 1
  auto pinv = PlanTextureUploadBp(bp, 0);
  assert(pinv.valid && pinv.mip_levels == 2);
  auto chain2 = PlanMipChain(pinv);
  bufs.clear(); ptrs.clear(); lens.clear();
  for (auto& lv : chain2) bufs.emplace_back(lv.rgba_bytes, 0x44);
  for (auto& b : bufs) { ptrs.push_back(b.data()); lens.push_back(b.size()); }
  auto cmds2 = PlanUploadExecution(pinv, ptrs.data(), lens.data(), 2, ust);
  assert(cmds2.back().lod_min == 1.0f && cmds2.back().lod_max == 1.0f);

  // Multi-map: vertex loader carries every valid map identity and
  // sizes fragment slots to TEV stages (cap 8).
  uint32_t bp2[256] = {};
  SetBpTex(bp2, 0, (6u << 5), 96 << 8);
  SetBpTex(bp2, 2, (4u << 5), 0);
  SetBpTex(bp2, 5, (1u << 5), 32 << 8);
  gx_draw_record rec{};
  rec.vertex_count = 3;
  std::memcpy(rec.state.bp, bp2, sizeof(bp2));
  rec.state.tex0_valid = 1;
  rec.state.tex0_address = 0x8000;
  rec.state.tex0_format = 6;
  gx_metal_vertex verts[3] = {};
  for (auto& v : verts) { v.position[3] = 1; v.color[3] = 1; }
  DrawCmd cmd; VertexLoaderStats vst;
  assert(ConvertDrawRecord(rec, verts, 3, cmd, vst));
  assert(vst.maps_bound == 3 && vst.maps_unbound == 5);
  assert(cmd.map_texture_ids[0] != 0 && cmd.map_texture_ids[2] != 0 &&
         cmd.map_texture_ids[5] != 0);
  assert(cmd.map_texture_ids[1] == 0 && cmd.map_texture_ids[7] == 0);
  assert(cmd.map_texture_ids[0] != cmd.map_texture_ids[2]);
  assert(cmd.texture_id == cmd.map_texture_ids[0]);
  assert(cmd.ps.texture_count >= 1 && cmd.ps.texture_count <= 8);
  // Stage bindings resolve distinct maps to distinct identities.
  TextureBindingTable table; BindingStats bst;
  assert(table.Bind(0, PlanTextureUploadBp(bp2, 0), bst));
  assert(table.Bind(2, PlanTextureUploadBp(bp2, 2), bst));
  assert(table.Bind(5, PlanTextureUploadBp(bp2, 5), bst));
  std::vector<TevStage> stages(4);
  stages[0].texture = 0; stages[1].texture = 2;
  stages[2].texture = 5; stages[3].texture = 3;  // unbound -> white
  BindingExecStats est;
  auto binds = PlanStageBindings(table, stages, est);
  assert(binds.size() == 4 && est.bound == 3 && est.white_fallbacks == 1);
  assert(binds[0].texture_id == cmd.map_texture_ids[0]);
  assert(binds[1].texture_id == cmd.map_texture_ids[2]);
  assert(binds[2].texture_id == cmd.map_texture_ids[5]);
  assert(binds[3].white_fallback && binds[3].texture_id == 0);

  std::printf("milestone13 ok\n");
  return 0;
}
