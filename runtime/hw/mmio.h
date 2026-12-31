// Hollywood MMIO bus dispatch (milestone 5). Original, GPL-2.0-only.
// Shape follows upstream runtime/hw/mmio.cpp + hollywood.cpp
// (GPL-2.0-only); handlers register per 0x1000 block so CP/PE/VI/PI/
// DI/SI/EXI/AI/DSP slices land independently. Unmapped MMIO faults
// loudly (counted) instead of returning fabricated success.
#pragma once
#include <cstdint>
#include <functional>
#include <unordered_map>
namespace bkr {
inline constexpr uint32_t kMmioBase = 0xC8000000u;
struct MmioBus {
  using ReadFn = std::function<bool(uint32_t off, uint32_t& v)>;
  using WriteFn = std::function<bool(uint32_t off, uint32_t v)>;
  void Register(uint32_t block_base, ReadFn r, WriteFn w) {
    blocks_[block_base & ~0xFFFu] = {std::move(r), std::move(w)};
  }
  bool Read32(uint32_t ea, uint32_t& v) {
    auto it = blocks_.find(ea & ~0xFFFu);
    if (ea < kMmioBase || it == blocks_.end() || !it->second.r) {
      faults++; last_fault = ea; return false;
    }
    return it->second.r(ea & 0xFFFu, v);
  }
  bool Write32(uint32_t ea, uint32_t v) {
    auto it = blocks_.find(ea & ~0xFFFu);
    if (ea < kMmioBase || it == blocks_.end() || !it->second.w) {
      faults++; last_fault = ea; return false;
    }
    return it->second.w(ea & 0xFFFu, v);
  }
  uint64_t faults = 0;
  uint32_t last_fault = 0;
 private:
  struct Block { ReadFn r; WriteFn w; };
  std::unordered_map<uint32_t, Block> blocks_;
};
}  // namespace bkr
