// Milestone 66: iPhone 2027-01-01 18:53 black screen, entry 1/0,
// frames/draws/FIFO/copies/presents/disc/IPC all 0, MMIO
// r290936288/w16, IRQ 0, retrace 271. Guest spun polling one
// register before GX/disc/IPC. Root-cause class: early status
// registers that never reported completion -- EXI/SI TSTART kept
// by generic store, DSPCR reset never queued ROM boot mail,
// Hollywood HW register writes dropped (read back 0 forever),
// ARAM DMA busy bit never cleared. Fixes + poll instrumentation
// (top/last read+write in boot overlay) proven here. No init
// skipped, no fake success: no GC pad (SI type 0), no EXI device
// ID, SRAM DMA zeros (SDK defaults on bad checksum).
#include <cassert>
#include <cstdio>
#include <vector>
#include "hw/hollywood.h"
#include "hw/mmio.h"
#include "input/touch_pad.h"
using namespace bkr;
int main() {
  Hollywood hw; MmioBus bus; hw.RegisterInto(bus);
  uint32_t v = 0;
  std::vector<uint8_t> guest_ram(0x10000, 0xAA);
  hw.on_guest_write = [&](uint32_t a, const uint8_t* d, size_t n) {
    if ((a & 0xFFFF) + n > guest_ram.size()) return false;
    std::memcpy(guest_ram.data() + (a & 0xFFFF), d, n);
    return true;
  };
  hw.on_guest_read = [&](uint32_t a, uint8_t* d, size_t n) {
    if ((a & 0xFFFF) + n > guest_ram.size()) return false;
    std::memcpy(d, guest_ram.data() + (a & 0xFFFF), n);
    return true;
  };

  // EXI ch0 DMA read (SRAM): TSTART completes, TCINT sets, W1C.
  assert(bus.Write(0xCC006800u, 0x00000070u, 4));  // CSR cs/clk
  assert(bus.Write(0xCC006804u, 0x80001000u, 4));  // MAR
  assert(bus.Write(0xCC006808u, 64u, 4));          // LENGTH
  assert(bus.Write(0xCC00680Cu, 0x3u, 4));         // CR DMA+TSTART
  assert(bus.Read(0xCC00680Cu, v, 4) && !(v & 1u));  // TSTART clear
  assert(bus.Read(0xCC006800u, v, 4) && (v & 0x8u)); // TCINT
  assert(guest_ram[0x1000] == 0 && guest_ram[0x103F] == 0);
  assert(hw.stats.exi_transfers == 1);
  assert(bus.Write(0xCC006800u, 0x8u, 4));           // W1C TCINT
  assert(bus.Read(0xCC006800u, v, 4) && !(v & 0x8u));
  // EXI imm ID read: DATA echoes 0 = no device, still completes.
  assert(bus.Write(0xCC006810u, 0u, 4));
  assert(bus.Write(0xCC00680Cu, 0x1u, 4));
  assert(bus.Read(0xCC006810u, v, 4) && v == 0);
  assert(bus.Read(0xCC006800u, v, 4) && (v & 0x8u));

  // SI transfer: TSTART completes, TCINT latches, PI SI level
  // with mask, W1C clears.
  assert(bus.Write(0xCC006434u, 0x40000001u, 4));  // TCINTMSK+TSTART
  assert(bus.Read(0xCC006434u, v, 4));
  assert(!(v & 1u) && (v & 0x80000000u));
  assert(hw.stats.si_transfers == 1);
  assert(bus.Read(0xCC003000u, v, 4) && (v & kPiSi));
  assert(bus.Write(0xCC006434u, 0x80000000u, 4));  // W1C
  assert(bus.Read(0xCC006434u, v, 4) && !(v & 0x80000000u));
  assert(bus.Read(0xCC006438u, v, 4) && v == 0);   // SISR no error
  assert(bus.Read(0xCC006004u, v, 4) && v == 0);   // DICVR closed

  // DSPCR reset: hold RES, release -> ROM boot mail DCD10000.
  assert(bus.Write(0xCC005008u, 0x00010000u, 2));  // hi16 lane noop-ish
  assert(bus.Write(0xCC00500Au, 0x0001u, 2));      // RES=1 (lo16)
  assert(bus.Read(0xCC005004u, v, 4) && v == 0);   // no mail yet
  assert(bus.Write(0xCC00500Au, 0x0000u, 2));      // RES=0 release
  assert(hw.stats.dsp_resets == 1);
  assert(bus.Read(0xCC005004u, v, 2) && (v >> 16) == 0xDCD1u);
  assert(bus.Read(0xCC005006u, v, 2) && (v & 0xFFFFu) == 0x0000u);

  // Hollywood HW regs store+read back; AHBPROT full access;
  // RESETS bits self-clear.
  assert(bus.Write(0xCD8000E0u, 0x00000020u, 4));  // GPIO-class
  assert(bus.Read(0xCD8000E0u, v, 4) && v == 0x20u);
  assert(bus.Read(0xCD800064u, v, 4) && v == 0xFFFFFFFFu);
  assert(bus.Write(0xCD800194u, 0x000007FFu, 4));
  assert(bus.Read(0xCD800194u, v, 4) && (v & 0x7FFu) == 0);

  // ARAM DMA busy bit clears after transfer.
  assert(bus.Write(0xCC005020u, 0x80002000u, 4));  // MMADDR
  assert(bus.Write(0xCC005024u, 0u, 4));           // ARADDR
  assert(bus.Write(0xCC005028u, 64u, 4));          // guest->ARAM
  assert(bus.Write(0xCC005028u, 0x80000040u, 4));  // ARAM->guest
  assert(bus.Read(0xCC005028u, v, 4) && !(v & 0x80000000u));

  // Poll instrumentation: spin on one register names it.
  for (int i = 0; i < 20000; i++)
    assert(bus.Read(0xCC006434u, v, 4));
  assert(hw.stats.top_read_addr == 0xCC006434u);
  assert(hw.stats.top_read_count >= 16384);
  assert(hw.stats.last_read_addr == 0xCC006434u);
  assert(hw.stats.last_write_addr == 0xCC005028u);

  // Touch Z/C explicit mapping (one button each in SwiftUI).
  MotionSynth motion;
  TouchInput t; t.z = true; t.c = true;
  PadState p = TouchToPad(t, motion);
  assert(p.nunchuk_z && p.nunchuk_c);

  std::printf("milestone66 ok\n");
  return 0;
}
