// Stereo s16 ring buffer (milestone 4). Original, GPL-2.0-only.
// AX mixer pushes 48 kHz interleaved stereo; the AVAudioEngine source
// node pulls. Single-producer/single-consumer with atomic indices so the
// audio render thread never locks. Underrun yields silence, never stale
// samples; overrun drops oldest frames and counts them.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace bkr {

class AudioRing {
 public:
  explicit AudioRing(size_t capacity_frames = 48000 / 4)  // 250 ms
      : cap_(capacity_frames), buf_(capacity_frames * 2, 0) {}

  size_t capacity() const { return cap_; }
  size_t available() const {
    size_t w = write_.load(std::memory_order_acquire);
    size_t r = read_.load(std::memory_order_acquire);
    return w - r;
  }
  uint64_t dropped_frames() const { return dropped_.load(); }
  uint64_t underrun_frames() const { return underrun_.load(); }

  // Producer (game/AX thread). Returns frames accepted.
  size_t Push(const int16_t* interleaved, size_t frames) {
    if (!interleaved || frames == 0 || cap_ == 0) return 0;
    if (frames > cap_) {  // keep only the newest capacity worth
      dropped_.fetch_add(frames - cap_);
      interleaved += (frames - cap_) * 2;
      frames = cap_;
    }
    size_t w = write_.load(std::memory_order_relaxed);
    size_t r = read_.load(std::memory_order_acquire);
    if (w - r + frames > cap_) {  // drop oldest to make room
      size_t drop = (w - r + frames) - cap_;
      read_.store(r + drop, std::memory_order_release);
      dropped_.fetch_add(drop);
    }
    for (size_t i = 0; i < frames; i++) {
      size_t idx = ((w + i) % cap_) * 2;
      buf_[idx] = interleaved[i * 2];
      buf_[idx + 1] = interleaved[i * 2 + 1];
    }
    write_.store(w + frames, std::memory_order_release);
    return frames;
  }

  // Consumer (audio render thread). Always fills `frames`; silence on
  // underrun. Returns real frames copied.
  size_t Pull(int16_t* out, size_t frames) {
    if (!out || frames == 0) return 0;
    size_t r = read_.load(std::memory_order_relaxed);
    size_t w = write_.load(std::memory_order_acquire);
    size_t avail = w > r ? w - r : 0;
    size_t n = avail < frames ? avail : frames;
    for (size_t i = 0; i < n; i++) {
      size_t idx = ((r + i) % cap_) * 2;
      out[i * 2] = buf_[idx];
      out[i * 2 + 1] = buf_[idx + 1];
    }
    if (n < frames) {
      std::memset(out + n * 2, 0, (frames - n) * 2 * sizeof(int16_t));
      underrun_.fetch_add(frames - n);
    }
    read_.store(r + n, std::memory_order_release);
    return n;
  }

 private:
  size_t cap_;
  std::vector<int16_t> buf_;
  std::atomic<size_t> write_{0}, read_{0};
  std::atomic<uint64_t> dropped_{0}, underrun_{0};
};

}  // namespace bkr
