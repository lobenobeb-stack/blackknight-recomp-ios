// Wii IOS IPC device routing (milestone 5). Original, GPL-2.0-only.
// Device split mirrors upstream runtime/ios (dev_di/dev_fs/dev_es +
// ios.cpp, GPL-2.0-only) and Gabe's WiiNative ios_ipc verified
// semantics: FS errors are -101..-107 layer, ReadDir count-only
// probe (max=0) succeeds with total count, names packed strlen+1.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
namespace bkr {
enum class IosDevice { kDi, kFs, kEs, kStm, kUnknown };
inline IosDevice RouteIosPath(const std::string& p) {
  if (p == "/dev/di") return IosDevice::kDi;
  if (p == "/dev/fs") return IosDevice::kFs;
  if (p == "/dev/es") return IosDevice::kEs;
  if (p.rfind("/dev/stm", 0) == 0) return IosDevice::kStm;
  return IosDevice::kUnknown;
}
// ISFS error layer (real IOS values, WiiNative-verified).
enum FsError : int32_t {
  kFsOk = 0, kFsInvalid = -101, kFsAccess = -102, kFsExists = -105,
  kFsNotFound = -106, kFsNoSpace = -107,
};
// ReadDir: returns total entry count; writes up to max packed
// NUL-terminated names. max==0 is a count probe and must succeed
// (the bootfresh9->11 gate). Returns kFsInvalid on bad args.
inline int32_t FsReadDir(const std::vector<std::string>& entries,
                         uint32_t max_names, uint8_t* out,
                         size_t out_cap, uint32_t* written) {
  if (written) *written = 0;
  if (max_names > 0 && !out) return kFsInvalid;
  size_t pos = 0; uint32_t n = 0;
  for (const auto& e : entries) {
    if (n >= max_names) break;
    if (pos + e.size() + 1 > out_cap) break;
    std::memcpy(out + pos, e.data(), e.size() + 1);
    pos += e.size() + 1; n++;
  }
  if (written) *written = n;
  return (int32_t)entries.size();
}
// GetUsage ioctlv is 1-in/2-out in the SDK form; validate vector
// counts exactly (WiiNative bootfresh8 gate).
inline bool ValidGetUsageVectors(uint32_t in_count, uint32_t out_count) {
  return in_count == 1 && out_count == 2;
}
// DI seam (milestone 8): DVDLowRead ioctl code served by disc_fs
// virtual-offset reads (WiiNative disc_fs.h); disc status -> ISFS
// error layer mapping for the FS/DI slices. 0=OK,1=not found,
// 2=bad path (wn_disc_status order in disc_fs.h).
enum DiIoctl : uint32_t { kDiLowRead = 0x71 };
inline FsError FsErrorFromDisc(int disc_status) {
  if (disc_status == 0) return kFsOk;
  if (disc_status == 1) return kFsNotFound;
  return kFsInvalid;
}
}  // namespace bkr
