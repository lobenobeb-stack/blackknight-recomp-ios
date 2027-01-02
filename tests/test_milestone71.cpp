// Milestone 71: WiiNative/KartPad/Qilin boot patterns.
// IOS reply delayed (Y2 ack doorbell, Y1 later) so guest
// bookkeeping is not raced; reply lands during poll/retrace.
#include <cassert>
#include <cstdio>
#include "hw/hollywood.h"
#include "hw/mmio.h"
using namespace bkr;
int main() {
  Hollywood hw; MmioBus bus; hw.RegisterInto(bus);
  int serviced = 0;
  hw.on_ipc = [&](uint32_t) { serviced++; return 0; };
  uint32_t v = 0;
  assert(bus.Write(0xCD800000u, 0x80001000u, 4));  // PPCMSG
  assert(bus.Write(0xCD800004u, 0x31u, 4));        // X1|IY1|IY2
  // Immediately: Y2 ack set, Y1 reply NOT yet, not serviced.
  assert(bus.Read(0xCD800004u, v, 4));
  assert((v & 0x02u) && !(v & 0x04u));
  assert(serviced == 0);
  // Polling PPCCTRL delivers reply promptly.
  for (int i = 0; i < 2000 && !(v & 0x04u); i++)
    assert(bus.Read(0xCD800004u, v, 4));
  assert(v & 0x04u);
  assert(serviced == 1);
  assert(bus.Read(0xCD800008u, v, 4) && v == 0x80001000u);
  // Retrace sleep path: second request, no polls, BumpRetrace.
  assert(bus.Write(0xCD800004u, 0x04u, 4));  // ack Y1
  assert(bus.Write(0xCD800000u, 0x80002000u, 4));
  assert(bus.Write(0xCD800004u, 0x31u, 4));
  assert(serviced == 1);
  hw.BumpRetrace();
  assert(serviced == 2);
  assert(bus.Read(0xCD800004u, v, 4) && (v & 0x04u));
  std::puts("test_milestone71 ok");
  return 0;
}
