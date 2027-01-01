// Milestone 46: route-(b) hardening (tools/static_check) + boot
// audit IRQ-latch fixes. Synthetic only; each assert is a real
// blocker vs Dolphin/WiiBrew device models (GPL, credit in
// NOTICE; no emulator, no ISO importer, no fake boot):
//  1. VI PI line asserted every retrace and never cleared ->
//     IRQ storm once the guest unmasked VI.
//  2. CP read-idle line latched on FIFO flush, never cleared by
//     ack or new FIFO work -> same storm via GX sync.
//  3. DISR TCINT/DEINT status bits stored as written instead of
//     write-1-to-clear -> DI line re-pended after every ack,
//     DVD completion handler spun forever.
//  4. AICR AIINT same latch bug for the audio interrupt.
//  5. SetRetraceCount absolute store could move VI retrace
//     backwards vs the guest self-clock -> VIGetRetraceCount
//     target-field waits could hang.
#include <cassert>
#include <cstdio>
#include "hw/hollywood.h"
#include "hw/mmio.h"
#include "cpu/upstream_hooks.h"
using namespace bkr;
int main() {
  Hollywood hw; MmioBus bus; hw.RegisterInto(bus);
  bool irq = false;
  hw.on_irq = [&](bool p) { irq = p; };
  hw.Reset();
  uint32_t v = 0;
  auto wr = [&](uint32_t ea, uint32_t val) {
    assert(bus.Write(ea, val, 4));
  };
  auto rd = [&](uint32_t ea) {
    assert(bus.Read(ea, v, 4)); return v;
  };
  // Unmask VI+CP+DI+AI in PI.
  wr(0xCC003004, kPiVi | kPiCp | kPiDi | kPiAi);
  // 1. Retrace with no DI enabled: no VI line, no IRQ.
  hw.BumpRetrace();
  assert((hw.pi_cause() & kPiVi) == 0 && !irq);
  // Enable DI0 (bit28, line 0): next retrace latches status+line.
  wr(0xCC002028, 1u << 28);
  hw.BumpRetrace();
  assert(rd(0xCC002028) & 0x80000000u);
  assert((hw.pi_cause() & kPiVi) && irq);
  // Guest clears DI status (RMW write-back) + acks PI: line drops
  // and stays dropped across further retraces with DI disabled.
  wr(0xCC002028, 0);
  wr(0xCC003000, kPiVi);
  assert((hw.pi_cause() & kPiVi) == 0 && !irq);
  hw.BumpRetrace();
  assert((hw.pi_cause() & kPiVi) == 0 && !irq);

  // 2. FIFO flush asserts CP idle; PI ack clears it; new WGP
  // work also clears it; it does not re-latch by itself.
  wr(0xCC008000, 0x61000000u);  // one FIFO word
  hw.FlushFifo();
  assert((hw.pi_cause() & kPiCp) && irq);
  wr(0xCC003000, kPiCp);
  assert((hw.pi_cause() & kPiCp) == 0 && !irq);
  wr(0xCC008000, 0x61000000u);
  hw.FlushFifo();  // drained real work: idle asserts again
  assert((hw.pi_cause() & kPiCp) != 0);
  wr(0xCC008000, 0x61000000u);  // new work clears idle
  assert((hw.pi_cause() & kPiCp) == 0);

  // 3. DI transfer completes -> TCINT + PI DI. Mask-only DISR
  // write (status bits 0) must NOT clear it; write-1 clears it.
  hw.on_di_id = [](uint32_t, uint32_t) { return true; };
  wr(0xCC006008, 0xA8000000u);  // DICMDBUF0 read disc id
  wr(0xCC006014, 0x80004000u);  // DIMAR
  wr(0xCC006018, 32);           // DILENGTH
  wr(0xCC00601C, 1);            // DICR start
  assert((rd(0xCC006000) & 0x10u));  // TCINT set
  wr(0xCC006000, 0x08u);        // TCINTMASK enable
  assert((hw.pi_cause() & kPiDi) && irq);
  wr(0xCC006000, 0x08u);        // TCINTMASK only, status bits written 0
  assert((rd(0xCC006000) & 0x10u) && (hw.pi_cause() & kPiDi));
  wr(0xCC006000, 0x18u);        // write-1-to-clear TCINT + mask
  assert((rd(0xCC006000) & 0x10u) == 0);
  assert((hw.pi_cause() & kPiDi) == 0 && !irq);

  // 4. AI interrupt: enable + threshold, retrace crosses it,
  // write-1-to-clear AIINT drops the line.
  wr(0xCC006C0C, 2000);          // AIIT
  wr(0xCC006C00, 0x5u);         // PSTAT + AIINTMSK
  for (int i = 0; i < 4; i++) hw.BumpRetrace();
  assert((rd(0xCC006C00) & 0x8u) && (hw.pi_cause() & kPiAi) && irq);
  wr(0xCC006C00, 0xDu);         // write-1-to-clear AIINT
  assert((rd(0xCC006C00) & 0x8u) == 0);
  assert((hw.pi_cause() & kPiAi) == 0 && !irq);

  // 5. Retrace count never moves backwards.
  SetRetraceCount(100);
  assert(RetraceCount() >= 100);
  uint32_t before = RetraceCount();
  SetRetraceCount(3);           // stale RunFrame frame counter
  assert(RetraceCount() == before);
  SetRetraceCount(before + 5);
  assert(RetraceCount() == before + 5);

  std::printf("test_milestone46 ok\n");
  return 0;
}
