// Physical controller -> PadState + touch/controller merge (m27).
// GPL-2.0-only. Swift GameController polling fills ControllerInput;
// this header is the single mapping place (host-testable), mirroring
// touch_pad.h. Merge rule: buttons OR, stick from whichever source
// has larger magnitude (controller wins ties), accel from the
// active swing source. No fake input: disconnected = neutral.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include "input.h"
#include "motion_synth.h"
#include "touch_pad.h"
#include "wpad_hle.h"
namespace bkr {
struct ControllerInput {
  bool connected = false;
  bool a = false, b = false, x = false, y = false;
  bool plus = false, minus = false, home = false;
  bool dpad_up = false, dpad_down = false, dpad_left = false,
       dpad_right = false;
  bool left_shoulder = false;   // guard
  bool right_shoulder = false;  // swing (edge handled by caller flag)
  bool swing_pressed = false;
  float stick_x = 0, stick_y = 0;    // left stick = Nunchuk
  float right_x = 0, right_y = 0;    // right stick tilt -> accel lean
};
inline PadState ControllerToPad(const ControllerInput& c,
                                MotionSynth& motion) {
  PadState p;
  p.connected = c.connected;
  if (!c.connected) return p;
  if (c.a) p.buttons |= kBtnA;
  if (c.b || c.left_shoulder) p.buttons |= kBtnB;
  if (c.left_shoulder) p.nunchuk_z = true;
  if (c.x) p.buttons |= kBtn1;
  if (c.y) p.buttons |= kBtn2;
  if (c.plus) p.buttons |= kBtnPlus;
  if (c.minus) p.buttons |= kBtnMinus;
  if (c.home) p.buttons |= kBtnHome;
  if (c.dpad_up) p.buttons |= kBtnUp;
  if (c.dpad_down) p.buttons |= kBtnDown;
  if (c.dpad_left) p.buttons |= kBtnLeft;
  if (c.dpad_right) p.buttons |= kBtnRight;
  float sx = ApplyDeadzone(std::clamp(c.stick_x, -1.0f, 1.0f));
  float sy = ApplyDeadzone(std::clamp(c.stick_y, -1.0f, 1.0f));
  float mag = std::sqrt(sx * sx + sy * sy);
  if (mag > 1.0f) { sx /= mag; sy /= mag; }
  p.stick_x = sx; p.stick_y = sy;
  // Right-stick lean tilts the remote (upstream tilt mapping shape).
  p.accel_x = std::clamp(c.right_x, -1.0f, 1.0f) * 0.5f;
  p.accel_y = std::clamp(c.right_y, -1.0f, 1.0f) * 0.5f;
  if (c.swing_pressed) motion.Swing();  // edge only (m35)
  return motion.Apply(p);
}
inline PadState MergePads(const PadState& touch, const PadState& pad) {
  if (!pad.connected) return touch;
  if (!touch.connected) return pad;
  PadState m;
  m.connected = true;
  m.buttons = touch.buttons | pad.buttons;
  m.nunchuk_c = touch.nunchuk_c || pad.nunchuk_c;
  m.nunchuk_z = touch.nunchuk_z || pad.nunchuk_z;
  float tm = touch.stick_x * touch.stick_x + touch.stick_y * touch.stick_y;
  float pm = pad.stick_x * pad.stick_x + pad.stick_y * pad.stick_y;
  const PadState& stick = pm >= tm ? pad : touch;
  m.stick_x = stick.stick_x; m.stick_y = stick.stick_y;
  // Accel: whichever deviates more from rest (swing pulse wins).
  auto dev = [](const PadState& s) {
    return std::fabs(s.accel_x) + std::fabs(s.accel_y) +
           std::fabs(s.accel_z - 1.0f);
  };
  const PadState& acc = dev(pad) >= dev(touch) ? pad : touch;
  m.accel_x = acc.accel_x; m.accel_y = acc.accel_y; m.accel_z = acc.accel_z;
  return m;
}
// Input source feeding RuntimeSession: latest touch + controller
// states set from the shell (Swift/bridge), merged on Poll.
class MergedInputSource : public IInputSource {
 public:
  // m63: Set* runs on the main/UI thread, Poll on the guest
  // thread. Mutex guards the structs (was a plain data race), and
  // rising button edges latch until the next Poll so a short
  // A/+START tap that presses+releases between guest polls still
  // reaches WPAD/KPAD (title/menu advance). Swing latches too.
  void SetTouch(const TouchInput& t) {
    std::lock_guard<std::mutex> lock(mu_);
    uint16_t now = TouchButtons(t);
    latched_buttons_ |= now & ~prev_touch_buttons_;
    prev_touch_buttons_ = now;
    if (t.swing) latched_swing_ = true;
    touch_ = t;
  }
  void SetController(const ControllerInput& c) {
    std::lock_guard<std::mutex> lock(mu_);
    uint16_t now = c.connected ? ControllerButtons(c) : 0;
    latched_buttons_ |= now & ~prev_pad_buttons_;
    prev_pad_buttons_ = now;
    if (c.connected && c.right_shoulder && !prev_right_shoulder_)
      latched_swing_ = true;
    prev_right_shoulder_ = c.connected && c.right_shoulder;
    controller_ = c;
  }
  PadState Poll() override {
    TouchInput touch; ControllerInput controller;
    uint16_t latched; bool swing;
    {
      std::lock_guard<std::mutex> lock(mu_);
      polls++;
      touch = touch_; controller = controller_;
      latched = latched_buttons_; latched_buttons_ = 0;
      swing = latched_swing_; latched_swing_ = false;
    }
    if (swing) touch.swing = true;
    PadState t = TouchToPad(touch, touch_motion_);
    controller.swing_pressed = false;  // swing via touch motion once
    PadState c = ControllerToPad(controller, pad_motion_);
    PadState m = MergePads(t, c);
    m.buttons |= latched;
    m.connected = true;
    return m;
  }
  uint64_t polls = 0;

 private:
  static uint16_t TouchButtons(const TouchInput& t) {
    MotionSynth dummy; TouchInput copy = t; copy.swing = false;
    return TouchToPad(copy, dummy).buttons;
  }
  static uint16_t ControllerButtons(const ControllerInput& c) {
    MotionSynth dummy; ControllerInput copy = c;
    copy.swing_pressed = false;
    return ControllerToPad(copy, dummy).buttons;
  }
  std::mutex mu_;
  TouchInput touch_{};
  ControllerInput controller_{};
  uint16_t latched_buttons_ = 0;
  uint16_t prev_touch_buttons_ = 0, prev_pad_buttons_ = 0;
  bool latched_swing_ = false;
  bool prev_right_shoulder_ = false;
  MotionSynth touch_motion_, pad_motion_;
};
}  // namespace bkr
