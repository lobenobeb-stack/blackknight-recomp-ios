// Milestone 68: iPhone m67b poll 0xCC005004 x423M, last write
// DSPCR=0, mail hi reads 0. Boot mail must post on DSP unhalt,
// persist across HALT/INIT writes, hi peek / lo pop semantics.
#include <cassert>
#include <cstdio>
#include "hw/hollywood.h"
#include "hw/mmio.h"
using namespace bkr;
int main() {
  Hollywood hw; MmioBus bus; hw.RegisterInto(bus);
  uint32_t v = 0;
  auto rd16 = [&](uint32_t a) { assert(bus.Read(a, v, 2));
    return (v & MmioLaneMask(a, 2)) >> MmioLaneShift(a, 2); };
  // Exact guest sequence: RES write, poll RES clear, DSPCR=0
  // (unhalt), poll mail hi.
  assert(bus.Write(0xCC00500Au, 0x0805u, 2));
  assert((rd16(0xCC00500Au) & 1u) == 0);
  assert(bus.Write(0xCC00500Au, 0x0000u, 2));
  // Hi peek: bit15 set (mail valid), repeated peeks do not pop.
  for (int i = 0; i < 3; i++) assert(rd16(0xCC005004u) == 0xDCD1u);
  // Lo read pops exactly once.
  assert(rd16(0xCC005006u) == 0x0000u);
  assert(rd16(0xCC005004u) == 0x0000u);
  // Halt/unhalt again before AX init: DSP reboots, boot mail again
  // (the m67b stall: consumed earlier, unhalt, poll forever).
  assert(bus.Write(0xCC00500Au, 0x0804u, 2));
  assert(rd16(0xCC005004u) == 0x0000u);  // halted: no mail yet
  assert(bus.Write(0xCC00500Au, 0x0000u, 2));
  assert(rd16(0xCC005004u) == 0xDCD1u);
  // Mail persists across HALT/INIT writes (not cleared).
  assert(bus.Write(0xCC00500Au, 0x0804u, 2));
  assert(bus.Write(0xCC00500Au, 0x0800u, 2));
  assert(rd16(0xCC005004u) == 0xDCD1u);
  assert(bus.Read(0xCC005004u, v, 4) && v == 0xDCD10000u);  // 32-bit pop
  // AX handshake: CDD10001 + ucode addr -> DCD10000, then BABE
  // cmdlist addr -> DCD10003 yield. Hi/lo mail-in pair.
  assert(bus.Write(0xCC005000u, 0xCDD10000u, 2));
  assert(bus.Write(0xCC005002u, 0x0001u, 2));
  assert(rd16(0xCC005004u) == 0x0000u);  // waits for addr mail
  assert(bus.Write(0xCC005000u, 0x80000000u, 2));
  assert(bus.Write(0xCC005002u, 0x1000u, 2));
  assert(bus.Read(0xCC005004u, v, 4) && v == 0xDCD10000u);
  assert(bus.Write(0xCC005000u, 0xBABE0000u, 2));
  assert(bus.Write(0xCC005002u, 0x0040u, 2));
  assert(bus.Write(0xCC005000u, 0x80000000u, 2));
  assert(bus.Write(0xCC005002u, 0x2000u, 2));
  assert(bus.Read(0xCC005004u, v, 4) && v == 0xDCD10003u);
  // AX running: halt/unhalt posts no spurious boot mail.
  assert(bus.Write(0xCC00500Au, 0x0004u, 2));
  assert(bus.Write(0xCC00500Au, 0x0000u, 2));
  assert(rd16(0xCC005004u) == 0x0000u);
  std::printf("milestone68 ok\n");
  return 0;
}
