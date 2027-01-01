// m39 launcher/settings actually wired: 3x resolution (upstream
// PC default, reverse-engineered settings), thermal caps, volume.
#include <cassert>
#include <cstdio>
#include "audio/audio_out.h"
#include "gx/efb_xfb_metal.h"
#include "platform/ios_experience.h"
#include "platform/launcher_settings.h"
using namespace bkr;
int main() {
  auto p3 = PlanEfbXfb(640, 480, 3);
  assert(p3.valid && p3.efb_w == 1920 && p3.efb_h == 1440);
  assert(!PlanEfbXfb(640, 480, 4).valid);
  assert(SanitizeLauncherSettings(3, true, "native60", .85, false)
             .internal_scale == 3);
  assert(SanitizeLauncherSettings(9, true, "x", .85, false)
             .internal_scale == 3);
  assert(CappedScale(3, PolicyForThermal(ThermalState::kNominal, false)) == 3);
  assert(CappedScale(3, PolicyForThermal(ThermalState::kFair, false)) == 2);
  assert(CappedScale(3, PolicyForThermal(ThermalState::kSerious, false)) == 1);
  CountingAudioOut a; a.SetVolume(0.4); assert(a.volume() == 0.4);
  a.SetVolume(2); assert(a.volume() == 1);
  a.SetVolume(-1); assert(a.volume() == 0);
  std::printf("test_milestone39 ok\n");
}
