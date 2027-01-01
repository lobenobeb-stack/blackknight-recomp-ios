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
  // Upstream PPCContext shape (m29): PPCFPR f64/ps1 union, cr[32]
  // byte-per-bit, split xer_*, no pc. Must compile + convert exact.
  struct UpFPR { union { double f64; uint64_t u64; }; double ps1; };
  struct UpContext { uint32_t r[32]{}; UpFPR f[32]{};
    uint32_t lr=0, ctr=0; uint8_t cr[32]{};
    uint8_t xer_so=0,xer_ov=0,xer_ca=0,xer_bc=0; };
  assert(PpcContextCoverage<UpContext>()==(1|2|8|16|32|64));
  auto gen_up = [](UpContext& u, uint8_t* base){
    u.r[3] = base ? 5 : 0; u.f[2].f64 = 3.5;
    u.cr[1] = 1; u.cr[31] = 1; u.xer_so = 1; u.xer_bc = 7; };
  CpuContext d; d.pc=0x80006124; d.cr=0x80000000u; d.xer=(1u<<29);
  SetGuestBase(arena);
  CallGeneratedCtxBase<UpContext>(gen_up, d);
  assert(d.gpr[3]==5 && d.fpr[2]==3.5);
  assert(d.cr==((1u<<31)|(1u<<30)|1u));  // input cr[0] persists
  assert(d.xer==(0x80000000u|(1u<<29)|7u));  // input xer_ca persists
  assert(d.pc==0x80006124);  // no pc upstream: left unchanged
  SetGuestBase(nullptr);
  std::printf("test_milestone25 ok\n"); return 0;
}
