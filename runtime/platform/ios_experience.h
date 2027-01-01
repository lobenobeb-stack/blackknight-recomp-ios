// iOS experience policy (milestone 36). Patterns studied from
// DolphiniOS (OatmealDome/dolphin-ios, GPL-2.0-or-later Dolphin
// core) and adapted as *patterns only* -- no DolphiniOS code copied,
// no emulator, no ISO/NAND importer, no JIT enabler (this port is
// AOT-recompiled, so it needs none of DolphiniOS's JIT machinery).
// Adapted: native Metal present pacing, Game Mode eligibility,
// pause on background/interruption, thermal-aware quality caps,
// FPS/diagnostics overlay, touch transparency + haptics, audio
// interruption recovery. Rejected: software list / disc import,
// JIT/Cached-Interpreter modes, save-state slots (guest state is
// not serializable yet -- never faked). See docs/DOLPHINIOS_PATTERNS.md.
#pragma once
#include <cstdint>
namespace bkr {

// Guest logic is fixed 60Hz (VI). Display may be 60/90/120Hz:
// accumulate wall time, run at most kMaxCatchUp guest frames per
// display tick, drop (count) excess instead of spiral-of-death --
// the VI-skip idea: audio/present stay realtime, guest slows
// honestly under load instead of freezing the shell.
struct FramePacer {
  static constexpr uint64_t kFrameNs = 1000000000ull / 60;
  static constexpr uint32_t kMaxCatchUp = 3;
  uint64_t accumulator_ns = 0;
  uint64_t last_ns = 0;
  uint64_t dropped_frames = 0;
  bool paused = false;
  // Returns guest frames to run this display tick (0..kMaxCatchUp).
  uint32_t Advance(uint64_t now_ns) {
    if (paused) { last_ns = now_ns; accumulator_ns = 0; return 0; }
    if (!last_ns) { last_ns = now_ns; return 1; }
    if (now_ns <= last_ns) return 0;
    accumulator_ns += now_ns - last_ns;
    last_ns = now_ns;
    uint64_t due = accumulator_ns / kFrameNs;
    accumulator_ns %= kFrameNs;
    if (due > kMaxCatchUp) {
      dropped_frames += due - kMaxCatchUp;
      due = kMaxCatchUp;
      accumulator_ns = 0;  // resync to realtime, counted above
    }
    return (uint32_t)due;
  }
  void SetPaused(bool p, uint64_t now_ns) {
    paused = p;
    last_ns = now_ns;
    accumulator_ns = 0;
  }
};

// ProcessInfo.thermalState raw values (nominal/fair/serious/critical).
enum class ThermalState : uint32_t {
  kNominal = 0, kFair = 1, kSerious = 2, kCritical = 3
};
struct QualityPolicy {
  uint32_t internal_scale_cap = 3;  // EFB scale ceiling
  bool allow_native60 = true;
  bool warn_user = false;           // show thermal note in overlay
};
// Serious/critical heat: cap EFB at 1x and original-30 present for
// the next Play session (renderer textures allocate at Start, so
// policy applies at configure time, never mid-frame realloc).
inline QualityPolicy PolicyForThermal(ThermalState t, bool low_power) {
  QualityPolicy q;
  if (t == ThermalState::kSerious || t == ThermalState::kCritical ||
      low_power) {
    q.internal_scale_cap = 1;
    q.allow_native60 = false;
    q.warn_user = true;
  } else if (t == ThermalState::kFair) {
    q.internal_scale_cap = 2;  // warm: hold 3x, keep 60
    q.warn_user = false;
  }
  return q;
}
// Thermal guard modes (m40 presets): 0 strict (warm already caps
// to 1x/original-30, low-end stability), 1 balanced (above),
// 2 performance (only critical heat caps; user accepts warmth).
inline QualityPolicy PolicyForThermalGuard(ThermalState t,
                                           bool low_power,
                                           uint32_t guard) {
  if (guard == 0) {
    if (t != ThermalState::kNominal || low_power) {
      QualityPolicy q; q.internal_scale_cap = 1;
      q.allow_native60 = false; q.warn_user = true; return q;
    }
    return QualityPolicy{};
  }
  if (guard == 2 && !low_power && t != ThermalState::kCritical)
    return QualityPolicy{};
  return PolicyForThermal(t, low_power);
}
inline uint32_t CappedScale(uint32_t requested, const QualityPolicy& q) {
  if (requested < 1) requested = 1;
  return requested > q.internal_scale_cap ? q.internal_scale_cap
                                          : requested;
}
}  // namespace bkr
