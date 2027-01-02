// Milestone 73: HW IRQ flag drives PPC external interrupt.
// iPhone m72: IPC 1 serviced, MMIO r52/w61, IRQ 0, retrace
// 3708, last r CD000004=0x38 last w=0x31 (IY1|IY2|X1). Y1
// reply set HW_PPCIRQFLAG bit30 but UpdateIrq consulted only
// PI cause&mask; guest slept, never woke. Level model:
// pending = PI cause&mask OR HW flag&mask (KartPad/Qilin
// pattern only, GPL-3, own code).
#include <cassert>
#include <cstdio>
#include "hw/hollywood.h"
#include "hw/mmio.h"
using namespace bkr;
int main() {
  Hollywood hw; MmioBus bus; hw.RegisterInto(bus);
  hw.on_ipc = [](uint32_t) { return 0; };
  bool irq = false;
  hw.on_irq = [&](bool p) { irq = p; };
  uint32_t v = 0;
  // PI mask deliberately 0 (guest enabled HW mask first).
  assert(bus.Write(0xCD000034u, 1u << 30, 4));  // HW mask IPC
  assert(bus.Write(0xCD000000u, 0x80001000u, 4));
  assert(bus.Write(0xCD000004u, 0x31u, 4));     // X1|IY1|IY2
  assert(irq);  // IY2 -> HW flag -> pending even with PI mask 0
  hw.BumpRetrace();  // delayed Y1 while guest sleeps
  assert(bus.Read(0xCD000004u, v, 4) && (v & 0x04u));
  assert(hw.irq_pending() && irq);
  assert(bus.Read(0xCC003000u, v, 4) && (v & (1u << 14)));  // PI cause IPC
  // Ack Y1/Y2 only: HW flag still asserted -> still pending
  // (level re-pend, handler must ack HW flag too).
  assert(bus.Write(0xCD000004u, 0x06u, 4));
  assert(hw.irq_pending());
  // Ack HW flag: pending drops.
  assert(bus.Write(0xCD000030u, 1u << 30, 4));
  assert(!hw.irq_pending() && !irq);
  // Masking HW IRQ also drops pending.
  assert(bus.Write(0xCD000004u, 0x31u, 4));
  hw.BumpRetrace();
  assert(hw.irq_pending());
  assert(bus.Write(0xCD000034u, 0u, 4));
  // PI IPC level from Y/IY may still assert cause, but PI mask
  // is 0 and HW masked -> no PPC pending.
  assert(!hw.irq_pending());
  std::puts("test_milestone73 ok");
  return 0;
}
