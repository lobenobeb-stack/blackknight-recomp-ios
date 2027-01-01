// Metal MVP draw planning (milestone 3, extended milestone 4). Original,
// GPL-2.0-only. Host-testable half of the Metal backend: pipeline cache
// (LRU, keyed by full VS/PS), primitive -> indexed-triangle expansion
// (counts and actual index lists), vertex ring buffer allocation.
// metal_renderer.mm executes the plan on device.
#pragma once
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>
#include "draw_queue.h"
namespace bkr {
struct PipelineKey {
  VSKey vs;
  PSKey ps;
  // m37: TEV stage contents + blend state are part of the shader /
  // pipeline identity. Before this, two draws with the same stage
  // count but different combiners shared the first compiled
  // pipeline (wrong colors past the first material).
  uint64_t tev_hash = 0;
  bool blend_enable = false, blend_subtract = false;
  uint32_t blend_src = 1, blend_dst = 0;
  bool color_update = true, alpha_update = true;
  bool operator==(const PipelineKey& o) const {
    return vs == o.vs && ps == o.ps && tev_hash == o.tev_hash &&
           blend_enable == o.blend_enable &&
           blend_subtract == o.blend_subtract &&
           blend_src == o.blend_src && blend_dst == o.blend_dst &&
           color_update == o.color_update &&
           alpha_update == o.alpha_update;
  }
};
inline uint64_t TevStagesHash(const std::vector<TevStage>& stages) {
  uint64_t h = 1469598103934665603ull;
  auto mix = [&](uint64_t v) { h ^= v; h *= 1099511628211ull; };
  mix(stages.size());
  for (const TevStage& t : stages) {
    mix((uint64_t)t.color_a | (uint64_t)t.color_b << 8 |
        (uint64_t)t.color_c << 16 | (uint64_t)t.color_d << 24 |
        (uint64_t)t.alpha_a << 32 | (uint64_t)t.alpha_b << 40 |
        (uint64_t)t.alpha_c << 48 | (uint64_t)t.alpha_d << 56);
    mix((uint64_t)t.color_op | (uint64_t)t.alpha_op << 8 |
        (uint64_t)t.color_bias << 16 | (uint64_t)t.alpha_bias << 24 |
        (uint64_t)t.color_scale << 32 | (uint64_t)t.alpha_scale << 40 |
        (uint64_t)(t.color_clamp ? 1 : 0) << 48 |
        (uint64_t)(t.alpha_clamp ? 1 : 0) << 56);
    mix((uint64_t)t.texcoord | (uint64_t)t.texture << 32);
  }
  return h;
}
struct PipelineKeyHash {
  size_t operator()(PipelineKey const& k) const noexcept {
    size_t h = k.vs.texcoord_count * 1315423911u ^ k.ps.tev_stages * 2654435761u ^
               k.ps.texture_count * 97u;
    h ^= (k.ps.alpha_test ? 1 : 0) ^ (k.ps.indirect ? 2 : 0) ^
         (k.vs.lighting ? 4 : 0) ^ (k.vs.fog ? 8 : 0) ^ (k.ps.fog ? 16 : 0);
    h ^= (size_t)k.ps.alpha_func << 8;
    h ^= (size_t)(k.ps.alpha_ref * 255.0f) << 16;
    h ^= (size_t)(k.tev_hash ^ (k.tev_hash >> 32));
    h ^= (k.blend_enable ? 0x10000 : 0) ^ (k.blend_src << 20) ^
         (k.blend_dst << 24);
    return h;
  }
};
inline PipelineKey KeyFor(const DrawCmd& c) {
  PipelineKey k{c.vs, c.ps};
  // Clamp to emitter ranges so equivalent shaders share one pipeline.
  k.vs.texcoord_count = k.vs.texcoord_count > 8 ? 8 : k.vs.texcoord_count;
  k.ps.tev_stages = k.ps.tev_stages < 1 ? 1 : k.ps.tev_stages > 16 ? 16 : k.ps.tev_stages;
  k.ps.texture_count = k.ps.texture_count > 8 ? 8 : k.ps.texture_count;
  k.tev_hash = TevStagesHash(c.tev);
  k.blend_enable = c.blend_enable;
  k.blend_subtract = c.blend_subtract;
  k.blend_src = c.blend_src;
  k.blend_dst = c.blend_dst;
  k.color_update = c.color_update;
  k.alpha_update = c.alpha_update;
  return k;
}

class PipelineCache {
 public:
  explicit PipelineCache(size_t capacity = 256) : cap_(capacity) {}
  // Returns pipeline id (0 = cache disabled/full with zero capacity);
  // compiles=true on first sight (MSL compile on device).
  uint32_t Get(const PipelineKey& k, bool* compiles) {
    bool local = false;
    if (!compiles) compiles = &local;
    auto it = map_.find(k);
    if (it != map_.end()) {
      *compiles = false;
      Touch(k);
      return it->second;
    }
    *compiles = true;
    if (cap_ == 0) return 0;
    uint32_t id = next_++;
    if (map_.size() >= cap_ && !lru_.empty()) {
      map_.erase(lru_.front());
      lru_.erase(lru_.begin());
      evictions_++;
    }
    map_[k] = id;
    lru_.push_back(k);
    compiles_++;
    return id;
  }
  size_t size() const { return map_.size(); }
  uint64_t compiles() const { return compiles_; }
  uint64_t evictions() const { return evictions_; }

