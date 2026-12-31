#include <cassert>
#include <cstdio>
#include "gx/fifo_decoder.h"
#include "kernel/vi_pacing.h"
#include "input/motion_synth.h"
#include "ios/save_paths.h"
int main(){
  using namespace bkr;
  // FIFO: nop, BP load, XF load(1), triangle draw 3 verts tev2 alpha, quad 4
  uint8_t stream[]={0x00, 0x61,1,2,3,4, 0x10,0,1,9,9,9,9,
                    0x90,0,3,2,1, 0x80,0,4,1,0, 0xFF};
  DrawQueue q; auto s=DecodeFifo(stream,sizeof(stream),q);
  assert(s.nops==1&&s.bp_loads==1&&s.xf_loads==1&&s.draws==2&&s.unknown==1);
  assert(!s.truncated); assert(q.size()==2&&q.total_vertices()==7);
  assert(q.distinct_pipelines()==2);
  uint8_t trunc[]={0x90,0}; DrawQueue q2;
  assert(DecodeFifo(trunc,sizeof(trunc),q2).truncated);
  // VI pacing
  ViPacing v; int presents=0; for(int i=0;i<60;i++) if(v.Advance()) presents++;
  assert(presents==30&&v.presented_fps()==30.0);
  v.native60=true; presents=0; for(int i=0;i<60;i++) if(v.Advance()) presents++;
  assert(presents==60);
  // Motion synth decay
  MotionSynth m; assert(!m.active()); m.Swing(); assert(m.active());
  PadState p=m.Apply(PadState{}); assert(p.accel_x>1.9f);
  for(int i=0;i<20;i++) m.Apply(PadState{}); assert(!m.active());
  // Save paths
  assert(SaveDir("/Docs")=="/Docs/nand/title/00010000/52454e45/data");
  assert(IsSafeSaveName("game_0.sav")); assert(!IsSafeSaveName("../evil"));
  assert(!IsSafeSaveName("a/b")); assert(!IsSafeSaveName(""));
  puts("milestone2 ok"); return 0;
}
