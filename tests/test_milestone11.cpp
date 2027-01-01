// Milestone 11: texture upload/binding, EFB/XFB render texture,
// indirect + lighting seams. Synthetic only, no game data.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>
#include "gx/texture_binding.h"
using namespace bkr;
int main() {
  // Upload plan from Gabe's BP-decoded binding.
  gx_metal_texture t{};
  t.width = 64; t.height = 32; t.format = 6; t.guest_address = 0x8000;
  t.wrap_s = 1; t.wrap_t = 2; t.valid = 1;
  auto p = PlanTextureUpload(t);
  assert(p.valid && p.rgba_bytes == 64u * 32 * 4);
  assert(p.bytes_per_row == 256 && p.mip_levels == 1 && !p.filter_decoded);
  assert(p.wrap_s == SamplerWrap::kRepeat && p.wrap_t == SamplerWrap::kMirror);
  assert(p.texture_id != 0);
  gx_metal_texture t2 = t; t2.guest_address = 0x9000;
  assert(PlanTextureUpload(t2).texture_id != p.texture_id);
  gx_metal_texture bad = t; bad.width = 2048;
  assert(!PlanTextureUpload(bad).valid);
  bad = t; bad.wrap_s = 3; assert(!PlanTextureUpload(bad).valid);
  bad = t; bad.valid = 0; assert(!PlanTextureUpload(bad).valid);

  // Cache-entry match: exact buffer only.
  std::vector<uint8_t> px(p.rgba_bytes, 0x7f);
  gx_texture_cache_entry e{};
  e.guest_address = 0x8000; e.format = 6; e.width = 64; e.height = 32;
  e.rgba = px.data(); e.rgba_len = px.size(); e.valid = 1;
  assert(UploadMatchesEntry(p, e));
  e.rgba_len -= 4; assert(!UploadMatchesEntry(p, e));
  e.rgba_len = px.size(); e.width = 32; assert(!UploadMatchesEntry(p, e));

  // Binding table + stage resolve / white fallback counted.
  TextureBindingTable table; BindingStats st;
  assert(table.Bind(0, p, st) && table.bound_count() == 1);
  assert(!table.Bind(8, p, st) && st.rejected_binds == 1);
  TevStage s; s.texture = 0;
  assert(table.ResolveStage(s, st) == 0 && st.white_fallbacks == 0);
  s.texture = 3;
  assert(table.ResolveStage(s, st) == TextureBindingTable::kWhiteFallback);
  assert(st.white_fallbacks == 1);
  table.Unbind(0); s.texture = 0;
  assert(table.ResolveStage(s, st) == TextureBindingTable::kWhiteFallback);

  // EFB/XFB render textures + copies.
  auto r = PlanRenderTextures(640, 480, 2);
  assert(r.valid && r.efb_render_target && r.efb_shader_read);
  assert(r.depth_bits == 32 && r.sample_count == 1);
  assert(r.base.efb_w == 1280 && r.base.xfb_w == 640);
  assert(PlanRenderTextures(640, 480, 3).valid); assert(!PlanRenderTextures(640, 480, 4).valid);
  assert(PlanEfbCopy(r, 0x100000, 320, 240, 6, false).valid);
  assert(!PlanEfbCopy(r, 0x100001, 320, 240, 6, false).valid);  // align
  assert(!PlanEfbCopy(r, 0x100000, 641, 240, 6, false).valid);  // rect
  assert(PlanEfbCopy(r, 0, 640, 480, 0, true).valid);           // XFB

  // Indirect offset host reference.
  IndirectStage ind; ind.texmap = 1; ind.texcoord = 0;
  ind.scale_s = 0.5f; ind.scale_t = 0.25f;
  float uv[2] = {0.5f, 0.5f}; float texel[4] = {1, 0, 0, 1};
  IndirectStats ist;
  assert(ApplyIndirectOffset(ind, uv, texel, ist));
  assert(std::fabs(uv[0] - 0.75f) < 1e-6 && std::fabs(uv[1] - 0.375f) < 1e-6);
  ind.has_matrix = true;
  assert(!ApplyIndirectOffset(ind, uv, texel, ist) && ist.unsupported == 1);
  ind.has_matrix = false; ind.texmap = 8;
  assert(!ApplyIndirectOffset(ind, uv, texel, ist));

  // Lighting pack + evaluate (Gabe simplified model).
  gx_lighting_config c{};
  c.enabled = 1; c.light_mask = 0x1; c.diffuse_function = 2;
  c.ambient[0] = c.ambient[1] = c.ambient[2] = 0.25f; c.ambient[3] = 1;
  c.material[0] = c.material[1] = c.material[2] = c.material[3] = 1;
  c.lights[0].color[0] = c.lights[0].color[1] = c.lights[0].color[2] = 0.5f;
  c.lights[0].direction[2] = 2.0f;  // normalized to +z
  c.lights[0].cos_attenuation[0] = 1.0f;  // counted unsupported
  auto u = PackLighting(c);
  assert(u.valid && u.enabled && u.unsupported_attenuation == 1);
  assert(std::fabs(u.light_dir[0][2] - 1.0f) < 1e-6);
  float n[3] = {0, 0, 1}, vc[4] = {1, 1, 1, 0.8f}, out[4] = {};
  assert(EvaluateLighting(u, n, vc, out));
  assert(std::fabs(out[0] - 0.75f) < 1e-6 && std::fabs(out[3] - 0.8f) < 1e-6);
  float nback[3] = {0, 0, -1};
  assert(EvaluateLighting(u, nback, vc, out));
  assert(std::fabs(out[0] - 0.25f) < 1e-6);  // ambient only
  c.enabled = 0; auto uoff = PackLighting(c);
  assert(EvaluateLighting(uoff, n, vc, out) && out[0] == 1.0f);
  c.diffuse_function = 3; assert(!PackLighting(c).valid);
  float nzero[3] = {0, 0, 0};
  assert(!EvaluateLighting(u, nzero, vc, out));

  std::printf("milestone11 ok\n");
  return 0;
}
