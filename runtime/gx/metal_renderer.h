// Metal renderer interface (milestone 4). No Metal headers here so host
// tests compile on Linux; the .mm implementation owns MTLDevice/queue,
// pipeline-state cache keyed by VSKey/PSKey, vertex/index ring buffers,
// and CAMetalLayer present. EFB render-to-texture + XFB copy land with
// the adapted GX front-end; draws currently encode to the drawable.
#pragma once
#include <cstddef>
#include <cstdint>
#include "msl_emitter.h"
#include "texture_execution.h"
#include "draw_queue.h"

namespace bkr {

struct RendererConfig {
  uint32_t internal_scale = 1;  // start 1x-2x on iPhone, upstream PC default 3x
  bool widescreen = true;
  bool vsync = true;
};
struct FrameStats {
  uint64_t frames_presented = 0;
  uint64_t draw_calls = 0;        // planned draws seen
  uint64_t encoded_draws = 0;     // draws actually encoded (had vertices)
  uint64_t pipeline_compiles = 0;
  uint64_t texture_uploads = 0;   // MTLTexture uploads executed (m12)
  uint64_t texture_binds = 0;     // fragment binds of uploaded textures
  uint64_t white_fallbacks = 0;   // binds that fell back to white
  double last_frame_ms = 0;
};

class IVideoBackend {
 public:
  virtual ~IVideoBackend() = default;
  virtual bool Init(void* metal_layer, const RendererConfig& cfg) = 0;
  virtual void BeginFrame() = 0;
  // GX FIFO bytes decoded by portable gx_fifo front-end (fork step).
  virtual void SubmitFIFO(const uint8_t* data, size_t size) = 0;
  // Decoded draws with real vertices (m26: session FIFO -> Gabe
  // gx_metal vertex loader -> here). Default counts via stats only;
  // Metal backend queues them for the next PresentXFB encode.
  virtual void SubmitDrawQueue(const DrawQueue& q) {
    (void)q;
  }
  // Upload decoded RGBA8 mip levels as an MTLTexture + sampler
  // (milestone 12 execution seam). Default: unsupported (host stub);
  // Metal backend executes PlanUploadExecution commands. Draws whose
  // texture_id matches bind it; others use counted white fallback.
  virtual bool UploadTexture(const TextureUploadPlan&,
                             const uint8_t* const*, const size_t*,
                             uint32_t) { return false; }
  virtual void PresentXFB() = 0;  // VI-paced present
  virtual void Shutdown() = 0;
  virtual FrameStats stats() const = 0;
};

// Implemented in metal_renderer.mm on Apple platforms; nullptr elsewhere.
IVideoBackend* CreateMetalRenderer();

}  // namespace bkr
