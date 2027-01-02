// Milestone 70: Restart crash + next boot walls.
// Restart: guest spins in MMIO poll forever; cooperative stop must
// longjmp it out so teardown/new session never frees live state.
// Polls: CP status idle, VI DPV line, ARAM DMA hi/lo lane trigger.
#include <cassert>
#include <cstdio>
#include <thread>
#include <chrono>
#include "cpu/upstream_hooks.h"
#include "hw/hollywood.h"
#include "hw/mmio.h"
using namespace bkr;
extern "C" uint32_t mmio_read32(uint32_t);
int main() {
  Hollywood hw; MmioBus bus; hw.RegisterInto(bus);
  SetMmioBus(&bus);
  uint32_t v = 0;
  // CP status: read+command idle when FIFO drained.
  assert(bus.Read(0xCC000000u, v, 4) && v == 0x0Cu);
  // VI DPV is a display line (<525), advances on retrace.
  assert(bus.Read(0xCC002024u, v, 4) && v < 525);
  uint32_t line0 = v;
  hw.BumpRetrace();
  assert(bus.Read(0xCC002024u, v, 4) && v != line0 && v < 525);
  // ARAM DMA hi16-then-lo16: fires once len completes.
  static uint8_t guest[64];
  hw.on_guest_read = [](uint32_t, uint8_t* d, size_t n) {
    for (size_t i = 0; i < n; i++) d[i] = 0xAB; return true; };
  hw.on_guest_write = [](uint32_t, const uint8_t* d, size_t n) {
    for (size_t i = 0; i < n && i < sizeof(guest); i++) guest[i] = d[i];
    return true; };
  assert(bus.Write(0xCC005020u, 0x80001000u, 4));  // MMADDR
  assert(bus.Write(0xCC005024u, 0u, 4));           // ARADDR
  // guest->ARAM, len 32: hi16 first (bit31 set, len still 0)...
  assert(bus.Write(0xCC005028u, 0x80000000u, 2));
  assert(hw.stats.ar_dma_transfers == 0);  // not yet: len incomplete
  // ...then lo16 completes it: DMA must fire now.
  assert(bus.Write(0xCC00502Au, 32u, 2));
  assert(hw.stats.ar_dma_transfers == 1);
  assert(bus.Read(0xCC005028u, v, 4) && !(v & 0x80000000u));
  // Cooperative stop: spinning guest poll exits via longjmp.
  ClearGuestStop();
  std::thread stopper([] {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    RequestGuestStop();
  });
  bool stopped = RunGuestGuarded([] {
    for (;;) (void)mmio_read32(0xCC005004u);  // DSP mailbox poll
  });
  stopper.join();
  assert(stopped && GuestStopRequested());
  // After clear, guarded code runs normally again (fresh Play).
  ClearGuestStop();
  int ran = 0;
  assert(!RunGuestGuarded([&] { ran = 1; }) && ran == 1);
  // ResetHookSessionState clears a stale stop (new session).
  RequestGuestStop();
  ResetHookSessionState();
  assert(!GuestStopRequested());
  SetMmioBus(nullptr);
  std::printf("milestone70 ok\n");
  return 0;
}
