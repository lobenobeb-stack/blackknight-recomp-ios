// Milestone 33: real DOL load into guest arena + entry dispatch.
#include <cassert>
#include <cstdio>
#include <vector>
#include "kernel/runtime_session.h"
using namespace bkr;
static uint64_t Now(){ return 1; }
static uint32_t g_seen_word = 0;
static void Entry(CpuContext& c){
  // Generated-code stand-in: read loaded DOL data via guest base.
  uint8_t* base = GuestBase();
  assert(base != nullptr);
  uint32_t off = CanonAddr(0x80005000u);
  g_seen_word = (uint32_t(base[off])<<24)|(uint32_t(base[off+1])<<16)|
                (uint32_t(base[off+2])<<8)|base[off+3];
  c.gpr[3] = g_seen_word;
  c.pc = 0x80004000;
}
static void Idle(CpuContext& c){ (void)c; }
static void Put32(std::vector<uint8_t>& d, size_t off, uint32_t v){
  d[off]=v>>24; d[off+1]=v>>16; d[off+2]=v>>8; d[off+3]=v;
}
int main(){
  std::vector<uint8_t> dol(0x100+32, 0);
  Put32(dol,0x00,0x100); Put32(dol,0x48,0x80003000); Put32(dol,0x90,16);
  Put32(dol,0x1C,0x110); Put32(dol,0x64,0x80005000); Put32(dol,0xAC,16);
  Put32(dol,0xD8,0x80006000); Put32(dol,0xDC,0x200); Put32(dol,0xE0,0x80003000);
  Put32(dol,0x100,0x4E800020u);          // blr at entry
  Put32(dol,0x110,0xDEADBEEFu);          // data word
  GuestMemory mem; DolLoadStats ds;
  assert(LoadDol(mem,dol.data(),dol.size(),ds)==DolError::kOk);
  assert(ds.entry_pc==0x80003000 && ds.text_sections==1 && ds.data_sections==1);
  assert(ds.bytes_loaded==32 && ds.bss_bytes==0x200);
  uint32_t v=0; assert(mem.ld32(0x80005000,v)&&v==0xDEADBEEFu);
  assert(mem.ld32(0x00003000,v)&&v==0x4E800020u);  // alias sees text
  uint8_t b=1; assert(mem.ld8(0x80006000,b)&&b==0); // BSS zeroed
  // Malformed refusals, no partial claim.
  auto bad=dol; Put32(bad,0x90,0xFFFFFF);
  assert(LoadDol(mem,bad.data(),bad.size(),ds)==DolError::kSectionFileOverrun);
  bad=dol; Put32(bad,0x48,0xC8000000u);
  assert(LoadDol(mem,bad.data(),bad.size(),ds)==DolError::kSectionBadAddress);
  bad=dol; Put32(bad,0xE0,0x12345678u);
  assert(LoadDol(mem,bad.data(),bad.size(),ds)==DolError::kBadEntry);
  assert(LoadDol(mem,dol.data(),16,ds)==DolError::kTooSmall);

  CountingVideoBackend video; CountingAudioOut audio; ScriptedInput input;
  PlatformServices plat; plat.video=&video; plat.audio=&audio;
  plat.input=&input; plat.now_nanos=&Now;
  plat.documents_path="/tmp/bkr-test-docs"; plat.bundle_path="/bundle";
  InjectionManifest data; data.game_id="RENE8P";
  data.files={"GameData/main.dol"}; data.total_bytes=dol.size();
  GeneratedManifest gen; gen.game_id="RENE8P"; gen.entry_pc=0x80003000;
  gen.function_count=2; gen.placeholder=false;
  gen.dol_sha256=std::string(64,'a'); gen.generated_sha256=std::string(64,'b');
  DispatchTable table; table.Register(0x80003000,&Entry);
  table.Register(0x80004000,&Idle);
  GeneratedModule mod{"RENE8P",0x80003000,2,false,nullptr};
  RuntimeSession session(plat,SessionConfig{});
  // Entry mismatch between DOL header and manifest/module refuses.
  auto mismatch=dol; Put32(mismatch,0xE0,0x80004000);
  assert(session.Start(data,gen,mod,table,nullptr,
                       mismatch.data(),mismatch.size())==
         BootStage::kDolLoadFailed);
  assert(session.Start(data,gen,mod,table,nullptr,
                       dol.data(),dol.size())==BootStage::kReadyToBoot);
  assert(session.dol_loaded());
  assert(session.stats().dol_bytes_loaded==32);
  assert(session.stats().entry_pc==0x80003000);
  assert(session.ctx().gpr[1]==0x817F0000u);  // m71 stack below FST/arena hi
  assert(GuestBase()!=nullptr);
  assert(session.RunFrame());
  assert(g_seen_word==0xDEADBEEFu);
  assert(session.ctx().gpr[3]==0xDEADBEEFu);
  assert(session.stats().guest_steps>=1);
  session.Shutdown();
  assert(GuestBase()==nullptr);
  std::printf("test_milestone33 ok\n"); return 0;
}
