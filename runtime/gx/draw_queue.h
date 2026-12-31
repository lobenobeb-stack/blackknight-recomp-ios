// GX FIFO -> draw-command queue (milestone 1, extended milestone 4).
// Original, GPL-2.0-only. Portable front-end shape: FIFO decoder (adapted
// in fork) emits DrawCmd; Metal backend consumes. Host-testable without
// Metal headers.
#pragma once
#include <cstdint>
#include <vector>
#include "msl_emitter.h"
#include "tev.h"
namespace bkr {
enum class Primitive : uint8_t { kTriangles, kTriangleStrip, kQuads, kLines };
// Interleaved vertex the Metal backend uploads: pos4 + color4 + uv2.
// The adapted GX vertex loader fills these; skeleton FIFO framing does
// not, so encoder draws only happen for commands carrying vertex data.
struct GxVertex {
  float pos[4] = {0, 0, 0, 1};
  float color[4] = {1, 1, 1, 1};
  float uv[2] = {0, 0};
};
struct DrawCmd {
  Primitive prim = Primitive::kTriangles;
  uint32_t vertex_count = 0;
  VSKey vs;
  PSKey ps;
  std::vector<TevStage> tev;      // empty = default modulation stages
  uint64_t texture_id = 0;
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
