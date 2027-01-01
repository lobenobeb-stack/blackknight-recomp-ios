// Milestone 43: clean SF Pro Rounded type (static_check) + boot
// handoff words adapted from WiiBrew/Dolphin/BlackKnightRecomp
// patterns (GPL, docs/BOOT_SOURCES.md). Synthetic only: disc id
// bytes, Wii magic, apploader version, MEM/IOS words, FST high in
// MEM1 with the arena below it (not above it).
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>
#include "kernel/runtime_session.h"
using namespace bkr;
static uint64_t g_now = 1000000000ull;
static uint64_t Now() { g_now += 16666666ull; return g_now; }
static void Idle(CpuContext& c) { (void)c; }
static void Put32(std::vector<uint8_t>& d, size_t o, uint32_t v) {
  d[o] = v >> 24; d[o + 1] = v >> 16; d[o + 2] = v >> 8; d[o + 3] = v;
}
int main() {
  namespace fs = std::filesystem;
  fs::path root = fs::temp_directory_path() / "bkr-m43-files";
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
  PlatformServices plat; plat.video = &video; plat.audio = &audio;
  plat.input = &input; plat.now_nanos = &Now;
  plat.documents_path = (fs::temp_directory_path() / "bkr-m43-docs").string();
  fs::remove_all(plat.documents_path);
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
  uint32_t v = 0;
  auto word = [&](uint32_t a) {
    assert(s.memory()->ld32(a, v)); return v;
  };
  // Disc header: RENE8P + disc number 0 + revision 0 (binary).
  assert(word(0x80000000) == 0x52454E45u);  // RENE
  assert(word(0x80000004) == 0x38500000u);  // 8P\0\0, not "8P01"
  assert(word(0x80000018) == 0x5D1C9EA3u);  // Wii magic
  assert(word(0x8000001C) == 0u);           // no GC magic
  assert(word(0x80000020) == 0x0D15EA5Eu);  // boot code
  assert(word(0x80000024) == 1u);           // apploader version
  assert(word(0x80000028) == 0x1800000u);   // MEM1 24MiB
  assert(word(0x800000CC) == 0u);           // NTSC
  assert(word(0x800000F8) == 243000000u);
  assert(word(0x800000FC) == 729000000u);
  // IOS/global words.
  assert(word(0x80003100) == 0x1800000u);
  assert(word(0x80003118) == 0x4000000u);   // MEM2 64MiB
  assert(word(0x80003130) == 0x933E0000u);
  assert(word(0x80003134) == 0x93400000u);
  assert(word(0x80003138) == 0x11u);
  assert(word(0x80003140) == 0x0035161Fu);  // IOS53 v5663
  assert(word(0x80003160) == 0u);           // init semaphore clear
  assert(word(0x80003180) == 0x52454E45u);  // game id match
  assert(word(0x80003184) == 0x80000000u);
  assert(word(0x80003188) == 0x00351011u);  // expected IOS53 v4113
  // FST high in MEM1; arena is below it and past the DOL, with a
  // real heap span (m34/m37 arena started above the FST).
  uint32_t fst = word(0x80000038), fst_size = word(0x80000040);
  uint32_t lo = word(0x80000030), hi = word(0x80000034);
  assert(fst > 0x81600000u && fst + fst_size <= 0x817F0000u);
  assert(fst_size > 0 && word(0x8000003C) == fst_size);
  assert(hi == fst && lo >= 0x80006000u && lo < hi);
  assert(hi - lo > 0x100000u);  // >1MiB arena, not a sliver
  std::printf("test_milestone43 ok\n");
}
