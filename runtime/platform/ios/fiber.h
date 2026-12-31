// AAPCS64 fiber switch for BlackKnightRecomp iOS (milestone 0 spike).
// Guest threads run as host fibers (OSSaveContext/OSLoadContext upstream).
// iOS has no ucontext, so ARM64 uses hand-written asm (fiber_arm64.S)
// saving x19-x28, fp/lr, d8-d15, FPCR/FPSR. Non-ARM64 host builds use a
// ucontext fallback with the identical API so logic tests run on Linux.
#pragma once
#include <cstddef>
#include <cstdint>
#if !defined(__aarch64__) && defined(__linux__)
#include <ucontext.h>
#define BKR_FIBER_UCONTEXT 1
#endif

namespace bkr {

struct Fiber {
#if defined(__aarch64__)
  void* sp = nullptr;  // saved stack pointer (asm frame)
#elif defined(BKR_FIBER_UCONTEXT)
  ucontext_t ctx{};
  bool started = false;
#else
  void* sp = nullptr;
#endif
  void (*entry)(void*) = nullptr;
  void* arg = nullptr;
  uint8_t* stack_base = nullptr;
  size_t stack_size = 0;
  bool finished = false;
};

// Prepare `fiber` to run entry(arg) on [stack_base, stack_base+stack_size).
// Stack must be 16-byte aligned at top; caller owns the memory (mmap+guard
// page on iOS). Entry must switch back before returning; returning traps.
void FiberInit(Fiber& fiber, uint8_t* stack_base, size_t stack_size,
               void (*entry)(void*), void* arg);
// Switch from current fiber to `to`, saving current state into `from`.
void FiberSwitch(Fiber& from, Fiber& to);

}  // namespace bkr
