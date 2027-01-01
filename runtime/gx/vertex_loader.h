// Vertex loader -> Metal encoder bridge (milestone 10). GPL-2.0-only.
// Gabe's WiiNative gx_metal_submit_draws (runtime/wiinative/gx_metal.c,
// verbatim) decodes FIFO, transforms per-draw with snapshot matrices/
// texgen, and emits gx_draw_record + gx_metal_vertex triangles. This
// header converts those records into DrawCmd/GxVertex for the Metal
// encoder (metal_renderer.mm): expanded triangles, TEV stages decoded
// from the record's BP snapshot via his gx_tev_config_from_state,
// alpha-test/fog keys, texture identity. Nothing is faked: bad ranges
// and non-finite triangles drop counted, unrepresentable alpha logic
// is reported, not silently approximated as a pass.
#pragma once
#include <cmath>
#include <cstring>
#include <cstddef>
#include <cstdint>
#include <vector>
#include "draw_queue.h"
#include "texture_binding.h"
#include "../wiinative/gx_metal.h"

namespace bkr {

struct VertexLoaderStats {
  uint64_t draws_in = 0, draws_out = 0, vertices_out = 0;
  uint64_t dropped_bad_range = 0;
  uint64_t dropped_nonfinite_triangles = 0;
  uint64_t unsupported_tev_inputs = 0;
  uint64_t unsupported_alpha_logic = 0;
  uint64_t maps_bound = 0;       // valid BP map plans (m13)
  uint64_t maps_unbound = 0;     // maps with no valid BP binding
  uint64_t tev_order_applied = 0;  // stages w/ BP 0x28 texmap (m14)
  uint64_t tev_tex_disabled = 0;   // TEXC/TEXA but tex_enable=0
  uint64_t tev_texcoord_aliased = 0;  // stage set absent in FIFO
};

// GX color input numbering (gx_metal.h): 0 CPREV 1 APREV 2 C0 3 A0
// 4 C1 5 A1 6 C2 7 A2 8 TEXC 9 TEXA 10 RASC 11 RASA 12 ONE 13 HALF
// 14 KONST 15 ZERO.
inline bool MapTevColorIn(uint8_t in, TevColorIn& out) {
  switch (in) {
    case 0: out = TevColorIn::kPrev; return true;
    case 1: out = TevColorIn::kPrevAlpha; return true;
    case 2: out = TevColorIn::kC0; return true;
    case 3: out = TevColorIn::kC0Alpha; return true;
    case 4: out = TevColorIn::kC1; return true;
    case 5: out = TevColorIn::kC1Alpha; return true;
    case 6: out = TevColorIn::kC2; return true;
    case 7: out = TevColorIn::kC2Alpha; return true;
    case 8: out = TevColorIn::kTex; return true;
    case 9: out = TevColorIn::kTexAlpha; return true;
    case 10: out = TevColorIn::kRas; return true;
    case 11: out = TevColorIn::kRasAlpha; return true;
    case 12: out = TevColorIn::kOne; return true;
    case 13: out = TevColorIn::kHalf; return true;
    case 14: out = TevColorIn::kKonst; return true;
    case 15: out = TevColorIn::kZero; return true;
    default: return false;
  }
}
// GX alpha input numbering: 0 APREV 1 A0 2 A1 3 A2 4 TEXA 5 RASA
// 6 KONST 7 ZERO.
inline bool MapTevAlphaIn(uint8_t in, TevAlphaIn& out) {
  switch (in) {
    case 0: out = TevAlphaIn::kPrev; return true;
    case 1: out = TevAlphaIn::kC0; return true;
    case 2: out = TevAlphaIn::kC1; return true;
    case 3: out = TevAlphaIn::kC2; return true;
    case 4: out = TevAlphaIn::kTex; return true;
    case 5: out = TevAlphaIn::kRas; return true;
    case 6: out = TevAlphaIn::kKonst; return true;
    case 7: out = TevAlphaIn::kZero; return true;
    default: return false;
  }
}
inline TevBias MapTevBias(uint8_t b, VertexLoaderStats& st) {
  if (b == 1) return TevBias::kAddHalf;
  if (b == 2) return TevBias::kSubHalf;
  if (b == 3) st.unsupported_tev_inputs++;  // compare mode, unmodelled
  return TevBias::kNone;
}
inline TevScale MapTevScale(uint8_t s) {
  return s == 1 ? TevScale::k2 : s == 2 ? TevScale::k4
         : s == 3 ? TevScale::kHalf : TevScale::k1;
}

// Convert one transformed draw record. verts/total address the
// gx_metal_submit_draws output array. Returns false (counted) when
// the record range is invalid or every triangle is non-finite.
inline bool ConvertDrawRecord(const gx_draw_record& rec,
                              const gx_metal_vertex* verts, size_t total,
                              DrawCmd& out, VertexLoaderStats& st) {
  st.draws_in++;
  if (!verts || rec.vertex_count == 0 || rec.vertex_count % 3 != 0 ||
      rec.vertex_start > total || rec.vertex_count > total - rec.vertex_start) {
    st.dropped_bad_range++;
    return false;
  }
  out = DrawCmd{};
  out.fifo_draw_index = rec.stream_index;
  out.prim = Primitive::kTriangles;  // records are expanded triangles
  out.vertices.reserve(rec.vertex_count);
  for (size_t i = 0; i < rec.vertex_count; i += 3) {
    bool finite = true;
    for (size_t j = 0; j < 3; j++) {
      const gx_metal_vertex& v = verts[rec.vertex_start + i + j];
      for (float f : v.position) finite &= std::isfinite(f);
      for (float f : v.color) finite &= std::isfinite(f);
      for (float f : v.uv) finite &= std::isfinite(f);
    }
    if (!finite) { st.dropped_nonfinite_triangles++; continue; }
    for (size_t j = 0; j < 3; j++) {
      const gx_metal_vertex& v = verts[rec.vertex_start + i + j];
      GxVertex g;
      // GX clip z is [-w,0]; Metal clip z is [0,w] (gx_metal.h).
      g.pos[0] = v.position[0]; g.pos[1] = v.position[1];
      g.pos[2] = v.position[2] + v.position[3]; g.pos[3] = v.position[3];
      for (int k = 0; k < 4; k++) g.color[k] = v.color[k];
      // Per-set texcoords (m19): real FIFO sets when present;
      // absent sets alias uv0 and aliasing is counted per stage
      // below only when no vertex carried that set.
      for (unsigned s2 = 0; s2 < 8; s2++)
        if (v.has_uv_mask & (1u << s2))
          g.SetUv(s2, v.uvs[s2][0], v.uvs[s2][1]);
        else
          g.SetUv(s2, v.uv[0], v.uv[1]);
      for (int k = 0; k < 4; k++) g.normal[k] = v.normal[k];
      out.vertices.push_back(g);
    }
  }
  if (out.vertices.empty()) return false;
  out.vertex_count = (uint32_t)out.vertices.size();
  uint8_t uv_mask_union = 0;
  for (size_t i = 0; i < rec.vertex_count; i++)
    uv_mask_union |= verts[rec.vertex_start + i].has_uv_mask;

  // Per-draw TEV/pipeline state from the record snapshot (his code).
  gx_fifo_state snap;
  gx_draw_snapshot_state(&rec, &snap);
  gx_tev_config cfg;
  if (gx_tev_config_from_state(&snap, &cfg) == 0) {
    uint32_t stages = cfg.stage_count ? cfg.stage_count : 1;
    if (stages > 16) stages = 16;
    out.ps.tev_stages = stages;
    for (uint32_t s = 0; s < stages; s++) {
      const gx_tev_stage_config& c = cfg.stages[s];
      TevStage t;
      auto mapc = [&](uint8_t in, TevColorIn& dst) {
        if (!MapTevColorIn(in, dst)) st.unsupported_tev_inputs++;
      };
      auto mapa = [&](uint8_t in, TevAlphaIn& dst) {
        if (!MapTevAlphaIn(in, dst)) st.unsupported_tev_inputs++;
      };
      mapc(c.color_a, t.color_a); mapc(c.color_b, t.color_b);
      mapc(c.color_c, t.color_c); mapc(c.color_d, t.color_d);
      mapa(c.alpha_a, t.alpha_a); mapa(c.alpha_b, t.alpha_b);
      mapa(c.alpha_c, t.alpha_c); mapa(c.alpha_d, t.alpha_d);
      t.color_op = c.color_subtract ? TevOp::kSub : TevOp::kAdd;
      t.alpha_op = c.alpha_subtract ? TevOp::kSub : TevOp::kAdd;
      t.color_bias = MapTevBias(c.color_bias, st);
      t.alpha_bias = MapTevBias(c.alpha_bias, st);
      t.color_scale = MapTevScale(c.color_scale);
      t.alpha_scale = MapTevScale(c.alpha_scale);
      t.color_clamp = c.color_clamp != 0;
      t.alpha_clamp = c.alpha_clamp != 0;
      // TEV order (m14, Gabe gx_metal BP 0x28 decode): stage binds
      // its real texmap/texcoord. Disabled texmap keeps slot 0
      // identity but is counted when the stage reads TEXC/TEXA;
      // texcoord>0 aliases uv0 (GxVertex has one set), counted.
      t.texture = c.texmap;
      t.texcoord = c.texcoord;
      if (c.tex_enable) st.tev_order_applied++;
      else if (c.color_a == 8 || c.color_b == 8 || c.color_c == 8 ||
               c.color_d == 8 || c.color_a == 9 || c.color_b == 9 ||
               c.color_c == 9 || c.color_d == 9 || c.alpha_a == 4 ||
               c.alpha_b == 4 || c.alpha_c == 4 || c.alpha_d == 4)
        st.tev_tex_disabled++;
      if (c.texcoord > 0 && !(uv_mask_union & (1u << c.texcoord)))
        st.tev_texcoord_aliased++;  // set absent: uv0 alias (m19)
      out.tev.push_back(t);
    }
    // Alpha test: encoder supports one compare. Representable forms:
    // always/always (off), AND with one side always, OR with one side
    // never. Anything else is counted unsupported, never faked as pass
    // in stats (alpha_test stays off and the caller sees the count).
    const gx_alpha_test& at = cfg.alpha_test;
    auto set_alpha = [&](unsigned comp, unsigned ref) {
      out.ps.alpha_test = comp != 7;
      out.ps.alpha_func = (AlphaFunc)comp;  // GX numbering matches
      out.ps.alpha_ref = ref / 255.0f;
    };
    if (at.comp0 == 7 && at.comp1 == 7) {
      out.ps.alpha_test = false;
    } else if (at.logic == 0 && at.comp1 == 7) {
      set_alpha(at.comp0, at.ref0);
    } else if (at.logic == 0 && at.comp0 == 7) {
      set_alpha(at.comp1, at.ref1);
    } else if (at.logic == 1 && at.comp0 == 0) {
      set_alpha(at.comp1, at.ref1);
    } else if (at.logic == 1 && at.comp1 == 0) {
      set_alpha(at.comp0, at.ref0);
    } else {
      st.unsupported_alpha_logic++;
      out.ps.alpha_test = false;
    }
    out.vs.fog = out.ps.fog = cfg.fog.enabled != 0;
    out.vs.lighting = cfg.lighting.enabled != 0;
    // m37: TEV register/konst/fog colors from the snapshot config
    // (encoder previously hardcoded all of them to 1.0).
    for (int k = 0; k < 4; k++) {
      out.tev_c0[k] = cfg.reg_color[1][k];
      out.tev_c1[k] = cfg.reg_color[2][k];
      out.tev_c2[k] = cfg.reg_color[3][k];
      out.fog_color[k] = k < 3 ? cfg.fog.color[k] : 1.0f;
    }
    if (cfg.stage_count) {
      // kcsel 0-7 = K0-K3 rgb variants, 8-11 alpha; approximate
      // with the selected konst register (documented in STATUS).
      unsigned sel = cfg.stages[0].kcsel & 3;
      for (int k = 0; k < 4; k++) out.konst[k] = cfg.konst[sel][k];
    }
  }
  // m37 BP depth/blend/cull/scissor + XF viewport decode.
  {
    uint32_t zmode = snap.bp[0x40];
    out.depth_test = (zmode & 1u) != 0;
    out.depth_func = (zmode >> 1) & 7u;
    out.depth_update = (zmode & 0x10u) != 0;
    // m65 CMODE0 (BP 0x41) correct fields, matching
    // gx_metal_pipeline_from_bp: color upd bit3, alpha bit4,
    // dst 5-7, src 8-10, subtract bit11. Shifted decode made
    // blended draws black; BP 0x43 is dst-alpha, not write mask
    // (nonzero there zeroed the Metal write mask = invisible).
    uint32_t blend = snap.bp[0x41];
    out.blend_enable = (blend & 1u) != 0;
    out.color_update = (blend & 0x08u) != 0;
    out.alpha_update = (blend & 0x10u) != 0;
    out.blend_dst = (blend >> 5) & 7u;
    out.blend_src = (blend >> 8) & 7u;
    out.blend_subtract = (blend & 0x800u) != 0;
    out.cull_mode = (snap.bp[0x00] >> 14) & 3u;
    // m65: use Gabe's gx_decode_scissor (x in high 12 bits;
    // local decode transposed x/y, cutting right 160px).
    if (snap.bp[0x20] || snap.bp[0x21]) {
      int x0=0,y0=0,x1=0,y1=0;
      gx_decode_scissor(snap.bp[0x20], snap.bp[0x21], snap.bp[0x22],
                        &x0, &y0, &x1, &y1, nullptr, nullptr);
      if (x1 >= x0 && y1 >= y0) {
        out.scissor[0] = x0 < 0 ? 0 : (float)x0;
        out.scissor[1] = y0 < 0 ? 0 : (float)y0;
        out.scissor[2] = (float)(x1 - x0 + 1);
        out.scissor[3] = (float)(y1 - y0 + 1);
      }
    }
    auto xf_f = [&](int idx) {
      float f;
      uint32_t u = snap.xf[0x1000 + idx];
      std::memcpy(&f, &u, 4);
      return f;
    };
    // m65: XF viewport raw[1] is -height/2, so ht>0 never passed
    // and viewport stayed default. Use gx_decode_viewport.
    float raw[6];
    for (int i = 0; i < 6; i++) raw[i] = xf_f(0x1A + i);
    if (raw[0] > 0 && raw[1] < 0 && std::isfinite(raw[0]) &&
        std::isfinite(raw[1]) && std::isfinite(raw[3]) &&
        std::isfinite(raw[4])) {
      gx_decode_viewport(raw, &out.viewport[0], &out.viewport[1],
                         &out.viewport[2], &out.viewport[3]);
    }
  }
  uint32_t tc = 1;
  for (auto& t : out.tev) if (t.texcoord + 1 > tc) tc = t.texcoord + 1;
  out.vs.texcoord_count = tc > 8 ? 8 : tc;
  // Encoder fragment slots = TEV stages (cap 8, m13 multi-map);
  // slot i binds map tev[i].texture, now the real BP 0x28 texmap
  // (m14). Every valid map identity is carried for the cache.
  uint32_t slots = out.tev.empty() ? 1 : (uint32_t)out.tev.size();
  out.ps.texture_count = slots > 8 ? 8 : slots;
  // Unified identity (m12/m13): BP plan id per map, the encoder
  // upload cache keys on it; legacy addr/format id only for map 0
  // when no valid BP binding exists (white fallback, counted).
  out.texture_id = 0;
  for (unsigned map = 0; map < 8; map++) {
    auto plan = PlanTextureUploadBp(snap.bp, map);
    if (plan.valid) {
      out.map_texture_ids[map] = plan.texture_id;
      out.map_texture_plans[map] = plan;
      out.map_plan_mask |= (uint8_t)(1u << map);
      st.maps_bound++;
    } else {
      st.maps_unbound++;
    }
  }
  if (out.map_texture_ids[0]) {
    out.texture_id = out.map_texture_ids[0];
  } else if (rec.state.tex0_valid) {
    out.texture_id =
        ((uint64_t)rec.state.tex0_address << 32) | rec.state.tex0_format;
  }
  st.draws_out++;
  st.vertices_out += out.vertex_count;
  return true;
}

inline size_t LoadDraws(const gx_draw_record* records, size_t record_count,
                        const gx_metal_vertex* verts, size_t total,
                        DrawQueue& queue, VertexLoaderStats& st) {
  size_t loaded = 0;
  if (!records) return 0;
  for (size_t i = 0; i < record_count; i++) {
    DrawCmd cmd;
    if (ConvertDrawRecord(records[i], verts, total, cmd, st)) {
      queue.Push(std::move(cmd));
      loaded++;
    }
  }
  return loaded;
}

// Full chunk path: Gabe's FIFO decode+transform -> encoder queue.
// Scratch buffers are caller-owned and reused across chunks. Returns
// false only on bad arguments; FIFO status/drops ride in `draw`.
inline bool SubmitFifoChunk(gx_fifo_state* state, const uint8_t* bytes,
                            size_t length, DrawQueue& queue,
                            std::vector<gx_vertex>& scratch,
                            std::vector<gx_metal_vertex>& transformed,
                            std::vector<gx_draw_record>& records,
                            gx_metal_draw& draw, VertexLoaderStats& st) {
  if (!state || (!bytes && length)) return false;
  if (scratch.empty()) scratch.resize(65536);
  if (transformed.size() < scratch.size()) transformed.resize(scratch.size());
  if (records.empty()) records.resize(1024);
  size_t record_count = 0;
  if (gx_metal_submit_draws(state, bytes, length, nullptr, nullptr,
                            scratch.data(), transformed.data(),
                            transformed.size(), records.data(),
                            records.size(), &record_count, &draw) != 0)
    return false;
  LoadDraws(records.data(), record_count, transformed.data(), draw.vertices,
            queue, st);
  return true;
}

}  // namespace bkr
