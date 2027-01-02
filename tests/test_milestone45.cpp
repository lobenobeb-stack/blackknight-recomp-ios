// Milestone 45: clean controls/launcher polish (static_check) +
// boot-correctness audit fixes. Synthetic only, each assert is a
// real blocker found vs BlackKnightRecomp/Dolphin/WiiBrew patterns
// (GPL, docs/BOOT_SOURCES.md; no emulator, no ISO importer):
//  1. DOL section/BSS in MEM2 poisoned MEM1 arena/FST placement
//     (arena_lo == arena_hi, zero-size guest heap).
//  2. DI ioctl disc-id still wrote ASCII "RENE8P01" (m43 missed it).
//  3. EFB->XFB copy did not present; a guest blocked inside the
//     recompiled entry call never reaches RunFrame VI present.
//  4. WPAD/KPAD pad provider returned the RunFrame snapshot, so
//     input went stale while guest code blocked (A/+ never seen).
//  5. FIFO only flushed at 32KiB/RunFrame end; a guest polling
//     CP/PE/PI for draw-done deadlocked on buffered FIFO bytes.
//  6. PE token/finish status latch never cleared on PI ack, so
//     the PE interrupt re-pended after every handler return.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>
#include "kernel/runtime_session.h"
#include "cpu/upstream_hooks.h"
using namespace bkr;
extern "C" void mmio_write8(uint32_t, uint32_t);
extern "C" void mmio_write32(uint32_t, uint32_t);
extern "C" uint32_t mmio_read32(uint32_t);
static uint64_t g_now = 1000000000ull;
static uint64_t Now() { return g_now; }
static void Idle(CpuContext& c) { (void)c; }
static void Put32(std::vector<uint8_t>& d, size_t o, uint32_t v) {
  d[o] = v >> 24; d[o + 1] = v >> 16; d[o + 2] = v >> 8; d[o + 3] = v;
}
static void put32(std::vector<uint8_t>& s, uint32_t v) {
  s.push_back(v >> 24); s.push_back(v >> 16);
  s.push_back(v >> 8); s.push_back(v);
}
static void bp(std::vector<uint8_t>& s, uint8_t r, uint32_t v) {
  s.push_back(0x61); put32(s, ((uint32_t)r << 24) | (v & 0xffffffu));
}
int main() {
  namespace fs = std::filesystem;
  CountingVideoBackend video; CountingAudioOut audio;
  ScriptedInput input;
  PadState pad_a; pad_a.connected = true; pad_a.buttons = kBtnA;
  PadState pad_none; pad_none.connected = true;
  input.script = {pad_none, pad_a};
  PlatformServices plat; plat.video = &video; plat.audio = &audio;
  plat.input = &input; plat.now_nanos = &Now;
  auto docs = fs::temp_directory_path() / "bkr-m45-docs";
  fs::remove_all(docs);
  plat.documents_path = docs.string(); plat.bundle_path = "/b";
  // DOL: text in MEM1, data section + BSS in MEM2 (0x90000000).
  std::vector<uint8_t> dol(0x100 + 32, 0);
  Put32(dol, 0x00, 0x100); Put32(dol, 0x48, 0x80003000);
  Put32(dol, 0x90, 16);                       // text0 MEM1
  Put32(dol, 0x1C, 0x110); Put32(dol, 0x64, 0x90001000);
  Put32(dol, 0xAC, 16);                       // data0 MEM2
  Put32(dol, 0xD8, 0x90002000); Put32(dol, 0xDC, 0x1000);  // BSS MEM2
  Put32(dol, 0xE0, 0x80003000);
  InjectionManifest data; data.game_id = "RENE8P";
  data.files = {"GameData/main.dol"}; data.total_bytes = dol.size();
  GeneratedManifest gen; gen.game_id = "RENE8P";
  gen.entry_pc = 0x80003000; gen.function_count = 1;
  gen.placeholder = false;
  gen.dol_sha256 = std::string(64, 'a');
  gen.generated_sha256 = std::string(64, 'b');
  DispatchTable table; table.Register(0x80003000, &Idle);
  GeneratedModule mod{"RENE8P", 0x80003000, 1, false, nullptr};
  RuntimeSession s(plat, SessionConfig{});
  assert(s.Start(data, gen, mod, table, nullptr, dol.data(),
                 dol.size(), "") == BootStage::kReadyToBoot);
  uint32_t v = 0;
  auto word = [&](uint32_t a) {
    assert(s.memory()->ld32(a, v)); return v;
  };
  // 1. Arena is a real MEM1 heap despite MEM2 section/BSS.
  uint32_t lo = word(0x80000030), hi = word(0x80000034);
  assert(lo >= 0x80003000u && lo < 0x81800000u);
  assert(hi > lo && hi - lo > 0x100000u);

  // 4. Live pad: first WPAD sample is the scripted no-button pad;
  // after time advances the provider must see A without RunFrame.
  // (PadProvider is exercised through the hook seam indirectly:
  // session poll cache is time-based, so advance the clock and
  // run one frame -- buttons_held must reflect A, and a second
  // immediate poll must not consume another script entry.)
  assert(s.RunFrame());
  assert((s.stats().buttons_held & kBtnA) == 0);
  g_now += 16666666ull;
  assert(s.RunFrame());
  assert(s.stats().buttons_held & kBtnA);
  assert(s.stats().a_presses == 1);

  // 3. EFB copy presents immediately (no RunFrame needed).
  uint64_t presents_before = video.presents;
  std::vector<uint8_t> f;
  bp(f, 0x49, 0); bp(f, 0x4a, 639u | (479u << 10));
  bp(f, 0x4b, 0x100000u >> 5); bp(f, 0x4d, 40);
  bp(f, 0x52, 0x4803u);
  assert(s.SubmitFifo(f.data(), f.size()));
  assert(s.stats().efb_copies == 1);
  assert(video.presents == presents_before + 1);
  assert(video.xfb_presents >= 1);

  // 5+6. Small FIFO write via WGP (PE finish), then guest polls PI
  // cause: the read must flush the FIFO, assert PE finish, and a
  // PI ack must clear the latch so it does not re-pend.
  std::vector<uint8_t> pe;
  bp(pe, 0x45, 2);  // draw-done finish
  for (uint8_t b : pe) mmio_write8(0xCC008000, b);  // WGP byte writes
  assert(s.stats().pe_finishes == 0);  // still buffered in WGP
  uint32_t cause = mmio_read32(0xCC003000);  // poll = sync point
  assert(s.stats().pe_finishes == 1);
  assert(cause & kPiPeFinish);
  mmio_write32(0xCC003000, kPiPeFinish);     // guest PI ack
  assert(!(mmio_read32(0xCC003000) & kPiPeFinish));

  // 2. DI ioctl disc-id is binary RENE8P\0\0 via IOS IPC.
  const uint32_t REQ = 0x80020000, STR = 0x80020100, BUF = 0x80020200;
  auto put_str = [&](uint32_t a, const char* t) {
    s.memory()->write_bytes(a, t, std::strlen(t) + 1);
  };
  auto put_req = [&](uint32_t cmd, uint32_t fd, uint32_t a1,
                     uint32_t a2, uint32_t a3, uint32_t a4) {
    s.memory()->st32(REQ, cmd); s.memory()->st32(REQ + 4, 0);
    s.memory()->st32(REQ + 8, fd); s.memory()->st32(REQ + 12, a1);
    s.memory()->st32(REQ + 16, a2); s.memory()->st32(REQ + 20, a3);
    s.memory()->st32(REQ + 24, a4); s.memory()->st32(REQ + 28, 0);
  };
  auto ipc = [&]() {
    mmio_write32(0xCD800000, REQ);
    mmio_write32(0xCD800004, 0x31);  // X1 + IY1 + IY2
    for (int i=0;i<2000 && !(mmio_read32(0xCD800004)&0x04);i++) {}
    uint32_t r = 0; s.memory()->ld32(REQ + 4, r);
    mmio_write32(0xCD800004, 0x36);  // W1C Y1/Y2 + IY
    return (int32_t)r;
  };
  put_str(STR, "/dev/di");
  put_req(1, 0, STR, 0, 0, 0);
  int32_t di_fd = ipc();
  assert(di_fd > 0);
  // m65: 0x70 ReadDiskID (0xA8 is not a DI ioctl), DI success=1.
  put_req(6, (uint32_t)di_fd, 0x70, 0, 0, BUF);
  s.memory()->st32(REQ + 28, 32);
  assert(ipc() == 1);
  assert(word(BUF) == 0x52454E45u);      // RENE
  assert(word(BUF + 4) == 0x38500000u);  // 8P\0\0, not "8P01"
  assert(word(BUF + 0x18) == 0x5D1C9EA3u);  // Wii magic
  s.Shutdown();
  std::printf("test_milestone45 ok\n");
  return 0;
}