 private:
  void Touch(const PipelineKey& k) {
    for (size_t i = 0; i < lru_.size(); i++)
      if (lru_[i] == k) {
        lru_.erase(lru_.begin() + i);
        break;
      }
    lru_.push_back(k);
  }
  size_t cap_;
  uint32_t next_ = 1;
  uint64_t compiles_ = 0, evictions_ = 0;
  std::unordered_map<PipelineKey, uint32_t, PipelineKeyHash> map_;
  std::vector<PipelineKey> lru_;
};

// Indexed triangles Metal will draw for a GX primitive.
inline uint32_t ExpandedIndexCount(Primitive p, uint32_t verts) {
  switch (p) {
    case Primitive::kTriangles: return (verts / 3) * 3;
    case Primitive::kTriangleStrip: return verts >= 3 ? (verts - 2) * 3 : 0;
    case Primitive::kQuads: return (verts / 4) * 6;
    case Primitive::kLines: return (verts / 2) * 2;
  }
  return 0;
}

// Actual index list (base = first vertex index in the uploaded buffer).
// Triangle strip alternates winding so facing stays consistent; quads
// split as (0,1,2)(0,2,3); lines pass through as line-list indices.
inline std::vector<uint32_t> ExpandIndices(Primitive p, uint32_t verts,
                                           uint32_t base = 0) {
  std::vector<uint32_t> out;
  out.reserve(ExpandedIndexCount(p, verts));
  switch (p) {
    case Primitive::kTriangles:
      for (uint32_t i = 0; i + 2 < verts; i += 3) {
        out.push_back(base + i);
        out.push_back(base + i + 1);
        out.push_back(base + i + 2);
      }
      break;
    case Primitive::kTriangleStrip:
      for (uint32_t i = 0; i + 2 < verts; i++) {
        if (i % 2 == 0) {
          out.push_back(base + i);
          out.push_back(base + i + 1);
          out.push_back(base + i + 2);
        } else {
          out.push_back(base + i + 1);
          out.push_back(base + i);
          out.push_back(base + i + 2);
        }
      }
      break;
    case Primitive::kQuads:
      for (uint32_t i = 0; i + 3 < verts; i += 4) {
        out.push_back(base + i);
        out.push_back(base + i + 1);
        out.push_back(base + i + 2);
        out.push_back(base + i);
        out.push_back(base + i + 2);
        out.push_back(base + i + 3);
      }
      break;
    case Primitive::kLines:
      for (uint32_t i = 0; i + 1 < verts; i += 2) {
        out.push_back(base + i);
        out.push_back(base + i + 1);
      }
      break;
  }
  return out;
}

struct PlannedDraw {
  uint32_t pipeline = 0;
  PipelineKey key;
  uint64_t texture_id = 0;
  uint32_t index_count = 0;
  uint32_t vertex_count = 0;
  Primitive prim = Primitive::kTriangles;
  bool new_pipeline = false;
  bool has_vertices = false;
};
inline std::vector<PlannedDraw> PlanFrame(const DrawQueue& q,
                                          PipelineCache& cache) {
  std::vector<PlannedDraw> out;
  for (auto& c : q.cmds()) {
    if (!ExpandedIndexCount(c.prim, c.vertex_count)) continue;
    bool comp = false;
    PlannedDraw d;
    d.key = KeyFor(c);
    d.pipeline = cache.Get(d.key, &comp);
    d.new_pipeline = comp;
    d.texture_id = c.texture_id;
    d.prim = c.prim;
    d.vertex_count = c.vertex_count;
    d.index_count = ExpandedIndexCount(c.prim, c.vertex_count);
    d.has_vertices = c.vertices.size() >= c.vertex_count && c.vertex_count > 0;
    if (d.index_count) out.push_back(d);
  }
  return out;
}

// Ring allocator for per-frame vertex/index upload (MTLBuffer, shared mode).
class RingBuffer {
 public:
  explicit RingBuffer(size_t capacity) : cap_(capacity) {}
  // 256-byte aligned offset, or SIZE_MAX if it does not fit this frame.
  size_t Alloc(size_t bytes) {
    if (bytes == 0 || bytes > cap_) return SIZE_MAX;
    size_t off = (head_ + 255) & ~size_t(255);
    if (off > cap_ || bytes > cap_ - off) return SIZE_MAX;
    head_ = off + bytes;
    return off;
  }
  void ResetFrame() { head_ = 0; }
  size_t used() const { return head_; }
  size_t capacity() const { return cap_; }

 private:
  size_t cap_, head_ = 0;
};
// m63 triple-sliced ring: one slice per in-flight command buffer
// (semaphore bounds CBs to 3). CPU writes slice N while GPU may
// still read N-1/N-2; a slice is reused only after Advance wraps,
// by which point the semaphore wait guarantees its CB finished.
// Before: single buffer ResetFrame+memcpy raced GPU reads.
class SlicedRingBuffer {
 public:
  static constexpr size_t kSlices = 3;
  explicit SlicedRingBuffer(size_t slice_capacity)
      : slice_cap_(slice_capacity) {}
  size_t slice() const { return slice_; }
  size_t slice_capacity() const { return slice_cap_; }
  // Advance to next slice and reset its allocator. Returns slice.
  size_t Advance() {
    slice_ = (slice_ + 1) % kSlices;
    rings_[slice_].ResetFrame();
    return slice_;
  }
  size_t Alloc(size_t bytes) { return rings_[slice_].Alloc(bytes); }
  size_t used() const { return rings_[slice_].used(); }

 private:
  size_t slice_cap_;
  size_t slice_ = 0;
  RingBuffer rings_[kSlices] = {RingBuffer(slice_cap_),
                                RingBuffer(slice_cap_),
                                RingBuffer(slice_cap_)};
};
}  // namespace bkr
