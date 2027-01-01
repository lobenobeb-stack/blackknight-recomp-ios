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
#include <algorithm>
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
  // BP LOD state (milestone 13): mode1 min/max LOD are 8-bit fixed
  // point /16, mode0 lod_bias is signed 8-bit /32, max_aniso is
  // 2-bit (1/2/4/8), lod_clamp is the bias-clamp bit. Defaults are
  // the undecoded-plan values (level 0 only, no bias, aniso 1).
  float lod_min = 0, lod_max = 0, lod_bias = 0;
  uint32_t max_anisotropy = 1;
  bool lod_clamp = false;
  bool lod_decoded = false;  // true only from BP mode0+mode1 (m13)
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

// BP mode0/mode1 filter+LOD decode (milestones 12-13). Mode0 low
// bits (YAGCD/WiiBrew GX texture registers; Dolphin TexMode0 layout
// cross-checked 2026-12-31): wrap_s 0-1, wrap_t 2-3, mag_filter
// bit 4 (0 near, 1 linear), min_filter bits 5-7 in HARDWARE TX_MIN
// encoding (not GXTexFilter enum order -- the SDK converts via
// GX2HWFiltConv {0,4,1,5,2,6}): bit 2 of the field = linear base,
// low 2 bits = mip mode (0 none, 1 mip_near, 2 mip_lin, 3 invalid),
// so 0 near, 1 near_mip_near, 2 near_mip_lin, 4 linear,
// 5 lin_mip_near, 6 lin_mip_lin; 3 and 7 are rejected. diag_lod
// bit 8, lod_bias bits 9-16 signed /32, pad 17-18, max_aniso
// bits 19-20 (1<<n), lod_clamp bit 21. Mode1 (0x84+map, maps 4-7
// at +0x20): min_lod bits 0-7 /16, max_lod bits 8-15 /16.
// Mip-filtered modes plan the guest mip chain capped at
// floor(max_lod)+1 levels (hardware never samples past max_lod);
// plain near/linear plan level 0 only, matching GX sampling.
inline TextureUploadPlan PlanTextureUploadBp(const uint32_t bp[256],
                                             unsigned map) {
  gx_metal_texture t{};
  if (!bp || map > 7 || gx_metal_texture_from_bp(bp, map, &t) != 0)
    return TextureUploadPlan{};
  TextureUploadPlan p = PlanTextureUpload(t);
  if (!p.valid) return p;
  unsigned base = (map & 3u) + ((map & 4u) ? 0x20u : 0u);
  uint32_t mode0 = bp[0x80 + base];
  uint32_t mode1 = bp[0x84 + base];
  unsigned minf = (mode0 >> 5) & 7u;
  unsigned mip_mode = minf & 3u;
  if (mip_mode == 3) return TextureUploadPlan{};
  p.mag_filter = (mode0 & 0x10u) ? SamplerFilter::kLinear
                                 : SamplerFilter::kNearest;
  p.min_filter = (minf & 4u) ? SamplerFilter::kLinear
                             : SamplerFilter::kNearest;
  p.mip_filter = mip_mode == 2 ? SamplerFilter::kLinear
                               : SamplerFilter::kNearest;
  p.diag_lod = (mode0 & 0x100u) != 0;
  int32_t bias_raw = (int32_t)((mode0 >> 9) & 0xffu);
  if (bias_raw & 0x80) bias_raw -= 0x100;
  p.lod_bias = bias_raw / 32.0f;
  p.max_anisotropy = 1u << ((mode0 >> 19) & 3u);
  p.lod_clamp = (mode0 & (1u << 21)) != 0;
  p.lod_min = (mode1 & 0xffu) / 16.0f;
  p.lod_max = ((mode1 >> 8) & 0xffu) / 16.0f;
  if (mip_mode != 0) {
    uint32_t by_lod = (uint32_t)p.lod_max + 1;
    uint32_t full = MipChainLevels(p.width, p.height);
    p.mip_levels = by_lod < full ? by_lod : full;
    if (p.mip_levels < 1) p.mip_levels = 1;
  } else {
    p.mip_levels = 1;
  }
  p.filter_decoded = true;
  p.lod_decoded = true;
  // Filter/LOD are part of upload identity: same texels sampled
  // differently need a distinct MTLTexture/sampler pair.
  uint64_t h = p.texture_id;
  auto mix = [&](uint64_t v) {
    for (int i = 0; i < 8; i++) { h ^= (v >> (i * 8)) & 0xff; h *= 1099511628211ull; }
  };
  mix(mode0 & 0x3fffffu); mix(mode1 & 0xffffu); mix(p.mip_levels);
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

// --- Indirect BP packed decode + attenuation/specular (m18) ---
// Layouts from public docs (concepts, no code copied): BP 0x06-0x0E
// three 2x3 indirect matrices, each column one register: 11-bit
// signed entries /1024 (row0 bits 0-10, row1 bits 11-21), scale
// exponent 6 bits split 2 per column (bits 22-23), value-17
// (libogc GX_SetIndTexMatrix encoding, mkwiiki BP page). TEV
// indirect BP 0x10+stage fields per libogc GX_SetTevIndirect:
// indstage 0-1, format 2-3, bias 4-6, alpha_sel 7-8, matrix 9-12,
// wrap_s 13-15, wrap_t 16-18, utc_lod 19, add_prev 20.
struct IndirectMatrixBp { float m[2][3] = {}; int32_t scale_exp = 0; bool valid=false; };
inline int32_t Sign11(uint32_t v){ v&=0x7ff; return v&0x400 ? (int32_t)v-0x800 : (int32_t)v; }
inline IndirectMatrixBp DecodeIndirectMatrixBp(const uint32_t bp[256], unsigned which){
  IndirectMatrixBp r; if(!bp||which>2) return r;
  uint32_t scale=0;
  for(unsigned col=0;col<3;col++){ uint32_t reg=bp[0x06+which*3+col];
    r.m[0][col]=Sign11(reg)/1024.0f; r.m[1][col]=Sign11(reg>>11)/1024.0f;
    scale |= ((reg>>22)&3u)<<(col*2); }
  r.scale_exp=(int32_t)scale-17; r.valid=true; return r;
}
struct TevIndirectBp { uint32_t ind_stage=0,format=0,bias=0,alpha_sel=0,matrix=0,wrap_s=0,wrap_t=0; bool utc_lod=false,add_prev=false,valid=false; };
inline TevIndirectBp DecodeTevIndirectBp(const uint32_t bp[256], unsigned stage){
  TevIndirectBp r; if(!bp||stage>15) return r; uint32_t v=bp[0x10+stage];
  r.ind_stage=v&3; r.format=(v>>2)&3; r.bias=(v>>4)&7; r.alpha_sel=(v>>7)&3;
  r.matrix=(v>>9)&0xf; r.wrap_s=(v>>13)&7; r.wrap_t=(v>>16)&7;
  r.utc_lod=(v>>19)&1; r.add_prev=(v>>20)&1; r.valid=true; return r;
}
// RAS1_IREF 0x27: 4 indirect stages x 6 bits (texcoord low 3,
// texmap high 3). RAS1_SS 0x25/0x26: per stage scale_s 4 bits,
// scale_t 4 bits, value = power-of-two exponent (GX_ITS_*).
struct IndirectRefBp { uint32_t texcoord=0,texmap=0; float scale_s=1,scale_t=1; bool valid=false; };
inline IndirectRefBp DecodeIndirectRefBp(const uint32_t bp[256], unsigned ind){
  IndirectRefBp r; if(!bp||ind>3) return r;
  uint32_t ref=(bp[0x27]>>(ind*6))&0x3f; r.texcoord=ref&7; r.texmap=(ref>>3)&7;
  uint32_t ss=bp[0x25+(ind/2)]>>((ind%2)*8);
  r.scale_s=std::ldexp(1.0f,(int)(ss&0xf)); r.scale_t=std::ldexp(1.0f,(int)((ss>>4)&0xf));
  r.valid=true; return r;
}
// Format truncation: GX_ITF_8/5/4/3 keep top 8/5/4/3 bits of the
// 8-bit offset component. Applied before bias/matrix in shader.
inline float TruncateIndirect(float c, uint32_t format){
  if(format>3||!std::isfinite(c)) return c;
  int bits = format==0?8:format==1?5:format==2?4:3;
  float steps=(float)(1<<bits);
  float q=std::floor(std::clamp(c,0.0f,0.99999f)*steps)/steps;
  return q;
}
// Build a ready IndirectStage from BP state for one TEV stage.
// matrix field 0=off,1-3 = matrix0-2 (5-7/9-11 are S/T variants in
// SDK numbering; counted unsupported here via valid=false).
inline bool IndirectStageFromBp(const uint32_t bp[256], unsigned tev_stage, IndirectStage& out){
  auto ti=DecodeTevIndirectBp(bp,tev_stage); if(!ti.valid) return false;
  auto ref=DecodeIndirectRefBp(bp,ti.ind_stage); if(!ref.valid) return false;
  out=IndirectStage{}; out.texmap=ref.texmap; out.texcoord=ref.texcoord;
  out.scale_s=ref.scale_s; out.scale_t=ref.scale_t; out.bias_mask=ti.bias&3;
  if(ti.matrix==0){ out.has_matrix=false; return true; }
  if(ti.matrix>3) return false;
  auto mx=DecodeIndirectMatrixBp(bp,ti.matrix-1); if(!mx.valid) return false;
  out.has_matrix=true; out.scale_exp=mx.scale_exp;
  for(int r=0;r<2;r++) for(int c=0;c<3;c++) out.matrix[r][c]=mx.m[r][c];
  return true;
}
// Lighting attenuation + specular host reference. GX attenuation:
// cos_att = max(a0 + a1*cos + a2*cos^2,0) style triples and
// distance_att = d0 + d1*dist + d2*dist^2 (XF light words, Gabe
// gx_metal decode); specular = pow(max(dot(n,half),0),shininess).
// Zero triples mean no attenuation (factor 1), matching m11 count.
struct LightingExStats{ uint64_t attenuated=0,specular=0,rejected=0; };
inline bool EvaluateLightingEx(const gx_lighting_config& c,
    const float normal[3], const float frag_pos[3], const float view_dir[3],
    float shininess, const float vertex_color[4], float out[4], LightingExStats& st){
  if(!normal||!frag_pos||!view_dir||!vertex_color||!out||!(shininess>=0&&shininess<=1024)){st.rejected++;return false;}
  auto norm=[&](const float v[3],float o[3]){ float l=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);
    if(!(l>0)||!std::isfinite(l)) return false; for(int k=0;k<3;k++)o[k]=v[k]/l; return true; };
  float n[3],vd[3]; if(!norm(normal,n)||!norm(view_dir,vd)){st.rejected++;return false;}
  if(!c.enabled){ std::memcpy(out,vertex_color,16); return true; }
  float lit[3]={c.ambient[0],c.ambient[1],c.ambient[2]};
  for(int i=0;i<8;i++){ if(!(c.light_mask&(1u<<i))) continue;
    const auto& L=c.lights[i];
    float to[3]={L.position[0]-frag_pos[0],L.position[1]-frag_pos[1],L.position[2]-frag_pos[2]};
    float dist=std::sqrt(to[0]*to[0]+to[1]*to[1]+to[2]*to[2]);
    float dir[3]; bool directional=false;
    float dl=std::sqrt(L.direction[0]*L.direction[0]+L.direction[1]*L.direction[1]+L.direction[2]*L.direction[2]);
    if(dl>0){ directional=true; for(int k=0;k<3;k++)dir[k]=L.direction[k]/dl; }
    else if(dist>0){ for(int k=0;k<3;k++)dir[k]=to[k]/dist; }
    else continue;
    float ndotl=std::clamp(n[0]*dir[0]+n[1]*dir[1]+n[2]*dir[2],0.0f,1.0f);
    if(c.diffuse_function==0) ndotl=1.0f;
    float att=1.0f;
    bool has_cos=L.cos_attenuation[0]||L.cos_attenuation[1]||L.cos_attenuation[2];
    bool has_dist=L.distance_attenuation[0]||L.distance_attenuation[1]||L.distance_attenuation[2];
    if(has_cos){ float ca=L.cos_attenuation[0]+L.cos_attenuation[1]*ndotl+L.cos_attenuation[2]*ndotl*ndotl;
      att*=std::max(ca,0.0f); st.attenuated++; }
    if(has_dist&&!directional){ float da=L.distance_attenuation[0]+L.distance_attenuation[1]*dist+L.distance_attenuation[2]*dist*dist;
      if(!(da>0)){st.rejected++;return false;} att/=da; st.attenuated++; }
    float spec=0;
    if(shininess>0){ float h[3]={dir[0]+vd[0],dir[1]+vd[1],dir[2]+vd[2]}; float hn[3];
      if(norm(h,hn)){ float ndh=std::clamp(n[0]*hn[0]+n[1]*hn[1]+n[2]*hn[2],0.0f,1.0f);
        spec=std::pow(ndh,shininess); st.specular++; } }
    for(int k=0;k<3;k++) lit[k]+=L.color[k]*att*(ndotl+spec);
  }
  for(int k=0;k<3;k++) out[k]=lit[k]*c.material[k];
  out[3]=vertex_color[3]; return true;
}
}  // namespace bkr
