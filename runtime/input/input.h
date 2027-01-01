// Touch/controller -> WPAD feed interface (milestone 1). Original, GPL-2.0-only.
#pragma once
#include <cstdint>
namespace bkr {
struct PadState {
  uint16_t buttons=0;      // WPAD button bits
  bool nunchuk_c=false, nunchuk_z=false;  // m37: was unrepresentable
  float stick_x=0, stick_y=0;       // Nunchuk
  float accel_x=0, accel_y=0, accel_z=1; // synthesized swing pulses
  bool connected=true;
};
class IInputSource { public: virtual ~IInputSource()=default; virtual PadState Poll()=0; };
} // namespace bkr
