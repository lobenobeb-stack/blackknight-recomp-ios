#include <cassert>
#include <cstdio>
#include <cstring>
#include "gx/texture_decode.h"
#include "gx/metal_mvp.h"
#include "audio/ax_mixer.h"
#include "input/wpad_hle.h"
#include "input/motion_synth.h"
int main(){
  using namespace bkr;
  std::vector<uint8_t> out;
  // I4: 8x4 tile, first byte 0xF0 -> white, black
  { uint8_t src[32]={0}; src[0]=0xF0;
    assert(DecodeTexture(TexFormat::kI4,src,sizeof(src),8,4,out));
    assert(out[0]==255&&out[3]==255&&out[4]==0); }
  // RGB565 red 0xF800, RGB5A3 alpha form
  { uint8_t src[32]={0}; src[0]=0xF8; src[1]=0x00;
    assert(DecodeTexture(TexFormat::kRGB565,src,sizeof(src),4,4,out));
    assert(out[0]==255&&out[1]==0&&out[2]==0); }
  { uint8_t src[32]={0}; src[0]=0x7F; src[1]=0xFF; // a=7/7, rgb=15,15,15
    assert(DecodeTexture(TexFormat::kRGB5A3,src,sizeof(src),4,4,out));
    assert(out[0]==255&&out[3]==255); }
  // RGBA8: AR half then GB half
  { uint8_t src[64]={0}; src[0]=128; src[1]=10; src[32]=20; src[33]=30;
    assert(DecodeTexture(TexFormat::kRGBA8,src,sizeof(src),4,4,out));
    assert(out[0]==10&&out[1]==20&&out[2]==30&&out[3]==128); }
  // CMPR: c0 white > c1 black, indices all 0 -> white; too-small rejected
  { uint8_t src[64]={0}; src[0]=0xFF; src[1]=0xFF;
    assert(DecodeTexture(TexFormat::kCMPR,src,sizeof(src),8,8,out));
    assert(out[0]==255&&out[3]==255);
    assert(!DecodeTexture(TexFormat::kCMPR,src,10,8,8,out)); }
  // IA8 alpha+intensity
  { uint8_t src[32]={0}; src[0]=64; src[1]=200;
    assert(DecodeTexture(TexFormat::kIA8,src,sizeof(src),4,4,out));
    assert(out[0]==200&&out[3]==64); }
  // Metal MVP plan + pipeline cache LRU
  { DrawQueue q; DrawCmd a; a.prim=Primitive::kQuads; a.vertex_count=8; a.ps.tev_stages=2; q.Push(a);
    DrawCmd b=a; q.Push(b); DrawCmd c; c.prim=Primitive::kTriangleStrip; c.vertex_count=5; q.Push(c);
    PipelineCache cache(2); auto plan=PlanFrame(q,cache);
    assert(plan.size()==3&&plan[0].index_count==12&&plan[2].index_count==9);
    assert(plan[0].new_pipeline&&!plan[1].new_pipeline&&plan[2].new_pipeline);
    assert(cache.compiles()==2);
    RingBuffer ring(1024); assert(ring.Alloc(100)==0); assert(ring.Alloc(100)==256);
    assert(ring.Alloc(2000)==SIZE_MAX); ring.ResetFrame(); assert(ring.Alloc(10)==0); }
  // AX mixer: pitch 2, pan left, loop, clipping
  { int16_t tone[4]={1000,2000,3000,4000}; AxMixer mix;
    auto&v=mix.voice(0); v.active=true; v.samples=tone; v.length=4; v.pitch=2; v.pan=-1;
    int16_t buf[8]={0}; mix.Mix(buf,4);
    assert(buf[0]==1000&&buf[1]==0&&buf[2]==3000); assert(!v.active);
    auto&w=mix.voice(1); w.active=true; w.loop=true; w.samples=tone; w.length=4; w.volume=100;
    mix.Mix(buf,4); assert(buf[0]==32767&&w.active); }
  // WPAD packing + callbacks
  { PadState p; p.buttons=kBtnA|kBtnB; p.stick_x=1; p.stick_y=-1;
    MotionSynth m; m.Swing(); p=m.Apply(p);
    auto s=PackWpad(p,0); assert(s.connected&&s.nunchuk&&s.buttons==(kBtnA|kBtnB));
    assert(s.stick_x==255&&s.stick_y==1); assert(s.accel[0]>256);
    assert(!PackWpad(p,1).connected);
    WpadCallbacks cb; cb.QueueConnect(); cb.QueueExtension();
    assert(cb.Pump()==2&&cb.Pump()==0); }
  puts("milestone3 ok"); return 0;
}
