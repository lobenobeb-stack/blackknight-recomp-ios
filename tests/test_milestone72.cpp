// Milestone 72: Hollywood IPC alias CD000000 == CD800000.
// iPhone m71b: entry1/0, disc0, IPC0, MMIO r52/w61, IRQ0,
// retrace935, last w 0xCD000004=1, last r 0xCD000004=0.
// Guest doorbelled PPCCTRL X1 at CD000004; runtime treated
// CD000000 as CP mirror (read back token 0), never serviced
// IOS, guest slept on an IPC IRQ that never came. WiiBrew:
// Hollywood regs physical 0x0D000000, AHB mirror 0x0D800000,
// PPC address bit23 forced zero -> both bases alias. Legacy
// CCxxxxxx blocks have no CD mirror.
#include <cassert>
#include <cstdio>
#include "hw/hollywood.h"
#include "hw/mmio.h"
using namespace bkr;
int main() {
  Hollywood hw; MmioBus bus; hw.RegisterInto(bus);
  int serviced = 0; uint32_t serviced_req = 0;
  hw.on_ipc = [&](uint32_t req) { serviced++; serviced_req = req; return 0; };
  bool irq = false;
  hw.on_irq = [&](bool p) { irq = p; };
  uint32_t v = 0;
  // Exact iPhone sequence: PPCMSG then PPCCTRL=1 (X1 only).
  assert(bus.Write(0xCD000000u, 0x80001000u, 4));
  assert(bus.Write(0xCD000004u, 0x01u, 4));
  assert(serviced == 0);  // m71 delayed reply, Y2 ack first
  assert(bus.Read(0xCD000004u, v, 4) && (v & 0x02u) && !(v & 0x04u));
  // Alias sees same PPCMSG/PPCCTRL.
  assert(bus.Read(0xCD800000u, v, 4) && v == 0x80001000u);
  assert(bus.Read(0xCD800004u, v, 4) && (v & 0x02u));
  // Polling either alias delivers Y1 + ARMMSG + HW IRQ flag.
  for (int i = 0; i < 2000 && !(v & 0x04u); i++)
    assert(bus.Read(0xCD000004u, v, 4));
  assert((v & 0x06u) == 0x06u);
  assert(serviced == 1 && serviced_req == 0x80001000u);
  assert(bus.Read(0xCD000008u, v, 4) && v == 0x80001000u);  // ARMMSG
  assert(bus.Read(0xCD800008u, v, 4) && v == 0x80001000u);
  assert(bus.Read(0xCD000030u, v, 4) && (v & (1u << 30)));  // HW flag
  // Ack Y1/Y2 via the other alias (W1C), flag W1C via CD000030.
  assert(bus.Write(0xCD800004u, 0x06u, 4));
  assert(bus.Read(0xCD000004u, v, 4) && !(v & 0x06u));
  assert(bus.Write(0xCD000030u, 1u << 30, 4));
  assert(bus.Read(0xCD800030u, v, 4) && !(v & (1u << 30)));
  // IY1/IY2 doorbell raises PI IPC level + guest IRQ when unmasked.
  assert(bus.Write(0xCC003004u, 1u << 14, 4));  // PI mask IPC
  assert(bus.Write(0xCD000000u, 0x80002000u, 4));
  assert(bus.Write(0xCD000004u, 0x31u, 4));     // X1|IY1|IY2
  assert(bus.Read(0xCC003000u, v, 4) && (v & (1u << 14)));  // Y2 level
  assert(irq);
  hw.BumpRetrace();  // retrace sleep delivery (guest not polling)
  assert(serviced == 2);
  assert(bus.Read(0xCD000004u, v, 4) && (v & 0x04u));
  // Legacy blocks are CC-only: CP idle at CC000000, DSPCR at
  // CC00500A; CD005000 page is not a DSP mirror (unregistered).
  assert(bus.Read(0xCC000000u, v, 4) && v == 0x0Cu);
  assert(!bus.Read(0xCD00500Au, v, 4));
  assert(!bus.Read(0xCD002000u, v, 4));  // no VI mirror at CD
  std::puts("test_milestone72 ok");
  return 0;
}
