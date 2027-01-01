// Hollywood MMIO bus dispatch (milestone 5, width-aware m37).
// Original, GPL-2.0-only. Shape follows upstream runtime/hw/mmio.cpp
// + hollywood.cpp (GPL-2.0-only); handlers register per 0x1000 block
// so CP/PE/VI/PI/DI/SI/EXI/AI/DSP slices land independently.
// Unmapped MMIO faults loudly (counted) instead of returning
// fabricated success.
//
// m37 root cause: the bus was 32-bit only and mmio_write8/16 did a
// read-modify-write of the whole 32-bit register. The GX write-gather
// pipe (0xCC008000) is written by guest GX code with st8/st16/st32;
// every byte/halfword FIFO write therefore emitted a full 4-byte word
// (3 garbage zero bytes + the lane), corrupting the FIFO stream past
// the first byte-wide command. The bus now carries the access width
// end to end so WGP appends exactly 1/2/4 big-endian bytes and other
// registers merge/extract lanes without spurious side effects.
#pragma once
#include <cstdint>
#include <functional>
#include <unordered_map>
namespace bkr {
inline constexpr uint32_t kMmioBase = 0xC8000000u;
struct MmioBus {
  // width is 1, 2 or 4. Read returns the full 32-bit register value
  // (caller extracts the lane); Write receives the lane value already
  // shifted into its big-endian position within the 32-bit register.
  using ReadFn = std::function<bool(uint32_t off, uint32_t& v, int width)>;
  using WriteFn = std::function<bool(uint32_t off, uint32_t v, int width)>;
  void Register(uint32_t block_base, ReadFn r, WriteFn w) {
    blocks_[block_base & ~0xFFFu] = {std::move(r), std::move(w)};
  }
  // Pre-m37 32-bit-only handler shape (kept for existing tests).
  using ReadFn32 = std::function<bool(uint32_t off, uint32_t& v)>;
  using WriteFn32 = std::function<bool(uint32_t off, uint32_t v)>;
  void Register(uint32_t block_base, ReadFn32 r, WriteFn32 w) {
    Register(block_base,
             [r](uint32_t off, uint32_t& v, int) { return r(off, v); },
             [w](uint32_t off, uint32_t v, int) { return w(off, v); });
  }
  bool Read(uint32_t ea, uint32_t& v, int width) {
    auto it = blocks_.find(ea & ~0xFFFu);
    if (ea < kMmioBase || it == blocks_.end() || !it->second.r) {
      faults++; last_fault = ea; return false;
    }
    return it->second.r(ea & 0xFFFu, v, width);
  }
  bool Write(uint32_t ea, uint32_t v, int width) {
    auto it = blocks_.find(ea & ~0xFFFu);
    if (ea < kMmioBase || it == blocks_.end() || !it->second.w) {
      faults++; last_fault = ea; return false;
    }
    return it->second.w(ea & 0xFFFu, v, width);
  }
  bool Read32(uint32_t ea, uint32_t& v) { return Read(ea, v, 4); }
  bool Write32(uint32_t ea, uint32_t v) { return Write(ea, v, 4); }
  uint64_t faults = 0;
  uint32_t last_fault = 0;
 private:
  struct Block { ReadFn r; WriteFn w; };
  std::unordered_map<uint32_t, Block> blocks_;
};
// Big-endian lane helpers: position of a width-byte access at ea
// within its aligned 32-bit register.
inline uint32_t MmioLaneMask(uint32_t ea, int width) {
  if (width >= 4) return 0xFFFFFFFFu;
  if (width == 2) return (ea & 2) ? 0x0000FFFFu : 0xFFFF0000u;
  return 0xFF000000u >> (8 * (ea & 3));
}
inline uint32_t MmioLaneShift(uint32_t ea, int width) {
  if (width >= 4) return 0;
  if (width == 2) return (ea & 2) ? 0 : 16;
  return 24 - 8 * (ea & 3);
}
}  // namespace bkr
