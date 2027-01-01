// AI DMA + 32kHz->48kHz SRC (milestone 15). Original, GPL-2.0-only.
// Behavioural reference (concepts, no code copied): Dolphin project
// documentation/write-ups describe GC/Wii audio as DSP/AX mixing at
// 32 kHz, the Audio Interface DMA feeding a small FIFO 32 bytes at a
// time (8 stereo s16 frames, a 4 kHz cadence), and a hardware sample
// rate converter 32 kHz -> 48 kHz before the DAC. Sources:
// delroth.net/posts/emulating-gamecube-audio-dolphin/ and Dolphin
// (GPLv2+) HW/DSP + AudioCommon/Mixer descriptions. Our previous
// mixer jumped straight to 48 kHz; this models the real chain:
// AX 32 kHz -> AI DMA blocks -> SRC -> 48 kHz ring/AVAudioEngine.
// No ISO importer, no game audio data here.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace bkr {

struct AiDma {
  static constexpr uint32_t kInputRate = 32000;
  static constexpr uint32_t kOutputRate = 48000;
  static constexpr uint32_t kBlockBytes = 32;          // per DMA step
  static constexpr uint32_t kFramesPerBlock = 8;       // 32B stereo s16
  static constexpr uint32_t kBlockRateHz = 4000;       // 32k/8

  uint32_t current_address = 0;   // guest physical, advances 32/block
  uint32_t remaining_blocks = 0;
  bool playing = false;
  bool irq_pending = false;       // latched when a transfer starts
  uint64_t blocks_consumed = 0;
  uint64_t underrun_blocks = 0;   // ticked with nothing latched

  // Latch address/count and raise the AID interrupt, as hardware does
  // at transfer start (handler then refills via AX). Zero blocks is
  // rejected honestly rather than faking a transfer.
  bool Start(uint32_t address, uint32_t blocks) {
    if (blocks == 0) return false;
    current_address = address;
    remaining_blocks = blocks;
    playing = true;
    irq_pending = true;
    return true;
  }
  bool TakeIrq() {
    bool was = irq_pending;
    irq_pending = false;
    return was;
  }
  // Consume one 32-byte block. `src` is the 8 stereo frames the
  // caller read from guest RAM at current_address (big-endian decode
  // is the caller's/memory layer's job). Returns frames copied.
  size_t ConsumeBlock(const int16_t* src, int16_t* dst8) {
    if (!playing || remaining_blocks == 0) {
      underrun_blocks++;
      if (dst8) std::memset(dst8, 0, kFramesPerBlock * 2 * sizeof(int16_t));
      return 0;
    }
    if (src && dst8)
      std::memcpy(dst8, src, kFramesPerBlock * 2 * sizeof(int16_t));
    current_address += kBlockBytes;
    remaining_blocks--;
    blocks_consumed++;
    if (remaining_blocks == 0) playing = false;
    return kFramesPerBlock;
  }
};

// Phase-continuous linear SRC 32k -> 48k (exact 2:3). Streaming:
// Push 32 kHz stereo frames, Pull 48 kHz frames. Output frame n maps
// to input position n*2/3 relative to stream start; phase survives
// arbitrary Push/Pull chunking (no clicks at block boundaries).
// Linear interpolation is a stated simplification of the hardware
// resampler filter; rate/phase/block cadence are exact.
class Src32To48 {
 public:
  void Push(const int16_t* interleaved, size_t frames) {
    if (!interleaved || frames == 0) return;
    buf_.insert(buf_.end(), interleaved, interleaved + frames * 2);
    pushed_ += frames;
  }
  // Always fills `frames`; silence (counted) where input ran dry.
  size_t Pull(int16_t* out, size_t frames) {
    if (!out || frames == 0) return 0;
    size_t real = 0;
    for (size_t i = 0; i < frames; i++) {
      double pos = next_pos_;  // in absolute input-frame coordinates
      size_t idx = (size_t)std::floor(pos);
      double frac = pos - (double)idx;
      // Need idx and idx+1 (or exact idx when frac==0).
      size_t need = idx + (frac > 0 ? 2 : 1);
      if (need > pushed_) {
        out[i * 2] = out[i * 2 + 1] = 0;
        underrun_frames_++;
        continue;  // phase does not advance on silence
      }
      size_t base = idx - dropped_base_;
      for (int ch = 0; ch < 2; ch++) {
        float a = (float)buf_[base * 2 + ch];
        float b = frac > 0 ? (float)buf_[(base + 1) * 2 + ch] : a;
        float s = a + (b - a) * (float)frac;
        out[i * 2 + ch] =
            (int16_t)std::clamp(s, -32768.0f, 32767.0f);
      }
      next_pos_ += 2.0 / 3.0;
      real++;
    }
    Compact();
    return real;
  }
  uint64_t pushed_frames() const { return pushed_; }
  uint64_t underrun_frames() const { return underrun_frames_; }
  double next_input_pos() const { return next_pos_; }

 private:
  void Compact() {  // drop input frames phase has passed
    size_t keep_from = (size_t)std::floor(next_pos_);
    if (keep_from > dropped_base_) {
      size_t drop = std::min(keep_from - dropped_base_, buf_.size() / 2);
      buf_.erase(buf_.begin(), buf_.begin() + (ptrdiff_t)(drop * 2));
      dropped_base_ += drop;
    }
  }
  std::vector<int16_t> buf_;
  size_t dropped_base_ = 0;
  uint64_t pushed_ = 0;
  uint64_t underrun_frames_ = 0;
  double next_pos_ = 0.0;
};

// Full chain: one AI DMA block (8 frames @32k) in, 12 frames @48k out
// once phase is primed. Caller owns guest-memory reads.
struct AiPipeline {
  AiDma dma;
  Src32To48 src;
  // Returns 48 kHz frames written to out48 (capacity >= 12+slack).
  size_t StepBlock(const int16_t* guest_block8, int16_t* out48,
                   size_t out_capacity) {
    int16_t block[AiDma::kFramesPerBlock * 2];
    if (dma.ConsumeBlock(guest_block8, block) == 0) return 0;
    src.Push(block, AiDma::kFramesPerBlock);
    size_t want = std::min<size_t>(12, out_capacity);
    return src.Pull(out48, want);
  }
};

}  // namespace bkr
