// Milestone 22: generated-module linking contract (synthetic only).
#include <cassert>
#include <cstdio>
#include "cpu/generated_link.h"
using namespace bkr;
static void FnA(CpuContext& c){ c.gpr[3]=1; c.pc=c.lr; }
static void FnB(CpuContext& c){ c.gpr[3]=2; c.pc=c.lr; }
static void RegisterAll(DispatchTable& t){
  t.Register(0x80003000, &FnA); t.Register(0x80004000, &FnB);
  t.Register(0x80003000, &FnB);  // duplicate: first wins, counted
  t.Register(0x80005000, nullptr);
}
int main(){
  // Public placeholder module: empty, refuses boot validation.
  const GeneratedModule& ph = GeneratedModuleInfo();
  assert(ph.placeholder && ph.function_count==0 && !ph.register_all);
  assert(GeneratedDispatch().size()==0);
  GeneratedManifest man; man.game_id="RENE8P"; man.entry_pc=0x80003000;
  man.function_count=2; man.placeholder=false;
  man.dol_sha256=std::string(64,'a'); man.generated_sha256=std::string(64,'b');
  DispatchTable empty;
  assert(ValidateLinkedModule(ph,man,empty)==GeneratedError::kPlaceholder);
  // Synthetic private module: duplicates counted, count mismatch caught.
  GeneratedModule mod{"RENE8P",0x80003000,2,false,&RegisterAll};
  DispatchTable t; assert(BuildDispatch(mod,t)==2);
  assert(t.duplicates()==1); assert(t.Contains(0x80003000));
  assert(ValidateLinkedModule(mod,man,t)==GeneratedError::kCountMismatch);
  // Clean registration validates; entry/region mismatches refuse.
  DispatchTable clean; clean.Register(0x80003000,&FnA);
  clean.Register(0x80004000,&FnB);
  assert(ValidateLinkedModule(mod,man,clean)==GeneratedError::kOk);
  GeneratedModule bad_entry=mod; bad_entry.entry_pc=0x80004000;
  assert(ValidateLinkedModule(bad_entry,man,clean)==
         GeneratedError::kEntryMismatch);
  GeneratedModule bad_region=mod; bad_region.game_id="RENP8P";
  assert(ValidateLinkedModule(bad_region,man,clean)==
         GeneratedError::kWrongRegion);
  CpuContext ctx; ctx.pc=0x80003000; ctx.lr=0x80006000;
  assert(clean.Call(ctx) && ctx.gpr[3]==1 && ctx.pc==0x80006000);
  std::printf("test_milestone22 ok\n"); return 0;
}
