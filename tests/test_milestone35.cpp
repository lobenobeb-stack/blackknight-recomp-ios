// Milestone 35: real EFB/XFB present, no demo geometry. Present
// decision (XFB > FIFO draws > blank medieval), BP 0x52 copy via
// session FIFO -> backend, guest texture decode+upload, FIFO guest
// callbacks, swing edge, wall-interval FPS, save orphan cleanup.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>
#include "kernel/runtime_session.h"
#include "input/controller_pad.h"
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
int main() {
  // Present decision + copy plan clamp/reject + clear color decode.
  assert(DecidePresent(false, 0) == PresentKind::kBlankMedieval);
  assert(DecidePresent(false, 2) == PresentKind::kFifoFallback);
  assert(DecidePresent(true, 0) == PresentKind::kXfb);
  auto full = PlanEfbCopy(1, 0, 0, 640, 480, 0x100000, 1280, true,
                          0xFF10, 0x2030);
  assert(full.valid && full.clear_r == 0x10 && full.clear_a == 0xFF);
  assert(full.clear_g == 0x20 && full.clear_b == 0x30);
  auto clamped = PlanEfbCopy(2, 600, 500, 100, 100, 0, 0, false, 0, 0);
  assert(clamped.valid && clamped.width == 40 && clamped.height == 28);
  assert(!PlanEfbCopy(3, 640, 0, 10, 10, 0, 0, false, 0, 0).valid);
  assert(!PlanEfbCopy(4, 0, 0, 0, 10, 0, 0, false, 0, 0).valid);

  CountingVideoBackend video; CountingAudioOut audio;
  ScriptedInput input;
  PlatformServices plat; plat.video = &video; plat.audio = &audio;
  plat.input = &input; plat.now_nanos = &Now;
  auto docs = std::filesystem::temp_directory_path() / "bkr-m35-docs";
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
  SessionConfig cfg; cfg.widescreen = false;
  RuntimeSession s(plat, cfg);
  assert(s.Start(data, gen, mod, table) == BootStage::kReadyToBoot);
  assert(video.cfg.widescreen == false);
  // FIFO guest callbacks wired (indexed/DL/texture reads).
  assert(s.fifo_state().guest_read && s.fifo_state().guest_write);
  // Guest texture: 4x4 RGB565 at 0x80040000 (tiled source bytes).
  std::vector<uint8_t> tex(64, 0xF8);
  assert(s.memory()->write_bytes(0x80040000, tex.data(), tex.size()));
  // FIFO: BP texture map0 + draw (m26 shape) + BP EFB copy trigger.
  std::vector<uint8_t> f;
  bp(f, 0x80, 0);  // mode0 wrap clamp, nearest
  bp(f, 0x88, (3u) | (3u << 10) | (4u << 20));  // 4x4 RGB565
  bp(f, 0x94, 0x40000u >> 5);                  // image3 guest addr
  cp(f, 0x50, 1u << 9); cp(f, 0x60, 1u); cp(f, 0x70, 9u | (9u << 21));
  f.push_back(0x90); f.push_back(0); f.push_back(3);
  for (int i = 0; i < 3; i++) {
    putf(f, i - 1.0f); putf(f, 0); putf(f, -0.5f);
    putf(f, 0.25f); putf(f, 0.75f);
  }
  bp(f, 0x49, 0);
  bp(f, 0x4a, 639u | (479u << 10));
  bp(f, 0x4b, 0x100000u >> 5);
  bp(f, 0x4d, 40);
  bp(f, 0x4f, 0xFF0000u >> 8);  // clear AR: A=FF R=00 (24-bit reg)
  bp(f, 0x52, 0x4803u);         // copy to XFB + clear after
  assert(s.SubmitFifo(f.data(), f.size()));
  assert(s.stats().fifo_draws == 1);
  assert(s.stats().texture_uploads == 1);       // decoded + uploaded
  assert(video.texture_uploads == 1);
  assert(s.stats().efb_copies == 1);            // BP copy executed
  assert(video.efb_copies == 1 && video.xfb_valid);
  assert(s.stats().last_xfb_w == 640 && s.stats().last_xfb_h == 480);
  assert(!s.fifo_state().xfb_present_pending);  // acked after copy
  // VI present scans XFB; wall-interval FPS ~60 at 16.666ms steps.
  for (int i = 0; i < 4; i++) {
    g_now += 16666666ull;
    assert(s.RunFrame());
  }
  assert(video.xfb_presents >= 1);
  assert(video.blank_presents == 0);
  assert(s.stats().fps_ema > 55 && s.stats().fps_ema < 65);
  assert(s.stats().present_fps_ema > 25 &&
         s.stats().present_fps_ema < 35);  // original-30 pacing
  s.Shutdown();

  // Blank present: fresh backend, no XFB/draws = medieval clear.
  CountingVideoBackend blank;
  blank.Init(nullptr, RendererConfig{});
  blank.PresentXFB();
  assert(blank.blank_presents == 1 && blank.xfb_presents == 0);
  // Fallback: queued draws, no copy.
  DrawQueue q; DrawCmd c; c.vertex_count = 3;
  c.vertices.resize(3); q.Push(c);
  blank.SubmitDrawQueue(q);
  blank.PresentXFB();
  assert(blank.fallback_presents == 1 && blank.pending_draws == 0);

  // Swing edge: held right-shoulder pulses once, not every poll.
  MergedInputSource merged;
  ControllerInput pad; pad.connected = true; pad.right_shoulder = true;
  merged.SetController(pad);
  PadState first = merged.Poll();
  assert(first.accel_x > 1.5f);  // swing pulse
  for (int i = 0; i < 20; i++) merged.Poll();  // pulse decays
  PadState held = merged.Poll();
  assert(std::fabs(held.accel_x) < 0.01f);  // no retrigger while held
  pad.right_shoulder = false; merged.SetController(pad);
  merged.Poll();
  pad.right_shoulder = true; merged.SetController(pad);
  assert(merged.Poll().accel_x > 1.5f);  // re-press pulses again

  // Save orphan cleanup keeps real saves.
  SaveContainer saves(docs.string());
  assert(saves.EnsureDir());
  const uint8_t payload[4] = {1, 2, 3, 4};
  assert(saves.Write("save.bin", payload, 4));
  { std::ofstream o(std::filesystem::path(saves.dir()) / "save.bin.tmp");
    o << "orphan"; }
  assert(saves.CleanupOrphans() == 1);
  std::vector<uint8_t> back;
  assert(saves.Read("save.bin", back) && back.size() == 4);
  std::printf("test_milestone35 ok\n");
  return 0;
}
