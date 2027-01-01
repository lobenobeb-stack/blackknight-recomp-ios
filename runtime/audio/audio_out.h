// Audio output interface (milestone 1). Original, GPL-2.0-only.
// AX HLE (adapted, Dolphin-derived) pushes 48kHz stereo s16; iOS backend
// is AVAudioEngine (milestone 4). Host stub counts samples for tests.
#pragma once
#include <cstdint>
#include <cstddef>
namespace bkr {
class IAudioOut {
 public:
  virtual ~IAudioOut()=default;
  virtual bool Init(uint32_t sample_rate)=0;
  virtual void PushStereo(const int16_t* interleaved, size_t frames)=0;
  virtual void Shutdown()=0;
  virtual void SetVolume(double v) { volume_ = v < 0 ? 0 : (v > 1 ? 1 : v); }
  double volume() const { return volume_; }
  // Preferred IO buffer (m40): latency vs crackle headroom.
  virtual void SetBufferMs(uint32_t ms) {
    buffer_ms_ = ms < 5 ? 5 : (ms > 200 ? 200 : ms);
  }
  uint32_t buffer_ms() const { return buffer_ms_; }
 protected:
  double volume_ = 1.0;
  uint32_t buffer_ms_ = 50;
};
class CountingAudioOut : public IAudioOut {
 public:
  bool Init(uint32_t r) override { if(r!=48000) return false; rate=r; return true; }
  void PushStereo(const int16_t*, size_t frames) override { total_frames+=frames; }
  void Shutdown() override {}
  uint32_t rate=0; uint64_t total_frames=0;
};
} // namespace bkr
