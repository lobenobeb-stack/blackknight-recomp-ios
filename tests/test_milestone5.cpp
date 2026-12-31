// Milestone 5 regression tests: PI interrupts, MMIO bus, IOS IPC
// routing/ReadDir/GetUsage, WPAD traps + WPADData packing, scheduler.
#include <cassert>
#include <cstring>
#include <cstdio>
#include "kernel/interrupt.h"
#include "kernel/scheduler.h"
#include "hw/mmio.h"
#include "ios/ios_ipc.h"
#include "input/wpad_traps.h"
using namespace bkr;
int main() {
  // PI: level-triggered, mask gates pending, ack of asserted re-pends.
  InterruptController pi; pi.mask = kPiVi | kPiIpc;
  pi.SetLevel(kPiVi, true); assert(pi.pending() && pi.cause() == kPiVi);
  pi.SetLevel(kPiDi, true); assert(pi.cause() == (kPiVi | kPiDi));
  pi.Ack(kPiVi); assert(!pi.pending());  // device deasserted via ack path
  pi.SetLevel(kPiIpc, true); assert(pi.pending());

  // MMIO: registered block dispatch + unmapped fault counted.
  MmioBus bus; uint32_t reg = 0x1234;
  bus.Register(0xCC003000,
    [&](uint32_t off, uint32_t& v) { if (off) return false; v = reg; return true; },
    [&](uint32_t off, uint32_t v) { if (off) return false; reg = v; return true; });
  uint32_t v = 0;
  assert(bus.Read32(0xCC003000, v) && v == 0x1234);
  assert(bus.Write32(0xCC003000, 0x99) && reg == 0x99);
  assert(!bus.Read32(0xCC009000, v) && bus.faults == 1);
  assert(!bus.Read32(0x80000000, v) && bus.faults == 2);

  // IOS routing + FS semantics.
  assert(RouteIosPath("/dev/di") == IosDevice::kDi);
  assert(RouteIosPath("/dev/fs") == IosDevice::kFs);
  assert(RouteIosPath("/dev/es") == IosDevice::kEs);
  assert(RouteIosPath("/dev/stm/immediate") == IosDevice::kStm);
  assert(RouteIosPath("/dev/bogus") == IosDevice::kUnknown);
  std::vector<std::string> names = {"banner.bin", "game_1.sav"};
  uint32_t written = 99;
  assert(FsReadDir(names, 0, nullptr, 0, &written) == 2 && written == 0);
  uint8_t buf[64] = {};
  assert(FsReadDir(names, 2, buf, sizeof buf, &written) == 2 && written == 2);
  assert(std::strcmp((char*)buf, "banner.bin") == 0);
  assert(std::strcmp((char*)buf + 11, "game_1.sav") == 0);  // packed
  assert(FsReadDir(names, 1, nullptr, 0, &written) == kFsInvalid);
  assert(ValidGetUsageVectors(1, 2) && !ValidGetUsageVectors(1, 1));

  // WPAD traps: verified USA addresses resolve, others don't.
  assert(FindWpadTrap(0x803D3750)->fn == WpadFn::kInit);
  assert(FindWpadTrap(0x803D5488)->fn == WpadFn::kRead);
  assert(FindWpadTrap(0x80574558)->fn == WpadFn::kKpadReadCore);
  assert(FindWpadTrap(0x803D0000) == nullptr);

  // WPADData packing: BE buttons, 100/g accel, freestyle, stick s8.
  PadState p; p.buttons = 0x0800; p.accel_z = 1.0f; p.stick_x = 1.0f;
  uint8_t out[kWpadDataSize];
  PackWpadData(p, out);
  assert(out[0] == 0x08 && out[1] == 0x00);
  assert(out[6] == 0 && out[7] == 100);          // accel z = 1g
  assert(out[0x28] == kWpadDevFreestyle && out[0x29] == 0);
  assert((int8_t)out[0x30] == 127 && (int8_t)out[0x31] == 0);
  p.connected = false; PackWpadData(p, out);
  assert(out[0x28] == 253 && (int8_t)out[0x29] == -1);

  // Scheduler: priority pick, timed wake, idle = 0 (not fatal).
  Scheduler s; s.Add({1, 10}); s.Add({2, 20}); s.Add({3, 5});
  assert(s.PickNext() == 2);
  assert(s.SleepUntil(2, 100));
  assert(s.PickNext() == 1);
  s.SleepUntil(1, 50); s.SleepUntil(3, 50);
  assert(s.PickNext() == 0);                     // idle wait
  s.frame = 50; assert(s.PickNext() == 1);       // wake at frame
  std::puts("milestone5 ok");
  return 0;
}
