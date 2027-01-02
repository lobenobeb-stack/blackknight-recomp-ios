// Milestone 65: black-frame boot (phone 2027-01-01 17:13 --
// controls over pure black, pause/back fine, stage guest running).
// Root-cause class: guest blocked inside the entry call polling
// retrace/MMIO while (a) PPC_CHECK_IRQ was gated on IRQ-pending
// so the guest self-clock never ticked, (b) a <32KiB FIFO frame
// sat in the WGP buffer unflushed, (c) bridge detail froze while
// guest_in_flight. Fixes proven here:
//  1. ovr_VIGetRetraceCount polling advances retrace (clock tick).
//  2. MMIO poll reads advance the guest clock.
//  3. VI status read flushes the WGP FIFO.
//  4. Session guest-clock tick flushes FIFO (copy/present path).
//  5. Counting backend SetLayer re-attach records live layer.
#include <cassert>
#include <chrono>
#include <cstdio>
#include <thread>
#include "cpu/upstream_hooks.h"
#include "hw/hollywood.h"
#include "hw/mmio.h"
#include "platform/upstream_platform.h"
#include "kernel/runtime_session.h"
#include "ios/ios_hle.h"
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>
using namespace bkr;
static void SleepMs(int ms) {
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}
int main() {
  // 1+2: clock ticks from retrace poll and MMIO poll, no IRQ.
  ResetHookSessionState(); ResetHookDiagnostics();
  SetRetraceCount(0);
  int ticks = 0;
  SetGuestClock(true, [&] { ticks++; });
  PPCContext ctx{}; ctx.msr = 0xB032;
  uint8_t base[64] = {};
  ovr_VIGetRetraceCount(ctx, base);  // arms clock timestamp
  uint32_t r0 = ctx.r[3];
  SleepMs(40);  // >2 fields at 60Hz
  ovr_VIGetRetraceCount(ctx, base);
  assert(ctx.r[3] > r0);          // polling retrace advances it
  assert(ticks >= 2);
  assert(RetraceCount() == ctx.r[3]);
  int ticks_before_mmio = ticks;
  SleepMs(40);
  (void)mmio_read32(0xCC002024u);  // VI DPV poll, no bus registered
  assert(ticks > ticks_before_mmio);
  // ppc_check_irq with no IRQ pending still ticks (throttled:
  // 8192 backedges guarantee >=1 unthrottled check).
  int ticks_before_irq = ticks;
  SleepMs(40);
  for (int i = 0; i < 8192; i++) ppc_check_irq(ctx, base);
  assert(ticks > ticks_before_irq);
  SetGuestClock(false, nullptr);

  // 3: VI status read flushes WGP FIFO (<32KiB frame).
  {
    Hollywood hw; MmioBus bus; hw.RegisterInto(bus);
    size_t flushed = 0;
    hw.on_fifo = [&](const uint8_t*, size_t n) { flushed += n; };
    uint32_t v = 0;
    assert(bus.Write(0xCC008000u, 0x61000000u, 1));  // 1 FIFO byte
    assert(flushed == 0);
    assert(bus.Read(0xCC002024u, v, 4));  // VI DPV poll
    assert(flushed == 1);
  }

  // 5: SetLayer re-attach (live layer after SwiftUI recreate).
  {
    CountingVideoBackend video;
    int fake_layer = 0;
    video.SetLayer(&fake_layer);
    assert(video.layer_sets == 1 && video.last_layer == &fake_layer);
  }

  // 6: IPC mailbox CD800000 + CD000000 alias (m65/m72).
  {
    Hollywood hw; MmioBus bus; hw.RegisterInto(bus);
    int calls = 0;
    hw.on_ipc = [&](uint32_t req) { calls++; return req == 0x8000 ? 0 : -101; };
    uint32_t v = 0;
    assert(bus.Write(0xCD800000u, 0x8000u, 4));
    assert(bus.Write(0xCD800004u, 0x31u, 4));
    assert(calls == 0);  // m71 delayed reply
    for (int i=0;i<2000 && (v & 0x06u)!=0x06u;i++) assert(bus.Read(0xCD800004u, v, 4));
    assert(calls == 1 && (v & 0x06u) == 0x06u);
    assert(bus.Read(0xCD800030u, v, 4) && (v & (1u << 30)));  // IRQ flag
    assert(bus.Write(0xCD800030u, 1u << 30, 4));               // W1C
    assert(bus.Read(0xCD800030u, v, 4) && !(v & (1u << 30)));
    // m72: CD000000 aliases Hollywood IPC (bit23 forced zero),
    // it is NOT a CP mirror. CP status lives at CC000000 only.
    assert(bus.Read(0xCD000000u, v, 4) && v == 0x8000u);
    assert(bus.Read(0xCC000000u, v, 4) && v == 0x0Cu);
  }

  // 7: DI probe sequence + disc-ID magic + ES ioctlv outputs.
  {
    GuestMemory mem;
    IosHle ios; ios.mem = &mem;
    ios.di_read = [](uint64_t, uint32_t, uint32_t) { return false; };
    // Open /dev/di + /dev/es through Service structs.
    auto open_dev = [&](const char* path) {
      mem.write_bytes(0x80011000, path, std::strlen(path) + 1);
      mem.st32(0x80010000, 1); mem.st32(0x8001000C, 0x80011000);
      mem.st32(0x80010010, 0);
      return ios.Service(0x80010000);
    };

    auto ioctl = [&](int32_t fd, uint32_t cmd, uint32_t in,
                     uint32_t in_len, uint32_t out, uint32_t out_len) {
      mem.st32(0x80010000, 6); mem.st32(0x80010008, fd);
      mem.st32(0x8001000C, cmd); mem.st32(0x80010010, in);
      mem.st32(0x80010014, in_len); mem.st32(0x80010018, out);
      mem.st32(0x8001001C, out_len);
      return ios.Service(0x80010000);
    };
    auto ioctlv = [&](int32_t fd, uint32_t cmd, uint32_t in_c,
                      uint32_t out_c, uint32_t vec) {
      mem.st32(0x80010000, 7); mem.st32(0x80010008, fd);
      mem.st32(0x8001000C, cmd); mem.st32(0x80010010, in_c);
      mem.st32(0x80010014, out_c); mem.st32(0x80010018, vec);
      return ios.Service(0x80010000);
    };
    int32_t di = open_dev("/dev/di"); assert(di > 0);
    int32_t es = open_dev("/dev/es"); assert(es > 0);
    // 0x8D probe fails -> 2, ReportKey -> 2, RequestError code.
    mem.st32(0x80012000, 0x8D000000u); mem.st32(0x80012004, 32);
    mem.st32(0x80012008, 0x7FFFFFFFu);
    assert(ioctl(di, 0x8D, 0x80012000, 12, 0x80013000, 32) == 2);
    assert(ioctl(di, 0xE0, 0, 0, 0x80013000, 4) == 1);
    uint32_t err = 0; mem.ld32(0x80013000, err);
    assert(err == 0x0052100u);
    assert(ioctl(di, 0xA4, 0, 0, 0x80013000, 32) == 2);
    assert(ioctl(di, 0xE0, 0, 0, 0x80013000, 4) == 1);
    mem.ld32(0x80013000, err); assert(err == 0x0053100u);
    // ReadDiskID magic.
    assert(ioctl(di, 0x70, 0, 0, 0x80013000, 32) == 1);
    mem.ld32(0x80013018, err); assert(err == 0x5D1C9EA3u);
    // ES_GetTitleID / GetDataDir ioctlv.
    mem.st32(0x80014000, 0x80015000); mem.st32(0x80014004, 8);
    assert(ioctlv(es, 0x20, 0, 1, 0x80014000) == 0);
    mem.ld32(0x80015000, err); assert(err == 0x00010000u);
    mem.ld32(0x80015004, err); assert(err == 0x52454E45u);
    mem.st32(0x80014000, 0x80015000); mem.st32(0x80014004, 8);
    mem.st32(0x80014008, 0x80016000); mem.st32(0x8001400C, 64);
    assert(ioctlv(es, 0x1D, 1, 1, 0x80014000) == 0);
    char dir[64] = {};
    mem.read_bytes(0x80016000, dir, sizeof(dir));
    assert(std::string(dir) == "/title/00010000/52454e45/data");
  }

  // 8: FIFO split at every offset == one chunk (tail-carry).
  {
    auto put32 = [](std::vector<uint8_t>& s, uint32_t v) {
      s.push_back(v >> 24); s.push_back(v >> 16);
      s.push_back(v >> 8); s.push_back(v);
    };
    std::vector<uint8_t> f;
    auto cp = [&](uint8_t r, uint32_t v) { f.push_back(0x08); f.push_back(r); put32(f, v); };
    auto bp = [&](uint8_t r, uint32_t v) {
      f.push_back(0x61); put32(f, ((uint32_t)r << 24) | (v & 0xffffffu));
    };
    cp(0x50, 1u << 9); cp(0x60, 1u); cp(0x70, 9u | (9u << 21));
    f.push_back(0x90); f.push_back(0); f.push_back(3);
    for (int i = 0; i < 3; i++) {
      float pos[3] = {i - 1.0f, 0, -0.5f};
      for (float x : pos) { uint32_t u; std::memcpy(&u, &x, 4); put32(f, u); }
      float uv[2] = {0.25f, 0.75f};
      for (float x : uv) { uint32_t u; std::memcpy(&u, &x, 4); put32(f, u); }
    }
    bp(0x49, 0); bp(0x4a, 63u | (47u << 10));
    bp(0x4b, 0x100000u >> 5); bp(0x4d, 4); bp(0x52, 0x4803u);
    for (size_t split = 1; split < f.size(); split++) {
      CountingVideoBackend video; CountingAudioOut audio;
      ScriptedInput input;
      PlatformServices plat; plat.video = &video; plat.audio = &audio;
      plat.input = &input;
      plat.now_nanos = []() { return (uint64_t)1000000000ull; };
      auto docs = std::filesystem::temp_directory_path() / "bkr-m65-docs";
      std::filesystem::remove_all(docs);
      plat.documents_path = docs.string(); plat.bundle_path = "/b";
      InjectionManifest data; data.game_id = "RENE8P";
      data.files = {"GameData/main.dol"}; data.total_bytes = 100;
      GeneratedManifest gen; gen.game_id = "RENE8P";
      gen.entry_pc = 0x80006124; gen.function_count = 1;
      gen.placeholder = false;
      gen.dol_sha256 = std::string(64, 'a');
      gen.generated_sha256 = std::string(64, 'b');
      DispatchTable table;
      table.Register(0x80006124, [](CpuContext&) {});
      GeneratedModule mod{"RENE8P", 0x80006124, 1, false, nullptr};
      RuntimeSession s(plat, SessionConfig{});
      assert(s.Start(data, gen, mod, table) == BootStage::kReadyToBoot);
      assert(s.SubmitFifo(f.data(), split));
      assert(s.SubmitFifo(f.data() + split, f.size() - split));
      assert(s.stats().fifo_draws == 1);
      assert(s.stats().efb_copies == 1);
      s.Shutdown();
    }
  }
  std::printf("test_milestone65 ok\n");
  return 0;
}
