// Milestone 76: PI IPC ack drains sources.
// iPhone m75: IPC6 err2, IRQ delivered 575,675,554, guest poll
// PI_INTSR 0xCC003000 x575M last r 0x4000, PI cause 0x4000 mask
// 0x40f8, HW flag/mask 0x40000000, MSR 0x9032, pend1 noH0.
// Handler acked PI cause W1C; RefreshLevels re-asserted kPiIpc
// from PPCCTRL Y1/Y2 + HW flag. Any ack path (PI W1C, HW flag
// W1C, PPCCTRL Y ack) must drop the IPC level; next IOS reply
// re-asserts it.
#include <cassert>
#include <cstdio>
#include "hw/hollywood.h"
#include "hw/mmio.h"
using namespace bkr;
static void Doorbell(Hollywood& hw, MmioBus& bus) {
  assert(bus.Write(0xCD000034u, 1u << 30, 4));   // HW mask IPC
  assert(bus.Write(0xCC003004u, 0x40f8u, 4));    // PI mask (m75)
  assert(bus.Write(0xCD000000u, 0x80001000u, 4));
  assert(bus.Write(0xCD000004u, 0x31u, 4));      // X1|IY1|IY2
  hw.BumpRetrace();                              // delayed Y1
  assert(hw.irq_pending());
  assert(hw.pi_cause() & kPiIpc);
}
int main() {
  uint32_t v = 0;
  {  // PI cause W1C ack (exact m75 storm sequence)
    Hollywood hw; MmioBus bus; hw.RegisterInto(bus);
    hw.on_ipc = [](uint32_t) { return -106; };  // err audit
    Doorbell(hw, bus);
    assert(hw.stats.ipc_errors == 1);
    assert(hw.stats.last_ipc_result == -106);
    assert(hw.stats.last_ipc_msg == 0x80001000u);
    assert(bus.Write(0xCC003000u, 0x4000u, 4));  // handler ack
    assert(!(hw.pi_cause() & kPiIpc));
    assert(!hw.irq_pending());
    assert(bus.Read(0xCC003000u, v, 4) && !(v & 0x4000u));
    Doorbell(hw, bus);  // next reply re-asserts
  }
  {  // HW flag W1C ack only
    Hollywood hw; MmioBus bus; hw.RegisterInto(bus);
    hw.on_ipc = [](uint32_t) { return 0; };
    Doorbell(hw, bus);
    assert(bus.Write(0xCD000030u, 1u << 30, 4));
    assert(!(hw.pi_cause() & kPiIpc) && !hw.irq_pending());
  }
  {  // PPCCTRL Y ack only
    Hollywood hw; MmioBus bus; hw.RegisterInto(bus);
    hw.on_ipc = [](uint32_t) { return 0; };
    Doorbell(hw, bus);
    assert(bus.Write(0xCD000004u, 0x36u, 4));  // IY1|IY2|Y1|Y2 ack
    assert(!(hw.pi_cause() & kPiIpc) && !hw.irq_pending());
  }
  std::puts("test_milestone76 ok");
  return 0;
}
