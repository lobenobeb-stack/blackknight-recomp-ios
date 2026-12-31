#include "../runtime/kernel/guest_memory.h"
#include <cassert>
#include <cstdio>
using namespace bkr;
int main() {
  GuestMemory mem;
  assert(mem.size() == kArenaSize);
  // Alias collapse: physical / cached / uncached MEM1 same cell.
  assert(mem.st32(0x80001000, 0xDEADBEEF));
  uint32_t v = 0;
  assert(mem.ld32(0x00001000, v) && v == 0xDEADBEEF);
  assert(mem.ld32(0xC0001000, v) && v == 0xDEADBEEF);
  // Big-endian byte order in arena.
  uint8_t b = 0;
  assert(mem.ld8(0x80001000, b) && b == 0xDE);
  assert(mem.ld8(0x80001003, b) && b == 0xEF);
  // MEM2 aliases.
  assert(mem.st16(0x90000010, 0x1234));
  uint16_t h = 0;
  assert(mem.ld16(0x10000010, h) && h == 0x1234);
  assert(mem.ld16(0xD0000010, h) && h == 0x1234);
  // 64-bit + unaligned.
  assert(mem.st64(0x80002001, 0x0123456789ABCDEFull));
  uint64_t q = 0;
  assert(mem.ld64(0x80002001, q) && q == 0x0123456789ABCDEFull);
  // Faults: MMIO, locked cache, gap between MEM1/MEM2, past MEM2, crossing.
  assert(!mem.ld32(0xCC000000, v));
  assert(!mem.ld32(0xE0000000, v));
  assert(!mem.ld32(0x81800000, v));            // 24 MiB boundary, gap
  assert(!mem.ld32(0x94000000, v));            // past MEM2 (64 MiB)
  assert(!mem.st32(0x817FFFFE, 1));            // crosses MEM1 end
  assert(CanonAddr(0x80000000) == 0);
  assert(CanonAddr(0x90000000) == kMem2Offset);
  assert(CanonAddr(0xC8000000) == UINT32_MAX);
  puts("test_guest_memory OK");
  return 0;
}
