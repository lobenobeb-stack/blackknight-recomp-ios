// Milestone 23: platform services + runtime session wiring (synthetic).
#include <cassert>
#include <cstdio>
#include "kernel/runtime_session.h"
using namespace bkr;
static uint64_t Now(){ return 123456789; }
static void Entry(CpuContext& c){ c.gpr[3]++; c.pc=0x80004000; }
static void Idle(CpuContext& c){ /* pc unchanged: frame yield */ (void)c; }
int main(){
  CountingVideoBackend video; CountingAudioOut audio; ScriptedInput input;
  PadState pad; pad.buttons=kBtnA; pad.stick_x=0.5f; input.script={pad};
  PlatformServices plat; plat.video=&video; plat.audio=&audio;
  plat.input=&input; plat.now_nanos=&Now;
  plat.documents_path="/tmp/bkr-test-docs"; plat.bundle_path="/bundle";
  assert(ValidatePlatformServices(plat)==kPlatformOk);
  PlatformServices incomplete=plat; incomplete.audio=nullptr;
  assert(ValidatePlatformServices(incomplete)==kMissingAudio);
  InjectionManifest data; data.game_id="RENE8P";
  data.files={"GameData/main.dol"}; data.total_bytes=100;
  GeneratedManifest gen; gen.game_id="RENE8P"; gen.entry_pc=0x80003000;
  gen.function_count=2; gen.placeholder=false;
  gen.dol_sha256=std::string(64,'a'); gen.generated_sha256=std::string(64,'b');
  DispatchTable table; table.Register(0x80003000,&Entry);
  table.Register(0x80004000,&Idle);
  GeneratedModule mod{"RENE8P",0x80003000,2,false,nullptr};
  SessionConfig cfg; cfg.native60=false; cfg.step_budget=100;
  RuntimeSession session(plat,cfg);
  // Placeholder module refuses before any platform init side effects.
  GeneratedModule ph{"RENE8P",0,0,true,nullptr};
  assert(session.Start(data,gen,ph,table)==BootStage::kNoGeneratedCode);
  assert(session.Start(data,gen,mod,table)==BootStage::kReadyToBoot);
  uint8_t fifo[64]={}; session.SubmitFifo(fifo,sizeof(fifo));
  for(int i=0;i<60;i++) assert(session.RunFrame());
  const SessionStats& st=session.stats();
  assert(st.frames==60 && st.presents==30);       // original 30 present
  assert(st.guest_steps>=60 && st.uncovered_pcs==0);
  assert(st.input_polls==60 && session.last_wpad().buttons==kBtnA);
  assert(session.last_wpad().stick_x>128);
  assert(video.fifo_bytes==64 && video.presents==30);
  // AX not initialized: no audio frames faked, cadence still exact
  // once initialized (4000 blocks/s -> 48000 frames/s at 48k).
  assert(st.audio_frames_48k==0);
  AxMessage init{AxCmd::kInit}; assert(session.ax().Post(init));
  for(int i=0;i<60;i++) assert(session.RunFrame());
  uint64_t frames=session.stats().audio_frames_48k;
  assert(frames>=47900 && frames<=48100);
  assert(audio.total_frames==frames);
  session.Shutdown();
  // Uncovered PC: counted + reported, frame returns false.
  DispatchTable t2; t2.Register(0x80003000,&Entry);
  GeneratedManifest g2=gen; g2.function_count=1;
  GeneratedModule m2{"RENE8P",0x80003000,1,false,nullptr};
  RuntimeSession s2(plat,cfg);
  assert(s2.Start(data,g2,m2,t2)==BootStage::kReadyToBoot);
  assert(!s2.RunFrame());
  assert(s2.stats().uncovered_pcs==1);
  assert(s2.stats().last_uncovered_pc==0x80004000);
  s2.Shutdown();
  std::printf("test_milestone23 ok\n"); return 0;
}
