// Milestone 62: post-dlopen boot blockers (WiiBrew Hardware/DSP +
// Hardware/Audio Interface device models, GPL credit in NOTICE;
// standalone native port, no emulator, no ISO importer):
//  1. DSPCR W1C mask was 0x3A (cleared masks, never DSPINT);
//     AIDINT/ARINT never set, PI-DSP level never recomputed.
//  2. AISCNT ran while PSTAT=0, drifted (32000/60 truncated),
//     SCRESET ignored, PI-AI ignored AIINTMSK.
//  3. WPAD callbacks starved while guest blocked in generated
//     code (pump only in RunFrame/KPADReadCore) -- now pumped
//     per retrace from the guest clock in ppc_check_irq.
#include <cassert>
#include <cstdio>
#include "hw/hollywood.h"
#include "hw/mmio.h"
#include "cpu/upstream_hooks.h"
#include "platform/upstream_platform.h"
#include "ios/ios_hle.h"
#include "kernel/guest_memory.h"
using namespace bkr;
int main() {
  Hollywood hw; MmioBus bus; hw.RegisterInto(bus);
  bool irq = false;
  hw.on_irq = [&](bool p) { irq = p; };
  hw.Reset();
  uint32_t v = 0;
  auto wr = [&](uint32_t ea, uint32_t val) { assert(bus.Write(ea, val, 4)); };
  auto rd = [&](uint32_t ea) { assert(bus.Read(ea, v, 4)); return v; };
  wr(0xCC003004, kPiAi | kPiDsp);  // unmask AI+DSP in PI

  // AI: counter frozen while PSTAT=0.
  wr(0xCC006C0C, 100);             // AIIT=100
  wr(0xCC006C00, 0x40 | 0x04);     // RATE=32k, AIINTMSK, no PSTAT
  for (int i = 0; i < 10; i++) hw.BumpRetrace();
  assert(rd(0xCC006C08) == 0);
  // PSTAT on: exact 32000/s over 60 fields, AIINT at AIIT.
  wr(0xCC006C00, 0x40 | 0x04 | 0x01);
  for (int i = 0; i < 60; i++) hw.BumpRetrace();
  assert(rd(0xCC006C08) == 32000);
  assert(rd(0xCC006C00) & 0x08);           // AIINT latched
  assert(hw.pi_cause() & kPiAi);
  // Mask off: PI-AI drops even though status stays.
  wr(0xCC006C00, 0x40 | 0x01);
  assert(!(hw.pi_cause() & kPiAi));
  assert(rd(0xCC006C00) & 0x08);
  // W1C AIINT + SCRESET zeroes counter.
  wr(0xCC006C00, 0x40 | 0x04 | 0x01 | 0x08 | 0x20);
  assert(!(rd(0xCC006C00) & 0x08));
  assert(rd(0xCC006C08) == 0);

  // DSP: AI DMA completion sets AIDINT; mask gates PI-DSP; W1C acks.
  hw.on_ai_pcm = [](uint32_t, uint32_t) {};
  wr(0xCC005008, 0x0010);          // AIDINTMSK (lo16 of DSPCR reg)
  wr(0xCC005030, 0x80001000);      // DMA addr
  wr(0xCC005034, 0x8001);          // start, 1 block
  assert(rd(0xCC005008) & 0x0008); // AIDINT set
  assert(hw.pi_cause() & kPiDsp);
  wr(0xCC005008, 0x0010 | 0x0008); // ack AIDINT, keep mask
  assert(!(rd(0xCC005008) & 0x0008));
  assert(rd(0xCC005008) & 0x0010); // mask survived ack
  assert(!(hw.pi_cause() & kPiDsp));
  // Guest writing DSPINT (W1C status) must not set it.
  wr(0xCC005008, 0x0100 | 0x0080);
  assert(!(rd(0xCC005008) & 0x0080));
  assert(!(hw.pi_cause() & kPiDsp));

  // WPAD pump from guest clock: register sampling cb via ovr,
  // enable clock, advance time by calling check_irq after a
  // retrace interval is simulated through SetGuestClock tick.
  // (Full wall-time pump is device-timed; here assert the pump
  // entry points exist and are safe with no callbacks queued.)
  PPCContext ctx{}; ctx.msr = 0x8000;
  ResetHookSessionState();
  assert(PumpWpadCallbacks(ctx, nullptr) == 0);
  assert(FireSamplingCallback(ctx, nullptr) == 0);
  // Shader warm-up seam: host backend honestly reports 0
  // precompiled (Metal backend compiles present pipeline at
  // Init and counts it); present gating counted, never faked.
  CountingVideoBackend video;
  assert(video.WarmUpPipelines() == 0);
  assert(video.stats().warmup_pipelines == 0);
  assert(video.stats().present_gated == 0);
  // DI handshake (WiiBrew /dev/di): cover/disc-ready/partition.
  {
    GuestMemory mem; assert(mem.ok());
    IosHle ios; ios.mem = &mem;
    auto svc = [&](uint32_t cmd, uint32_t fd, uint32_t a, uint32_t b,
                   uint32_t c, uint32_t d, uint32_t e) {
      uint32_t req = 0x80002000;
      mem.st32(req, cmd); mem.st32(req + 8, fd);
      mem.st32(req + 12, a); mem.st32(req + 16, b);
      mem.st32(req + 20, c); mem.st32(req + 24, d);
      mem.st32(req + 28, e);
      return ios.Service(req);
    };
    mem.write_bytes(0x80002100, "/dev/di", 8);
    int32_t fd = svc(1, 0, 0x80002100, 0, 0, 0, 0);
    assert(fd > 0);
    // GetCoverStatus: 2 = disc inserted; short out -> 0x20.
    assert(svc(6, fd, 0x88, 0x80002200, 0x20, 0x80002300, 4) == 1);
    uint32_t v2 = 0; mem.ld32(0x80002300, v2); assert(v2 == 2);
    assert(svc(6, fd, 0x88, 0x80002200, 0x20, 0x80002300, 2) == 0x20);
    // WaitForCoverClose returns 0x4, cover reg DICVR=0.
    assert(svc(6, fd, 0x79, 0x80002200, 0x20, 0, 0) == 0x4);
    assert(svc(6, fd, 0x7A, 0x80002200, 0x20, 0x80002300, 4) == 1);
    mem.ld32(0x80002300, v2); assert(v2 == 0);
    // BCA completes with zeroed 64 bytes (no hang).
    assert(svc(6, fd, 0xDA, 0x80002200, 0x20, 0x80002400, 0x40) == 1);
    uint8_t bca[0x40]; mem.read_bytes(0x80002400, bca, 0x40);
    for (uint8_t x : bca) assert(x == 0);
    // OpenPartition ioctlv: ES error written 0, returns 1.
    mem.st32(0x80002500, 0x8B000000);
    mem.st32(0x80002600, 0xDEADBEEF);
    uint32_t vec = 0x80002700;
    mem.st32(vec, 0x80002500); mem.st32(vec + 4, 0x20);
    mem.st32(vec + 8, 0x80002800); mem.st32(vec + 12, 0x49e4);
    mem.st32(vec + 16, 0x80002600); mem.st32(vec + 20, 0x20);
    assert(svc(7, fd, 0x8B, 1, 2, vec, 0) == 1);
    mem.ld32(0x80002600, v2); assert(v2 == 0);
    // Plain-ioctl OpenPartition refused like real IOS.
    assert(svc(6, fd, 0x8B, 0x80002200, 0x20, 0, 0) == 0x20);
  }
  std::printf("milestone62 ok\n");
  return 0;
}
