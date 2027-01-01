// Metal renderer interface (milestone 4, real EFB/XFB present m35).
// No Metal headers here so host tests compile on Linux; the .mm
// implementation owns MTLDevice/queue, pipeline-state cache keyed by
// VSKey/PSKey, vertex/index ring buffers, EFB render texture, XFB
// copy texture, and CAMetalLayer present. Hardware model (WiiBrew
// GX Blitting Processor / Dolphin): FIFO draws -> EFB, BP 0x52 copy
// -> XFB, VI present scans XFB letterboxed. No demo geometry: no
// XFB and no queued draws = blank medieval clear only.
#pragma once
#include <cstddef>
#include <cstdint>
#include "msl_emitter.h"
#include "texture_execution.h"
#include "draw_queue.h"
#include "efb_xfb_metal.h"

namespace bkr {

struct RendererConfig {
  uint32_t internal_scale = 1;  // start 1x-2x on iPhone, upstream PC default 3x
  bool widescreen = true;
  bool vsync = true;
  uint32_t present_filter = 0;  // 0 smooth linear, 1 sharp nearest (m40)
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
  // m35 real-present diagnostics (counts only).
  uint64_t efb_copies = 0;        // BP 0x52 copies executed
  uint64_t efb_copy_rejected = 0; // invalid copy rects refused
  uint64_t xfb_presents = 0;      // VI presents of a real XFB
  uint64_t blank_presents = 0;    // no XFB/draws: medieval clear
  uint64_t fallback_presents = 0; // FIFO draws, no copy seen yet
  uint32_t last_xfb_w = 0, last_xfb_h = 0;
  uint64_t pending_draws = 0;     // queued, not yet encoded to EFB
  uint64_t warmup_pipelines = 0;  // m62 real precompiled pipelines
  uint64_t present_gated = 0;     // unchanged-XFB presents skipped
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
  // BP 0x52 EFB->XFB copy (m35): encode queued FIFO draws into the
  // EFB, copy the rect to the XFB texture, apply clear-after-copy.
  // Default: unsupported (host stub counts via stats override).
  virtual bool CopyEfbToXfb(const EfbCopyRequest&, XfbPixels* = nullptr) {
    return false;
  }
  virtual void PresentXFB() = 0;  // VI-paced present of XFB/blank
  // m65: SwiftUI may recreate the MTKView/layer while the guest
  // keeps running; re-point present at the live layer instead of
  // nextDrawable on a detached one (black screen, controls fine).
  virtual void SetLayer(void* /*metal_layer*/) {}
  // m62 shader warm-up: compile pipelines that are certain to be
  // needed (present/copy quad) during loading, return real count
  // compiled. GX TEV variants compile on first use and are
  // counted in pipeline_compiles -- never fake progress.
  virtual uint64_t WarmUpPipelines() { return 0; }
  virtual void Shutdown() = 0;
  virtual FrameStats stats() const = 0;
};

// Implemented in metal_renderer.mm on Apple platforms; nullptr elsewhere.
IVideoBackend* CreateMetalRenderer();

}  // namespace bkr
