// Milestone 34: first-level gate wiring -- Hollywood MMIO (WGP FIFO,
// DI DVDLowRead DMA, DSP AI PCM), disc/FST boot info, pad provider,
// save service, A/+ edge + FPS diagnostics. Synthetic only.
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>
#include "kernel/runtime_session.h"
using namespace bkr;
extern "C" void mmio_write32(uint32_t, uint32_t);
extern "C" uint32_t mmio_read32(uint32_t);
static uint64_t g_now = 1000000000ull;
static uint64_t Now() { g_now += 16666666ull; return g_now; }
static void Idle(CpuContext& c) { (void)c; }
static void Put32(std::vector<uint8_t>& d, size_t o, uint32_t v) {
  d[o] = v >> 24; d[o + 1] = v >> 16; d[o + 2] = v >> 8; d[o + 3] = v;
}
int main() {
  namespace fs = std::filesystem;
  fs::path root = fs::temp_directory_path() / "bkr-m34-files";
  fs::remove_all(root);
  fs::create_directories(root / "stage");
  { std::ofstream f(root / "stage" / "level.bin", std::ios::binary);
    f << "LEVELDATA1234567"; }
  std::vector<uint8_t> dol(0x100 + 16, 0);
  Put32(dol, 0x00, 0x100); Put32(dol, 0x48, 0x80003000);
  Put32(dol, 0x90, 16); Put32(dol, 0xD8, 0x80006000);
  Put32(dol, 0xDC, 0x100); Put32(dol, 0xE0, 0x80003000);
  CountingVideoBackend video; CountingAudioOut audio;
  ScriptedInput input;
  PadState press; press.buttons = kBtnA | kBtnPlus;
  input.script = {press, press, PadState{}};
  PlatformServices plat; plat.video = &video; plat.audio = &audio;
  plat.input = &input; plat.now_nanos = &Now;
  plat.documents_path = (fs::temp_directory_path() / "bkr-m34-docs").string();
  plat.bundle_path = "/bundle";
  InjectionManifest data; data.game_id = "RENE8P";
  data.files = {"GameData/main.dol"}; data.total_bytes = dol.size();
  GeneratedManifest gen; gen.game_id = "RENE8P"; gen.entry_pc = 0x80003000;
  gen.function_count = 1; gen.placeholder = false;
  gen.dol_sha256 = std::string(64, 'a');
  gen.generated_sha256 = std::string(64, 'b');
  DispatchTable table; table.Register(0x80003000, &Idle);
  GeneratedModule mod{"RENE8P", 0x80003000, 1, false, nullptr};
  RuntimeSession s(plat, SessionConfig{});
  assert(s.Start(data, gen, mod, table, nullptr, dol.data(), dol.size(),
                 root.string()) == BootStage::kReadyToBoot);
  assert(s.disc_open() && s.stats().disc_files == 1);
  assert(s.stats().fst_bytes > 0);
  uint32_t v = 0;
  assert(s.memory()->ld32(0x80000038, v) && v > 0x81600000u &&
         v < 0x817F0000u);  // FST high in MEM1 (m43)
  assert(s.memory()->ld32(0x80000000, v) && v == 0x52454E45u);  // "RENE"
  // DI DVDLowRead via MMIO regs: FST blob offset -> guest DMA.
  mmio_write32(0xCC006008, 0x71000000u);            // cmd 0x71
  mmio_write32(0xCC00600C, WN_DISC_FST_BLOB_OFFSET >> 2);
  mmio_write32(0xCC006014, 0x80010000u);            // DIMAR
  mmio_write32(0xCC006018, 64);                     // DILENGTH
  mmio_write32(0xCC00601C, 1);                      // DICR start
  assert(s.stats().di_reads == 1 && s.stats().di_bytes == 64);
  assert(s.hollywood_stats().di_transfers == 1);
  assert(s.hollywood_stats().di_bytes == 64);
  // FS read of the level file into guest RAM.
  assert(s.FsReadFile("stage/level.bin", 0x80020000, 16) == 16);
  char buf[17] = {};
  assert(s.memory()->read_bytes(0x80020000, buf, 16));
  assert(std::string(buf, 16) == "LEVELDATA1234567");
  // WGP GX FIFO word + generic MMIO reg round-trip (no fault stall).
  mmio_write32(0xCC008000, 0x00000000u);  // GX NOP word
  mmio_write32(0xCC002000, 0x12345678u);  // VI reg store
  assert(mmio_read32(0xCC002000) == 0x12345678u);
  assert(mmio_read32(0xCC000000) == 0x0Cu);   // CP status drained
  // DSP AI PCM: 32B block of BE s16 in guest RAM -> 48k audio out.
  std::vector<uint8_t> pcm(32, 0);
  for (int i = 0; i < 16; i++) pcm[i * 2] = 0x1F;  // ~8000
  assert(s.memory()->write_bytes(0x80030000, pcm.data(), 32));
  mmio_write32(0xCC005030, 0x80030000u);
  mmio_write32(0xCC005034, 0x8001u);  // enable, 1x32B block
  assert(s.stats().ai_pcm_frames > 0);
  assert(audio.total_frames > 0);
  // Frames: A/+ edge counted once, pad provider live, FPS measured.
  assert(s.RunFrame()); assert(s.RunFrame()); assert(s.RunFrame());
  assert(s.stats().a_presses == 1 && s.stats().plus_presses == 1);
  assert(s.stats().fps_ema > 30 && s.stats().fps_ema < 120);
  assert(s.stats().mmio_writes >= 8 && s.stats().wgp_bytes == 4);
  // m65: MMIO polls tick the guest clock, so retrace may pass 3
  // in real time; it must never go backwards / freeze below frames.
  assert(RetraceCount() >= 3);
  // Save service: write/read/probe, missing = error counted.
  const uint8_t save[4] = {1, 2, 3, 4};
  assert(s.SaveWrite("save.bin", save, 4));
  std::vector<uint8_t> back;
  assert(s.SaveRead("save.bin", back) && back.size() == 4);
  uint8_t names[64]; uint32_t written = 0;
  assert(s.SaveProbe(4, names, sizeof(names), &written) >= 1);
  assert(written >= 1);
  assert(!s.SaveRead("missing.bin", back));
  assert(s.stats().save_writes == 1 && s.stats().save_errors == 1);
  s.Shutdown();
  assert(GuestBase() == nullptr);
  std::printf("test_milestone34 ok\n");
  return 0;
}
