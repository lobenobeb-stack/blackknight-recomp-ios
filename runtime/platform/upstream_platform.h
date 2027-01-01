// iOS platform services seam (milestone 23). GPL-2.0-only.
// Shape follows the public upstream module split (docs/UPSTREAM_MAP.md:
// platform/win32|linux fiber/window/input/audio behind runtime-facing
// interfaces; concepts only, no upstream code copied). iOS provides:
// Metal video (gx/metal_renderer), AVAudioEngine audio
// (audio/audio_out_ios), touch/GameController input (input/touch_pad),
// AAPCS64 fibers (platform/ios/fiber_arm64.S), container paths
// (platform/ios/ios_platform). No window/XInput/D3D11/XAudio/SDL, no
// ISO importer: private data arrives pre-injected in the bundle.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../audio/audio_out.h"
#include "../gx/metal_renderer.h"
#include "../input/input.h"
namespace bkr {
struct PlatformServices {
  IVideoBackend* video = nullptr;   // Metal on device, counting host stub
  IAudioOut* audio = nullptr;       // AVAudioEngine on device
  IInputSource* input = nullptr;    // touch overlay / GameController
  uint64_t (*now_nanos)() = nullptr;
  void (*log_line)(const char*) = nullptr;
  std::string documents_path;       // writable saves/logs/config
  std::string bundle_path;          // read-only injected private data
};
enum PlatformMissing : uint32_t {
  kPlatformOk = 0, kMissingVideo = 1, kMissingAudio = 2,
  kMissingInput = 4, kMissingClock = 8, kMissingPaths = 16,
};
inline uint32_t ValidatePlatformServices(const PlatformServices& p) {
  uint32_t m = kPlatformOk;
  if (!p.video) m |= kMissingVideo;
  if (!p.audio) m |= kMissingAudio;
  if (!p.input) m |= kMissingInput;
  if (!p.now_nanos) m |= kMissingClock;
  if (p.documents_path.empty() || p.bundle_path.empty()) m |= kMissingPaths;
  return m;
}
// Host/test video backend: counts, never pretends to render.
class CountingVideoBackend : public IVideoBackend {
 public:
  bool Init(void*, const RendererConfig& c) override {
    if (c.internal_scale < 1 || c.internal_scale > 3) return false;
    cfg = c; initialized = true; return true;
  }
  void BeginFrame() override { frames_begun++; }
  void SubmitFIFO(const uint8_t* data, size_t size) override {
    if (data && size) { fifo_bytes += size; fifo_submits++; }
  }
  void SubmitDrawQueue(const DrawQueue& q) override {
    draw_queues++; queued_draws += q.size();
    for (auto& c : q.cmds()) {
      event_log += "D" + std::to_string(c.fifo_draw_index) + ";";
    }
    queued_vertices += q.total_vertices();
    pending_draws += q.size();
  }
  bool UploadTexture(const TextureUploadPlan& plan,
                     const uint8_t* const*, const size_t*,
                     uint32_t levels) override {
    if (!plan.valid || !levels) return false;
    texture_uploads++; uploaded_levels += levels;
    last_texture_id = plan.texture_id;
    return true;
  }
  bool CopyEfbToXfb(const EfbCopyRequest& r,
                    XfbPixels* out = nullptr) override {
    if (!r.valid) { efb_copy_rejected++; return false; }
    efb_copies++; xfb_valid = true;
    event_log += "C;";
    if (out && emit_xfb_pixels) {
      out->width = r.width; out->height = r.height;
      out->stride_bytes = r.width * 4;
      out->bgra.assign(size_t(out->stride_bytes) * r.height, 0);
      for (size_t i = 0; i + 3 < out->bgra.size(); i += 4) {
        out->bgra[i] = xfb_b; out->bgra[i+1] = xfb_g;
        out->bgra[i+2] = xfb_r; out->bgra[i+3] = 255;
      }
      out->valid = true;
    }
    last_xfb_w = r.width; last_xfb_h = r.height;
    pending_draws = 0;  // encoded into EFB by the copy
    return true;
  }
  void PresentXFB() override {
    presents++; event_log += "P;";
    switch (DecidePresent(xfb_valid, pending_draws)) {
      case PresentKind::kXfb: xfb_presents++; break;
      case PresentKind::kFifoFallback:
        fallback_presents++; pending_draws = 0; break;
      case PresentKind::kBlankMedieval: blank_presents++; break;
    }
  }
  void SetLayer(void* layer) override {
    layer_sets++; last_layer = layer;
  }
  void Shutdown() override { initialized = false; }
  FrameStats stats() const override {
    FrameStats s; s.frames_presented = presents;
    s.texture_uploads = texture_uploads;
    s.efb_copies = efb_copies; s.efb_copy_rejected = efb_copy_rejected;
    s.xfb_presents = xfb_presents; s.blank_presents = blank_presents;
    s.fallback_presents = fallback_presents;
    s.last_xfb_w = last_xfb_w; s.last_xfb_h = last_xfb_h;
    s.pending_draws = pending_draws;
    return s;
  }
  RendererConfig cfg; bool initialized = false;
  uint64_t frames_begun = 0, fifo_bytes = 0, fifo_submits = 0, presents = 0;
  uint64_t draw_queues = 0, queued_draws = 0, queued_vertices = 0;
  uint64_t texture_uploads = 0, uploaded_levels = 0;
  uint64_t last_texture_id = 0;
  uint64_t efb_copies = 0, efb_copy_rejected = 0, xfb_presents = 0;
  uint64_t blank_presents = 0, fallback_presents = 0;
  uint64_t pending_draws = 0;
  uint32_t last_xfb_w = 0, last_xfb_h = 0;
  bool xfb_valid = false;
  uint64_t layer_sets = 0; void* last_layer = nullptr;  // m65
  std::string event_log;  // m63 ordering diagnostics (tests)
  bool emit_xfb_pixels = false;  // test opt-in readback colour
  uint8_t xfb_r = 0, xfb_g = 0, xfb_b = 0;
};
// Host/test input: scripted pad states, last one repeats.
class ScriptedInput : public IInputSource {
 public:
  std::vector<PadState> script; size_t index = 0; uint64_t polls = 0;
  PadState Poll() override {
    polls++;
    if (script.empty()) return PadState{};
    PadState p = script[index < script.size() ? index : script.size() - 1];
    if (index < script.size()) index++;
    return p;
  }
};
}  // namespace bkr
