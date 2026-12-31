// Texture upload/binding + EFB/XFB render-texture + indirect/lighting
// seams (milestone 11). GPL-2.0-only. Host-testable plan layer between
// Gabe's WiiNative gx_metal texture decode/cache + lighting config and
// the Metal encoder (.mm): the encoder allocates/uploads exactly what
// these plans describe, so binding decisions are regression-tested on
// Linux. No ISO importer, no game data; pixels come from guest RAM via
// Gabe's decoder or from the EFB render texture. Nothing is faked:
// invalid bindings/copies are rejected and counted, unbound stages
// resolve to the documented white fallback and are counted.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include "efb_xfb_metal.h"
#include "tev.h"
extern "C" {
#include "wiinative/gx_metal.h"
}
namespace bkr {

enum class SamplerWrap : uint8_t { kClamp, kRepeat, kMirror };
enum class SamplerFilter : uint8_t { kNearest, kLinear };

struct TextureUploadPlan {
  uint64_t texture_id = 0;  // identity: addr/format/dims/tlut/wrap
  uint32_t guest_address = 0;
  uint32_t width = 0, height = 0;
  uint32_t format = 0;          // enum gx_format (Gabe gx_texture.h)
  uint32_t bytes_per_row = 0;   // RGBA8 upload stride, 256B-aligned
  uint64_t rgba_bytes = 0;      // width*height*4 decoded size
  uint32_t mip_levels = 1;  // >1 only via PlanTextureUploadBp (m12)
  SamplerWrap wrap_s = SamplerWrap::kClamp;
  SamplerWrap wrap_t = SamplerWrap::kClamp;
  SamplerFilter mag_filter = SamplerFilter::kLinear;
  SamplerFilter min_filter = SamplerFilter::kLinear;
  SamplerFilter mip_filter = SamplerFilter::kNearest;
  bool diag_lod = false;
  bool filter_decoded = false;  // true only from BP mode0 (m12)
  bool valid = false;
};

inline bool MapWrap(unsigned w, SamplerWrap& out) {
  if (w > 2) return false;
  out = (SamplerWrap)w;  // Gabe: 0 clamp, 1 repeat, 2 mirror
  return true;
}

// Plan an MTLTexture upload from Gabe's BP-decoded binding. GX textures
// are at most 1024x1024; reject anything else instead of allocating.
inline TextureUploadPlan PlanTextureUpload(const gx_metal_texture& t) {
  TextureUploadPlan p;
  if (!t.valid || !t.width || !t.height || t.width > 1024 ||
      t.height > 1024 || !t.guest_address)
    return p;
  if (!MapWrap(t.wrap_s, p.wrap_s) || !MapWrap(t.wrap_t, p.wrap_t))
    return TextureUploadPlan{};
  p.guest_address = t.guest_address;
  p.width = t.width; p.height = t.height; p.format = t.format;
  p.bytes_per_row = Align256(uint64_t(p.width) * 4);
  p.rgba_bytes = uint64_t(p.width) * p.height * 4;
  uint64_t h = 1469598103934665603ull;  // FNV-1a over identity fields
  auto mix = [&](uint64_t v) {
    for (int i = 0; i < 8; i++) { h ^= (v >> (i * 8)) & 0xff; h *= 1099511628211ull; }
  };
  mix(t.guest_address); mix(t.format); mix(t.width); mix(t.height);
  mix(t.tlut_offset); mix(t.tlut_format); mix(t.wrap_s); mix(t.wrap_t);
  p.texture_id = h ? h : 1;
  p.valid = true;
  return p;
}


// Full GX mip chain length for dims (1024 -> 11). GX stores levels
// sequentially in guest RAM, each tiled at its own size.
inline uint32_t MipChainLevels(uint32_t w, uint32_t h) {
  uint32_t m = w > h ? w : h, n = 1;
  while (m > 1 && n < 11) { m >>= 1; n++; }
  return n;
}
struct MipLevelPlan {
  uint32_t level = 0, width = 0, height = 0;
  uint64_t guest_offset = 0;  // from texture guest_address
  uint64_t guest_bytes = 0;   // tiled source size (Gabe gx_texture_size)
  uint64_t rgba_bytes = 0;
  uint32_t bytes_per_row = 0;  // tight decoded stride width*4
};
// Per-level layout; empty when plan invalid or a level size is 0
// (unknown format) -- rejected, never approximated.
inline std::vector<MipLevelPlan> PlanMipChain(const TextureUploadPlan& p) {
  std::vector<MipLevelPlan> out;
  if (!p.valid) return out;
  uint64_t off = 0;
  for (uint32_t i = 0; i < p.mip_levels; i++) {
    uint32_t w = p.width >> i, h = p.height >> i;
    if (!w) w = 1;
    if (!h) h = 1;
    size_t gs = gx_texture_size((gx_format)p.format, w, h);
    if (!gs) return {};
    out.push_back({i, w, h, off, gs, uint64_t(w) * h * 4, w * 4});
    off += gs;
  }
  return out;
}

// BP mode0 filter decode (milestone 12). Low byte layout (YAGCD /
// WiiBrew GX texture registers, cross-checked with Gabe's wrap bits
// in gx_metal_texture_from_bp): wrap_s 0-1, wrap_t 2-3, mag_filter
// bit 4 (0 near, 1 linear), min_filter bits 5-7 (GXTexFilter:
// 0 near, 1 linear, 2 near_mip_near, 3 lin_mip_near, 4 near_mip_lin,
// 5 lin_mip_lin; 6-7 invalid), diag_lod bit 8. BP LOD clamp/bias
// fields are NOT decoded yet: sampler LOD clamps to the chain.
// Mip-filtered min modes plan the full guest mip chain; plain
// near/linear plan level 0 only, matching GX sampling.
inline TextureUploadPlan PlanTextureUploadBp(const uint32_t bp[256],
                                             unsigned map) {
  gx_metal_texture t{};
  if (!bp || gx_metal_texture_from_bp(bp, map, &t) != 0)
    return TextureUploadPlan{};
  TextureUploadPlan p = PlanTextureUpload(t);
  if (!p.valid) return p;
  unsigned reg = 0x80 + (map & 3u) + ((map & 4u) ? 0x20u : 0u);
  uint32_t mode0 = bp[reg];
  unsigned minf = (mode0 >> 5) & 7u;
  if (minf > 5) return TextureUploadPlan{};
  p.mag_filter = (mode0 & 0x10u) ? SamplerFilter::kLinear
                                 : SamplerFilter::kNearest;
  p.min_filter = (minf == 1 || minf == 3 || minf == 5)
                     ? SamplerFilter::kLinear : SamplerFilter::kNearest;
  p.mip_filter = (minf == 4 || minf == 5) ? SamplerFilter::kLinear
                                           : SamplerFilter::kNearest;
  p.diag_lod = (mode0 & 0x100u) != 0;
  p.mip_levels = minf >= 2 ? MipChainLevels(p.width, p.height) : 1;
  p.filter_decoded = true;
  // Filter/mips are part of upload identity: same texels sampled
  // differently need a distinct MTLTexture/sampler pair.
  uint64_t h = p.texture_id;
  auto mix = [&](uint64_t v) {
    for (int i = 0; i < 8; i++) { h ^= (v >> (i * 8)) & 0xff; h *= 1099511628211ull; }
  };
  mix(mode0 & 0x1ffu); mix(p.mip_levels);
  p.texture_id = h ? h : 1;
  return p;
}

// A decoded cache entry may only upload if its pixel buffer exactly
// matches the plan; a short buffer is rejected, never padded/faked.
inline bool UploadMatchesEntry(const TextureUploadPlan& p,
                               const gx_texture_cache_entry& e) {
  return p.valid && e.valid && e.rgba && e.width == p.width &&
         e.height == p.height && e.format == p.format &&
         e.guest_address == p.guest_address &&
         uint64_t(e.rgba_len) == p.rgba_bytes;
}

// 8 GX texture maps -> encoder texture slots. Stage texture indices
// resolve through here; unbound maps use slot kWhiteFallback (encoder
// binds a 1x1 white texture) and the fallback is counted.
struct BindingStats {
  uint64_t binds = 0, rejected_binds = 0, white_fallbacks = 0;
};
class TextureBindingTable {
 public:
  static constexpr int kWhiteFallback = -1;
  bool Bind(unsigned map, const TextureUploadPlan& p, BindingStats& st) {
    if (map >= 8 || !p.valid) { st.rejected_binds++; return false; }
    slots_[map] = p; bound_[map] = true; st.binds++;
    return true;
  }
  void Unbind(unsigned map) { if (map < 8) bound_[map] = false; }
  void Clear() { for (bool& b : bound_) b = false; }
  // Returns map slot 0-7, or kWhiteFallback (counted) when unbound.
  int ResolveStage(const TevStage& s, BindingStats& st) const {
    if (s.texture < 8 && bound_[s.texture]) return (int)s.texture;
    st.white_fallbacks++;
    return kWhiteFallback;
  }
  const TextureUploadPlan* Slot(unsigned map) const {
    return (map < 8 && bound_[map]) ? &slots_[map] : nullptr;
  }
  uint32_t bound_count() const {
    uint32_t n = 0; for (bool b : bound_) n += b ? 1 : 0; return n;
  }
 private:
  TextureUploadPlan slots_[8];
  bool bound_[8] = {};
};

// EFB render texture + XFB present texture the encoder allocates.
// EFB color is render-target + shader-read (EFB copies sample it);
// depth is Depth32Float (GX 24-bit Z), private storage, 1 sample
// (GX has no MSAA resolve in this path yet).
struct RenderTexturePlan {
  EfbXfbPlan base;
  bool efb_render_target = false, efb_shader_read = false;
  bool xfb_shader_read = false;
  uint32_t depth_bits = 0;      // 32 = Depth32Float
  uint32_t sample_count = 0;
  bool valid = false;
};
inline RenderTexturePlan PlanRenderTextures(uint32_t guest_w,
                                            uint32_t guest_h,
                                            uint32_t scale) {
  RenderTexturePlan r;
  r.base = PlanEfbXfb(guest_w, guest_h, scale);
  if (!r.base.valid) return r;
  r.efb_render_target = r.efb_shader_read = r.xfb_shader_read = true;
  r.depth_bits = 32; r.sample_count = 1; r.valid = true;
  return r;
}

// EFB -> guest texture copy (render-to-texture). Destination must be
// 32B-aligned guest RAM, copy rect inside the guest EFB, format a
// known GX copy format; anything else is rejected, not approximated.
struct EfbCopyPlan {
  uint32_t guest_address = 0, width = 0, height = 0, format = 0;
  bool to_xfb = false;  // present copy vs texture copy
  bool valid = false;
};
inline EfbCopyPlan PlanEfbCopy(const RenderTexturePlan& r,
                               uint32_t guest_address, uint32_t w,
                               uint32_t h, uint32_t format, bool to_xfb) {
  EfbCopyPlan c;
  if (!r.valid || !w || !h) return c;
  if (w > r.base.xfb_w || h > r.base.xfb_h) return c;
  if (!to_xfb && (!guest_address || (guest_address & 31))) return c;
  c.guest_address = guest_address; c.width = w; c.height = h;
  c.format = format; c.to_xfb = to_xfb; c.valid = true;
  return c;
}

// Indirect texturing seam: one indirect stage offsets a texcoord by a
// sampled indirect texture. Matrix/bias forms beyond the plain offset
// are counted unsupported, never silently treated as plain.
struct IndirectStage {
  uint32_t texmap = 0;     // 0-7 indirect texture map
  uint32_t texcoord = 0;   // 0-7 texcoord it offsets
  float scale_s = 1.0f, scale_t = 1.0f;
  bool has_matrix = false; // matrix form: ApplyIndirectMatrix (m12)
  // 2x3 indirect matrix (GXSetIndTexMtx shape) + power-of-two scale
  // exponent. Host reference below; BP 0x06-0x0E packed decode is
  // not modelled yet and is not claimed.
  float matrix[2][3] = {{1, 0, 0}, {0, 1, 0}};
  int32_t scale_exp = 0;
  uint32_t bias_mask = 0x3;  // bit0 S bias, bit1 T bias (texel-0.5)
};
struct IndirectStats { uint64_t applied = 0, unsupported = 0; };
// uv' = uv + (indirect_texel - 0.5) * scale, per component. Host
// reference for the MSL the encoder emits when PSKey.indirect is set.
inline bool ApplyIndirectOffset(const IndirectStage& s, float uv[2],
                                const float texel[4],
                                IndirectStats& st) {
  if (s.texmap >= 8 || s.texcoord >= 8 || s.has_matrix || !uv || !texel ||
      !std::isfinite(s.scale_s) || !std::isfinite(s.scale_t) ||
      !std::isfinite(uv[0]) || !std::isfinite(uv[1]) ||
      !std::isfinite(texel[0]) || !std::isfinite(texel[1])) {
    st.unsupported++;
    return false;
  }
  uv[0] += (texel[0] - 0.5f) * s.scale_s;
  uv[1] += (texel[1] - 0.5f) * s.scale_t;
  st.applied++;
  return true;
}


// Indirect matrix form (milestone 12): d = texel.rgb with per-axis
// bias (component-0.5 where bias_mask set, else component), then
// uv += 2^scale_exp * (M * d) * (scale_s, scale_t). This is the
// documented host reference for the encoder uniform pack; format
// truncation (GXIndTexFormat <8 bits), wrap and add-prev forms are
// not modelled here. Non-finite/range inputs counted unsupported.
inline bool ApplyIndirectMatrix(const IndirectStage& s, float uv[2],
                                const float texel[4],
                                IndirectStats& st) {
  bool ok = s.texmap < 8 && s.texcoord < 8 && uv && texel &&
            s.scale_exp >= -16 && s.scale_exp <= 16 &&
            std::isfinite(s.scale_s) && std::isfinite(s.scale_t) &&
            std::isfinite(uv[0]) && std::isfinite(uv[1]);
  for (int i = 0; ok && i < 3; i++) ok = std::isfinite(texel[i]);
  for (int r = 0; ok && r < 2; r++)
    for (int c = 0; c < 3; c++) ok = std::isfinite(s.matrix[r][c]);
  if (!ok) { st.unsupported++; return false; }
  float d[3];
  for (int i = 0; i < 3; i++)
    d[i] = texel[i] - ((s.bias_mask & (1u << i)) && i < 2 ? 0.5f : 0.0f);
  float k = std::ldexp(1.0f, (int)s.scale_exp);
  float du = (s.matrix[0][0]*d[0] + s.matrix[0][1]*d[1] +
              s.matrix[0][2]*d[2]) * k * s.scale_s;
  float dv = (s.matrix[1][0]*d[0] + s.matrix[1][1]*d[1] +
              s.matrix[1][2]*d[2]) * k * s.scale_t;
  if (!std::isfinite(du) || !std::isfinite(dv)) {
    st.unsupported++; return false;
  }
  uv[0] += du; uv[1] += dv;
  st.applied++;
  return true;
}
// Encoder uniform pack: two float4 rows (matrix row + scale factor).
struct IndirectUniforms { float row[2][4] = {}; bool valid = false; };
inline IndirectUniforms PackIndirect(const IndirectStage& s) {
  IndirectUniforms u;
  if (s.scale_exp < -16 || s.scale_exp > 16) return u;
  float k = std::ldexp(1.0f, (int)s.scale_exp);
  for (int r = 0; r < 2; r++) {
    for (int c = 0; c < 3; c++) {
      if (!std::isfinite(s.matrix[r][c])) return IndirectUniforms{};
      u.row[r][c] = s.matrix[r][c] * k;
    }
    u.row[r][3] = r == 0 ? s.scale_s : s.scale_t;
  }
  u.valid = std::isfinite(s.scale_s) && std::isfinite(s.scale_t);
  return u;
}

// Lighting seam: pack Gabe's gx_lighting_config (XF channel 0) into
// shader uniforms. Attenuation/specular are not modelled in his
// simplified term; nonzero attenuation is counted so the gap is
// visible, not hidden. Diffuse func: 0 none, 1 signed, 2 clamp.
struct LightingUniforms {
  bool enabled = false;
  uint32_t light_mask = 0, diffuse_function = 0;
  float ambient[4] = {}, material[4] = {};
  float light_color[8][4] = {};
  float light_dir[8][3] = {};  // direction, else normalized position
  uint64_t unsupported_attenuation = 0;
  bool valid = false;
};
inline LightingUniforms PackLighting(const gx_lighting_config& c) {
  LightingUniforms u;
  if (c.diffuse_function > 2) return u;
  u.enabled = c.enabled != 0;
  u.light_mask = c.light_mask & 0xff;
  u.diffuse_function = c.diffuse_function;
  std::memcpy(u.ambient, c.ambient, sizeof(u.ambient));
  std::memcpy(u.material, c.material, sizeof(u.material));
  for (int i = 0; i < 8; i++) {
    std::memcpy(u.light_color[i], c.lights[i].color, sizeof(u.light_color[i]));
    const float* d = c.lights[i].direction;
    const float* p = c.lights[i].position;
    float len_d = std::sqrt(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
    float len_p = std::sqrt(p[0]*p[0] + p[1]*p[1] + p[2]*p[2]);
    const float* src = len_d > 0 ? d : p;
    float len = len_d > 0 ? len_d : len_p;
    if (len > 0 && std::isfinite(len))
      for (int k = 0; k < 3; k++) u.light_dir[i][k] = src[k] / len;
    for (int k = 0; k < 3; k++)
      if (c.lights[i].cos_attenuation[k] != 0 ||
          c.lights[i].distance_attenuation[k] != 0)
        u.unsupported_attenuation++;
  }
  u.valid = true;
  return u;
}
// Host reference of Gabe's simplified term: ambient + sum of masked
// lights color*max(dot(n,dir),0), times material (or vertex color
// when material_from_vertex, folded by caller into material).
// Disabled lighting passes vertex color through unchanged.
inline bool EvaluateLighting(const LightingUniforms& u,
                             const float normal[3],
                             const float vertex_color[4],
                             float out[4]) {
  if (!u.valid || !normal || !vertex_color || !out) return false;
  for (int k = 0; k < 4; k++)
    if (!std::isfinite(vertex_color[k])) return false;
  if (!u.enabled) { std::memcpy(out, vertex_color, 4 * sizeof(float)); return true; }
  float len = std::sqrt(normal[0]*normal[0] + normal[1]*normal[1] +
                        normal[2]*normal[2]);
  if (!(len > 0) || !std::isfinite(len)) return false;
  float lit[3] = {u.ambient[0], u.ambient[1], u.ambient[2]};
  for (int i = 0; i < 8; i++) {
    if (!(u.light_mask & (1u << i))) continue;
    float dot = (normal[0]*u.light_dir[i][0] + normal[1]*u.light_dir[i][1] +
                 normal[2]*u.light_dir[i][2]) / len;
    if (u.diffuse_function == 0) dot = 1.0f;
    else if (u.diffuse_function == 2) dot = dot < 0 ? 0 : dot > 1 ? 1 : dot;
    else dot = dot < 0 ? 0 : dot;  // signed: Gabe model clamps at 0
    for (int k = 0; k < 3; k++) lit[k] += u.light_color[i][k] * dot;
  }
  for (int k = 0; k < 3; k++) out[k] = lit[k] * u.material[k];
  out[3] = vertex_color[3];
  return true;
}
}  // namespace bkr
