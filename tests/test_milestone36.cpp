// Milestone 36: DolphiniOS patterns adapted (patterns only, GPL
// credit in docs/DOLPHINIOS_PATTERNS.md) -- 60Hz frame pacer with
// counted catch-up drops, pause, thermal quality caps. No JIT, no
// ISO/NAND importer, no emulator, no demo geometry.
#include <cassert>
#include <cstdio>
#include "platform/ios_experience.h"
using namespace bkr;
int main() {
  FramePacer p;
  uint64_t t = 1000000000ull;
  assert(p.Advance(t) == 1);                    // first tick
  assert(p.Advance(t) == 0);                    // same instant
  t += FramePacer::kFrameNs;
  assert(p.Advance(t) == 1);                    // 60Hz steady
  t += FramePacer::kFrameNs / 2;
  assert(p.Advance(t) == 0);                    // 120Hz display half
  t += FramePacer::kFrameNs / 2;
  assert(p.Advance(t) == 1);                    // guest still 60Hz
  t += 1000000000ull;                           // 1s hitch
  assert(p.Advance(t) == FramePacer::kMaxCatchUp);
  assert(p.dropped_frames >= 50);               // counted, resynced
  t += FramePacer::kFrameNs;
  assert(p.Advance(t) == 1);                    // realtime again
  p.SetPaused(true, t);
  t += 5000000000ull;
  assert(p.Advance(t) == 0);                    // background: no run
  p.SetPaused(false, t);
  t += FramePacer::kFrameNs;
  assert(p.Advance(t) == 1);                    // resume, no jump

  auto nominal = PolicyForThermal(ThermalState::kNominal, false);
  assert(nominal.internal_scale_cap == 3 && nominal.allow_native60);
  assert(CappedScale(2, nominal) == 2);
  auto fair = PolicyForThermal(ThermalState::kFair, false);
  assert(fair.internal_scale_cap == 2 && !fair.warn_user);
  auto serious = PolicyForThermal(ThermalState::kSerious, false);
  assert(serious.internal_scale_cap == 1 && !serious.allow_native60);
  assert(serious.warn_user && CappedScale(2, serious) == 1);
  auto critical = PolicyForThermal(ThermalState::kCritical, false);
  assert(CappedScale(2, critical) == 1);
  auto low_power = PolicyForThermal(ThermalState::kNominal, true);
  assert(low_power.internal_scale_cap == 1 && low_power.warn_user);
  assert(CappedScale(0, nominal) == 1);
  std::printf("test_milestone36 ok\n");
  return 0;
}
