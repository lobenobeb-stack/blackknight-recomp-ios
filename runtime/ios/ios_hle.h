// IOS IPC HLE service (milestone 37). GPL-2.0-only.
// Before m37 there was NO IOS service: RouteIosPath/FsReadDir/
// ValidGetUsageVectors existed as tested seams, but nothing parsed
// an IPC request, and the CD000000 mailbox aliased CP status, so
// IOS_Open("/dev/di") / ISFS save access polled ack forever. This
// services synchronous IPC requests from guest RAM:
//   cmd 1 open, 2 close, 3 read, 4 write, 5 seek, 6 ioctl, 7 ioctlv
//   request: +0 cmd, +4 result, +8 fd, +12 args (WiiBrew IPC)
// Devices: /dev/di (DVDLowRead 0x71/0x8D, cover/status/error,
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
  uint32_t last_di_error_ = 0;  // m65 DI probe/RequestError

  void Reset() {
    for (auto& kv : fds_) CloseFd(kv.second, false);
    fds_.clear();
    next_fd_ = 1;
    stats = IosStats{}; last_di_error_ = 0;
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
    if (fd->kind == Fd::kFs || fd->kind == Fd::kSave)
      return FsIoctl(fd, cmd, in, in_len, out, out_len);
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
        if (di_read(off, out, len)) return 1;  // DI success=1
        // m65 SDK anti-piracy probe: failed unencrypted read sets
        // drive error 0x0052100 for the following RequestError.
        if (cmd == 0x8D) last_di_error_ = 0x0052100u;
        return 2;
      }
      case 0x70:  // ReadDiskID: full 32-byte disc header (m65:
        // Wii magic at +0x18 was zeroed, clobbering boot info).
        if (!out || out_len < 32) return 0x80;
        { static const uint8_t kId[8]={'R','E','N','E','8','P',0,0};
          std::vector<uint8_t> b(32,0); std::memcpy(b.data(),kId,8);
          b[0x18]=0x5D; b[0x19]=0x1C; b[0x1A]=0x9E; b[0x1B]=0xA3;
          mem->write_bytes(out,b.data(),32); }
        return 1;
      case 0xA4:  // DVDLowReportKey (m65 SDK probe): virtual
        last_di_error_ = 0x0053100u;  // disc has no keys to report
        return 2;
      case 0x88:  // GetCoverStatus: cover closed, disc present
        // WiiBrew /dev/di: out<4 -> 0x20 security error;
        // result 2 = disc inserted (DICVR bit1 clear).
        if (!out || out_len < 4) return 0x20;
        mem->st32(out, 0x2);
        return 1;
      case 0x79:  // DVDLowWaitForCoverClose: disc already in,
        return 0x4;  // cover closed (WiiBrew: returns 0x4)
      case 0x7A:  // DVDLowGetCoverReg: DICVR, closed, no int
        if (!out || out_len < 4) return 0x20;
        mem->st32(out, 0);
        return 1;
      case 0x8B:  // OpenPartition via plain ioctl: real IOS
        return 0x20;  // refuses; SDK uses ioctlv (below)
      case 0x8A: case 0x8C: case 0xAB: case 0xD2: case 0xDD:
        return 1;  // Reset/ClosePartition/Seek/StopLaser/SetMaxRot
      case 0xDA: {  // DVDLowReadDiskBca: 0x40 bytes of BCA
        // NSMBW-class hang: game waits for the BCA DI
        // completion; an unknown-command error (or no reply)
        // stalls boot forever. Extracted GameData carries no
        // BCA marks, so the virtual disc reports a zeroed
        // 64-byte BCA (WiiBrew: zeros/dummy BCA is accepted,
        // drive ignores BCA for boot) and completes
        // synchronously through the IPC reply. Black Knight
        // (Mar 2009) predates NSMBW's BCA anti-piracy check
        // (Nov 2009, first to use it), but the SDK path must
        // never hang if called.
        if (!out || out_len < 0x40) return 0x80;
        std::vector<uint8_t> bca(0x40, 0);
        mem->write_bytes(out, bca.data(), 0x40);
        return 1;
      }
      case 0xDB:  // RequestCoverStatus (cIOS/libogc numbering)
        if (!out || out_len < 4) return 0x20;
        mem->st32(out, 0x2);
        return 1;
      case 0xE0:  // RequestError: last drive error (m65 probe)
        if (out && out_len >= 4) mem->st32(out, last_di_error_);
        return 1;
      case 0x83:  // GetLength
        if (out && out_len >= 4) mem->st32(out, 0);
        return 1;
      case 0x85: case 0x86: case 0x89:  // cover interrupt ctl
      case 0x7E:  // NotifyReset
      case 0x95: case 0x96:  // status/control register
        return 1;
      case 0x74:  // legacy cover status alias
      case 0x7B:  // DVDLowGetCoverRegister alias
        if (out && out_len >= 4) mem->st32(out, 0);
        return 1;  // DI success is 1, not 0 (m65)
      case 0x7F:  // DVDLowRequestError
        if (out && out_len >= 4) mem->st32(out, last_di_error_);
        return 1;
      case 0x76: case 0x75: case 0x72: case 0x73:
      case 0x7C: case 0x78:
        return 1;
      case 0xA8:  // not a DI ioctl: security error (m65)
        return 0x20;
      case 0x12: {  // Inquiry: drive info, zeroed virtual drive
        if (!out || out_len < 32) return 0x80;
        std::vector<uint8_t> b(32, 0);
        mem->write_bytes(out, b.data(), 32);
        return 1;
      }
      default:
        stats.unknown++;
        return kFsInvalid;
    }
  }
  // ISFS ioctl numbers (WiiBrew /dev/fs, libogc isfs.c):
  // 1 format, 2 getstats, 3 createdir, 4 readdir, 5 setattr,
  // 6 getattr, 7 delete, 8 rename, 9 createfile, 11 getfilestats,
  // 12 getusage (ioctlv form, below).
  // m55 root cause: CreateDir/SetAttr/CreateFile input is NOT a
  // bare path -- it is the attr struct {u32 owner, u16 group,
  // char filename[64], u8 owner/group/other perms, u8 attributes,
  // pad[2]} (0x4A/0x4C bytes), so the filename lives at +6.
  // Reading the path at +0 turned real SDK calls into garbage
  // paths that failed access checks before save creation. GetAttr
  // input IS a bare 64-byte filename at +0, output is that same
  // attr struct (filename +6, perms +70..72, attributes +73).
  struct FsAttr {
    uint32_t owner = 0x52454E45u;  // title low word "RENE"
    uint16_t group = 0;
    uint8_t owner_perm = 3, group_perm = 3, other_perm = 3;
    uint8_t attributes = 0;
  };
  std::map<std::string, FsAttr> attrs_;  // by save name / dir path
  static constexpr uint32_t kFsClusterBytes = 16384;
  static uint64_t FsClustersFor(uint64_t bytes) {
    return (bytes + kFsClusterBytes - 1) / kFsClusterBytes;
  }
  // Container quota expressed in ISFS units (honest model: the
  // save container caps total bytes; one inode per cluster cap).
  uint64_t FsUsedClusters() const {
    uint64_t used = 0;
    if (saves)
      for (auto& e : saves->List()) used += FsClustersFor(e.bytes);
    return used;
  }
  bool ParseAttrInput(uint32_t in, uint32_t in_len, FsAttr& attr,
                      std::string& path) const {
    if (!in || in_len < 74) return false;  // 0x4A attr struct
    attr.owner = Rd(in);
    uint16_t group = 0;
    if (mem) mem->ld16(in + 4, group);
    attr.group = group;
    path = ReadString(in + 6, 64);
    uint8_t b = 0;
    if (mem && mem->ld8(in + 70, b)) attr.owner_perm = b;
    if (mem && mem->ld8(in + 71, b)) attr.group_perm = b;
    if (mem && mem->ld8(in + 72, b)) attr.other_perm = b;
    if (mem && mem->ld8(in + 73, b)) attr.attributes = b;
    return !path.empty();
  }
  int32_t FsIoctl(Fd* fd, uint32_t cmd, uint32_t in, uint32_t in_len,
                  uint32_t out, uint32_t out_len) {
    // GetFileStats is issued on the open file fd, not /dev/fs.
    if (cmd == 11) {
      if (!fd || fd->kind != Fd::kSave) return kFsAccess;
      if (!out || out_len < 8) return kFsInvalid;
      mem->st32(out, (uint32_t)fd->buffer.size());
      mem->st32(out + 4, (uint32_t)fd->pos);
      return kFsOk;
    }
    if (!fd || fd->kind != Fd::kFs) return kFsAccess;
    std::string path = in ? ReadString(in, 128) : "";
    switch (cmd) {
      case 2: {  // GetStats: 7 u32 (WiiBrew /dev/fs)
        if (!out || out_len < 28) return kFsInvalid;
        uint64_t used_clusters = FsUsedClusters();
        uint64_t total_clusters =
            SaveContainer::kMaxTotalBytes / kFsClusterBytes;
        uint64_t used_inodes = saves ? saves->List().size() : 0;
        uint32_t vals[7] = {
            kFsClusterBytes,
            (uint32_t)(total_clusters > used_clusters
                           ? total_clusters - used_clusters : 0),
            (uint32_t)used_clusters,
            0,  // bad clusters: container has none
            0,  // reserved clusters
            (uint32_t)(total_clusters > used_inodes
                           ? total_clusters - used_inodes : 0),
            (uint32_t)used_inodes};
        for (int i = 0; i < 7; i++) mem->st32(out + 4 * i, vals[i]);
        return kFsOk;
      }
      case 3: {  // CreateDir: attr struct, filename at +6
        FsAttr attr; std::string dir;
        if (!ParseAttrInput(in, in_len, attr, dir)) return kFsInvalid;
        // Save dir always exists in the container model.
        return IsSaveDirPath(dir) ? kFsExists : kFsAccess;
      }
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
      case 5: {  // SetAttr: attr struct, filename at +6
        FsAttr attr; std::string target;
        if (!ParseAttrInput(in, in_len, attr, target))
          return kFsInvalid;
        if (IsSaveDirPath(target)) {
          attrs_[target] = attr;
          return kFsOk;
        }
        std::string name = SaveNameForPath(target);
        if (name.empty() || !saves) return kFsAccess;
        if (!saves->Exists(name)) return kFsNotFound;
        attrs_[name] = attr;
        return kFsOk;
      }
      case 6: {  // GetAttr: in filename +0, out attr struct
        if (!out || out_len < 74) return kFsInvalid;
        bool is_dir = IsSaveDirPath(path);
        std::string name = SaveNameForPath(path);
        if (!is_dir && (name.empty() || !saves || !saves->Exists(name)))
          return kFsNotFound;
        FsAttr attr;
        auto it = attrs_.find(is_dir ? path : name);
        if (it != attrs_.end()) attr = it->second;
        std::vector<uint8_t> buf(76, 0);
        buf[0] = attr.owner >> 24; buf[1] = attr.owner >> 16;
        buf[2] = attr.owner >> 8;  buf[3] = attr.owner;
        buf[4] = attr.group >> 8;  buf[5] = attr.group;
        std::memcpy(buf.data() + 6, path.data(),
                    std::min<size_t>(path.size(), 63));
        buf[70] = attr.owner_perm;
        buf[71] = attr.group_perm;
        buf[72] = attr.other_perm;
        buf[73] = attr.attributes;
        mem->write_bytes(out, buf.data(),
                         std::min<uint32_t>(out_len, 76));
        return kFsOk;
      }
      case 7: {  // Delete: bare 64-byte filename at +0
        std::string name = SaveNameForPath(path);
        if (name.empty() || !saves) return kFsAccess;
        if (!saves->Remove(name)) return kFsNotFound;
        attrs_.erase(name);
        return kFsOk;
      }
      case 8: {  // Rename: two 64-byte paths (src +0, dst +64)
        if (!in || in_len < 128) return kFsInvalid;
        std::string src = ReadString(in, 64);
        std::string dst = ReadString(in + 64, 64);
        std::string old_name = SaveNameForPath(src);
        std::string new_name = SaveNameForPath(dst);
        if (old_name.empty() || new_name.empty() || !saves)
          return kFsAccess;
        if (!saves->Exists(old_name)) return kFsNotFound;
        if (saves->Exists(new_name)) return kFsExists;
        if (!saves->Rename(old_name, new_name)) return kFsAccess;
        auto it = attrs_.find(old_name);
        if (it != attrs_.end()) {
          attrs_[new_name] = it->second;
          attrs_.erase(it);
        }
        // Open fds follow the file, so a later close flush writes
        // the new name instead of resurrecting the old one.
        for (auto& kv : fds_)
          if (kv.second.kind == Fd::kSave &&
              kv.second.save_name == old_name)
            kv.second.save_name = new_name;
        return kFsOk;
      }
      case 9: {  // CreateFile: attr struct, filename at +6;
                 // owner/group fields unused per WiiBrew
        FsAttr attr; std::string target;
        if (!ParseAttrInput(in, in_len, attr, target))
          return kFsInvalid;
        std::string name = SaveNameForPath(target);
        if (name.empty() || !saves) return kFsAccess;
        if (saves->Exists(name)) return kFsExists;
        if (!saves->Write(name, nullptr, 0)) return kFsNoSpace;
        attr.owner = FsAttr{}.owner;
        attr.group = FsAttr{}.group;
        attrs_[name] = attr;
        return kFsOk;
      }
      default:
        stats.unknown++;
        return kFsInvalid;
    }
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
      // m55: outputs are used CLUSTERS (ceil(bytes/16384) per
      // file) and used INODES (file count), not bytes/files --
      // reporting bytes made the guest think the NAND was full.
      if (!ValidGetUsageVectors(in_count, out_count)) return kFsInvalid;
      std::string path = in[0].addr ? ReadString(in[0].addr, 128) : "";
      uint64_t clusters = 0, inodes = 0;
      if (IsSaveDirPath(path)) {
        clusters = FsUsedClusters();
        inodes = saves ? saves->List().size() : 0;
      } else {
        std::string name = SaveNameForPath(path);
        if (name.empty() || !saves || !saves->Exists(name))
          return kFsNotFound;
        clusters = FsClustersFor(saves->FileBytes(name));
        inodes = 1;
      }
      if (out[0].addr) mem->st32(out[0].addr, (uint32_t)clusters);
      if (out[1].addr) mem->st32(out[1].addr, (uint32_t)inodes);
      return kFsOk;
    }
    if (fd->kind == Fd::kDi &&
        (cmd == 0x8B || cmd == 0x93 || cmd == 0x94)) {
      // DVDLowOpenPartition[/WithTmdAndTicket[View]] (WiiBrew
      // /dev/di): virtual disc partition is already open over
      // extracted GameData (no ISO, no importer); ES verify
      // error output (last out vector) must be written even
      // when 0, else guest waits/reads garbage. TMD buffer is
      // left as guest supplied it -- extracted data carries
      // no TMD and inventing one would be fake.
      stats.di_ioctls++;
      if (in.empty() || in[0].len < 0x20) return 0x80;
      if (!out.empty() && out.back().addr && out.back().len >= 4)
        mem->st32(out.back().addr, 0);
      return 1;
    }
    if (fd->kind == Fd::kEs) {
      // m65: ES is ioctlv-only (WiiBrew /dev/es). Plain-ioctl
      // shapes returned success with no output, so title ID /
      // save home dir were garbage. Write real outputs.
      stats.es_ioctls++;
      if (cmd == 0x20) {  // ES_GetTitleID 0-in/1-out u64
        if (out.empty() || !out[0].addr || out[0].len < 8)
          return kFsInvalid;
        mem->st32(out[0].addr, 0x00010000u);
        mem->st32(out[0].addr + 4, 0x52454E45u);  // RENE
        return kFsOk;
      }
      if (cmd == 0x1D) {  // ES_GetDataDir 1-in/1-out path
        if (out.empty() || !out[0].addr || out[0].len < 32)
          return kFsInvalid;
        static const char kDir[] = "/title/00010000/52454e45/data";
        std::vector<uint8_t> b(out[0].len, 0);
        std::memcpy(b.data(), kDir, sizeof(kDir));
        mem->write_bytes(out[0].addr, b.data(), b.size());
        return kFsOk;
      }
      if (cmd == 0x07) {  // ES_GetDeviceID
        if (out.empty() || !out[0].addr || out[0].len < 4)
          return kFsInvalid;
        mem->st32(out[0].addr, 0x52454E45u);
        return kFsOk;
      }
      stats.unknown++;
      return kFsInvalid;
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
