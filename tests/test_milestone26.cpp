// Milestone 26: session FIFO -> vertex loader -> DrawQueue -> video
// present wiring (synthetic FIFO triangle, counting backend).
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include "kernel/runtime_session.h"
using namespace bkr;
static uint64_t Now(){ return 1; }
static void Idle(CpuContext& c){ (void)c; }
static void put32(std::vector<uint8_t>& s,uint32_t v){
  s.push_back(v>>24);s.push_back(v>>16);s.push_back(v>>8);s.push_back(v);}
static void putf(std::vector<uint8_t>& s,float f){
  uint32_t v; std::memcpy(&v,&f,4); put32(s,v);}
static void cp(std::vector<uint8_t>& s,uint8_t r,uint32_t v){
  s.push_back(0x08);s.push_back(r);put32(s,v);}
int main(){
  CountingVideoBackend video; CountingAudioOut audio; ScriptedInput input;
  PlatformServices plat; plat.video=&video; plat.audio=&audio;
  plat.input=&input; plat.now_nanos=&Now;
  plat.documents_path="/tmp/bkr-test-docs26"; plat.bundle_path="/b";
  InjectionManifest data; data.game_id="RENE8P";
  data.files={"GameData/main.dol"}; data.total_bytes=100;
  GeneratedManifest gen; gen.game_id="RENE8P"; gen.entry_pc=0x80006124;
  gen.function_count=1; gen.placeholder=false;
  gen.dol_sha256=std::string(64,'a'); gen.generated_sha256=std::string(64,'b');
  DispatchTable table; table.Register(0x80006124,&Idle);
  GeneratedModule mod{"RENE8P",0x80006124,1,false,nullptr};
  RuntimeSession session(plat,SessionConfig{});
  assert(session.Start(data,gen,mod,table)==BootStage::kReadyToBoot);
  // Real GX FIFO triangle (pos+tex0 direct f32, m19 shape).
  std::vector<uint8_t> s;
  cp(s,0x50,1u<<9); cp(s,0x60,1u); cp(s,0x70,9u|(9u<<21));
  s.push_back(0x90); s.push_back(0); s.push_back(3);
  for(int i=0;i<3;i++){ putf(s,i-1.0f);putf(s,0);putf(s,-0.5f);
                        putf(s,0.25f);putf(s,0.75f); }
  assert(session.SubmitFifo(s.data(),s.size()));
  assert(session.stats().fifo_draws==1);
  assert(session.stats().fifo_vertices==3);
  assert(video.draw_queues==1 && video.queued_draws==1 &&
         video.queued_vertices==3);
  // Skeleton/NOP bytes counted, no draw queue faked.
  uint8_t nop[4]={0,0,0,0};
  assert(session.SubmitFifo(nop,sizeof(nop)));
  assert(video.draw_queues==1 && video.fifo_bytes==4);
  assert(!session.SubmitFifo(nullptr,4));
  for(int i=0;i<2;i++) assert(session.RunFrame());
  assert(video.presents==1);  // original-30 VI pacing
  session.Shutdown();
  std::printf("test_milestone26 ok\n"); return 0;
}
