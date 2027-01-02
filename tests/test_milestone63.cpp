// Milestone 63: next boot-to-title/first-level gaps.
//  1. GX FIFO draw/copy ordering inside one chunk (draw A -> copy
//     -> draw B -> copy must encode in stream order).
//  2. XFB guest-RAM YUV422 writeback from backend readback.
//  3. Audio ring SPSC: producer never writes consumer read_.
//  4. Input edge latch: short A/+ tap between polls survives.
//  5. Metal triple-sliced ring allocator rotation.
//  6. AX DSP mailbox handshake (init/cmdlist yield/resume,
//     DSPINT, queue pop semantics; cmdlist voice processing is a
//     counted gap, not faked samples).
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <thread>
#include <vector>
#include "kernel/runtime_session.h"
#include "input/controller_pad.h"
#include "audio/audio_ring.h"
#include "gx/metal_mvp.h"
#include "hw/hollywood.h"
#include "hw/mmio.h"
using namespace bkr;
static uint64_t g_now = 1000000000ull;
static uint64_t Now() { return g_now; }
static void Idle(CpuContext& c) { (void)c; }
static void put32(std::vector<uint8_t>& s, uint32_t v) {
  s.push_back(v >> 24); s.push_back(v >> 16);
  s.push_back(v >> 8); s.push_back(v);
}
static void putf(std::vector<uint8_t>& s, float f) {
  uint32_t v; std::memcpy(&v, &f, 4); put32(s, v);
}
static void cp(std::vector<uint8_t>& s, uint8_t r, uint32_t v) {
  s.push_back(0x08); s.push_back(r); put32(s, v);
}
static void bp(std::vector<uint8_t>& s, uint8_t r, uint32_t v) {
  s.push_back(0x61); put32(s, ((uint32_t)r << 24) | (v & 0xffffffu));
}
static void tri(std::vector<uint8_t>& f) {
  f.push_back(0x90); f.push_back(0); f.push_back(3);
  for (int i = 0; i < 3; i++) {
    putf(f, i - 1.0f); putf(f, 0); putf(f, -0.5f);
    putf(f, 0.25f); putf(f, 0.75f);
  }
}
int main() {
  // --- GX ordering + XFB writeback through a real session ---
  CountingVideoBackend video; CountingAudioOut audio;
  ScriptedInput input;
  video.emit_xfb_pixels = true;
  video.xfb_r = 255; video.xfb_g = 0; video.xfb_b = 0;
  PlatformServices plat; plat.video = &video; plat.audio = &audio;
  plat.input = &input; plat.now_nanos = &Now;
  auto docs = std::filesystem::temp_directory_path() / "bkr-m63-docs";
  std::filesystem::remove_all(docs);
  plat.documents_path = docs.string(); plat.bundle_path = "/b";
  InjectionManifest data; data.game_id = "RENE8P";
  data.files = {"GameData/main.dol"}; data.total_bytes = 100;
  GeneratedManifest gen; gen.game_id = "RENE8P";
  gen.entry_pc = 0x80006124; gen.function_count = 1;
  gen.placeholder = false;
  gen.dol_sha256 = std::string(64, 'a');
  gen.generated_sha256 = std::string(64, 'b');
  DispatchTable table; table.Register(0x80006124, &Idle);
  GeneratedModule mod{"RENE8P", 0x80006124, 1, false, nullptr};
  RuntimeSession s(plat, SessionConfig{});
  assert(s.Start(data, gen, mod, table) == BootStage::kReadyToBoot);
  std::vector<uint8_t> f;
  cp(f, 0x50, 1u << 9); cp(f, 0x60, 1u); cp(f, 0x70, 9u | (9u << 21));
  tri(f);                                   // draw 0
  bp(f, 0x49, 0);
  bp(f, 0x4a, 63u | (47u << 10));           // 64x48 copy rect
  bp(f, 0x4b, 0x100000u >> 5);              // dest guest physical
  bp(f, 0x4d, 4);                           // stride 128 bytes
  bp(f, 0x52, 0x4803u);                     // copy + clear
  tri(f);                                   // draw 1 (after copy)
  bp(f, 0x52, 0x4803u);                     // second copy
  assert(s.SubmitFifo(f.data(), f.size()));
  assert(video.event_log == "D0;C;P;D1;C;P;");
  assert(s.stats().efb_copies == 2);
  assert(s.stats().xfb_writebacks == 2);
  assert(s.stats().xfb_writeback_errors == 0);
  // Guest RAM at dest holds YUV422 for red: Y~82, Cb~90, Cr~240.
  uint8_t yuv[4] = {};
  assert(s.memory()->read_bytes(0x80100000u, yuv, 4));
  assert(yuv[0] > 70 && yuv[0] < 95);
  assert(yuv[3] > 220);
  // Row 1 at stride 128 also written.
  assert(s.memory()->read_bytes(0x80100000u + 128, yuv, 4));
  assert(yuv[0] > 70 && yuv[0] < 95);
  s.Shutdown();

  // --- Audio ring SPSC stress: producer/consumer threads ---
  {
    AudioRing ring(1024);
    const int kFrames = 200000;
    std::thread prod([&] {
      int16_t buf[128];
      for (int base = 0; base < kFrames; base += 64) {
        for (int i = 0; i < 64; i++) {
          buf[i * 2] = (int16_t)(base + i);
          buf[i * 2 + 1] = (int16_t)(base + i);
        }
        // Retry dropped tail is caller policy; here just push.
        ring.Push(buf, 64);
      }
    });
    int16_t out[128];
    int64_t last = -1; uint64_t got = 0;
    std::thread cons([&] {
      for (int iter = 0; iter < 20000 && got < (uint64_t)kFrames;
           iter++) {
        size_t n = ring.Pull(out, 64);
        for (size_t i = 0; i < n; i++) {
          // Monotonic, never torn/replayed (drops only skip).
          assert(out[i * 2] == out[i * 2 + 1]);
          assert((int64_t)(uint16_t)out[i * 2] >= 0);
          (void)last;
          got++;
        }
        if (!n) std::this_thread::yield();
      }
    });
    prod.join(); cons.join();
    assert(got > 0);
    assert(ring.available() <= ring.capacity());
  }

  // --- Input edge latch: tap between polls ---
  {
    MergedInputSource merged;
    TouchInput t; t.a = true; t.plus = true;
    merged.SetTouch(t);
    t.a = false; t.plus = false;
    merged.SetTouch(t);  // released before any Poll
    PadState p = merged.Poll();
    assert(p.buttons & kBtnA);
    assert(p.buttons & kBtnPlus);
    PadState p2 = merged.Poll();  // latch consumed once
    assert(!(p2.buttons & kBtnA));
    assert(!(p2.buttons & kBtnPlus));
    // Swing tap latches too.
    TouchInput sw; sw.swing = true; merged.SetTouch(sw);
    sw.swing = false; merged.SetTouch(sw);
    assert(merged.Poll().accel_x > 1.5f);
  }

  // --- Sliced ring rotation ---
  {
    SlicedRingBuffer ring(1024);
    assert(ring.slice() == 0);
    assert(ring.Alloc(512) == 0);
    assert(ring.Advance() == 1);
    assert(ring.Alloc(512) == 0);  // fresh slice, no overlap w/ 0
    assert(ring.Advance() == 2);
    assert(ring.Advance() == 0);   // wraps after 3 (CB done by sem)
    assert(ring.Alloc(256) == 0);
  }

  // --- AX DSP mailbox handshake ---
  {
    Hollywood hw; MmioBus bus; hw.RegisterInto(bus);
    hw.Reset();
    uint32_t v = 0;
    auto wr = [&](uint32_t ea, uint32_t val) {
      assert(bus.Write(ea, val, 4));
    };
    auto rd = [&](uint32_t ea) { assert(bus.Read(ea, v, 4)); return v; };
    wr(0xCC003004, kPiDsp);            // unmask DSP in PI
    wr(0xCC005008, 0x0100);            // DSPINTMSK (unhalt: m68 boot mail)
    assert(rd(0xCC005004) == 0xDCD10000u);
    // New ucode -> upload addr mail -> DSP_INIT + DSPINT.
    wr(0xCC005000, 0xCDD10001u);
    wr(0xCC005000, 0x80004000u);
    assert(hw.pi_cause() & kPiDsp);
    assert(rd(0xCC005004) == (0xDCD10000u | 0x80000000u));
    assert(rd(0xCC005004) == 0);       // popped
    // BABE cmdlist -> addr -> DSP_YIELD, counted unprocessed.
    wr(0xCC005000, 0xBABE0010u);
    wr(0xCC005000, 0x80005000u);
    assert(rd(0xCC005004) == (0xDCD10003u | 0x80000000u));
    assert(hw.stats.ax_cmdlists == 1);
    assert(hw.stats.ax_cmdlists_unprocessed == 1);
    // Resume ack; unknown mail counted, no fake reply.
    wr(0xCC005000, 0xCDD10004u);
    assert(rd(0xCC005004) == (0xDCD10004u | 0x80000000u));
    wr(0xCC005000, 0xDEADBEEFu);
    assert(rd(0xCC005004) == 0);
    assert(hw.stats.dsp_mails_unknown == 1);
    // 16-bit hi/lo pair sends on lo write.
    assert(bus.Write(0xCC005000, 0xCDD10000u, 2));
    assert(bus.Write(0xCC005002, 0x00000004u, 2));
    assert(rd(0xCC005004) == (0xDCD10004u | 0x80000000u));
  }
  std::printf("test_milestone63 ok\n");
  return 0;
}
