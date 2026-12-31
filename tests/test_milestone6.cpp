// Milestone 6: Gabe's actual WiiNative code integrated verbatim —
// runtime/wiinative/wpad_hle.c (WPAD/KPAD traps, callback queue,
// WPADData packing, swing pulse) and gx_texture.c (all GX formats
// incl. paletted TLUT + CMPR). Synthetic inputs only, no game data.
#include <cassert>
#include <cstring>
#include "wiinative/wpad_hle.h"
#include "wiinative/gx_texture.h"
int main() {
  wn_wpad_hle h{}; assert(wn_wpad_hle_add_defaults(&h)==0);
  assert(h.count==12 && h.enabled);
  wii_hle_input in{}; in.buttons=WN_WII_BTN_A|WN_WII_NUNCHUK_Z;
  in.nunchuk_stick_x=40; in.nunchuk_stick_y=-40;
  uint8_t buf[WN_WPAD_DATA_SIZE];
  assert(wn_wpad_hle_pack(&h,&in,buf)==WN_WPAD_DATA_SIZE);
  assert(buf[0]==0x28 && buf[1]==0x00); // A 0x0800 | Z 0x2000 BE
  assert(buf[0x28]==WN_WPAD_DEV_FREESTYLE && buf[0x29]==0);
  assert((int8_t)buf[0x30]==40 && (int8_t)buf[0x31]==-40);
  // Swing edge synthesizes accel pulse, then decays.
  in.buttons=WN_WII_BTN_SWING; wn_wpad_hle_pack(&h,&in,buf);
  assert(buf[2]==0x01 && buf[3]==0x5E); // ax=350 BE
  // Dispatch: WPADRead ch0 fills buffer; ch1 no controller.
  in.buttons=WN_WII_BTN_B;
  auto r=wn_wpad_hle_dispatch(&h,WN_WPAD_READ,0,0x80001000,0,&in);
  assert(r.write_addr==0x80001000 && r.write_len==WN_WPAD_DATA_SIZE);
  assert(r.buf[0]==0x04 && r.buf[1]==0x00); // B 0x0400
  r=wn_wpad_hle_dispatch(&h,WN_WPAD_PROBE,1,0x80002000,0,&in);
  assert(r.buf[3]==WN_WPAD_DEV_NOT_FOUND);
  assert((int32_t)r.r3==WN_WPAD_ERR_NO_CONTROLLER);
  // GX texture: I8 8x4 tile, RGBA8, CMPR, paletted C4, invalid.
  assert(gx_texture_size(GX_I8,8,4)==32);
  uint8_t src[64]={}; uint8_t out[8*8*4];
  memset(src,0x80,sizeof src);
  assert(gx_decode_rgba8(GX_I8,8,4,src,32,out,sizeof out)==0);
  assert(out[0]==0x80 && out[3]==0x80); // I8: alpha=intensity (WiiNative decoder)
  assert(gx_decode_rgba8(GX_C4,8,8,src,32,out,sizeof out)==-1);
  uint8_t pal[32]={0xFF,0xFF}; // IA8 entry0: alpha FF intensity FF
  memset(src,0,32); assert(gx_decode_rgba8_tlut(GX_C4,8,8,src,32,GX_TLUT_IA8,pal,16,out,sizeof out)==0);
  assert(out[0]==0xFF && out[3]==0xFF);
  assert(gx_texture_size(GX_CMPR,8,8)==32);
  assert(gx_decode_rgba8((gx_format)99,8,8,src,32,out,sizeof out)==-1);
  return 0;
}
