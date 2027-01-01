// Generated-code dispatch interface (milestone 1). Original, GPL-2.0-only.
// Generated C++ (private, from Gabe's own main.dol) registers one function
// per guest PC here; runtime calls through this table. No generated code
// is in this repo -- see generated_placeholder/ and docs/PRIVATE_INJECTION.md.
#pragma once
#include <cstdint>
#include <unordered_map>
namespace bkr {
struct CpuContext {
  uint32_t gpr[32]{}; double fpr[32]{}; uint32_t pc=0, lr=0, ctr=0, cr=0, xer=0;
  // m37: adapter thunks build a fresh PPCContext per generated
  // call; without carrying these, msr/fpscr/GQR/SPRG and paired-
  // single ps1 reset to 0 on every entry (EE off = IRQ delivery
  // impossible, GQR quantisation wrong after first call).
  double fpr_ps1[32]{};
  uint32_t msr=0, fpscr=0, gqr[8]{}, sprg[4]{};
  bool running=false;
};
using GuestFn = void (*)(CpuContext&);
class DispatchTable {
 public:
  // Returns false on null fn or duplicate PC (first registration wins;
  // duplicates counted so a private adapter cannot silently shadow).
  bool Register(uint32_t guest_pc, GuestFn fn){
    if(!fn) return false;
    if(table_.count(guest_pc)){ duplicates_++; return false; }
    table_[guest_pc]=fn; return true; }
  bool Contains(uint32_t guest_pc) const { return table_.count(guest_pc)!=0; }
  uint64_t duplicates() const { return duplicates_; }
  GuestFn Lookup(uint32_t guest_pc) const { auto it=table_.find(guest_pc); return it==table_.end()?nullptr:it->second; }
  size_t size() const { return table_.size(); }
  // Returns false when no recompiled function covers pc (interpreter
  // fallback / HOME-menu RSO path handles it in later milestone).
  bool Call(CpuContext& ctx) const { GuestFn fn=Lookup(ctx.pc); if(!fn) return false; fn(ctx); return true; }
 private:
  std::unordered_map<uint32_t,GuestFn> table_;
  uint64_t duplicates_=0;
};
// Provided by private generated code at link time in real builds;
// placeholder TU provides an empty table so CI links without game data.
const DispatchTable& GeneratedDispatch();
} // namespace bkr
