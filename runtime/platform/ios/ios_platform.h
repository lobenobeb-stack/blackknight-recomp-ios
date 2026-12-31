// iOS platform layer skeleton (milestone 0): paths, timers, stack alloc.
// Fork milestone 1 wires these behind upstream platform.h interfaces.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace bkr::ios {

// App container paths (implemented in ios_platform.mm on Apple).
std::string DocumentsPath();   // writable: NAND saves, logs, config
std::string BundlePath();      // read-only: locally injected private data
uint64_t MonotonicNanos();     // mach_absolute_time based
// mmap stack with guard page for fibers; nullptr on failure.
uint8_t* AllocFiberStack(size_t size);
void FreeFiberStack(uint8_t* base, size_t size);

}  // namespace bkr::ios
