// Synthesized sword-swing motion (milestone 2). Original, GPL-2.0-only.
// Touch swing button / controller flick -> accelerometer pulse decaying
// over ~12 frames, feeding WPAD HLE like upstream XInput mapping.
#pragma once
#include "input.h"
namespace bkr {
class MotionSynth {
 public:
  void Swing(){ pulse_=1.0f; }
  PadState Apply(PadState s){
    if(pulse_>0){ s.accel_x+=pulse_*2.0f; s.accel_z=1.0f-pulse_*0.5f;
      pulse_-=1.0f/12.0f; if(pulse_<0) pulse_=0; }
    return s;
  }
  bool active() const { return pulse_>0; }
 private: float pulse_=0;
};
} // namespace bkr
