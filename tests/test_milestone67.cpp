// Milestone 67: iPhone m66 photo poll 0xCC00500A x1.358B,
// value 0x0805 = INIT|HALT|RES. RES auto-clears on hardware
// (WiiBrew Hardware/DSP, Dolphin UDSPControl, __OSStopAudioSystem
// while(DSPCR&RES)); m66 latched it. Full DSPCR semantics here.
#include <cassert>
#include <cstdio>
#include <vector>
#include "hw/hollywood.h"
#include "hw/mmio.h"
using namespace bkr;
int main() {
  Hollywood hw; MmioBus bus; hw.RegisterInto(bus);
  uint32_t v = 0;
  auto rd16 = [&](uint32_t a) { assert(bus.Read(a, v, 2)); return v & 0xFFFFu; };
  // IPL initial state INIT|HALT.
  assert(rd16(0xCC00500Au) == 0x0804u);
  // Exact phone sequence: write 0x0805, poll RES -> clear, 0x0884
  // (DSPINT set by ROM boot mail DCD10000).
  assert(bus.Write(0xCC00500Au, 0x0805u, 2));
  assert((rd16(0xCC00500Au) & 1u) == 0);
  assert(rd16(0xCC00500Au) == 0x0884u);
  assert(hw.stats.dsp_resets == 1);
  assert(bus.Read(0xCC005004u, v, 4) && v == 0xDCD10000u);
  assert(bus.Read(0xCC005004u, v, 4) && v == 0);  // popped
  // W1C DSPINT, keep INIT|HALT; writing 0 does not clear.
  assert(bus.Write(0xCC00500Au, 0x0804u, 2));
  assert(rd16(0xCC00500Au) == 0x0884u);
  assert(bus.Write(0xCC00500Au, 0x0884u, 2));
  assert(rd16(0xCC00500Au) == 0x0804u);
  // Masks store, gate PI-DSP level; PIINT pulse sets DSPINT.
  assert(bus.Write(0xCC003004u, kPiDsp, 4));
  assert(bus.Write(0xCC00500Au, 0x0906u, 2));  // INIT|DSPINTMSK|HALT|PIINT
  assert(rd16(0xCC00500Au) == 0x0984u);        // PIINT read back 0
  assert(hw.pi_cause() & kPiDsp); assert(hw.irq_pending());
  assert(bus.Write(0xCC00500Au, 0x0984u, 2));  // ack DSPINT keep mask
  assert(rd16(0xCC00500Au) == 0x0904u);
  assert(!(hw.pi_cause() & kPiDsp));
  // Unhalt + AID/AR masks store; DMASTAT bits never latch.
  assert(bus.Write(0xCC00500Au, 0x0E50u, 2));
  assert(rd16(0xCC00500Au) == 0x08D0u);  // m68 unhalt boot mail DSPINT
  // ARAM DMA sets ARINT (mask on -> PI), busy/DMASTAT clear.
  std::vector<uint8_t> ram(0x10000, 0x5A);
  hw.on_guest_read = [&](uint32_t a, uint8_t* d, size_t n) {
    std::memcpy(d, ram.data() + (a & 0xFFFF), n); return true; };
  hw.on_guest_write = [&](uint32_t a, const uint8_t* d, size_t n) {
    std::memcpy(ram.data() + (a & 0xFFFF), d, n); return true; };
  assert(bus.Write(0xCC005020u, 0x80001000u, 4));
  assert(bus.Write(0xCC005024u, 0u, 4));
  assert(bus.Write(0xCC005028u, 64u, 4));
  assert(rd16(0xCC00500Au) == 0x08F0u);  // ARINT+DSPINT, no DMASTAT
  assert(hw.pi_cause() & kPiDsp);
  // AI DMA (0x5030 addr, 0x5034 ctrl) sets AIDINT.
  bool pcm = false; hw.on_ai_pcm = [&](uint32_t, uint32_t) { pcm = true; };
  assert(bus.Write(0xCC005030u, 0x80002000u, 4));
  assert(bus.Write(0xCC005034u, 0x8001u, 4));
  assert(pcm && (rd16(0xCC00500Au) & 0x0008u));
  assert(bus.Read(0xCC005004u, v, 4) && v == 0xDCD10000u);  // m68 unhalt boot mail
  // Mailbox in hi/lo pair still sends (CDD10004 resume ack).
  assert(bus.Write(0xCC005000u, 0xCDD10000u, 2));
  assert(bus.Write(0xCC005002u, 0x0004u, 2));
  assert(bus.Read(0xCC005004u, v, 4) && v == 0xDCD10004u);
  // 32-bit DSPCR write: lo16 is control, RES still auto-clears.
  assert(bus.Write(0xCC005008u, 0x00000805u, 4));
  assert((rd16(0xCC00500Au) & 1u) == 0);
  assert(hw.stats.dsp_resets == 2);
  std::printf("milestone67 ok\n");
  return 0;
}
