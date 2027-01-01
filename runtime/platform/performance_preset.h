// Performance presets (milestone 40): Low/Balanced/High/Ultra for
// low-end through high-end iPhones. Every field is a real runtime
// lever, never a fake toggle:
//   internal_scale -> EFB render size (GX draws, incl. the game's
//     own shadow draws, render at this scale; GX has no separate
//     shadow pass to switch, so shadow detail follows resolution)
//   native60       -> VI present every guest frame vs original 30
//   anisotropy     -> MTLSampler maxAnisotropy override (0 = game
//     BP mode0 value; Dolphin "Anisotropic Filtering" enhancement)
//   texture_filter -> sampler mag/min/mip override (0 = game,
//     1 = force linear, 2 = force nearest; Dolphin "Force Texture
//     Filtering" idea, BP sampler state per WiiBrew GX)
//   mip_cap        -> uploaded mip levels cap (0 = full chain;
//     lower = less memory/upload on low-end, level 0 untouched)
//   present_filter -> XFB->drawable sampler (0 smooth linear,
//     1 sharp nearest)
//   thermal_guard  -> PolicyForThermalGuard caps (ios_experience.h)
//   audio_buffer_ms-> AVAudioSession preferred IO buffer duration
//     (AX/AI DMA audio is 32kHz guest -> 48kHz out; buffer trades
//     latency vs crackle headroom on low-end devices)
//   touch_opacity/size/haptics -> touchscreen overlay
// Patterns studied from Dolphin/DolphiniOS enhancement settings and
// WiiBrew GX/AX hardware docs; no emulator code copied, no ISO
// importer, video stays GX FIFO -> EFB/XFB -> Metal, audio stays
// AX/AI DMA -> AVAudioEngine. GPL-2.0-only; see NOTICE.
#pragma once
#include <cstdint>
#include "../gx/texture_binding.h"
namespace bkr {
enum class PerfPreset : uint32_t {
  kLow = 0, kBalanced = 1, kHigh = 2, kUltra = 3, kCustom = 4
};
struct PerformanceSettings {
  uint32_t internal_scale = 1;
  bool native60 = false;
  uint32_t anisotropy = 0;      // 0 game, else 1/2/4/8/16
  uint32_t texture_filter = 0;  // 0 game, 1 linear, 2 nearest
  uint32_t mip_cap = 0;         // 0 full, else max levels (>=1)
  uint32_t present_filter = 0;  // 0 smooth, 1 sharp
  uint32_t thermal_guard = 1;   // 0 strict, 1 balanced, 2 performance
  uint32_t audio_buffer_ms = 50;
  double touch_opacity = 0.85;
  double touch_size = 1.0;
  bool haptics = true;
};
inline PerformanceSettings PresetSettings(PerfPreset p) {
  PerformanceSettings s;
  switch (p) {
    case PerfPreset::kLow:  // older iPhones: cool + stable first
      s.internal_scale = 1; s.native60 = false;
      s.anisotropy = 1; s.texture_filter = 0; s.mip_cap = 4;
      s.present_filter = 0; s.thermal_guard = 0;
      s.audio_buffer_ms = 100;
      s.touch_opacity = 0.9; s.touch_size = 1.1; s.haptics = false;
      break;
    case PerfPreset::kBalanced:
      s.internal_scale = 2; s.native60 = false;
      s.anisotropy = 4; s.texture_filter = 0; s.mip_cap = 0;
      s.present_filter = 0; s.thermal_guard = 1;
      s.audio_buffer_ms = 50;
      s.touch_opacity = 0.85; s.touch_size = 1.0; s.haptics = true;
      break;
    case PerfPreset::kHigh:
      s.internal_scale = 2; s.native60 = true;
      s.anisotropy = 8; s.texture_filter = 1; s.mip_cap = 0;
      s.present_filter = 0; s.thermal_guard = 1;
      s.audio_buffer_ms = 25;
      s.touch_opacity = 0.8; s.touch_size = 1.0; s.haptics = true;
      break;
    case PerfPreset::kUltra:  // iPhone 18 Pro class
      s.internal_scale = 3; s.native60 = true;
      s.anisotropy = 16; s.texture_filter = 1; s.mip_cap = 0;
      s.present_filter = 1; s.thermal_guard = 2;
      s.audio_buffer_ms = 10;
      s.touch_opacity = 0.75; s.touch_size = 0.95; s.haptics = true;
      break;
    case PerfPreset::kCustom:
      break;  // defaults; caller keeps the user's own values
  }
  return s;
}
inline PerformanceSettings SanitizePerformance(PerformanceSettings s) {
  if (s.internal_scale < 1) s.internal_scale = 1;
  if (s.internal_scale > 3) s.internal_scale = 3;
  if (s.anisotropy > 16) s.anisotropy = 16;
  if (s.texture_filter > 2) s.texture_filter = 0;
  if (s.mip_cap > 11) s.mip_cap = 11;
  if (s.present_filter > 1) s.present_filter = 0;
  if (s.thermal_guard > 2) s.thermal_guard = 1;
  if (s.audio_buffer_ms < 5) s.audio_buffer_ms = 5;
  if (s.audio_buffer_ms > 200) s.audio_buffer_ms = 200;
  if (!(s.touch_opacity >= 0.2)) s.touch_opacity = 0.85;
  if (s.touch_opacity > 1.0) s.touch_opacity = 1.0;
  if (!(s.touch_size >= 0.8)) s.touch_size = 1.0;
  if (s.touch_size > 1.3) s.touch_size = 1.3;
  return s;
}
// Apply texture-quality levers to an upload plan. Returns the mip
// level count to actually upload (level 0 always included).
inline uint32_t ApplyTextureQuality(TextureUploadPlan& plan,
                                    const PerformanceSettings& s) {
  if (s.anisotropy) plan.max_anisotropy = s.anisotropy;
  if (s.texture_filter == 1) {
    plan.mag_filter = plan.min_filter = plan.mip_filter =
        SamplerFilter::kLinear;
  } else if (s.texture_filter == 2) {
    plan.mag_filter = plan.min_filter = plan.mip_filter =
        SamplerFilter::kNearest;
  }
  uint32_t levels = plan.mip_levels ? plan.mip_levels : 1;
  if (s.mip_cap && levels > s.mip_cap) levels = s.mip_cap;
  plan.mip_levels = levels;
  return levels;
}
}  // namespace bkr
