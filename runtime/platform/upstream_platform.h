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
    if (c.internal_scale < 1 || c.internal_scale > 2) return false;
    cfg = c; initialized = true; return true;
  }
  void BeginFrame() override { frames_begun++; }
  void SubmitFIFO(const uint8_t* data, size_t size) override {
    if (data && size) { fifo_bytes += size; fifo_submits++; }
  }
  void SubmitDrawQueue(const DrawQueue& q) override {
    draw_queues++; queued_draws += q.size();
    queued_vertices += q.total_vertices();
  }
  void PresentXFB() override { presents++; }
  void Shutdown() override { initialized = false; }
  FrameStats stats() const override {
    FrameStats s; s.frames_presented = presents; return s;
  }
  RendererConfig cfg; bool initialized = false;
  uint64_t frames_begun = 0, fifo_bytes = 0, fifo_submits = 0, presents = 0;
  uint64_t draw_queues = 0, queued_draws = 0, queued_vertices = 0;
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
