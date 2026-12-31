#if defined(__APPLE__)
#import <Foundation/Foundation.h>
#include "ios_platform.h"
#include <mach/mach_time.h>
#include <sys/mman.h>
#include <unistd.h>

namespace bkr::ios {
std::string DocumentsPath() {
  NSArray<NSString*>* dirs = NSSearchPathForDirectoriesInDomains(
      NSDocumentDirectory, NSUserDomainMask, YES);
  return dirs.firstObject ? dirs.firstObject.UTF8String : "";
}
std::string BundlePath() {
  return NSBundle.mainBundle.bundlePath.UTF8String ?: "";
}
uint64_t MonotonicNanos() {
  static mach_timebase_info_data_t tb = [] {
    mach_timebase_info_data_t t; mach_timebase_info(&t); return t;
  }();
  return mach_absolute_time() * tb.numer / tb.denom;
}
uint8_t* AllocFiberStack(size_t size) {
  size_t page = (size_t)getpagesize();
  size_t total = size + page;  // guard page at bottom
  void* p = mmap(nullptr, total, PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANON, -1, 0);
  if (p == MAP_FAILED) return nullptr;
  mprotect(p, page, PROT_NONE);
  return (uint8_t*)p + page;
}
void FreeFiberStack(uint8_t* base, size_t size) {
  size_t page = (size_t)getpagesize();
  if (base) munmap(base - page, size + page);
}
}  // namespace bkr::ios
#endif
