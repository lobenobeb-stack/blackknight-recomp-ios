// Milestone 55: ISFS /dev/fs boot fixes (WiiBrew /dev/fs +
// libogc isfs.c attr-struct layout; synthetic only, no game data).
// CreateDir/SetAttr/CreateFile filename is at +6 inside the attr
// struct, not +0; GetAttr output is that struct; GetStats(2),
// Rename(8), GetFileStats(11) were unimplemented; GetUsage(12)
// reported bytes instead of clusters/inodes.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>
#include "ios/ios_hle.h"
using namespace bkr;
int main() {
  namespace fs = std::filesystem;
  fs::path docs = fs::temp_directory_path() / "bkr-m55-docs";
  fs::remove_all(docs);
  GuestMemory mem;
  SaveContainer saves(docs.string());
  IosHle ios;
  ios.mem = &mem;
  ios.saves = &saves;
  const uint32_t REQ = 0x80010000, IN = 0x80011000, OUT = 0x80012000;
  const uint32_t VEC = 0x80013000, STR = 0x80014000;
  const std::string kDir = "/title/00010000/52454e45/data";
  auto put_str = [&](uint32_t addr, const std::string& s) {
    assert(mem.write_bytes(addr, s.c_str(), s.size() + 1));
  };
  auto req = [&](uint32_t cmd, uint32_t fd, uint32_t a0, uint32_t a1,
                 uint32_t a2, uint32_t a3, uint32_t a4 = 0) {
    mem.st32(REQ, cmd); mem.st32(REQ + 8, fd);
    mem.st32(REQ + 12, a0); mem.st32(REQ + 16, a1);
    mem.st32(REQ + 20, a2); mem.st32(REQ + 24, a3);
    mem.st32(REQ + 28, a4);
    return ios.Service(REQ);
  };
  auto ioctl = [&](int32_t fd, uint32_t cmd, uint32_t in,
                   uint32_t in_len, uint32_t out, uint32_t out_len) {
    return req(6, (uint32_t)fd, cmd, in, in_len, out, out_len);
  };
  // Attr struct exactly as libogc sends it (76 bytes with pad).
  auto put_attr = [&](const std::string& path, uint32_t owner,
                      uint16_t group, uint8_t op, uint8_t gp,
                      uint8_t xp, uint8_t attributes) {
    std::vector<uint8_t> b(76, 0);
    b[0] = owner >> 24; b[1] = owner >> 16;
    b[2] = owner >> 8; b[3] = owner;
    b[4] = group >> 8; b[5] = group;
    std::memcpy(b.data() + 6, path.data(),
                std::min<size_t>(path.size(), 63));
    b[70] = op; b[71] = gp; b[72] = xp; b[73] = attributes;
    assert(mem.write_bytes(IN, b.data(), b.size()));
  };
  auto get_attr = [&](int32_t fd, const std::string& path) {
    put_str(STR, path);
    std::vector<uint8_t> zero(76, 0xEE);
    assert(mem.write_bytes(OUT, zero.data(), zero.size()));
    assert(ioctl(fd, 6, STR, 64, OUT, 76) == kFsOk);
    std::vector<uint8_t> b(76, 0);
    assert(mem.read_bytes(OUT, b.data(), b.size()));
    return b;
  };

  put_str(STR, "/dev/fs");
  int32_t fs_fd = req(1, 0, STR, 0, 0, 0);
  assert(fs_fd > 0);

  // CreateFile: filename at +6 (owner/group unused per WiiBrew).
  put_attr(kDir + "/save.bin", 0x11111111, 0x2222, 3, 2, 1, 0x5A);
  assert(ioctl(fs_fd, 9, IN, 76, 0, 0) == kFsOk);
  assert(saves.Exists("save.bin"));
  assert(ioctl(fs_fd, 9, IN, 76, 0, 0) == kFsExists);
  // Bare-path form (old bug) must not create anything.
  put_str(IN, kDir + "/bare.bin");
  assert(ioctl(fs_fd, 9, IN, 64, 0, 0) == kFsInvalid);
  assert(!saves.Exists("bare.bin"));

  // GetAttr: owner/group at +0/+4, filename +6, perms +70..72.
  auto attr = get_attr(fs_fd, kDir + "/save.bin");
  assert(attr[0] == 'R' && attr[1] == 'E' && attr[2] == 'N' &&
         attr[3] == 'E');  // default owner, CreateFile's ignored
  assert(attr[4] == 0 && attr[5] == 0);
  assert(std::string((char*)attr.data() + 6) == kDir + "/save.bin");
  assert(attr[70] == 3 && attr[71] == 2 && attr[72] == 1);
  assert(attr[73] == 0x5A);

  // SetAttr (+6 path) round-trips through GetAttr.
  put_attr(kDir + "/save.bin", 0x12345678, 0xBEEF, 1, 2, 3, 7);
  assert(ioctl(fs_fd, 5, IN, 76, 0, 0) == kFsOk);
  attr = get_attr(fs_fd, kDir + "/save.bin");
  assert(attr[0] == 0x12 && attr[1] == 0x34 && attr[2] == 0x56 &&
         attr[3] == 0x78);
  assert(attr[4] == 0xBE && attr[5] == 0xEF);
  assert(attr[70] == 1 && attr[71] == 2 && attr[72] == 3);
  assert(attr[73] == 7);
  put_attr(kDir + "/missing.bin", 1, 2, 3, 3, 3, 0);
  assert(ioctl(fs_fd, 5, IN, 76, 0, 0) == kFsNotFound);

  // CreateDir: existing save dir -> exists; elsewhere -> access.
  put_attr(kDir, 1, 2, 3, 3, 3, 0);
  assert(ioctl(fs_fd, 3, IN, 76, 0, 0) == kFsExists);
  put_attr("/title/00010000/52454e45/other", 1, 2, 3, 3, 3, 0);
  assert(ioctl(fs_fd, 3, IN, 76, 0, 0) == kFsAccess);

  // Write 20000 bytes (2 clusters), GetFileStats on the file fd.
  put_str(STR, kDir + "/save.bin");
  int32_t save_fd = req(1, 0, STR, 3, 0, 0);
  assert(save_fd > 0);
  std::vector<uint8_t> data(20000, 0xA5);
  assert(mem.write_bytes(0x80020000, data.data(), data.size()));
  assert(req(4, (uint32_t)save_fd, 0x80020000, 20000, 0, 0) == 20000);
  assert(req(5, (uint32_t)save_fd, 5, 0, 0, 0) == 5);  // seek set
  assert(ioctl(save_fd, 11, 0, 0, OUT, 8) == kFsOk);
  uint32_t v = 0;
  assert(mem.ld32(OUT, v) && v == 20000);      // file size
  assert(mem.ld32(OUT + 4, v) && v == 5);      // seek position
  assert(ioctl(fs_fd, 11, 0, 0, OUT, 8) == kFsAccess);
  assert(req(2, (uint32_t)save_fd, 0, 0, 0, 0) == kFsOk);

  // Second small file: 8 bytes = 1 more cluster/inode.
  put_attr(kDir + "/other.bin", 0, 0, 3, 3, 3, 0);
  assert(ioctl(fs_fd, 9, IN, 76, 0, 0) == kFsOk);
  assert(saves.Write("other.bin", (const uint8_t*)"12345678", 8));

  // GetStats: 7 u32, quota-derived (128MiB / 16KiB = 8192).
  assert(ioctl(fs_fd, 2, 0, 0, OUT, 28) == kFsOk);
  uint32_t stats[7];
  for (int i = 0; i < 7; i++) assert(mem.ld32(OUT + 4 * i, stats[i]));
  assert(stats[0] == 16384);        // cluster size
  assert(stats[1] == 8192 - 3);     // free clusters
  assert(stats[2] == 3);            // used: ceil(20000/16K)+1
  assert(stats[3] == 0 && stats[4] == 0);  // bad / reserved
  assert(stats[5] == 8192 - 2);     // free inodes
  assert(stats[6] == 2);            // used inodes

  // GetUsage ioctlv: clusters/inodes for dir and for one file.
  auto get_usage = [&](const std::string& path, uint32_t& clusters,
                       uint32_t& inodes) {
    put_str(STR, path);
    mem.st32(VEC, STR); mem.st32(VEC + 4, 64);
    mem.st32(VEC + 8, OUT); mem.st32(VEC + 12, 4);
    mem.st32(VEC + 16, OUT + 4); mem.st32(VEC + 20, 4);
    int32_t r = req(7, (uint32_t)fs_fd, 12, 1, 2, VEC);
    assert(mem.ld32(OUT, clusters) && mem.ld32(OUT + 4, inodes));
    return r;
  };
  uint32_t clusters = 0, inodes = 0;
  assert(get_usage(kDir, clusters, inodes) == kFsOk);
  assert(clusters == 3 && inodes == 2);
  assert(get_usage(kDir + "/save.bin", clusters, inodes) == kFsOk);
  assert(clusters == 2 && inodes == 1);
  assert(get_usage(kDir + "/nope.bin", clusters, inodes) ==
         kFsNotFound);

  // Rename: two 64-byte paths; attrs follow; errors are honest.
  auto put_rename = [&](const std::string& src, const std::string& dst) {
    std::vector<uint8_t> b(128, 0);
    std::memcpy(b.data(), src.data(), std::min<size_t>(src.size(), 63));
    std::memcpy(b.data() + 64, dst.data(),
                std::min<size_t>(dst.size(), 63));
    assert(mem.write_bytes(IN, b.data(), b.size()));
  };
  put_rename(kDir + "/save.bin", kDir + "/renamed.bin");
  assert(ioctl(fs_fd, 8, IN, 128, 0, 0) == kFsOk);
  assert(!saves.Exists("save.bin") && saves.Exists("renamed.bin"));
  assert(saves.FileBytes("renamed.bin") == 20000);
  attr = get_attr(fs_fd, kDir + "/renamed.bin");
  assert(attr[0] == 0x12 && attr[73] == 7);  // attrs followed rename
  put_rename(kDir + "/save.bin", kDir + "/again.bin");
  assert(ioctl(fs_fd, 8, IN, 128, 0, 0) == kFsNotFound);
  put_rename(kDir + "/renamed.bin", kDir + "/other.bin");
  assert(ioctl(fs_fd, 8, IN, 128, 0, 0) == kFsExists);
  put_rename(kDir + "/renamed.bin", "/etc/passwd");
  assert(ioctl(fs_fd, 8, IN, 128, 0, 0) == kFsAccess);
  assert(saves.Exists("renamed.bin"));  // failed renames changed nil

  // ReadDir packed names unchanged (WiiNative-verified behavior).
  put_str(STR, kDir);
  assert(ioctl(fs_fd, 4, STR, 64, OUT, 256) == 2);
  std::vector<uint8_t> names(256, 0);
  assert(mem.read_bytes(OUT, names.data(), names.size()));
  std::string packed((char*)names.data(), names.size());
  assert(packed.find("renamed.bin") != std::string::npos);
  assert(packed.find("other.bin") != std::string::npos);

  std::printf("milestone55 ok\n");
  return 0;
}
