// PPC context bridge (milestone 25; upstream layout fixed m29).
// Real upstream PPCContext (runtime/cpu/ppc_context.h, GPL-2.0-only,
// read 2026-12-31): r[32], f[32] PPCFPR union {f64/u64, ps1},
// lr, ctr, cr[32] one byte per CR bit ([4n]=LT [4n+1]=GT [4n+2]=EQ
// [4n+3]=SO), xer_so/xer_ov/xer_ca/xer_bc bytes, NO pc field.
// The m25 bridge assigned double->PPCFPR and uint32->cr[32], which
// cannot compile against that layout; detection below handles both
// the upstream shape and plain synthetic shapes. CpuContext.cr/xer
// use PPC register bit numbering (CR bit i = 1u<<(31-i); XER SO/OV/
// CA = bits 0/1/2, byte count = low 8 bits). No pc upstream means
// c.pc is left unchanged by a generated call (return/yield semantics
// are a runtime-session gate, not invented here).
// The private generated_adapter.cpp (emitted locally by
// tools/generate_adapter.py from Gabe's own generated tree, never
// committed/uploaded) is the only TU that knows the generated
// functions' native context type. This header converts between our
// CpuContext and that type without guessing its layout at compile
// time in public CI: member detection (r/gpr, f/fpr, pc/lr/ctr/cr/
// xer, paired-single ps) picks the fields that actually exist, and
// anything absent is left default -- counted by the adapter report,
// never silently claimed exact. Concepts/credit: upstream
// BlackKnightRecomp (yunophilia, GPL-2.0-only) generated functions
// take a PPC context (+ guest base on some signatures); no upstream
// or generated code is copied here.
#pragma once
#include <cstdint>
#include <type_traits>
#include <utility>
#include "cpu_context.h"
namespace bkr {

// Guest RAM base handed to generated functions whose signature takes
// one (upstream mirrors MEM1/MEM2 in a 4 GiB reservation; iOS uses
// the masked arena in kernel/guest_memory.h, so the base is the arena
// pointer and generated addressing must go through CanonAddr-aware
// helpers -- exact upstream addressing is a private-build gate).
// m46: NOT an inline static -- the adapter thunks live in the
// dlopened generated dylib, and an inline-function static is a
// separate copy per binary, so the dylib would see GuestBase()
// == nullptr forever. The slot is defined once in the main
// executable (upstream_hooks.cpp, anchored for export) and the
// dylib resolves it via dynamic_lookup.
extern "C" uint8_t** bkr_guest_base_slot();
inline uint8_t*& GuestBaseSlot() { return *bkr_guest_base_slot(); }
inline void SetGuestBase(uint8_t* base) { GuestBaseSlot() = base; }
inline uint8_t* GuestBase() { return GuestBaseSlot(); }

namespace detail {
template <typename T, typename = void> struct HasR : std::false_type {};
template <typename T>
struct HasR<T, std::void_t<decltype(std::declval<T&>().r[0])>>
    : std::true_type {};
template <typename T, typename = void> struct HasGpr : std::false_type {};
template <typename T>
struct HasGpr<T, std::void_t<decltype(std::declval<T&>().gpr[0])>>
    : std::true_type {};
template <typename T, typename = void> struct HasF : std::false_type {};
template <typename T>
struct HasF<T, std::void_t<decltype(std::declval<T&>().f[0])>>
    : std::true_type {};
template <typename T, typename = void> struct HasFpr : std::false_type {};
template <typename T>
struct HasFpr<T, std::void_t<decltype(std::declval<T&>().fpr[0])>>
    : std::true_type {};
template <typename T, typename = void> struct HasPc : std::false_type {};
template <typename T>
struct HasPc<T, std::void_t<decltype(std::declval<T&>().pc)>>
    : std::true_type {};
template <typename T, typename = void> struct HasLr : std::false_type {};
template <typename T>
struct HasLr<T, std::void_t<decltype(std::declval<T&>().lr)>>
    : std::true_type {};
template <typename T, typename = void> struct HasCtr : std::false_type {};
template <typename T>
struct HasCtr<T, std::void_t<decltype(std::declval<T&>().ctr)>>
    : std::true_type {};
template <typename T, typename = void> struct HasCr : std::false_type {};
template <typename T>
struct HasCr<T, std::void_t<decltype(std::declval<T&>().cr)>>
    : std::true_type {};
template <typename T, typename = void> struct HasXer : std::false_type {};
template <typename T>
struct HasXer<T, std::void_t<decltype(std::declval<T&>().xer)>>
    : std::true_type {};
// Upstream shapes: f[i].f64 (PPCFPR union), cr[i] byte-per-bit,
// split xer_* fields.
template <typename T, typename = void> struct HasF64 : std::false_type {};
template <typename T>
struct HasF64<T, std::void_t<decltype(std::declval<T&>().f[0].f64)>>
    : std::true_type {};
template <typename T, typename = void> struct HasPs1 : std::false_type {};
template <typename T>
struct HasPs1<T, std::void_t<decltype(std::declval<T&>().f[0].ps1)>>
    : std::true_type {};
template <typename T, typename = void> struct HasCrArray : std::false_type {};
template <typename T>
struct HasCrArray<T, std::void_t<decltype(std::declval<T&>().cr[0])>>
    : std::true_type {};
template <typename T, typename = void> struct HasXerParts : std::false_type {};
template <typename T>
struct HasXerParts<T, std::void_t<decltype(std::declval<T&>().xer_so),
                                  decltype(std::declval<T&>().xer_ov),
                                  decltype(std::declval<T&>().xer_ca),
                                  decltype(std::declval<T&>().xer_bc)>>
    : std::true_type {};
}  // namespace detail

// Which register groups a context type carries (adapter diagnostics).
template <typename T>
inline uint32_t PpcContextCoverage() {
  uint32_t m = 0;
  if (detail::HasR<T>::value || detail::HasGpr<T>::value) m |= 1;
  if (detail::HasF<T>::value || detail::HasFpr<T>::value) m |= 2;
  if (detail::HasPc<T>::value) m |= 4;
  if (detail::HasLr<T>::value) m |= 8;
  if (detail::HasCtr<T>::value) m |= 16;
  if (detail::HasCr<T>::value) m |= 32;
  if (detail::HasXer<T>::value || detail::HasXerParts<T>::value) m |= 64;
  return m;
}

namespace detail {
template <typename T, typename = void> struct HasMsr : std::false_type {};
template <typename T>
struct HasMsr<T, std::void_t<decltype(std::declval<T&>().msr)>>
    : std::true_type {};
template <typename T, typename = void> struct HasFpscr : std::false_type {};
template <typename T>
struct HasFpscr<T, std::void_t<decltype(std::declval<T&>().fpscr)>>
    : std::true_type {};
template <typename T, typename = void> struct HasGqr : std::false_type {};
template <typename T>
struct HasGqr<T, std::void_t<decltype(std::declval<T&>().gqr[0])>>
    : std::true_type {};
template <typename T, typename = void> struct HasSprg : std::false_type {};
template <typename T>
struct HasSprg<T, std::void_t<decltype(std::declval<T&>().sprg[0])>>
    : std::true_type {};
}  // namespace detail

template <typename T>
inline T ToPpcContext(const CpuContext& c) {
  T t{};
  if constexpr (detail::HasR<T>::value) {
    for (int i = 0; i < 32; i++) t.r[i] = c.gpr[i];
  } else if constexpr (detail::HasGpr<T>::value) {
    for (int i = 0; i < 32; i++) t.gpr[i] = c.gpr[i];
  }
  if constexpr (detail::HasF64<T>::value) {
    for (int i = 0; i < 32; i++) {
      t.f[i].f64 = c.fpr[i];
      if constexpr (detail::HasPs1<T>::value) t.f[i].ps1 = c.fpr_ps1[i];
    }
  } else if constexpr (detail::HasF<T>::value) {
    for (int i = 0; i < 32; i++) t.f[i] = c.fpr[i];
  } else if constexpr (detail::HasFpr<T>::value) {
    for (int i = 0; i < 32; i++) t.fpr[i] = c.fpr[i];
  }
  if constexpr (detail::HasPc<T>::value) t.pc = c.pc;
  if constexpr (detail::HasLr<T>::value) t.lr = c.lr;
  if constexpr (detail::HasCtr<T>::value) t.ctr = c.ctr;
  if constexpr (detail::HasCrArray<T>::value) {
    for (int i = 0; i < 32; i++)
      t.cr[i] = (uint8_t)((c.cr >> (31 - i)) & 1u);
  } else if constexpr (detail::HasCr<T>::value) {
    t.cr = c.cr;
  }
  if constexpr (detail::HasXerParts<T>::value) {
    t.xer_so = (uint8_t)((c.xer >> 31) & 1u);
    t.xer_ov = (uint8_t)((c.xer >> 30) & 1u);
    t.xer_ca = (uint8_t)((c.xer >> 29) & 1u);
    t.xer_bc = (uint8_t)(c.xer & 0xFFu);
  } else if constexpr (detail::HasXer<T>::value) {
    t.xer = c.xer;
  }
  if constexpr (detail::HasMsr<T>::value) t.msr = c.msr;
  if constexpr (detail::HasFpscr<T>::value) t.fpscr = c.fpscr;
  if constexpr (detail::HasGqr<T>::value)
    for (int i = 0; i < 8; i++) t.gqr[i] = c.gqr[i];
  if constexpr (detail::HasSprg<T>::value)
    for (int i = 0; i < 4; i++) t.sprg[i] = c.sprg[i];
  return t;
}

template <typename T>
inline void FromPpcContext(const T& t, CpuContext& c) {
  if constexpr (detail::HasR<T>::value) {
    for (int i = 0; i < 32; i++) c.gpr[i] = (uint32_t)t.r[i];
  } else if constexpr (detail::HasGpr<T>::value) {
    for (int i = 0; i < 32; i++) c.gpr[i] = (uint32_t)t.gpr[i];
  }
  if constexpr (detail::HasF64<T>::value) {
    for (int i = 0; i < 32; i++) {
      c.fpr[i] = (double)t.f[i].f64;
      if constexpr (detail::HasPs1<T>::value)
        c.fpr_ps1[i] = (double)t.f[i].ps1;
    }
  } else if constexpr (detail::HasF<T>::value) {
    for (int i = 0; i < 32; i++) c.fpr[i] = (double)t.f[i];
  } else if constexpr (detail::HasFpr<T>::value) {
    for (int i = 0; i < 32; i++) c.fpr[i] = (double)t.fpr[i];
  }
  if constexpr (detail::HasPc<T>::value) c.pc = (uint32_t)t.pc;
  if constexpr (detail::HasLr<T>::value) c.lr = (uint32_t)t.lr;
  if constexpr (detail::HasCtr<T>::value) c.ctr = (uint32_t)t.ctr;
  if constexpr (detail::HasCrArray<T>::value) {
    uint32_t cr = 0;
    for (int i = 0; i < 32; i++)
      if (t.cr[i]) cr |= (1u << (31 - i));
    c.cr = cr;
  } else if constexpr (detail::HasCr<T>::value) {
    c.cr = (uint32_t)t.cr;
  }
  if constexpr (detail::HasXerParts<T>::value) {
    c.xer = ((uint32_t)(t.xer_so & 1u) << 31) |
            ((uint32_t)(t.xer_ov & 1u) << 30) |
            ((uint32_t)(t.xer_ca & 1u) << 29) |
            (uint32_t)(t.xer_bc & 0xFFu);
  } else if constexpr (detail::HasXer<T>::value) {
    c.xer = (uint32_t)t.xer;
  }
  if constexpr (detail::HasMsr<T>::value) c.msr = (uint32_t)t.msr;
  if constexpr (detail::HasFpscr<T>::value) c.fpscr = (uint32_t)t.fpscr;
  if constexpr (detail::HasGqr<T>::value)
    for (int i = 0; i < 8; i++) c.gqr[i] = (uint32_t)t.gqr[i];
  if constexpr (detail::HasSprg<T>::value)
    for (int i = 0; i < 4; i++) c.sprg[i] = (uint32_t)t.sprg[i];
}

// One generated call through the bridge. Fn is the generated function
// pointer; signature kind is selected by the adapter generator.
template <typename T, typename Fn>
inline void CallGeneratedCtx(Fn fn, CpuContext& c) {
  T t = ToPpcContext<T>(c);
  fn(t);
  FromPpcContext(t, c);
}
template <typename T, typename Fn>
inline void CallGeneratedCtxBase(Fn fn, CpuContext& c) {
  T t = ToPpcContext<T>(c);
  fn(t, GuestBase());
  FromPpcContext(t, c);
}
}  // namespace bkr
