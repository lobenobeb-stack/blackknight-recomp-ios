// WPAD HLE trap table + WPADData packing (milestone 5).
// GPL-2.0-only. Verified USA (RENE8P) entry addresses and the
// 0x36-byte WPADData layout are from Gabe's WiiNative wpad_hle.h,
// itself adapted from BlackKnightRecomp runtime/input/wpad_hle.cpp
// + motion.cpp (GPL-2.0-only) under the 2026-12-27 GPL decision.
// Accel scale is 100 counts/g in WPADData (not 256).
#pragma once
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <cmath>
#include "input.h"
namespace bkr {
enum class WpadFn { kInit, kRead, kGetStatus, kProbe, kSetConnectCb,
  kSetExtensionCb, kSetDataFormat, kGetInfoAsync, kKpadReadCore };
struct WpadTrap { uint32_t pc; WpadFn fn; };
inline constexpr WpadTrap kWpadTraps[] = {
  {0x803D3750u, WpadFn::kInit},        {0x803D5488u, WpadFn::kRead},
  {0x803D37D0u, WpadFn::kGetStatus},   {0x803D4B58u, WpadFn::kProbe},
  {0x803D4C6Cu, WpadFn::kSetConnectCb},{0x803D4CF4u, WpadFn::kSetExtensionCb},
  {0x803D4D94u, WpadFn::kSetDataFormat},{0x803D4EA0u, WpadFn::kGetInfoAsync},
  {0x80574558u, WpadFn::kKpadReadCore},
};
inline const WpadTrap* FindWpadTrap(uint32_t pc) {
  for (const auto& t : kWpadTraps) if (t.pc == pc) return &t;
  return nullptr;
}
inline constexpr unsigned kWpadDataSize = 0x36;
inline constexpr uint8_t kWpadDevFreestyle = 1;
inline void PutBe16(uint8_t* p, uint16_t v) { p[0]=v>>8; p[1]=v&0xFF; }
// Pack channel-0 Remote+Nunchuk status, big-endian, 0x36 bytes.
// Layout: +0 u16 buttons, +2 s16 accel x/y/z (100/g), +8 IR dots
// (zeroed = no IR), +0x28 dev_type, +0x29 err, +0x2A nunchuk
// accel, +0x30/+0x31 stick s8 centered 0.
inline void PackWpadData(const PadState& p, uint8_t out[kWpadDataSize]) {
  std::memset(out, 0, kWpadDataSize);
  if (!p.connected) { out[0x28] = 253; out[0x29] = (uint8_t)-1; return; }
  // WPADData buttons include Nunchuk C (0x4000) / Z (0x2000).
  PutBe16(out, (uint16_t)(p.buttons | (p.nunchuk_c ? 0x4000 : 0) |
                          (p.nunchuk_z ? 0x2000 : 0)));
  auto acc = [](float g) {
    if (!std::isfinite(g)) g = 0;
    return (int16_t)std::clamp(g * 100.0f, -400.0f, 400.0f);
  };
  PutBe16(out + 2, (uint16_t)acc(p.accel_x));
  PutBe16(out + 4, (uint16_t)acc(p.accel_y));
  PutBe16(out + 6, (uint16_t)acc(p.accel_z));
  out[0x28] = kWpadDevFreestyle; out[0x29] = 0;
  PutBe16(out + 0x2A, 0); PutBe16(out + 0x2C, 0);
  PutBe16(out + 0x2E, (uint16_t)acc(1.0f));
  auto stick = [](float v) {
    if (!std::isfinite(v)) v = 0;
    return (int8_t)std::clamp(v * 127.0f, -127.0f, 127.0f);
  };
  out[0x30] = (uint8_t)stick(p.stick_x);
  out[0x31] = (uint8_t)stick(p.stick_y);
}
}  // namespace bkr
