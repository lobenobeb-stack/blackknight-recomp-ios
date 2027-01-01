// Freestanding shim header (m46). Windows LLVM ships clang +
// ld64.lld but no libc++ headers for the iOS target, so Gabe's
// real dylib compile died at ppc_context.h: 'cmath' file not
// found. These minimal headers let the generated TUs + adapter
// compile with -nostdinc++ and NO libc++ at all. ABI safety:
// only C types, C library functions (resolved from libSystem /
// the main executable via dynamic_lookup at dlopen), compiler
// builtins, and layout-identical structs (static_asserted) are
// used -- no std::string/unordered_map or any libc++ type ever
// crosses the dylib boundary. GPL-2.0-only, original.
#pragma once

#include <cstdint>
// Layout MUST match runtime/cpu/cpu_context.h exactly: the main
// executable builds CpuContext and the adapter thunks in the
// dylib read/write it by reference across the dlopen boundary.
namespace bkr {
struct CpuContext {
  uint32_t gpr[32]{}; double fpr[32]{}; uint32_t pc=0, lr=0, ctr=0, cr=0, xer=0;
  double fpr_ps1[32]{};
  uint32_t msr=0, fpscr=0, gqr[8]{}, sprg[4]{};
  bool running=false;
};
static_assert(sizeof(CpuContext) == 728,
              "CpuContext layout drift vs runtime/cpu/cpu_context.h");
using GuestFn = void (*)(CpuContext&);
// Opaque: the real DispatchTable (unordered_map) lives in the
// main executable. Register forwards through a C function the
// executable exports; no libc++ type crosses the boundary.
extern "C" bool bkr_dispatch_register(void* table, uint32_t pc,
                                      void* fn);
class DispatchTable {
 public:
  bool Register(uint32_t guest_pc, GuestFn fn) {
    return bkr_dispatch_register(this, guest_pc, (void*)fn);
  }
 private:
  // Never constructed in the dylib except the adapter's unused
  // GeneratedDispatch() static; sized to be harmless.
  alignas(8) unsigned char opaque_[64]{};
};
const DispatchTable& GeneratedDispatch();
}  // namespace bkr
