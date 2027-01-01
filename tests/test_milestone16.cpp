#include <cassert>
#include <cstdio>
#include "audio/ax_pipeline.h"
int main(){
  using namespace bkr; AxPipeline p; int16_t out[24]={};
  // Voice before init rejected counted.
  static int16_t tone[64]; for(int i=0;i<64;i++) tone[i]=10000;
  AxMessage start{AxCmd::kVoiceStart,0,0,tone,64,true};
  assert(p.Post(start)); assert(p.StepBlock(out,12)==0); assert(p.messages_rejected==1);
  AxMessage init{AxCmd::kInit}; assert(p.Post(init)); assert(p.Post(start));
  AxMessage vol{AxCmd::kVoiceVolume,0,0.5f}; assert(p.Post(vol));
  AxMessage bad{AxCmd::kVoicePan,0,2.0f}; assert(p.Post(bad));
  size_t n=p.StepBlock(out,12); assert(n==11); // SRC lookahead first block
  assert(p.messages_applied==3 && p.messages_rejected==2);
  assert(out[0]>4000 && out[0]<6000); // 10000*0.5 pan center
  n=p.StepBlock(out,12); assert(n==12); assert(p.blocks_rendered==2);
  AxMessage stop{AxCmd::kVoiceStop,0}; assert(p.Post(stop));
  p.StepBlock(out,12); p.StepBlock(out,12);
  assert(p.mixer.active_voices()==0);
  std::printf("milestone16 ok\n"); return 0;
}
