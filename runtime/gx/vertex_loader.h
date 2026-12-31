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
      g.uv[0] = v.uv[0]; g.uv[1] = v.uv[1];
      out.vertices.push_back(g);
    }
  }
  if (out.vertices.empty()) return false;
  out.vertex_count = (uint32_t)out.vertices.size();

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
  }
  out.vs.texcoord_count = 1;
  out.ps.texture_count = 1;  // encoder binds white fallback if unbound
  // Unified identity (m12): BP plan id the encoder upload cache keys
  // on; legacy addr/format id only when no valid BP binding exists
  // (encoder then white-fallbacks, counted).
  out.texture_id = 0;
  if (rec.state.tex0_valid) {
    auto plan = PlanTextureUploadBp(snap.bp, 0);
    out.texture_id = plan.valid
        ? plan.texture_id
        : (((uint64_t)rec.state.tex0_address << 32) | rec.state.tex0_format);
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
