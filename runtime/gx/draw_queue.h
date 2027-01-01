// GX FIFO -> draw-command queue (milestone 1, extended milestone 4).
// Original, GPL-2.0-only. Portable front-end shape: FIFO decoder (adapted
// in fork) emits DrawCmd; Metal backend consumes. Host-testable without
// Metal headers.
#pragma once
#include <cstdint>
#include <vector>
#include "msl_emitter.h"
#include "tev.h"
#include "texture_binding.h"
namespace bkr {
enum class Primitive : uint8_t { kTriangles, kTriangleStrip, kQuads, kLines };
// Interleaved vertex the Metal backend uploads: pos4 + color4 + uv2.
// The adapted GX vertex loader fills these; skeleton FIFO framing does
// not, so encoder draws only happen for commands carrying vertex data.
struct GxVertex {
  float pos[4] = {0, 0, 0, 1};
  float color[4] = {1, 1, 1, 1};
  float uv[2] = {0, 0};        // set 0 mirror (legacy readers)
  float uvs[8][2] = {};        // per-set texcoords (m17)
  float normal[4] = {0, 0, 1, 0};
  void SetUv(unsigned set, float u, float v) {
    if (set >= 8) return;
    uvs[set][0] = u; uvs[set][1] = v;
    if (set == 0) { uv[0] = u; uv[1] = v; }
  }
};
static_assert(sizeof(GxVertex) == 120, "pos16+color16+uv8+uvs64+normal16");
struct DrawCmd {
  Primitive prim = Primitive::kTriangles;
  uint64_t fifo_draw_index = 0;  // m63 stream order vs EFB copies
  uint32_t vertex_count = 0;
  VSKey vs;
  PSKey ps;
  std::vector<TevStage> tev;      // empty = default modulation stages
  uint64_t texture_id = 0;  // legacy slot-0/map-0 identity
  // Per-GX-map upload identities (milestone 13): encoder slot i
  // binds map_texture_ids[tev[i].texture]; 0 = white fallback.
  uint64_t map_texture_ids[8] = {};
  // Per-map upload plans (m35): session decodes guest texels and
  // uploads before encode; without these the encoder could only
  // white-fallback every textured draw.
  TextureUploadPlan map_texture_plans[8];
  uint8_t map_plan_mask = 0;
  // m37 per-draw GX state decoded from the BP/XF snapshot. Before
  // this the Metal encoder had no depth/blend/scissor/viewport at
  // all (painter's order, no alpha blending) and TEV register /
  // konst / fog colors were hardcoded 1.0.
  bool depth_test = false, depth_update = false;
  uint32_t depth_func = 7;       // GX compare numbering
  bool blend_enable = false, blend_subtract = false;
  uint32_t blend_src = 1, blend_dst = 0;  // GX factor numbering
  bool color_update = true, alpha_update = true;
  uint32_t cull_mode = 0;        // BP gen-mode bits 14-15
  float scissor[4] = {0, 0, 640, 528};    // x,y,w,h guest pixels
  float viewport[4] = {0, 0, 640, 480};   // x,y,w,h guest pixels
  float tev_c0[4] = {1, 1, 1, 1}, tev_c1[4] = {1, 1, 1, 1},
        tev_c2[4] = {1, 1, 1, 1};
  float konst[4] = {1, 1, 1, 1};  // stage-0 selected konst (approx)
  float fog_color[4] = {0, 0, 0, 1};
  std::vector<GxVertex> vertices; // empty until vertex loader lands
};
class DrawQueue {
 public:
  void Push(DrawCmd c) { if (c.vertex_count) cmds_.push_back(std::move(c)); }
  void Clear() { cmds_.clear(); }
  size_t size() const { return cmds_.size(); }
  uint64_t total_vertices() const {
    uint64_t n = 0;
    for (auto& c : cmds_) n += c.vertex_count;
    return n;
  }
  const std::vector<DrawCmd>& cmds() const { return cmds_; }
  // m63 ordered segment [begin,end) for EFB-copy interleaving.
  DrawQueue Subrange(size_t begin, size_t end) const {
    DrawQueue q;
    if (begin > cmds_.size()) begin = cmds_.size();
    if (end > cmds_.size()) end = cmds_.size();
    for (size_t i = begin; i < end; i++) q.cmds_.push_back(cmds_[i]);
    return q;
  }
  // Distinct pipeline keys this frame -> Metal pipeline-state cache size.
  // Full VS/PS key equality (milestone 4 fix: previously only 3 fields,
  // which undercounted distinct pipelines).
  size_t distinct_pipelines() const {
    size_t n = 0;
    for (size_t i = 0; i < cmds_.size(); i++) {
      bool seen = false;
      for (size_t j = 0; j < i; j++)
        if (cmds_[j].vs == cmds_[i].vs && cmds_[j].ps == cmds_[i].ps)
          seen = true;
      if (!seen) n++;
    }
    return n;
  }

 private:
  std::vector<DrawCmd> cmds_;
};
}  // namespace bkr
