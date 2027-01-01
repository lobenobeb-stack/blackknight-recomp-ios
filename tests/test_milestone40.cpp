// m40 performance presets: Low/Balanced/High/Ultra levers are real
// (EFB scale, VI present, sampler aniso/filter, mip cap, present
// filter, thermal guard, audio buffer, touch) and monotonic.
#include <cassert>
#include <cstdio>
#include "audio/audio_out.h"
#include "platform/ios_experience.h"
#include "platform/performance_preset.h"
using namespace bkr;
int main() {
  auto low = PresetSettings(PerfPreset::kLow);
  auto bal = PresetSettings(PerfPreset::kBalanced);
  auto high = PresetSettings(PerfPreset::kHigh);
  auto ultra = PresetSettings(PerfPreset::kUltra);
  assert(low.internal_scale == 1 && !low.native60);
  assert(bal.internal_scale == 2 && high.internal_scale == 2);
  assert(ultra.internal_scale == 3 && ultra.native60);
  assert(low.anisotropy < bal.anisotropy &&
         bal.anisotropy < high.anisotropy &&
         high.anisotropy < ultra.anisotropy);
  assert(low.audio_buffer_ms > bal.audio_buffer_ms &&
         bal.audio_buffer_ms > high.audio_buffer_ms &&
         high.audio_buffer_ms > ultra.audio_buffer_ms);
  assert(low.thermal_guard == 0 && ultra.thermal_guard == 2);
  assert(low.mip_cap == 4 && ultra.mip_cap == 0);
  // Sanitize clamps junk, never crashes Play.
  PerformanceSettings junk; junk.internal_scale = 99;
  junk.anisotropy = 99; junk.texture_filter = 9;
  junk.audio_buffer_ms = 1; junk.touch_opacity = -1;
  auto s = SanitizePerformance(junk);
  assert(s.internal_scale == 3 && s.anisotropy == 16);
  assert(s.texture_filter == 0 && s.audio_buffer_ms == 5);
  assert(s.touch_opacity == 0.85);
  // Texture levers land on the real upload/sampler plan.
  TextureUploadPlan plan; plan.valid = true; plan.mip_levels = 8;
  plan.max_anisotropy = 2;
  plan.mag_filter = SamplerFilter::kNearest;
  assert(ApplyTextureQuality(plan, low) == 4);  // mip cap
  assert(plan.mip_levels == 4 && plan.max_anisotropy == 1);
  TextureUploadPlan p2; p2.mip_levels = 8;
  assert(ApplyTextureQuality(p2, ultra) == 8);  // full chain
  assert(p2.max_anisotropy == 16);
  assert(p2.mag_filter == SamplerFilter::kLinear);
  assert(p2.mip_filter == SamplerFilter::kLinear);
  // Thermal guard modes: strict caps warm, performance only critical.
  assert(PolicyForThermalGuard(ThermalState::kFair, false, 0)
             .internal_scale_cap == 1);
  assert(PolicyForThermalGuard(ThermalState::kFair, false, 1)
             .internal_scale_cap == 2);
  assert(PolicyForThermalGuard(ThermalState::kSerious, false, 2)
             .internal_scale_cap == 3);
  assert(PolicyForThermalGuard(ThermalState::kCritical, false, 2)
             .internal_scale_cap == 1);
  assert(PolicyForThermalGuard(ThermalState::kNominal, true, 2)
             .internal_scale_cap == 1);  // low power always caps
  // Audio buffer clamp reaches the backend contract.
  CountingAudioOut a; a.SetBufferMs(10); assert(a.buffer_ms() == 10);
  a.SetBufferMs(9999); assert(a.buffer_ms() == 200);
  std::printf("test_milestone40 ok\n");
}
