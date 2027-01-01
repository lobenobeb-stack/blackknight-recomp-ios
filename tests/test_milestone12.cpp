// Milestone 12: encoder upload/binding execution seams, GX mip/BP
// filter decode, indirect matrix. Synthetic only, no game data.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>
#include "gx/texture_execution.h"
using namespace bkr;
static void SetBpTex(uint32_t bp[256], unsigned map, uint32_t mode0) {
  unsigned base = (map & 3u) + ((map & 4u) ? 0x20u : 0u);
  bp[0x80 + base] = mode0;
  bp[0x84 + base] = 96 << 8;  // mode1 max_lod 6.0 (m13 cap)
  bp[0x88 + base] = (64 - 1) | ((32 - 1) << 10) | (6u << 20);  // RGBA8
  bp[0x94 + base] = 0x8000 >> 5;
}
int main() {
  uint32_t bp[256] = {};
  // wrap repeat/mirror, mag linear, min HW lin_mip_lin (6), diag lod.
  // (m13 fix: BP carries TX_MIN hardware code, not GXTexFilter enum.)
  SetBpTex(bp, 0, 1 | (2 << 2) | (1 << 4) | (6 << 5) | (1 << 8));
  auto p = PlanTextureUploadBp(bp, 0);
  assert(p.valid && p.filter_decoded && p.diag_lod);
  assert(p.wrap_s == SamplerWrap::kRepeat && p.wrap_t == SamplerWrap::kMirror);
  assert(p.mag_filter == SamplerFilter::kLinear);
  assert(p.min_filter == SamplerFilter::kLinear);
  assert(p.mip_filter == SamplerFilter::kLinear);
  assert(p.mip_levels == 7);  // 64x32 full chain
  // Plain HW linear min (4): level 0 only. Near-mip-lin (2) mapping.
  SetBpTex(bp, 1, (4 << 5));
  auto p1 = PlanTextureUploadBp(bp, 1);
  assert(p1.valid && p1.mip_levels == 1 && p1.mag_filter == SamplerFilter::kNearest);
  assert(p1.min_filter == SamplerFilter::kLinear);
  SetBpTex(bp, 2, (2 << 5));
  auto p2 = PlanTextureUploadBp(bp, 2);
  assert(p2.min_filter == SamplerFilter::kNearest &&
         p2.mip_filter == SamplerFilter::kLinear && p2.mip_levels == 7);
  SetBpTex(bp, 3, (3 << 5));  // invalid HW mip mode
  assert(!PlanTextureUploadBp(bp, 3).valid);
  assert(!PlanTextureUploadBp(nullptr, 0).valid);
  assert(!PlanTextureUploadBp(bp, 8).valid);
  // Filter is identity: same texels, different filter -> different id.
  SetBpTex(bp, 0, 1 | (2 << 2) | (1 << 4) | (4 << 5));
  assert(PlanTextureUploadBp(bp, 0).texture_id != p.texture_id);
  assert(MipChainLevels(1024, 1024) == 11 && MipChainLevels(1, 1) == 1);

  // Mip chain guest layout: sequential tiled levels (RGBA8 via Gabe).
  auto chain = PlanMipChain(p);
  assert(chain.size() == 7);
  assert(chain[0].width == 64 && chain[0].height == 32);
  assert(chain[1].width == 32 && chain[1].height == 16);
  assert(chain[6].width == 1 && chain[6].height == 1);
  uint64_t off = 0;
  for (auto& lv : chain) {
    assert(lv.guest_offset == off);
    assert(lv.guest_bytes ==
           gx_texture_size(GX_RGBA8, lv.width, lv.height));
    assert(lv.rgba_bytes == uint64_t(lv.width) * lv.height * 4);
    assert(lv.bytes_per_row == lv.width * 4);
    off += lv.guest_bytes;
  }

  // Upload execution commands: allocate + 7 replaces + sampler.
  std::vector<std::vector<uint8_t>> bufs;
  std::vector<const uint8_t*> ptrs;
  std::vector<size_t> lens;
  for (auto& lv : chain) {
    bufs.emplace_back(lv.rgba_bytes, 0x55);
  }
  for (auto& b : bufs) { ptrs.push_back(b.data()); lens.push_back(b.size()); }
  UploadExecStats ust;
  auto cmds = PlanUploadExecution(p, ptrs.data(), lens.data(), 7, ust);
  assert(cmds.size() == 9 && ust.uploads == 1 && ust.levels_uploaded == 7);
  assert(cmds[0].kind == UploadCmdKind::kAllocate && cmds[0].mip_levels == 7);
  assert(cmds[1].kind == UploadCmdKind::kReplaceLevel && cmds[1].level == 0);
  assert(cmds[7].level == 6 && cmds[7].width == 1);
  assert(cmds[8].kind == UploadCmdKind::kMakeSampler);
  assert(cmds[8].lod_min == 0 && cmds[8].lod_max == 6);
  assert(cmds[8].wrap_s == SamplerWrap::kRepeat);
  // Short/missing/extra levels reject whole upload, counted.
  lens[3] -= 4;
  assert(PlanUploadExecution(p, ptrs.data(), lens.data(), 7, ust).empty());
  lens[3] += 4;
  assert(PlanUploadExecution(p, ptrs.data(), lens.data(), 6, ust).empty());
  assert(PlanUploadExecution(p, nullptr, lens.data(), 7, ust).empty());
  assert(ust.rejected == 3 && ust.uploads == 1);

  // Stage binding execution + white fallback + >8 rejected.
  TextureBindingTable table; BindingStats bst;
  assert(table.Bind(0, p, bst));
  std::vector<TevStage> stages(10);
  for (auto& stg : stages) stg.texture = 4;
  stages[0].texture = 0;
  BindingExecStats est;
  auto binds = PlanStageBindings(table, stages, est);
  assert(binds.size() == 8 && est.bound == 1 && est.white_fallbacks == 7);
  assert(est.rejected_stages == 2);
  assert(binds[0].texture_id == p.texture_id && !binds[0].white_fallback);
  assert(binds[0].sampler_key == SamplerKey(p));
  assert(binds[1].white_fallback && binds[1].texture_id == 0);

  // Indirect matrix host reference + uniform pack.
  IndirectStage ind; ind.texmap = 0; ind.texcoord = 0; ind.has_matrix = true;
  ind.matrix[0][0] = 2; ind.matrix[0][1] = 0; ind.matrix[0][2] = 1;
  ind.matrix[1][0] = 0; ind.matrix[1][1] = -1; ind.matrix[1][2] = 0;
  ind.scale_exp = 1;  // x2
  float uv[2] = {0.5f, 0.5f};
  float texel[4] = {1, 0, 0.25f, 1};  // d = (.5,-.5,.25)
  IndirectStats ist;
  assert(ApplyIndirectMatrix(ind, uv, texel, ist));
  // du=(2*.5+0+1*.25)*2=2.5 ; dv=(0+0.5+0)*2=1
  assert(std::fabs(uv[0] - 3.0f) < 1e-6 && std::fabs(uv[1] - 1.5f) < 1e-6);
  auto iu = PackIndirect(ind);
  assert(iu.valid && iu.row[0][0] == 4 && iu.row[0][3] == 1);
  ind.scale_exp = 99;
  assert(!ApplyIndirectMatrix(ind, uv, texel, ist) && ist.unsupported == 1);
  assert(!PackIndirect(ind).valid);
  ind.scale_exp = 0; ind.matrix[0][0] = NAN;
  assert(!ApplyIndirectMatrix(ind, uv, texel, ist));
  // Plain offset path still rejects matrix form (separate entry).
  ind.matrix[0][0] = 1;
  assert(!ApplyIndirectOffset(ind, uv, texel, ist));

  std::printf("milestone12 ok\n");
  return 0;
}
