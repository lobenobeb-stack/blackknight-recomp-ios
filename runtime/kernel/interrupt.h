// PI interrupt controller (milestone 5). Original, GPL-2.0-only.
// Adapted in shape from upstream BlackKnightRecomp runtime/hw +
// kernel (GPL-2.0-only, credit in NOTICE) and Gabe's WiiNative
// verified PI bit assignments. Level-triggered: cause is recomputed
// from device state, never edge-latched (WiiNative lesson).
#pragma once
#include <cstdint>
namespace bkr {
enum PiBit : uint32_t {
  kPiDi = 1u << 2, kPiSi = 1u << 3, kPiExi = 1u << 4, kPiAi = 1u << 5,
  kPiDsp = 1u << 6, kPiMem = 1u << 7, kPiVi = 1u << 8,
  kPiPeToken = 1u << 9, kPiPeFinish = 1u << 10, kPiCp = 1u << 11,
  kPiIpc = 1u << 14,
};
struct InterruptController {
  uint32_t mask = 0;
  uint32_t device_levels = 0;  // OR of currently-asserted device lines
  void SetLevel(uint32_t bit, bool asserted) {
    if (asserted) device_levels |= bit; else device_levels &= ~bit;
  }
  uint32_t cause() const { return device_levels; }
  bool pending() const { return (device_levels & mask) != 0; }
  // Guest ack clears only lines devices have deasserted; a still-
  // asserted level line re-pends immediately (no lost completion).
  void Ack(uint32_t bits) { device_levels &= ~bits; }
};
}  // namespace bkr
