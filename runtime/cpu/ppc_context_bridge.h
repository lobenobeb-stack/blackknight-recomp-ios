// PPC context bridge (milestone 25). GPL-2.0-only.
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
inline uint8_t*& GuestBaseSlot() { static uint8_t* base = nullptr; return base; }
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
  if (detail::HasXer<T>::value) m |= 64;
  return m;
}

template <typename T>
inline T ToPpcContext(const CpuContext& c) {
  T t{};
  if constexpr (detail::HasR<T>::value) {
    for (int i = 0; i < 32; i++) t.r[i] = c.gpr[i];
  } else if constexpr (detail::HasGpr<T>::value) {
    for (int i = 0; i < 32; i++) t.gpr[i] = c.gpr[i];
  }
  if constexpr (detail::HasF<T>::value) {
    for (int i = 0; i < 32; i++) t.f[i] = c.fpr[i];
  } else if constexpr (detail::HasFpr<T>::value) {
    for (int i = 0; i < 32; i++) t.fpr[i] = c.fpr[i];
  }
  if constexpr (detail::HasPc<T>::value) t.pc = c.pc;
  if constexpr (detail::HasLr<T>::value) t.lr = c.lr;
  if constexpr (detail::HasCtr<T>::value) t.ctr = c.ctr;
  if constexpr (detail::HasCr<T>::value) t.cr = c.cr;
  if constexpr (detail::HasXer<T>::value) t.xer = c.xer;
  return t;
}

template <typename T>
inline void FromPpcContext(const T& t, CpuContext& c) {
  if constexpr (detail::HasR<T>::value) {
    for (int i = 0; i < 32; i++) c.gpr[i] = (uint32_t)t.r[i];
  } else if constexpr (detail::HasGpr<T>::value) {
    for (int i = 0; i < 32; i++) c.gpr[i] = (uint32_t)t.gpr[i];
  }
  if constexpr (detail::HasF<T>::value) {
    for (int i = 0; i < 32; i++) c.fpr[i] = (double)t.f[i];
  } else if constexpr (detail::HasFpr<T>::value) {
    for (int i = 0; i < 32; i++) c.fpr[i] = (double)t.fpr[i];
  }
  if constexpr (detail::HasPc<T>::value) c.pc = (uint32_t)t.pc;
  if constexpr (detail::HasLr<T>::value) c.lr = (uint32_t)t.lr;
  if constexpr (detail::HasCtr<T>::value) c.ctr = (uint32_t)t.ctr;
  if constexpr (detail::HasCr<T>::value) c.cr = (uint32_t)t.cr;
  if constexpr (detail::HasXer<T>::value) c.xer = (uint32_t)t.xer;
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
