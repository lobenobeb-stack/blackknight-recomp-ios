// Milestone 25: PPC context bridge (synthetic generated signatures).
#include <cassert>
#include <cstdio>
#include "cpu/ppc_context_bridge.h"
using namespace bkr;
struct PPCContext { uint32_t r[32]{}; double f[32]{}; uint32_t pc=0,lr=0,ctr=0,cr=0,xer=0; };
struct AltContext { uint32_t gpr[32]{}; double fpr[32]{}; uint32_t pc=0,lr=0; };
static void GenCtx(PPCContext& c){ c.r[3]+=1; c.f[1]=2.5; c.pc=c.lr; }
static void GenCtxBase(PPCContext& c, uint8_t* base){
  c.r[4]=base?0xAA:0; c.pc=c.lr; }
static void GenAlt(AltContext& c){ c.gpr[5]=9; c.pc=c.lr; }
int main(){
  assert(PpcContextCoverage<PPCContext>()==0x7F);
  assert(PpcContextCoverage<AltContext>()==(1|2|4|8));
  CpuContext c; c.gpr[3]=41; c.pc=0x80003000; c.lr=0x80004000; c.ctr=7;
  CallGeneratedCtx<PPCContext>(&GenCtx,c);
  assert(c.gpr[3]==42 && c.fpr[1]==2.5 && c.pc==0x80004000 && c.ctr==7);
  uint8_t arena[16]={}; SetGuestBase(arena);
  assert(GuestBase()==arena);
  CallGeneratedCtxBase<PPCContext>(&GenCtxBase,c);
  assert(c.gpr[4]==0xAA);
  SetGuestBase(nullptr);
  CallGeneratedCtxBase<PPCContext>(&GenCtxBase,c);
  assert(c.gpr[4]==0);
  CallGeneratedCtx<AltContext>(&GenAlt,c);
  assert(c.gpr[5]==9 && c.pc==0x80004000);
  std::printf("test_milestone25 ok\n"); return 0;
}
