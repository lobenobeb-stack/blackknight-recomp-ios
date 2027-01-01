// Masked guest-memory arena for BlackKnightRecomp iOS (milestone 0).
// Original code for this port. Design per BlackKnightRecomp-iOS-Plan.md:
// upstream mirrors MEM1/MEM2 across a 4 GiB reservation; iOS cannot, so one
// arena + `ea & 0x3FFFFFFF` collapses physical/cached/uncached aliases.
// MEM1: 24 MiB at arena 0x00000000. MEM2: 64 MiB at arena 0x10000000.
// Guest (Broadway/PPC) is big-endian; helpers byte-swap.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace bkr {

inline constexpr uint32_t kArenaMask = 0x3FFFFFFFu;
inline constexpr size_t kMem1Size = 24u * 1024 * 1024;
inline constexpr size_t kMem2Offset = 0x10000000u;
inline constexpr size_t kMem2Size = 64u * 1024 * 1024;
inline constexpr size_t kArenaSize = kMem2Offset + kMem2Size;  // 320 MiB

// Canonical arena offset for a guest effective address, or UINT32_MAX if the
// address is MMIO (0xC8000000+), locked cache (0xE0000000+), or outside RAM.
// Those ranges are special-cased by the runtime, never backed by the arena.
inline uint32_t CanonAddr(uint32_t ea) {
  // Only real Wii segments alias into RAM: MEM1 physical/cached/uncached
  // (0x0/0x80000000/0xC0000000) and MEM2 (0x10000000/0x90000000/
  // 0xD0000000). Everything else faults: MMIO (0xC8000000+), locked
  // cache (0xE0000000+), and unmapped segments (audit fix: masking alone
  // let 0x40000000 silently alias MEM1).
  uint32_t seg = ea >> 28;
  uint32_t off = ea & kArenaMask;
  if ((seg == 0x0 || seg == 0x8 || seg == 0xC) && off < kMem1Size) return off;
  if ((seg == 0x1 || seg == 0x9 || seg == 0xD) && off >= kMem2Offset &&
      off < kArenaSize)
    return off;
  return UINT32_MAX;
}

class GuestMemory {
 public:
  // calloc: pages are demand-zero, so the 232 MiB MEM1->MEM2 gap does
  // not commit resident memory on iPhone (jetsam) until touched.
  GuestMemory() : arena_((uint8_t*)std::calloc(1, kArenaSize)) {}
  ~GuestMemory() { std::free(arena_); }
  GuestMemory(const GuestMemory&) = delete;
  GuestMemory& operator=(const GuestMemory&) = delete;
  size_t size() const { return kArenaSize; }
  bool ok() const { return arena_ != nullptr; }
  // Arena base handed to generated functions as `base` (m33: the
  // session sets this via SetGuestBase before entry dispatch; shim
  // ld/st translate guest EAs through CanonAddr into this arena).
  uint8_t* arena_data() { return arena_; }
  uint8_t* raw(uint32_t ea) {
    uint32_t off = CanonAddr(ea);
    return off == UINT32_MAX || !arena_ ? nullptr : arena_ + off;
  }
  const uint8_t* raw(uint32_t ea) const {
    uint32_t off = CanonAddr(ea);
    return off == UINT32_MAX || !arena_ ? nullptr : arena_ + off;
  }
  bool valid_range(uint32_t ea, size_t n) const {
    uint32_t off = CanonAddr(ea);
    if (off == UINT32_MAX) return false;
    if (n == 0) return true;  // zero-length DMA/FS transfer is ok
    if (n > kArenaSize || (uint64_t)ea + n - 1 > 0xFFFFFFFFull) return false;
    size_t limit = off < kMem1Size ? kMem1Size : kArenaSize;
    return off + n <= limit && CanonAddr(ea + (uint32_t)n - 1) != UINT32_MAX;
  }
  // Big-endian guest loads/stores. Return false on fault (no partial write).
  bool ld8(uint32_t ea, uint8_t& v) const { return load(ea, &v, 1); }
  bool ld16(uint32_t ea, uint16_t& v) const {
    uint8_t b[2]; if (!load(ea, b, 2)) return false;
    v = (uint16_t)((b[0] << 8) | b[1]); return true;
  }
  bool ld32(uint32_t ea, uint32_t& v) const {
    uint8_t b[4]; if (!load(ea, b, 4)) return false;
    v = (uint32_t(b[0]) << 24) | (uint32_t(b[1]) << 16) |
        (uint32_t(b[2]) << 8) | b[3]; return true;
  }
  bool ld64(uint32_t ea, uint64_t& v) const {
    if (!valid_range(ea, 8)) return false;
    uint32_t hi, lo;
    if (!ld32(ea, hi) || !ld32(ea + 4, lo)) return false;
    v = (uint64_t(hi) << 32) | lo; return true;
  }
  bool st8(uint32_t ea, uint8_t v) { return store(ea, &v, 1); }
  bool st16(uint32_t ea, uint16_t v) {
    uint8_t b[2] = {(uint8_t)(v >> 8), (uint8_t)v}; return store(ea, b, 2);
  }
  bool st32(uint32_t ea, uint32_t v) {
    uint8_t b[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16),
                    (uint8_t)(v >> 8), (uint8_t)v};
    return store(ea, b, 4);
  }
  bool st64(uint32_t ea, uint64_t v) {
    if (!valid_range(ea, 8)) return false;  // no partial write on fault
    return st32(ea, (uint32_t)(v >> 32)) && st32(ea + 4, (uint32_t)v);
  }
  bool read_bytes(uint32_t ea, void* dst, size_t n) const {
    return load(ea, (uint8_t*)dst, n);
  }
  bool write_bytes(uint32_t ea, const void* src, size_t n) {
    return store(ea, (const uint8_t*)src, n);
  }

 private:
  bool load(uint32_t ea, uint8_t* dst, size_t n) const {
    if (!dst || !arena_ || !valid_range(ea, n)) return false;
    const uint8_t* p = arena_ + CanonAddr(ea);
    for (size_t i = 0; i < n; i++) dst[i] = p[i];
    return true;
  }
  bool store(uint32_t ea, const uint8_t* src, size_t n) {
    if (!src || !arena_ || !valid_range(ea, n)) return false;
    uint8_t* p = arena_ + CanonAddr(ea);
    for (size_t i = 0; i < n; i++) p[i] = src[i];
    return true;
  }
  uint8_t* arena_;
};

}  // namespace bkr
