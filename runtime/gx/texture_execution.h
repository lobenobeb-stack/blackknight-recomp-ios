// Encoder MTLTexture upload/binding execution seams (milestone 12).
// GPL-2.0-only. Host-testable command layer the Metal encoder (.mm)
// executes verbatim: allocate descriptor, replaceRegion per mip
// level, sampler creation, per-stage fragment binding. Decisions
// (validation, fallback, counting) live here so they regression-test
// on Linux; the .mm only translates commands to Metal calls. No ISO
// importer, no game data; pixels are decoded guest texels or the
// white fallback. Invalid uploads/bindings are rejected and counted,
// never padded or faked.
#pragma once
#include <cstdint>
#include <vector>
#include "texture_binding.h"
namespace bkr {

enum class UploadCmdKind : uint8_t {
  kAllocate,      // MTLTextureDescriptor RGBA8Unorm, mip_levels, shader-read
  kReplaceLevel,  // replaceRegion level with tight RGBA8 bytes
  kMakeSampler,   // MTLSamplerState from wrap/filter/LOD clamp
};
struct UploadCommand {
  UploadCmdKind kind = UploadCmdKind::kAllocate;
  uint64_t texture_id = 0;
  uint32_t level = 0, width = 0, height = 0;
  uint32_t bytes_per_row = 0;  // tight decoded stride for replaceRegion
  uint64_t byte_count = 0;
  uint32_t mip_levels = 1;
  SamplerWrap wrap_s = SamplerWrap::kClamp, wrap_t = SamplerWrap::kClamp;
  SamplerFilter mag = SamplerFilter::kLinear, min = SamplerFilter::kLinear;
  SamplerFilter mip = SamplerFilter::kNearest;
  float lod_min = 0, lod_max = 0;  // BP LOD clamp, capped to chain (m13)
  float lod_bias = 0;              // BP lod_bias /32 (m13)
  uint32_t max_anisotropy = 1;     // BP max_aniso 1/2/4/8 (m13)
  bool lod_clamp = false;          // BP bias-clamp bit (m13)
};
struct UploadExecStats {
  uint64_t uploads = 0, rejected = 0, levels_uploaded = 0;
};

// Validate decoded level buffers against the plan and emit the exact
// command list. levels[i]/lens[i] must be the tight RGBA8 decode of
// mip level i (Gabe gx_decode_rgba8 per level); any missing/short/
// extra buffer rejects the whole upload (no partial texture).
inline std::vector<UploadCommand> PlanUploadExecution(
    const TextureUploadPlan& p, const uint8_t* const* levels,
    const size_t* lens, uint32_t level_count, UploadExecStats& st) {
  auto chain = PlanMipChain(p);
  if (!p.valid || chain.empty() || !levels || !lens ||
      level_count != p.mip_levels || chain.size() != p.mip_levels) {
    st.rejected++;
    return {};
  }
  for (uint32_t i = 0; i < level_count; i++)
    if (!levels[i] || lens[i] != chain[i].rgba_bytes) {
      st.rejected++;
      return {};
    }
  std::vector<UploadCommand> cmds;
  UploadCommand alloc;
  alloc.kind = UploadCmdKind::kAllocate;
  alloc.texture_id = p.texture_id;
  alloc.width = p.width; alloc.height = p.height;
  alloc.mip_levels = p.mip_levels;
  cmds.push_back(alloc);
  for (auto& lv : chain) {
    UploadCommand c;
    c.kind = UploadCmdKind::kReplaceLevel;
    c.texture_id = p.texture_id;
    c.level = lv.level; c.width = lv.width; c.height = lv.height;
    c.bytes_per_row = lv.bytes_per_row;
    c.byte_count = lv.rgba_bytes;
    cmds.push_back(c);
  }
  UploadCommand smp;
  smp.kind = UploadCmdKind::kMakeSampler;
  smp.texture_id = p.texture_id;
  smp.wrap_s = p.wrap_s; smp.wrap_t = p.wrap_t;
  smp.mag = p.mag_filter; smp.min = p.min_filter; smp.mip = p.mip_filter;
  // Sampler LOD window: BP min/max when decoded, capped to the
  // uploaded chain; min never exceeds max (Metal clamp order).
  float chain_max = p.mip_levels > 1 ? float(p.mip_levels - 1) : 0;
  smp.lod_max = p.lod_decoded && p.lod_max < chain_max ? p.lod_max
                                                       : chain_max;
  smp.lod_min = p.lod_decoded ? p.lod_min : 0;
  if (smp.lod_min > smp.lod_max) smp.lod_min = smp.lod_max;
  if (smp.lod_min < 0) smp.lod_min = 0;
  smp.lod_bias = p.lod_decoded ? p.lod_bias : 0;
  smp.max_anisotropy = p.lod_decoded ? p.max_anisotropy : 1;
  smp.lod_clamp = p.lod_decoded && p.lod_clamp;
  cmds.push_back(smp);
  st.uploads++;
  st.levels_uploaded += level_count;
  return cmds;
}

// Sampler cache key: wrap+filter+LOD clamp identity.
inline uint64_t SamplerKey(const TextureUploadPlan& p) {
  // LOD fields quantized back to their BP fixed-point units so the
  // key is exact, not float-hash dependent (m13).
  uint64_t k = (uint64_t)(uint8_t)p.wrap_s |
               (uint64_t)(uint8_t)p.wrap_t << 2 |
               (uint64_t)(uint8_t)p.mag_filter << 4 |
               (uint64_t)(uint8_t)p.min_filter << 5 |
               (uint64_t)(uint8_t)p.mip_filter << 6 |
               (uint64_t)p.mip_levels << 8 |
               (uint64_t)(uint32_t)(p.lod_min * 16.0f + 0.5f) << 16 |
               (uint64_t)(uint32_t)(p.lod_max * 16.0f + 0.5f) << 24 |
               (uint64_t)(uint32_t)(int32_t)(p.lod_bias * 32.0f) << 32 |
               (uint64_t)p.max_anisotropy << 40 |
               (uint64_t)(p.lod_clamp ? 1 : 0) << 44 |
               (uint64_t)(p.lod_decoded ? 1 : 0) << 45;
  return k;
}

// Per-stage fragment binding execution: for each TEV stage, the
// texture_id + sampler key the encoder binds at that fragment slot,
// or white fallback (texture_id 0, counted) when the stage's map is
// unbound. Slot order = stage order, capped at 8 fragment slots;
// stages beyond 8 are counted rejected, not silently dropped.
struct StageBinding {
  uint64_t texture_id = 0;  // 0 = white fallback texture
  uint64_t sampler_key = 0;
  bool white_fallback = true;
};
struct BindingExecStats {
  uint64_t bound = 0, white_fallbacks = 0, rejected_stages = 0;
};
inline std::vector<StageBinding> PlanStageBindings(
    const TextureBindingTable& table, const std::vector<TevStage>& stages,
    BindingExecStats& st) {
  std::vector<StageBinding> out;
  BindingStats bst;
  for (size_t i = 0; i < stages.size(); i++) {
    if (i >= 8) { st.rejected_stages++; continue; }
    int slot = table.ResolveStage(stages[i], bst);
    StageBinding b;
    if (slot >= 0) {
      const TextureUploadPlan* p = table.Slot((unsigned)slot);
      b.texture_id = p->texture_id;
      b.sampler_key = SamplerKey(*p);
      b.white_fallback = false;
      st.bound++;
    } else {
      st.white_fallbacks++;
    }
    out.push_back(b);
  }
  return out;
}
}  // namespace bkr
