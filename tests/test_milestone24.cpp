// Milestone 24: manifest/link/boot integration (synthetic only).
// Tool-side manifest creation is covered in tools/test_tools.py.
#include <cassert>
#include <cstdio>
#include "kernel/runtime_session.h"
using namespace bkr;
static uint64_t Now(){ return 1; }
static void Entry(CpuContext& c){ c.pc=c.lr; }
int main(){
  // Gabe-scale counts validate without any real generated code here.
  GeneratedManifest gen; gen.game_id="RENE8P"; gen.entry_pc=0x80003000;
  gen.function_count=28819; gen.placeholder=false;
  gen.dol_sha256=std::string(64,'c'); gen.generated_sha256=std::string(64,'d');
  assert(ValidateGeneratedManifest(gen,28819)==GeneratedError::kOk);
  assert(ValidateGeneratedManifest(gen,28818)==
         GeneratedError::kCountMismatch);
  // Entry not covered by dispatch/trap refuses session start.
  CountingVideoBackend video; CountingAudioOut audio; ScriptedInput input;
  PlatformServices plat; plat.video=&video; plat.audio=&audio;
  plat.input=&input; plat.now_nanos=&Now;
  plat.documents_path="/d"; plat.bundle_path="/b";
  InjectionManifest data; data.game_id="RENE8P";
  data.files={"main.dol"}; data.total_bytes=10;
  GeneratedManifest g1=gen; g1.function_count=1;
  DispatchTable table; table.Register(0x80004000,&Entry);
  GeneratedModule mod{"RENE8P",0x80003000,1,false,nullptr};
  RuntimeSession session(plat,SessionConfig{});
  assert(session.Start(data,g1,mod,table)==BootStage::kNoGeneratedCode);
  std::printf("test_milestone24 ok\n"); return 0;
}
