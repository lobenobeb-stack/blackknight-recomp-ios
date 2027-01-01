// Launcher settings seam (milestone 9): C++ mirror of the SwiftUI
// launcher's persisted settings so validation/clamping is host-
// tested and the bridge/runtime consume one contract. No fake
// toggles: fps native60 is a request, honoured only if sustained.
// GPL-2.0-only.
#pragma once
#include <cmath>
#include <string>
namespace bkr {
struct LauncherSettings {
  int internal_scale = 1;       // 1, 2 or 3
  bool widescreen = true;
  bool native60_requested = false;  // original30 default
  double touch_opacity = 0.85;      // 0.2..1.0
  bool left_handed = false;
  double volume = 1.0;          // 0..1 game audio
  double touch_size = 1.0;      // 0.8..1.3 button scale
};
inline LauncherSettings SanitizeLauncherSettings(
    int scale, bool widescreen, const std::string& fps_mode,
    double opacity, bool left_handed) {
  LauncherSettings s;
  s.internal_scale = scale < 1 ? 1 : (scale > 3 ? 3 : scale);
  s.widescreen = widescreen;
  s.native60_requested = (fps_mode == "native60");
  if (!std::isfinite(opacity)) opacity = 0.85;
  s.touch_opacity = opacity < 0.2 ? 0.2 : (opacity > 1.0 ? 1.0 : opacity);
  s.left_handed = left_handed;
  return s;
}
// VI pacing target: 60 only when requested AND sustained; else the
// game's original 30. Never frame generation.
inline uint32_t TargetFps(const LauncherSettings& s, bool sustained60) {
  return (s.native60_requested && sustained60) ? 60 : 30;
}
}  // namespace bkr
