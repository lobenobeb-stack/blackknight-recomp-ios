// Guest thread scheduler core (milestone 5). Original, GPL-2.0-only.
// Deterministic priority run-queue shape for upstream
// kernel/scheduler.cpp + threads.cpp adaptation; guest threads run
// on AAPCS64 fibers (runtime/platform/ios/fiber). Idle SelectThread
// loops are a legitimate wait, not a fatal loop (WiiNative lesson):
// the scheduler reports idle instead of killing the guest.
#pragma once
#include <cstdint>
#include <vector>
#include <algorithm>
namespace bkr {
enum class ThreadState { kReady, kRunning, kWaiting, kDead };
struct GuestThread {
  uint32_t id = 0; int priority = 0;  // higher runs first
  ThreadState state = ThreadState::kReady;
  uint32_t wake_frame = 0;
};
struct Scheduler {
  std::vector<GuestThread> threads;
  uint32_t frame = 0;
  void Add(GuestThread t) { threads.push_back(t); }
  // Wake timed waiters, then pick highest-priority ready thread.
  // Returns thread id or 0 when idle (all waiting/dead).
  uint32_t PickNext() {
    for (auto& t : threads)
      if (t.state == ThreadState::kWaiting && frame >= t.wake_frame)
        t.state = ThreadState::kReady;
    GuestThread* best = nullptr;
    for (auto& t : threads) {
      if (t.state != ThreadState::kReady) continue;
      if (!best || t.priority > best->priority) best = &t;
    }
    if (!best) return 0;
    for (auto& t : threads)
      if (t.state == ThreadState::kRunning) t.state = ThreadState::kReady;
    best->state = ThreadState::kRunning;
    return best->id;
  }
  bool SleepUntil(uint32_t id, uint32_t wake_frame) {
    for (auto& t : threads) if (t.id == id) {
      t.state = ThreadState::kWaiting; t.wake_frame = wake_frame;
      return true;
    }
    return false;
  }
};
}  // namespace bkr
