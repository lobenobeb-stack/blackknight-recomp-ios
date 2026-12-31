#include "fiber.h"
#include <cstring>
#include <cstdlib>

#if defined(__aarch64__)
extern "C" void bkr_fiber_switch(void** from_sp, void* to_sp);
extern "C" void bkr_fiber_trampoline();
namespace bkr {
void FiberInit(Fiber& f, uint8_t* base, size_t size,
               void (*entry)(void*), void* arg) {
  f.entry = entry; f.arg = arg; f.stack_base = base; f.stack_size = size;
  f.finished = false;
  if (!base || size < 4096) { f.sp = nullptr; return; }
  uintptr_t top = (uintptr_t)(base + size) & ~(uintptr_t)15;
  uint64_t* frame = (uint64_t*)(top - 176);
  memset(frame, 0, 176);
  frame[0] = (uint64_t)(uintptr_t)entry;   // x19
  frame[1] = (uint64_t)(uintptr_t)arg;     // x20
  frame[10] = 0;                           // fp
  frame[11] = (uint64_t)(uintptr_t)&bkr_fiber_trampoline;  // lr
  f.sp = frame;
}
void FiberSwitch(Fiber& from, Fiber& to) {
  if (!to.sp) std::abort();  // FiberInit rejected the stack
  bkr_fiber_switch(&from.sp, to.sp);
}
}  // namespace bkr
#elif defined(BKR_FIBER_UCONTEXT)
// Linux/x86 host fallback for logic tests only; never shipped on iOS.
namespace bkr {
namespace {
Fiber* g_current = nullptr;
void Trampoline() {
  Fiber* self = g_current;
  self->entry(self->arg);
  self->finished = true;
  // Entry must switch back before returning (same contract as ARM64
  // trampoline trap); returning here is a bug, fail loudly.
  std::abort();
}
}  // namespace
void FiberInit(Fiber& f, uint8_t* base, size_t size,
               void (*entry)(void*), void* arg) {
  f.entry = entry; f.arg = arg; f.stack_base = base; f.stack_size = size;
  f.finished = false; f.started = false;
  getcontext(&f.ctx);
  f.ctx.uc_stack.ss_sp = base;
  f.ctx.uc_stack.ss_size = size;
  f.ctx.uc_link = nullptr;
  makecontext(&f.ctx, Trampoline, 0);
}
void FiberSwitch(Fiber& from, Fiber& to) {
  g_current = &to;
  swapcontext(&from.ctx, &to.ctx);
  g_current = &from;
}
}  // namespace bkr
#endif

#if !defined(__aarch64__) && !defined(BKR_FIBER_UCONTEXT)
// No fiber backend on this host (e.g. x86_64 macOS/Windows): linkable
// stubs that fail loudly instead of undefined symbols.
namespace bkr {
void FiberInit(Fiber& f, uint8_t*, size_t, void (*entry)(void*), void* arg) {
  f.entry = entry; f.arg = arg; f.finished = false;
}
void FiberSwitch(Fiber&, Fiber&) { std::abort(); }
}  // namespace bkr
#endif
