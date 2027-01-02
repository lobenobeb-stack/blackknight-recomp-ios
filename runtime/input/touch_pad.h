// Touchscreen -> PadState mapping (milestone 4). Original, GPL-2.0-only.
// The SwiftUI touchscreen overlay (stick + A/B/X/Y + swing/guard/pause)
// feeds these values; this header is the single place that turns them
// into WPAD button bits + Nunchuk stick, host-testable without UIKit.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "input.h"
#include "motion_synth.h"
#include "wpad_hle.h"

namespace bkr {

struct TouchInput {
  bool a = false, b = false, x = false, y = false;
  bool plus = false, minus = false, home = false;
  bool dpad_up = false, dpad_down = false, dpad_left = false, dpad_right = false;
  bool swing = false;   // edge-triggered by caller (button press)
  bool guard = false;   // held -> B (block) by default mapping
  bool z = false, c = false;  // m66 explicit Nunchuk Z/C buttons
  float stick_x = 0, stick_y = 0;  // -1..1, y up
};

inline float ApplyDeadzone(float v, float dz = 0.12f) {
  if (std::fabs(v) <= dz) return 0.0f;
  float s = v > 0 ? 1.0f : -1.0f;
  return s * std::min((std::fabs(v) - dz) / (1.0f - dz), 1.0f);
}

inline PadState TouchToPad(const TouchInput& t, MotionSynth& motion) {
  PadState p;
  p.connected = true;
  if (t.a) p.buttons |= kBtnA;
  if (t.b || t.guard) p.buttons |= kBtnB;
  if (t.guard || t.z) p.nunchuk_z = true;  // guard/Z = Nunchuk Z
  if (t.c) p.nunchuk_c = true;
  if (t.x) p.buttons |= kBtn1;
  if (t.y) p.buttons |= kBtn2;
  if (t.plus) p.buttons |= kBtnPlus;
  if (t.minus) p.buttons |= kBtnMinus;
  if (t.home) p.buttons |= kBtnHome;
  if (t.dpad_up) p.buttons |= kBtnUp;
  if (t.dpad_down) p.buttons |= kBtnDown;
  if (t.dpad_left) p.buttons |= kBtnLeft;
  if (t.dpad_right) p.buttons |= kBtnRight;
  float sx = ApplyDeadzone(std::clamp(t.stick_x, -1.0f, 1.0f));
  float sy = ApplyDeadzone(std::clamp(t.stick_y, -1.0f, 1.0f));
  float mag = std::sqrt(sx * sx + sy * sy);
  if (mag > 1.0f) { sx /= mag; sy /= mag; }
  p.stick_x = sx;
  p.stick_y = sy;
  if (t.swing) motion.Swing();
  return motion.Apply(p);
}

}  // namespace bkr
