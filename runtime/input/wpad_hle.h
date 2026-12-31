// WPAD HLE report packing (milestone 3). Original, GPL-2.0-only.
// Packs PadState (touch/controller + synthesized motion) into the WPAD
// status shape guest KPAD code consumes: buttons, accel, Nunchuk stick.
// Channel 0 Remote+Nunchuk FREESTYLE; channels 1-3 disconnected.
#pragma once
#include <cstdint>
#include <algorithm>
#include <cmath>
#include "input.h"
namespace bkr {
// WPAD button bits (core remote).
enum WpadButton : uint16_t {
  kBtnLeft=0x0001,kBtnRight=0x0002,kBtnDown=0x0004,kBtnUp=0x0008,
  kBtnPlus=0x0010,kBtn2=0x0100,kBtn1=0x0200,kBtnB=0x0400,
  kBtnA=0x0800,kBtnMinus=0x1000,kBtnHome=0x8000 };
struct WpadStatus {
  uint16_t buttons=0;
  int16_t accel[3]={0,0,256};   // 256 = 1g on Z at rest
  uint8_t stick_x=128, stick_y=128; // Nunchuk, center 128
  bool connected=false, nunchuk=false;
};
inline uint8_t StickByte(float v){ // -1..1 -> 0..255
  if(!std::isfinite(v)) v=0;
  return (uint8_t)std::clamp(128.0f+v*127.0f,0.0f,255.0f); }
inline WpadStatus PackWpad(const PadState&p,int channel){
  WpadStatus s; if(channel!=0||!p.connected) return s;
  s.connected=true; s.nunchuk=true; s.buttons=p.buttons;
  s.accel[0]=(int16_t)std::clamp(p.accel_x*256.0f,-1024.0f,1024.0f);
  s.accel[1]=(int16_t)std::clamp(p.accel_y*256.0f,-1024.0f,1024.0f);
  s.accel[2]=(int16_t)std::clamp(p.accel_z*256.0f,-1024.0f,1024.0f);
  s.stick_x=StickByte(p.stick_x); s.stick_y=StickByte(p.stick_y);
  return s;
}
// Connect/extension callback queue: guest callbacks pumped at KPADRead,
// never re-entrantly from init (the bootfresh11 crash lesson).
struct WpadCallbacks {
  int connect_pending=0, extension_pending=0;
  void QueueConnect(){ connect_pending++; }
  void QueueExtension(){ extension_pending++; }
  // Returns callbacks delivered this pump; capped to bound guest time.
  int Pump(int max_per_pump=4){ int n=0;
    while(connect_pending&&n<max_per_pump){ connect_pending--; n++; }
    while(extension_pending&&n<max_per_pump){ extension_pending--; n++; }
    return n; }
};
} // namespace bkr
