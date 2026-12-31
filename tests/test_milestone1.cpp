#include <cassert>
#include <cstdio>
#include "cpu/cpu_context.h"
#include "ios/private_injection.h"
#include "gx/draw_queue.h"
#include "audio/audio_out.h"
using namespace bkr;
static void FakeFn(CpuContext& c){ c.gpr[3]=42; c.pc+=4; }
int main(){
  assert(IsSupportedGameId("RENE8P")); assert(!IsSupportedGameId("RENP8P"));
  DispatchTable d; d.Register(0x80003000,&FakeFn);
  CpuContext ctx; ctx.pc=0x80003000; assert(d.Call(ctx)); assert(ctx.gpr[3]==42);
  ctx.pc=0xdead0000; assert(!d.Call(ctx));
  assert(GeneratedDispatch().size()==0); // placeholder, no game code
  InjectionManifest m{"RENE8P",{"GameData/main.dol","GameData/files/a.bin"},123};
  assert(ValidateManifest(m)==InjectionError::kOk);
  m.game_id="RENJ8P"; assert(ValidateManifest(m)==InjectionError::kWrongRegion);
  m.game_id="RENE8P"; m.files={"../evil"}; assert(ValidateManifest(m)==InjectionError::kUnsafePath);
  m.files={"GameData/files/a.bin"}; assert(ValidateManifest(m)==InjectionError::kMissingMainDol);
  DrawQueue q; DrawCmd a; a.vertex_count=3; q.Push(a); q.Push(a);
  DrawCmd b; b.vertex_count=6; b.ps.tev_stages=4; q.Push(b);
  DrawCmd z; z.vertex_count=0; q.Push(z);
  assert(q.size()==3); assert(q.total_vertices()==12); assert(q.distinct_pipelines()==2);
  CountingAudioOut au; assert(au.Init(48000)); int16_t buf[4]={}; au.PushStereo(buf,2);
  assert(au.total_frames==2);
  std::puts("milestone1 ok"); return 0;
}
