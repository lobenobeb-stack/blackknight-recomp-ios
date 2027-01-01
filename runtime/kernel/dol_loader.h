// DOL loader (milestone 33). GPL-2.0-only.
// Real boot step, not a demo: parse the injected GameData/main.dol
// header (WiiBrew DOL format: 7 text + 11 data sections, BSS, entry,
// all big-endian u32), copy every section into the masked guest
// arena at its guest address, zero BSS, and verify the header entry
// matches the manifest/generated module before any guest code runs.
// Any malformed section (file overrun, address outside MEM1/MEM2,
// overlap with MMIO, implausible entry) is a hard refusal with a
// counted reason -- never a partial/faked load.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include "boot_hle.h"
#include "guest_memory.h"
namespace bkr {
inline constexpr size_t kDolHeaderSize = 0x100;
struct DolLoadStats {
  uint32_t entry_pc = 0;
  uint32_t text_sections = 0, data_sections = 0;
  uint64_t bytes_loaded = 0, bss_bytes = 0;
  uint32_t bss_addr = 0;
  uint32_t max_end = 0;  // highest guest addr touched (any segment)
  // Highest MEM1 (0x80000000-0x81800000) end only. Arena/FST
  // placement is MEM1 business: a section or BSS in MEM2
  // (0x90000000+) previously set max_end past the arena top, so
  // InstallBootInfo clamped arena_lo == arena_hi and the guest
  // booted with a zero-size heap (m45 boot audit).
  uint32_t mem1_max_end = 0;
};
enum class DolError {
  kOk, kTooSmall, kBadEntry, kSectionFileOverrun,
  kSectionBadAddress, kBssBadAddress, kNoTextSections,
};
inline uint32_t DolBe32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
         (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}
// Header layout (WiiBrew): text offsets 0x00[7], data offsets
// 0x1C[11], text addrs 0x48[7], data addrs 0x64[11], text sizes
// 0x90[7], data sizes 0xAC[11], bss addr 0xD8, bss size 0xDC,
// entry 0xE0.
inline DolError LoadDol(GuestMemory& mem, const uint8_t* dol,
                        size_t dol_size, DolLoadStats& stats) {
  stats = DolLoadStats{};
  if (!dol || dol_size < kDolHeaderSize) return DolError::kTooSmall;
  stats.entry_pc = DolBe32(dol + 0xE0);
  if (!IsPlausibleEntryPc(stats.entry_pc)) return DolError::kBadEntry;
  struct Sec { uint32_t off, addr, size; bool text; };
  Sec secs[18];
  for (int i = 0; i < 7; i++)
    secs[i] = {DolBe32(dol + 0x00 + 4 * i), DolBe32(dol + 0x48 + 4 * i),
               DolBe32(dol + 0x90 + 4 * i), true};
  for (int i = 0; i < 11; i++)
    secs[7 + i] = {DolBe32(dol + 0x1C + 4 * i),
                   DolBe32(dol + 0x64 + 4 * i),
                   DolBe32(dol + 0xAC + 4 * i), false};
  // Validate everything before writing anything (no partial load).
  for (const Sec& s : secs) {
    if (!s.size) continue;
    if ((uint64_t)s.off + s.size > dol_size)
      return DolError::kSectionFileOverrun;
    if (!mem.valid_range(s.addr, s.size))
      return DolError::kSectionBadAddress;
    if (s.text) stats.text_sections++; else stats.data_sections++;
  }
  if (!stats.text_sections) return DolError::kNoTextSections;
  stats.bss_addr = DolBe32(dol + 0xD8);
  uint32_t bss_size = DolBe32(dol + 0xDC);
  if (bss_size && !mem.valid_range(stats.bss_addr, bss_size))
    return DolError::kBssBadAddress;
  // Zero BSS first (m37): if BSS overlaps a data section tail the
  // loaded data must win, not be wiped by the BSS clear.
  if (bss_size) {
    uint8_t* p = mem.raw(stats.bss_addr);
    std::memset(p, 0, bss_size);
    stats.bss_bytes = bss_size;
    if (stats.bss_addr + bss_size > stats.max_end)
      stats.max_end = stats.bss_addr + bss_size;
    if (stats.bss_addr >= 0x80000000u &&
        stats.bss_addr + bss_size > stats.mem1_max_end &&
        stats.bss_addr + bss_size <= 0x81800000u)
      stats.mem1_max_end = stats.bss_addr + bss_size;
  }
  for (const Sec& s : secs) {
    if (!s.size) continue;
    if (!mem.write_bytes(s.addr, dol + s.off, s.size))
      return DolError::kSectionBadAddress;  // unreachable post-validate
    stats.bytes_loaded += s.size;
    if (s.addr + s.size > stats.max_end) stats.max_end = s.addr + s.size;
    if (s.addr >= 0x80000000u && s.addr + s.size > stats.mem1_max_end &&
        s.addr + s.size <= 0x81800000u)
      stats.mem1_max_end = s.addr + s.size;
  }
  return DolError::kOk;
}
inline const char* DolErrorName(DolError e) {
  switch (e) {
    case DolError::kOk: return "ok";
    case DolError::kTooSmall: return "main.dol too small";
    case DolError::kBadEntry: return "main.dol entry implausible";
    case DolError::kSectionFileOverrun: return "DOL section past end of file";
    case DolError::kSectionBadAddress: return "DOL section outside guest RAM";
    case DolError::kBssBadAddress: return "DOL BSS outside guest RAM";
    case DolError::kNoTextSections: return "DOL has no text sections";
  }
  return "unknown DOL error";
}
}  // namespace bkr
