// IOS FS/DI slices over Gabe's WiiNative disc_fs (milestone 9).
// KartPad model: NO ISO importer in the IPA. Private GameData is
// injected locally on Windows; this layer only serves the already-
// embedded files/ tree + synthesized FST through /dev/fs and /dev/di
// semantics. Original glue, GPL-2.0-only; disc_fs itself is Gabe's
// WiiNative code integrated verbatim in milestone 7.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "ios_ipc.h"
extern "C" {
#include "../wiinative/disc_fs.h"
}
namespace bkr {
// Full disc->FS mapping (extends milestone-8 FsErrorFromDisc).
inline FsError FsErrorFromDiscFull(int s) {
  switch (s) {
    case WN_DISC_OK: return kFsOk;
    case WN_DISC_NOT_FOUND: return kFsNotFound;
    case WN_DISC_NO_HANDLES: return kFsNoSpace;
    case WN_DISC_BAD_PATH:
    case WN_DISC_BAD_HANDLE:
    case WN_DISC_IO_ERROR:
    case WN_DISC_BAD_ARGUMENT:
    default: return kFsInvalid;
  }
}
// ISFS-style open/read/seek/close over embedded GameData/files.
// Read-only: save writes go to the NAND save root, never GameData.
struct FsFile {
  wn_disc_fs* fs = nullptr;
  int handle = -1;
  FsError Open(wn_disc_fs* f, const std::string& guest_path) {
    if (!f || guest_path.empty()) return kFsInvalid;
    fs = f;
    return FsErrorFromDiscFull(
        wn_disc_fs_open(fs, guest_path.c_str(), &handle));
  }
  // Returns bytes read (>=0) or negative FsError. EOF reads 0.
  int32_t Read(uint8_t* dst, size_t len) {
    if (!fs || handle < 0 || (!dst && len)) return kFsInvalid;
    size_t got = 0;
    wn_disc_status s = wn_disc_fs_read(fs, handle, dst, len, &got);
    if (s != WN_DISC_OK) return FsErrorFromDiscFull(s);
    return (int32_t)got;
  }
  FsError Seek(uint64_t off) {
    if (!fs || handle < 0) return kFsInvalid;
    return FsErrorFromDiscFull(wn_disc_fs_seek(fs, handle, off));
  }
  FsError Size(uint64_t* out) {
    if (!fs || handle < 0 || !out) return kFsInvalid;
    return FsErrorFromDiscFull(wn_disc_fs_size(fs, handle, out));
  }
  FsError Close() {
    if (!fs || handle < 0) return kFsInvalid;
    FsError e = FsErrorFromDiscFull(wn_disc_fs_close(fs, handle));
    handle = -1;
    return e;
  }
};
// DI DVDLowRead (0x71): virtual partition offset read. Offset is in
// bytes here; guest >>2 word offsets are shifted by the caller/HLE.
// Entirely-past-end is an error, gaps zero-pad (disc_fs contract).
inline FsError DiLowRead(wn_disc_fs* fs, uint64_t byte_offset,
                         uint8_t* dst, size_t len) {
  if (!fs || (!dst && len)) return kFsInvalid;
  return FsErrorFromDiscFull(
      wn_disc_fs_read_at_offset(fs, byte_offset, dst, len));
}
// Save-slot probe helper: entries already listed from the NAND save
// root feed FsReadDir; a missing slot dir is NOT_FOUND, never a
// fabricated empty success (bootfresh save-gate semantics).
inline int32_t FsProbeSaveDir(bool dir_exists,
                              const std::vector<std::string>& entries,
                              uint32_t max_names, uint8_t* out,
                              size_t out_cap, uint32_t* written) {
  if (!dir_exists) {
    if (written) *written = 0;
    return kFsNotFound;
  }
  return FsReadDir(entries, max_names, out, out_cap, written);
}
}  // namespace bkr
