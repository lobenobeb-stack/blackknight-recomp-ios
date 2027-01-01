// IOS IPC HLE service (milestone 37). GPL-2.0-only.
// Before m37 there was NO IOS service: RouteIosPath/FsReadDir/
// ValidGetUsageVectors existed as tested seams, but nothing parsed
// an IPC request, and the CD000000 mailbox aliased CP status, so
// IOS_Open("/dev/di") / ISFS save access polled ack forever. This
// services synchronous IPC requests from guest RAM:
//   cmd 1 open, 2 close, 3 read, 4 write, 5 seek, 6 ioctl, 7 ioctlv
//   request: +0 cmd, +4 result, +8 fd, +12 args (WiiBrew IPC)
// Devices: /dev/di (DVDLowRead 0x71/0x77, cover/status/error,
// partition open, disc id), /dev/fs (ISFS over the NAND save
// container: title data dir read/write/create/delete/readdir/
// getusage; disc files are NOT served here -- DVD goes via DI/FST),
// /dev/es (title id + counted no-ops), /dev/stm/* (counted ok).
// Unknown devices/commands return real IOS error codes and are
// counted; nothing is faked as success. Private GameData is only
// read through the session DI callback (disc_fs extents).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "ios_fs_di.h"
#include "save_container.h"
#include "../kernel/guest_memory.h"
namespace bkr {
struct IosStats {
  uint64_t requests = 0, errors = 0, opens = 0;
  uint64_t fs_reads = 0, fs_writes = 0, fs_bytes = 0;
  uint64_t di_ioctls = 0, es_ioctls = 0, unknown = 0;
};
class IosHle {
 public:
  GuestMemory* mem = nullptr;
  wn_disc_fs* disc = nullptr;
  SaveContainer* saves = nullptr;
  // DI DMA into guest RAM (session: stats + texture invalidation).
  std::function<bool(uint64_t, uint32_t, uint32_t)> di_read;
  IosStats stats;

  void Reset() {
    for (auto& kv : fds_) CloseFd(kv.second, false);
    fds_.clear();
    next_fd_ = 1;
    stats = IosStats{};
  }
  // Service one IPC request struct at guest addr; writes result
  // field and returns it. Called synchronously from the IPC
  // mailbox write (Hollywood), like Dolphin IOS HLE.
  int32_t Service(uint32_t req) {
    stats.requests++;
    if (!mem) return Fail(kFsInvalid);
    uint32_t cmd = Rd(req), fd = Rd(req + 8);
    int32_t result = kFsInvalid;
    switch (cmd) {
      case 1: result = Open(Rd(req + 12), Rd(req + 16)); break;
      case 2: result = Close((int)fd); break;
      case 3: result = Read((int)fd, Rd(req + 12), Rd(req + 16)); break;
      case 4: result = Write((int)fd, Rd(req + 12), Rd(req + 16)); break;
      case 5: result = Seek((int)fd, (int32_t)Rd(req + 12),
                             Rd(req + 16)); break;
      case 6: result = Ioctl((int)fd, Rd(req + 12), Rd(req + 16),
                             Rd(req + 20), Rd(req + 24), Rd(req + 28));
        break;
      case 7: result = Ioctlv((int)fd, Rd(req + 12), Rd(req + 16),
                              Rd(req + 20), Rd(req + 24));
        break;
      default: stats.unknown++; result = kFsInvalid; break;
    }
    mem->st32(req + 4, (uint32_t)result);
    if (result < 0) stats.errors++;
    return result;
  }

 private:
  struct Fd {
    enum Kind { kDi, kFs, kEs, kStm, kSave } kind = kFs;
    std::string save_name;          // kSave: container file name
    std::vector<uint8_t> buffer;    // kSave: whole-file buffer
    uint64_t pos = 0;
    bool writable = false, dirty = false;
  };
  std::map<int, Fd> fds_;
  int next_fd_ = 1;

