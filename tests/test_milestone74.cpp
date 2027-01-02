// Milestone 74: IRQ delivery contract + touch feed.
// iPhone m73 exact state: IPC 1, IRQ delivered 0, PI cause
// 0x4000 mask 0x40f8, HW flag/mask 0x40000000, MSR 0x9032,
// IRQchk 4.1B. Pending+EE true, handler never delivered:
// exact-vector lookup (0x80000500 runtime stub, not a
// recompiled function) failed and pending was cleared
// forever. Fix: level refresh in ppc_check_irq, handler via
// SDK exception table 0x80003000[id] / stub branch scan,
// OSContext save like the vector stub, pending retained when
// no handler. Touch: Swift feed -> TouchInput -> PadState
// bits/stick verified host-side (A jump, X swing, B/GUARD,
// Z/C, plus, dpad, stick deadzone/clamp).
#include <cassert>
#include <cstdio>
#include "cpu/upstream_hooks.h"
#include "input/controller_pad.h"
#include "kernel/guest_memory.h"
using namespace bkr;
static int g_hits = 0;
static uint32_t g_exc = 99, g_ctx_addr = 0;
static void SdkHandler(PPCContext& ctx, uint8_t*) {
  g_hits++; g_exc = ctx.r[3]; g_ctx_addr = ctx.r[4];
  assert(!(ctx.msr & 0x8000u));  // EE off inside handler
}
int main() {
  ResetHookSessionState(); ResetHookDiagnostics();
  GuestMemory mem;
  uint8_t* base = mem.arena_data();
  assert(base);
  PPCContext ctx{};
  ctx.msr = 0x9032;               // exact m73 MSR, EE set
  ctx.lr = 0x80006124;
  ctx.r[1] = 0x817F0000; ctx.r[3] = 0x1111; ctx.r[4] = 0x2222;
  // Current OSContext + SDK exception table[4] -> handler.
  st32n(base, 0x800000D8u, 0x80010000u);
  st32n(base, 0x80003000u + 16, 0x80020000u);
  assert(RegisterPpcFunc(0x80020000u, &SdkHandler));
  // Level asserted (PI/HW m73 state) but pending flag lost:
  // ppc_check_irq must refresh from level and deliver.
  bool level = true;
  SetIrqLevelProvider([&] { return level; });
  SetIrqPending(false);
  ppc_check_irq(ctx, base);
  assert(g_hits == 1 && g_exc == 4 && g_ctx_addr == 0x80010000u);
  assert(GetHookDiagnostics().irq_delivered == 1);
  assert(GetHookDiagnostics().last_irq_handler == 0x80020000u);
  // OSContext saved like vector stub; caller regs restored.
  assert(ld32n(base, 0x80010000u + 4) == 0x817F0000u);   // gpr1
  assert(ld32n(base, 0x80010000u + 0x84) == 0x80006124u); // lr
  assert(ld32n(base, 0x80010000u + 0x198) == 0x80006124u);// srr0
  assert(ld32n(base, 0x80010000u + 0x19C) == 0x9032u);    // srr1
  assert(ctx.r[3] == 0x1111 && ctx.r[4] == 0x2222);
  assert(ctx.msr == 0x9032);
  // Level still asserted -> re-pend + redeliver (not vanish).
  ppc_check_irq(ctx, base);
  assert(g_hits == 2);
  level = false;
  SetIrqPending(false);
  ppc_check_irq(ctx, base);
  assert(g_hits == 2);
  // No handler anywhere: pending retained, counted once.
  st32n(base, 0x80003000u + 16, 0);
  SetIrqPending(true);
  uint64_t no_h = GetHookDiagnostics().irq_no_handler;
  for (int i = 0; i < 1000; i++) ppc_check_irq(ctx, base);
  assert(g_ppcIrqPending == 1);  // not cleared forever (m73 bug)
  assert(GetHookDiagnostics().irq_no_handler == no_h + 1);
  SetIrqPending(false); SetIrqLevelProvider(nullptr);

  // Touch feed: every control Gabe named reaches PadState.
  MotionSynth motion;
  TouchInput t;
  t.a = true;                       // A jump
  PadState p = TouchToPad(t, motion);
  assert(p.connected && (p.buttons & kBtnA));
  t = TouchInput{}; t.x = true; t.swing = true;  // X swing
  p = TouchToPad(t, motion);
  assert(p.buttons & kBtn1);
  t = TouchInput{}; t.guard = true; // GUARD -> B + Nunchuk Z
  p = TouchToPad(t, motion);
  assert((p.buttons & kBtnB) && p.nunchuk_z);
  t = TouchInput{}; t.b = true; t.z = true; t.c = true;
  t.plus = true; t.minus = true; t.dpad_up = true;
  p = TouchToPad(t, motion);
  assert((p.buttons & kBtnB) && (p.buttons & kBtnPlus) &&
         (p.buttons & kBtnMinus) && (p.buttons & kBtnUp));
  assert(p.nunchuk_z && p.nunchuk_c);
  t = TouchInput{}; t.stick_x = 1.0f; t.stick_y = 0.05f;
  p = TouchToPad(t, motion);
  assert(p.stick_x > 0.9f && p.stick_y == 0.0f);  // deadzone
  // Merged source latch: tap between polls is not lost.
  MergedInputSource src;
  TouchInput tap; tap.a = true;
  src.SetTouch(tap);
  src.SetTouch(TouchInput{});
  p = src.Poll();
  assert(p.buttons & kBtnA);
  std::puts("test_milestone74 ok");
  return 0;
}
