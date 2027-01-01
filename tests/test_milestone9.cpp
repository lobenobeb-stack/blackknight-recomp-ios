// Milestone 9: ios_ipc FS/DI slices + EFB/XFB Metal plan + launcher
// settings seam. Synthetic tree only; no game data, no ISO importer.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include "ios/ios_fs_di.h"
#include "gx/efb_xfb_metal.h"
#include "platform/launcher_settings.h"
int main() {
  char tmpl[] = "/tmp/bkr_m9_XXXXXX"; char* root = mkdtemp(tmpl);
  assert(root);
  std::string f = std::string(root) + "/test.bin";
  FILE* fp = fopen(f.c_str(), "wb"); assert(fp);
  const char data[] = "BKR9DATA"; assert(fwrite(data, 1, 8, fp) == 8);
  fclose(fp);
  wn_disc_fs fs; assert(wn_disc_fs_init(&fs, root) == WN_DISC_OK);
  // FS slice: open/read/seek/size/close + honest errors.
  bkr::FsFile file;
  assert(file.Open(&fs, "/test.bin") == bkr::kFsOk);
  uint64_t sz = 0; assert(file.Size(&sz) == bkr::kFsOk && sz == 8);
  char buf[9] = {}; assert(file.Read((uint8_t*)buf, 8) == 8);
  assert(memcmp(buf, data, 8) == 0);
  assert(file.Read((uint8_t*)buf, 8) == 0);  // EOF, not fabricated
  assert(file.Seek(4) == bkr::kFsOk);
  assert(file.Read((uint8_t*)buf, 4) == 4 && memcmp(buf, "DATA", 4) == 0);
  assert(file.Close() == bkr::kFsOk);
  assert(file.Read((uint8_t*)buf, 1) == bkr::kFsInvalid);
  bkr::FsFile missing;
  assert(missing.Open(&fs, "/nope.bin") == bkr::kFsNotFound);
  assert(missing.Open(&fs, "../escape") == bkr::kFsInvalid);
  // DI slice: DVDLowRead over synthesized FST extents.
  assert(wn_disc_fs_build_fst(&fs) == WN_DISC_OK);
  char vbuf[8] = {};
  assert(bkr::DiLowRead(&fs, WN_DISC_FST_FIRST_OFFSET,
                        (uint8_t*)vbuf, 8) == bkr::kFsOk);
  assert(memcmp(vbuf, data, 8) == 0);
  assert(bkr::DiLowRead(&fs, 0x7fffffff, (uint8_t*)vbuf, 8) ==
         bkr::kFsNotFound);
  assert(bkr::FsErrorFromDiscFull(WN_DISC_NO_HANDLES) == bkr::kFsNoSpace);
  // Save-dir probe: missing dir is NOT_FOUND; count probe succeeds.
  uint32_t written = 99; uint8_t names[64];
  assert(bkr::FsProbeSaveDir(false, {}, 0, nullptr, 0, &written) ==
         bkr::kFsNotFound && written == 0);
  assert(bkr::FsProbeSaveDir(true, {"slot1", "slot2"}, 0, nullptr, 0,
                             &written) == 2 && written == 0);
  assert(bkr::FsProbeSaveDir(true, {"slot1", "slot2"}, 2, names,
                             sizeof names, &written) == 2 &&
         written == 2 && memcmp(names, "slot1\0slot2\0", 12) == 0);
  wn_disc_fs_free(&fs);
  remove(f.c_str()); rmdir(root);
  // EFB/XFB Metal plan + BGRA pack + letterbox.
  auto p = bkr::PlanEfbXfb(640, 480, 2);
  assert(p.valid && p.efb_w == 1280 && p.efb_h == 960);
  assert(p.xfb_w == 640 && p.efb_bytes_per_row == 5120);
  assert(p.xfb_bytes_per_row == 2560);
  assert(!bkr::PlanEfbXfb(641, 480, 1).valid);
  assert(bkr::PlanEfbXfb(640, 480, 3).efb_w == 1920); assert(!bkr::PlanEfbXfb(640, 480, 4).valid);
  assert(!bkr::PlanEfbXfb(0, 480, 1).valid);
  uint8_t rgb[6] = {255, 0, 0, 0, 0, 255};  // red, blue
  uint8_t alpha[2] = {128, 255};
  uint8_t bgra[256] = {};
  assert(bkr::PackXfbBgra(rgb, alpha, 2, 1, bgra, 256, sizeof bgra));
  assert(bgra[0] == 0 && bgra[2] == 255 && bgra[3] == 128);
  assert(bgra[4] == 255 && bgra[6] == 0 && bgra[7] == 255);
  assert(!bkr::PackXfbBgra(rgb, alpha, 2, 1, bgra, 4, sizeof bgra));
  assert(!bkr::PackXfbBgra(nullptr, alpha, 2, 1, bgra, 256, sizeof bgra));
  auto r16 = bkr::Letterbox(1920, 1080, true);
  assert(std::fabs(r16.w - 1920) < 0.01 && std::fabs(r16.y) < 0.01);
  auto r43 = bkr::Letterbox(1920, 1080, false);
  assert(std::fabs(r43.h - 1080) < 0.01 && r43.x > 0);
  assert(bkr::Letterbox(0, 1080, true).w == 0);
  // Launcher settings seam.
  auto s = bkr::SanitizeLauncherSettings(3, true, "native60", 2.0, true);
  assert(s.internal_scale == 3 && s.native60_requested);
  assert(s.touch_opacity == 1.0 && s.left_handed);
  assert(bkr::TargetFps(s, true) == 60);
  assert(bkr::TargetFps(s, false) == 30);  // not sustained -> original
  auto s2 = bkr::SanitizeLauncherSettings(2, false, "junk", NAN, false);
  assert(s2.internal_scale == 2 && !s2.native60_requested);
  assert(s2.touch_opacity == 0.85 && bkr::TargetFps(s2, true) == 30);
  puts("milestone9 ok"); return 0;
}