  int32_t Fail(int32_t e) { stats.errors++; return e; }
  uint32_t Rd(uint32_t ea) const {
    uint32_t v = 0;
    if (mem) mem->ld32(ea, v);
    return v;
  }
  std::string ReadString(uint32_t ea, size_t max_len = 256) const {
    std::string out;
    if (!mem) return out;
    for (size_t i = 0; i < max_len; i++) {
      uint8_t c = 0;
      if (!mem->ld8(ea + (uint32_t)i, c) || !c) break;
      out.push_back((char)c);
    }
    return out;
  }
  // NAND title data path -> save container name, or "".
  static std::string SaveNameForPath(const std::string& p) {
    static const char* kData = "/title/00010000/52454e45/data/";
    if (p.rfind(kData, 0) == 0) {
      std::string name = p.substr(std::strlen(kData));
      return IsSafeSaveName(name) ? name : "";
    }
    if (p.rfind("/tmp/", 0) == 0) {
      std::string name = p.substr(5);
      return IsSafeSaveName(name) ? name : "";
    }
    return "";
  }
  static bool IsSaveDirPath(const std::string& p) {
    return p == "/title/00010000/52454e45/data" ||
           p == "/title/00010000/52454e45/data/" || p == "/tmp" ||
           p == "/tmp/";
  }
  int32_t Open(uint32_t path_addr, uint32_t mode) {
    std::string path = ReadString(path_addr);
    Fd fd;
    IosDevice dev = RouteIosPath(path);
    if (dev == IosDevice::kDi) fd.kind = Fd::kDi;
    else if (dev == IosDevice::kFs) fd.kind = Fd::kFs;
    else if (dev == IosDevice::kEs) fd.kind = Fd::kEs;
    else if (dev == IosDevice::kStm) fd.kind = Fd::kStm;
    else {
      std::string name = SaveNameForPath(path);
      if (name.empty() || !saves) { stats.unknown++; return kFsNotFound; }
      fd.kind = Fd::kSave;
      fd.save_name = name;
      fd.writable = (mode & 3) != 1;  // ISFS mode 1=read,2=write,3=rw
      if (!saves->Read(name, fd.buffer)) {
        if ((mode & 3) == 1) return kFsNotFound;  // read missing save
        fd.buffer.clear();
        fd.dirty = true;  // create on close
      }
    }
    int id = next_fd_++;
    fds_[id] = std::move(fd);
    stats.opens++;
    return id;
  }
  void CloseFd(Fd& fd, bool flush) {
    if (flush && fd.kind == Fd::kSave && fd.dirty && saves) {
      if (saves->Write(fd.save_name, fd.buffer.data(), fd.buffer.size()))
        stats.fs_writes++;
      else
        stats.errors++;
    }
    fd.dirty = false;
  }
  int32_t Close(int id) {
    auto it = fds_.find(id);
    if (it == fds_.end()) return kFsInvalid;
    CloseFd(it->second, true);
    fds_.erase(it);
    return kFsOk;
  }
  Fd* Get(int id) {
    auto it = fds_.find(id);
    return it == fds_.end() ? nullptr : &it->second;
  }
  int32_t Read(int id, uint32_t dst, uint32_t len) {
    Fd* fd = Get(id);
    if (!fd) return kFsInvalid;
    if (fd->kind == Fd::kSave) {
      uint64_t avail = fd->pos < fd->buffer.size()
                           ? fd->buffer.size() - fd->pos : 0;
      uint32_t n = (uint32_t)std::min<uint64_t>(len, avail);
      if (n && !mem->write_bytes(dst, fd->buffer.data() + fd->pos, n))
        return kFsInvalid;
      fd->pos += n;
      stats.fs_reads++; stats.fs_bytes += n;
      return (int32_t)n;
    }
    if (fd->kind == Fd::kDi) {
      if (!di_read || !di_read(fd->pos, dst, len)) return kFsInvalid;
      fd->pos += len;
      return (int32_t)len;
    }
    return kFsAccess;
  }
  int32_t Write(int id, uint32_t src, uint32_t len) {
    Fd* fd = Get(id);
    if (!fd) return kFsInvalid;
    if (fd->kind != Fd::kSave || !fd->writable) return kFsAccess;
    if (len > SaveContainer::kMaxFileBytes) return kFsNoSpace;
    std::vector<uint8_t> data(len);
    if (len && !mem->read_bytes(src, data.data(), len)) return kFsInvalid;
    if (fd->pos + len > fd->buffer.size())
      fd->buffer.resize((size_t)(fd->pos + len), 0);
    std::memcpy(fd->buffer.data() + fd->pos, data.data(), len);
    fd->pos += len;
    fd->dirty = true;
    stats.fs_bytes += len;
    return (int32_t)len;
  }
  int32_t Seek(int id, int32_t off, uint32_t whence) {
    Fd* fd = Get(id);
    if (!fd) return kFsInvalid;
    int64_t base = whence == 0 ? 0
                   : whence == 1 ? (int64_t)fd->pos
                   : whence == 2 ? (int64_t)fd->buffer.size() : -1;
    if (base < 0) return kFsInvalid;
    int64_t np = base + off;
    if (np < 0) return kFsInvalid;
    fd->pos = (uint64_t)np;
    return (int32_t)fd->pos;
  }
  int32_t Ioctl(int id, uint32_t cmd, uint32_t in, uint32_t in_len,
                uint32_t out, uint32_t out_len) {
    Fd* fd = Get(id);
    if (!fd) return kFsInvalid;
    if (fd->kind == Fd::kDi) return DiIoctl(cmd, in, in_len, out, out_len);
    if (fd->kind == Fd::kFs) return FsIoctl(cmd, in, in_len, out, out_len);
    if (fd->kind == Fd::kEs) {
      stats.es_ioctls++;
      if (cmd == 0x0B && out && out_len >= 8) {  // ES_GetTitleID
        mem->st32(out, 0x00010000u);
        mem->st32(out + 4, 0x52454E45u);  // "RENE"
        return kFsOk;
      }
      if (cmd == 0x0C || cmd == 0x1D || cmd == 0x20) return kFsOk;
      stats.unknown++;
      return kFsInvalid;
    }
    if (fd->kind == Fd::kStm) return kFsOk;
    return kFsAccess;
  }
  int32_t DiIoctl(uint32_t cmd, uint32_t in, uint32_t in_len,
                  uint32_t out, uint32_t out_len) {
    stats.di_ioctls++;
    switch (cmd) {
      case 0x71:  // DVDLowRead: in[0]=cmd<<24 in[1]=len in[2]=off>>2
      case 0x8D: {  // DVDLowUnencryptedRead
        if (!in || in_len < 12 || !out || !out_len || !di_read)
          return 0x80;  // DI bad-arg bitmask
        uint32_t len = Rd(in + 4);
        uint64_t off = (uint64_t)Rd(in + 8) << 2;
        if (len > out_len) len = out_len;
        return di_read(off, out, len) ? 1 : 2;  // DI success=1
      }
      case 0x70:  // ReadDiskID
        if (!out || out_len < 32) return 0x80;
        { static const uint8_t kId[8]={'R','E','N','E','8','P',0,0};
          std::vector<uint8_t> b(32,0); std::memcpy(b.data(),kId,8);
          mem->write_bytes(out,b.data(),32); }
        return 1;
      case 0x88:  // GetCoverStatus: cover closed, disc present
        if (out && out_len >= 4) mem->st32(out, 0x2);
        return 1;
      case 0x8A: case 0x8C: case 0xAB: case 0xD2: case 0xDD:
        return 1;  // Reset/ClosePartition/Seek/StopLaser/SetMaxRot
      case 0xE0:  // RequestError: no error
        if (out && out_len >= 4) mem->st32(out, 0);
        return 1;
      case 0x74:  // DVDLowGetCoverStatus
      case 0x7A:  // DVDLowGetStatusRegister
      case 0x7B:  // DVDLowGetCoverRegister
      case 0x7F:  // DVDLowRequestError: 0 = no error
        if (out && out_len >= 4) mem->st32(out, 0);
        return kFsOk;
      case 0x79:  // DVDLowOpenPartition (virtual disc: already open)
      case 0x76:  // DVDLowClosePartition
      case 0x75:  // DVDLowReset
      case 0x72:  // DVDLowSeek
      case 0x73:  // DVDLowWaitCoverClose
      case 0x7C:  // DVDLowStopLaser
      case 0x78:  // DVDLowSetMaximumRotation
        return kFsOk;
      case 0xA8:  // disc id via ioctl form
      case 0x12: {
        if (!out || out_len < 8) return kFsInvalid;
        // Disc number/revision are binary 0/0, not ASCII "01"
        // (same m43 fix as boot info; this ioctl path was missed).
        static const uint8_t kDiscId[8] = {'R','E','N','E','8','P',0,0};
        mem->write_bytes(out, kDiscId, 8);
        return kFsOk;
      }
      default:
        stats.unknown++;
        return kFsInvalid;
    }
  }
  // ISFS ioctl numbers (libogc): 1 format, 2 getstats, 3 createdir,
  // 4 readdir, 5 setattr, 6 getattr, 7 delete, 8 rename,
  // 9 createfile, 12 getusage (ioctlv form).
  int32_t FsIoctl(uint32_t cmd, uint32_t in, uint32_t in_len,
                  uint32_t out, uint32_t out_len) {
    std::string path = in ? ReadString(in, 128) : "";
    switch (cmd) {
      case 3:  // CreateDir: save dir always exists in container
        return IsSaveDirPath(path) ? kFsExists : kFsAccess;
      case 4: {  // ReadDir (ioctl form): names into out
        if (!IsSaveDirPath(path)) return kFsNotFound;
        std::vector<std::string> names;
        if (saves) for (auto& e : saves->List()) names.push_back(e.name);
        std::vector<uint8_t> buf(out_len);
        uint32_t written = 0;
        int32_t r = FsReadDir(names, 0xFFFFFFFFu, buf.data(), out_len,
                              &written);
        if (out && out_len) mem->write_bytes(out, buf.data(), out_len);
        return r;
      }
      case 6: {  // GetAttr
        std::string name = SaveNameForPath(path);
        if (name.empty() || !saves || !saves->Exists(name))
          return kFsNotFound;
        if (out && out_len >= 0x40) {
          std::vector<uint8_t> attr(0x40, 0);
          std::memcpy(attr.data() + 12, name.data(),
                      std::min<size_t>(name.size(), 63));
          mem->write_bytes(out, attr.data(), 0x40);
        }
        return kFsOk;
      }
      case 7: {  // Delete
        std::string name = SaveNameForPath(path);
        if (name.empty() || !saves) return kFsAccess;
        return saves->Remove(name) ? kFsOk : kFsNotFound;
      }
      case 9: {  // CreateFile
        std::string name = SaveNameForPath(path);
        if (name.empty() || !saves) return kFsAccess;
        if (saves->Exists(name)) return kFsExists;
        return saves->Write(name, nullptr, 0) ? kFsOk : kFsNoSpace;
      }
      case 5:  // SetAttr: accepted, container has no attr model
        return SaveNameForPath(path).empty() ? kFsAccess : kFsOk;
      default:
        stats.unknown++;
        return kFsInvalid;
    }
    (void)in_len;
  }
  int32_t Ioctlv(int id, uint32_t cmd, uint32_t in_count,
                 uint32_t out_count, uint32_t vec) {
    Fd* fd = Get(id);
    if (!fd || !vec || in_count + out_count > 16) return kFsInvalid;
    struct Vec { uint32_t addr, len; };
    std::vector<Vec> in, out;
    for (uint32_t i = 0; i < in_count + out_count; i++) {
      Vec v{Rd(vec + 8 * i), Rd(vec + 8 * i + 4)};
      (i < in_count ? in : out).push_back(v);
    }
    if (fd->kind == Fd::kDi && (cmd == 0x71 || cmd == 0x8D)) {
      stats.di_ioctls++;
      if (in.empty() || out.empty() || in[0].len < 12 || !di_read)
        return 0x80;
      uint32_t len = std::min(Rd(in[0].addr + 4), out[0].len);
      uint64_t off = (uint64_t)Rd(in[0].addr + 8) << 2;
      return di_read(off, out[0].addr, len) ? 1 : 2;
    }
    if (fd->kind == Fd::kFs && cmd == 4) {  // ISFS_ReadDir ioctlv
      if (in.empty() || out.size() < 2) return kFsInvalid;
      std::string path = ReadString(in[0].addr, 128);
      if (!IsSaveDirPath(path)) return kFsNotFound;
      std::vector<std::string> names;
      if (saves) for (auto& e : saves->List()) names.push_back(e.name);
      uint32_t max_names = out[1].addr ? Rd(out[1].addr) : 0;
      std::vector<uint8_t> buf(out[0].len);
      uint32_t written = 0;
      int32_t r = FsReadDir(names, max_names, buf.data(), out[0].len,
                            &written);
      if (out[0].addr && out[0].len)
        mem->write_bytes(out[0].addr, buf.data(), out[0].len);
      if (out[1].addr) mem->st32(out[1].addr, (uint32_t)names.size());
      return r;
    }
    if (fd->kind == Fd::kFs && cmd == 12) {  // ISFS_GetUsage ioctlv
      if (!ValidGetUsageVectors(in_count, out_count)) return kFsInvalid;
      uint64_t bytes = 0, files = 0;
      if (saves)
        for (auto& e : saves->List()) { bytes += e.bytes; files++; }
      if (out[0].addr) mem->st32(out[0].addr, (uint32_t)bytes);
      if (out[1].addr) mem->st32(out[1].addr, (uint32_t)files);
      return kFsOk;
    }
    // Fall back to plain ioctl shape for single-vector forms.
    uint32_t in_addr = in.empty() ? 0 : in[0].addr;
    uint32_t in_len = in.empty() ? 0 : in[0].len;
    uint32_t out_addr = out.empty() ? 0 : out[0].addr;
    uint32_t out_len = out.empty() ? 0 : out[0].len;
    return Ioctl(id, cmd, in_addr, in_len, out_addr, out_len);
  }
};
}  // namespace bkr
