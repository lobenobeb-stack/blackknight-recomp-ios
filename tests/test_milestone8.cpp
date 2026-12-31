// Milestone 8: Gabe's WiiNative gx_metal + gx_softfb integrated verbatim
// (EFB/XFB software framebuffer seam), plus ios_ipc DI/FS glue values.
#include <cassert>
#include <cstdint>
#include <cstring>
#include "wiinative/gx_softfb.h"
#include "ios/ios_ipc.h"
static uint8_t guest[8192];
static int guest_write(void*, uint32_t addr, const uint8_t* d, size_t n){
  addr-=0x1000; if(addr>=sizeof guest || n>sizeof guest-addr) return -1;
  std::memcpy(guest+addr,d,n); return 0;
}
static int guest_read(void*, uint32_t addr, uint8_t* d, size_t n){
  addr-=0x1000; if(addr>=sizeof guest || n>sizeof guest-addr) return -1;
  std::memcpy(d,guest+addr,n); return 0;
}
int main(){
  // Alpha-test decode: canonical 0x3F0000 = always AND always.
  gx_alpha_test at; gx_alpha_test_decode(0x3F0000,&at);
  assert(gx_alpha_test_passes(&at,0) && gx_alpha_test_passes(&at,255));
  gx_alpha_test_decode(0,&at); assert(!gx_alpha_test_passes(&at,255));
  // SoftFB legacy raster: red clip-space triangle over black clear.
  gx_softfb fb; assert(gx_softfb_init(&fb,64,48)==0);
  gx_softfb_clear(&fb,0,0,0);
  gx_metal_vertex v[3]={};
  const float pos[3][4]={{-0.5f,-0.5f,-0.5f,1},{0.5f,-0.5f,-0.5f,1},{0,0.5f,-0.5f,1}};
  for(int i=0;i<3;i++){ std::memcpy(v[i].position,pos[i],sizeof pos[i]);
    v[i].color[0]=1; v[i].color[3]=1; }
  gx_softfb_draw_triangles(&fb,v,3,nullptr,0,0);
  assert(fb.triangles_drawn==1 && gx_softfb_nonblank_pixels(&fb,0,0,0)>100);
  // EFB->XFB snapshot, then guest YUV422 copy + VI scanout round-trip.
  assert(gx_softfb_efb_copy(&fb,0,0,64,48,0,0,0,0,255)==0);
  assert(fb.xfb_valid && gx_softfb_xfb_nonblank_pixels(&fb,0,0,0)>100);
  gx_efb_copy_snapshot copy{}; copy.dest_address=0x1000; copy.dest_stride_bytes=160;
  copy.width=64; copy.height=48;
  std::memset(guest,0xAA,sizeof guest);
  assert(gx_softfb_efb_copy_to_guest(&fb,&copy,guest_write,nullptr)==0);
  assert(guest[128]==0xAA && guest[159]==0xAA); // padding unwritten
  uint8_t rgb[64*48*3];
  assert(gx_softfb_vi_scanout_rgb(0x1000,guest_read,nullptr,64,48,160,rgb,sizeof rgb)==0);
  size_t red=0; for(size_t i=0;i<64*48;i++) if(rgb[i*3]>150) red++;
  assert(red>100);
  // Bad guest write fails honestly, no fabricated success.
  copy.dest_address=0x1000+sizeof guest-10;
  assert(gx_softfb_efb_copy_to_guest(&fb,&copy,guest_write,nullptr)!=0);
  gx_softfb_free(&fb);
  // ios_ipc DI/FS glue: DVDLowRead code + disc->FS error mapping.
  assert(bkr::kDiLowRead==0x71);
  assert(bkr::FsErrorFromDisc(0)==bkr::kFsOk);
  assert(bkr::FsErrorFromDisc(1)==bkr::kFsNotFound);
  assert(bkr::FsErrorFromDisc(2)==bkr::kFsInvalid);
  return 0;
}
