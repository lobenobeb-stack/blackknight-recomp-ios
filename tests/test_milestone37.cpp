// Milestone 37: boot->first-level audit fixes, synthetic only.
// Width-aware WGP, IPC/IOS service (DI/FS saves/ES), PI/VI/PE
// device levels + IRQ delivery, PE event drain, all EFB copies in
// a chunk, texture content re-upload + DMA invalidation, KPAD
// status fill, WPAD connect/sampling callbacks, OS context fiber
// switch, boot-info clocks, GX per-draw state + TEV pipeline key.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <algorithm>
#include <fstream>
#include <vector>
#include "kernel/runtime_session.h"
#include "gx/metal_mvp.h"
using namespace bkr;
extern "C" void mmio_write8(uint32_t, uint32_t);
extern "C" void mmio_write16(uint32_t, uint32_t);
extern "C" void mmio_write32(uint32_t, uint32_t);
extern "C" uint32_t mmio_read32(uint32_t);
static uint64_t g_now = 1000000000ull;
static uint64_t Now() { g_now += 16666666ull; return g_now; }
static void Idle(CpuContext& c) { (void)c; }
static void Put32(std::vector<uint8_t>& d, size_t o, uint32_t v) {
  d[o] = v >> 24; d[o + 1] = v >> 16; d[o + 2] = v >> 8; d[o + 3] = v;
}
static void bp(std::vector<uint8_t>& s, uint8_t r, uint32_t v) {
  s.push_back(0x61);
  uint32_t w = ((uint32_t)r << 24) | (v & 0xffffffu);
  s.push_back(w >> 24); s.push_back(w >> 16);
  s.push_back(w >> 8); s.push_back(w);
}
static uint32_t g_cb_chan = 99, g_sampling_hits = 0, g_irq_hits = 0;
static void ConnectCb(PPCContext& ctx, uint8_t*) { g_cb_chan = ctx.r[3]; }
static void SamplingCb(PPCContext&, uint8_t*) { g_sampling_hits++; }
static void IrqHandler(PPCContext&, uint8_t*) { g_irq_hits++; }
static void ThreadEntry(PPCContext& ctx, uint8_t* base) {
  st32(base, 0x80009000u, 0x600D);
  ctx.r[3] = 0x8000A000u;  // host context saved by main test
  ovr_OSLoadContext(ctx, base);
}
int main() {
  namespace fs = std::filesystem;
  fs::path root = fs::temp_directory_path() / "bkr-m37-files";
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
  press.nunchuk_z = true; press.stick_x = 0.5f;
  // m45 live pad poll: KPAD reads poll the source (held state),
  // not the RunFrame snapshot, so script the held press through.
  input.script = {press, press, press, press, PadState{}};
  PlatformServices plat; plat.video = &video; plat.audio = &audio;
  plat.input = &input; plat.now_nanos = &Now;
  plat.documents_path =
      (fs::temp_directory_path() / "bkr-m37-docs").string();
  fs::remove_all(plat.documents_path);
  plat.bundle_path = "/bundle";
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
                 dol.size(), root.string()) ==
         BootStage::kReadyToBoot);
  uint32_t v = 0;
  // Boot-info clocks/sizes + entry msr (EE on for IRQ delivery).
  assert(s.memory()->ld32(0x800000F8, v) && v == 243000000u);
  assert(s.memory()->ld32(0x800000FC, v) && v == 729000000u);
  assert(s.memory()->ld32(0x80000028, v) && v == 0x1800000u);
  assert(s.ctx().msr & 0x8000u);
  assert(s.memory()->valid_range(0x80001000, 0));  // zero-len ok

  // Width-aware WGP: st8+st16+st32 = 7 FIFO bytes, not 12.
  mmio_write8(0xCC008000, 0x00);            // GX NOP byte
  mmio_write16(0xCC008000, 0x0000);         // 2 NOP bytes
  mmio_write32(0xCC008000, 0x00000000u);    // 4 NOP bytes
  assert(s.stats().wgp_bytes == 0);         // not flushed yet
  assert(s.RunFrame());
  assert(s.stats().wgp_bytes == 7);
  assert(s.stats().fifo_bytes >= 7);

  // PI/VI: retrace asserts VI cause only when a DI is enabled
  // (m46: asserting it every field latched the line forever);
  // mask gates pending; DI-status clear + ack drops it.
  mmio_write32(0xCC003004, kPiVi | kPiDi | kPiIpc | kPiPeToken |
                               kPiPeFinish);
  assert(s.RunFrame());
  assert(!(mmio_read32(0xCC003000) & kPiVi));  // no DI enabled yet
  mmio_write32(0xCC002028, 1u << 28);          // enable DI0
  assert(s.RunFrame());
  assert(mmio_read32(0xCC003000) & kPiVi);
  mmio_write32(0xCC002028, 0);                 // clear DI status
  mmio_write32(0xCC003000, kPiVi);             // ack
  assert(!(mmio_read32(0xCC003000) & kPiVi));

  // IPC/IOS: open /dev/di, DVDLowRead ioctl, FS save round-trip,
  // readdir + getusage ioctlv, ES title id, unknown device error.
  auto ipc = [&](uint32_t req) {
    mmio_write32(0xCD800000, req);
    mmio_write32(0xCD800004, 0x31);  // X1 + IY1 + IY2
    uint32_t ctrl = 0;
    for (int i=0;i<2000 && (ctrl & 0x06)!=0x06;i++) ctrl = mmio_read32(0xCD800004);
    assert((ctrl & 0x06) == 0x06);   // m71 Y2 ack, Y1 delayed
    uint32_t result = 0;
    assert(s.memory()->ld32(req + 4, result));
    mmio_write32(0xCD800004, 0x36);  // W1C Y1/Y2 + IY
    return (int32_t)result;
  };
  auto put_req = [&](uint32_t req, uint32_t cmd, uint32_t fd,
                     uint32_t a0, uint32_t a1, uint32_t a2,
                     uint32_t a3) {
    s.memory()->st32(req, cmd); s.memory()->st32(req + 8, fd);
    s.memory()->st32(req + 12, a0); s.memory()->st32(req + 16, a1);
    s.memory()->st32(req + 20, a2); s.memory()->st32(req + 24, a3);
    s.memory()->st32(req + 28, 0);
  };
  auto put_str = [&](uint32_t addr, const char* str) {
    s.memory()->write_bytes(addr, str, std::strlen(str) + 1);
  };
  const uint32_t REQ = 0x80010000, STR = 0x80011000, BUF = 0x80012000;
  put_str(STR, "/dev/di");
  put_req(REQ, 1, 0, STR, 0, 0, 0);
  int32_t di_fd = ipc(REQ);
  assert(di_fd > 0);
  // DVDLowRead ioctl: in {0x71000000, 64, fst_blob_off>>2}.
  s.memory()->st32(BUF, 0x71000000u);
  s.memory()->st32(BUF + 4, 64);
  s.memory()->st32(BUF + 8, WN_DISC_FST_BLOB_OFFSET >> 2);
  put_req(REQ, 6, (uint32_t)di_fd, 0x71, BUF, 12, BUF + 0x100);
  s.memory()->st32(REQ + 28, 64);
  assert(ipc(REQ) == 1);  // DI success = 1
  assert(s.stats().di_reads >= 1);
  // BCA read (0xDA) completes with zeroed 64 bytes, never hangs
  // or unknown-errors (NSMBW BCA-check hang class).
  for (int i = 0; i < 16; i++) s.memory()->st32(BUF + 0x100 + i*4, 0xDEADBEEFu);
  s.memory()->st32(BUF, 0xDA000000u);
  put_req(REQ, 6, (uint32_t)di_fd, 0xDA, BUF, 0x20, BUF + 0x100);
  s.memory()->st32(REQ + 28, 0x40);
  assert(ipc(REQ) == 1);
  uint32_t bca_word = 0xFFFFFFFFu;
  assert(s.memory()->ld32(BUF + 0x100, bca_word) && bca_word == 0);
  assert(s.memory()->ld32(BUF + 0x100 + 60, bca_word) && bca_word == 0);
  assert(s.stats().ipc_requests >= 2 && s.stats().ios_opens >= 1);
  // Save write via ISFS open/write/close, read back, readdir.
  put_str(STR, "/title/00010000/52454e45/data/save.bin");
  put_req(REQ, 1, 0, STR, 3, 0, 0);  // rw
  int32_t save_fd = ipc(REQ);
  assert(save_fd > 0);
  s.memory()->write_bytes(BUF, "SAVEDATA", 8);
  put_req(REQ, 4, (uint32_t)save_fd, BUF, 8, 0, 0);
  assert(ipc(REQ) == 8);
  put_req(REQ, 2, (uint32_t)save_fd, 0, 0, 0, 0);
  assert(ipc(REQ) == 0);
  std::vector<uint8_t> back;
  assert(s.SaveRead("save.bin", back) && back.size() == 8 &&
         std::memcmp(back.data(), "SAVEDATA", 8) == 0);
  put_str(STR, "/dev/fs");
  put_req(REQ, 1, 0, STR, 0, 0, 0);
  int32_t fs_fd = ipc(REQ);
  assert(fs_fd > 0);
  // ReadDir ioctlv: in path, out names + count.
  put_str(STR, "/title/00010000/52454e45/data");
  s.memory()->st32(BUF, STR); s.memory()->st32(BUF + 4, 64);
  s.memory()->st32(BUF + 8, BUF + 0x100);
  s.memory()->st32(BUF + 12, 256);
  s.memory()->st32(BUF + 16, BUF + 0x200);
  s.memory()->st32(BUF + 20, 4);
  s.memory()->st32(BUF + 0x200, 4);  // max names
  put_req(REQ, 7, (uint32_t)fs_fd, 4, 1, 2, BUF);
  assert(ipc(REQ) >= 1);
  uint32_t count = 0;
  assert(s.memory()->ld32(BUF + 0x200, count) && count >= 1);
  char name[16] = {};
  assert(s.memory()->read_bytes(BUF + 0x100, name, 9));
  assert(std::string(name, 8) == "save.bin");
  // GetUsage ioctlv (1-in/2-out validated).
  s.memory()->st32(BUF + 8, BUF + 0x100);
  s.memory()->st32(BUF + 12, 4);
  put_req(REQ, 7, (uint32_t)fs_fd, 12, 1, 2, BUF);
  assert(ipc(REQ) == 0);
  // m55: GetUsage outputs clusters/inodes, not bytes/files:
  // one 8-byte save = 1 cluster, 1 inode.
  assert(s.memory()->ld32(BUF + 0x100, v) && v == 1);
  assert(s.memory()->ld32(BUF + 0x200, v) && v == 1);
  // ES title id + unknown device.
  put_str(STR, "/dev/es");
  put_req(REQ, 1, 0, STR, 0, 0, 0);
  int32_t es_fd = ipc(REQ);
  assert(es_fd > 0);
  put_req(REQ, 6, (uint32_t)es_fd, 0x0B, 0, 0, BUF);
  s.memory()->st32(REQ + 28, 8);
  assert(ipc(REQ) == 0);
  assert(s.memory()->ld32(BUF + 4, v) && v == 0x52454E45u);
  put_str(STR, "/dev/bogus");
  put_req(REQ, 1, 0, STR, 0, 0, 0);
  assert(ipc(REQ) < 0);
  assert(s.stats().ipc_errors >= 1);
  // PI IPC line was asserted by the mailbox and deasserted by
  // the X2 reply-ack in the ipc() helper (level model).
  assert(!(mmio_read32(0xCC003000) & kPiIpc));

  // PE token/finish drain + PI lines, two EFB copies in one chunk.
  std::vector<uint8_t> f;
  bp(f, 0x47, 0x1234); bp(f, 0x48, 0x1234);  // token interrupt
  bp(f, 0x45, 2);                            // draw-done finish
  bp(f, 0x49, 0); bp(f, 0x4a, 639u | (479u << 10));
  bp(f, 0x4b, 0x100000u >> 5); bp(f, 0x4d, 40);
  bp(f, 0x52, 0x4803u);
  bp(f, 0x52, 0x4803u);                      // second copy, same chunk
  uint64_t copies_before = s.stats().efb_copies;
  assert(s.SubmitFifo(f.data(), f.size()));
  assert(s.stats().pe_tokens == 1 && s.stats().pe_finishes == 1);
  assert(s.stats().efb_copies == copies_before + 2);
  assert(mmio_read32(0xCC003000) & kPiPeToken);
  assert(mmio_read32(0xCC003000) & kPiPeFinish);
  assert(mmio_read32(0xCC001010) == 0x1234u);  // PE token reg

  // Texture content re-upload: same identity, changed texels.
  std::vector<uint8_t> tex(64, 0xF8);
  assert(s.memory()->write_bytes(0x80040000, tex.data(), tex.size()));
  auto tex_draw = [&]() {
    std::vector<uint8_t> d;
    bp(d, 0x80, 0);
    bp(d, 0x88, 3u | (3u << 10) | (4u << 20));
    bp(d, 0x94, 0x40000u >> 5);
    d.push_back(0x08); d.push_back(0x50);
    d.insert(d.end(), {0, 0, 0x02, 0x00});   // CP VCD_LO
    d.push_back(0x08); d.push_back(0x60);
    d.insert(d.end(), {0, 0, 0, 1});
    d.push_back(0x08); d.push_back(0x70);
    uint32_t vat = 9u | (9u << 21);
    d.push_back(vat >> 24); d.push_back(vat >> 16);
    d.push_back(vat >> 8); d.push_back(vat);
    d.push_back(0x90); d.push_back(0); d.push_back(3);
    for (int i = 0; i < 3; i++) {
      float vals[5] = {i - 1.0f, 0, -0.5f, 0.25f, 0.75f};
      for (float fv : vals) {
        uint32_t u; std::memcpy(&u, &fv, 4);
        d.push_back(u >> 24); d.push_back(u >> 16);
        d.push_back(u >> 8); d.push_back(u);
      }
    }
    return d;
  };
  uint64_t uploads_before = s.stats().texture_uploads;
  auto d1 = tex_draw();
  assert(s.SubmitFifo(d1.data(), d1.size()));
  assert(s.stats().texture_uploads == uploads_before + 1);
  assert(s.SubmitFifo(d1.data(), d1.size()));  // same texels: cached
  assert(s.stats().texture_uploads == uploads_before + 1);
  tex.assign(64, 0x07);                        // guest rewrites texels
  assert(s.memory()->write_bytes(0x80040000, tex.data(), tex.size()));
  assert(s.SubmitFifo(d1.data(), d1.size()));
  assert(s.stats().texture_uploads == uploads_before + 2);
  assert(s.stats().texture_reuploads >= 1);

  // KPAD status fill: hold/trig/release + Nunchuk Z + stick.
  PPCContext ctx{};
  uint8_t* base = s.memory()->arena_data();
  ctx.r[3] = 0; ctx.r[4] = 0x80020000u;
  ovr_KPADReadCore(ctx, base);
  assert(ctx.r[3] == 1);
  assert(ld32(base, 0x80020000u) ==
         (uint32_t)(kBtnA | kBtnPlus | 0x2000));      // hold
  assert(ld32(base, 0x80020004u) ==
         (uint32_t)(kBtnA | kBtnPlus | 0x2000));      // trig
  assert(ld8(base, 0x80020044u) == kWpadDevFreestyle);
  assert(ld8(base, 0x80020047u) == 1);                // data valid
  ctx.r[3] = 0; ctx.r[4] = 0x80020000u;
  ovr_KPADReadCore(ctx, base);
  assert(ld32(base, 0x80020004u) == 0);               // no new trig

  // WPAD connect callback channel (second registration, old != 0)
  // + sampling callback fired by session RunFrame.
  assert(RegisterPpcFunc(0x80005000u, &ConnectCb));
  assert(RegisterPpcFunc(0x80005010u, &SamplingCb));
  ctx.r[3] = 0; ctx.r[4] = 0x80005000u;
  ovr_WPADSetConnectCallback(ctx, base);
  ctx.r[3] = 0; ctx.r[4] = 0x80005000u;
  ovr_WPADSetConnectCallback(ctx, base);  // old cb nonzero now
  g_cb_chan = 99;
  assert(PumpWpadCallbacks(ctx, base) >= 1);
  assert(g_cb_chan == 0);
  ctx.r[3] = 0; ctx.r[4] = 0x80005010u;
  ovr_WPADSetSamplingCallback(ctx, base);
  uint64_t sampling_before = g_sampling_hits;
  assert(s.RunFrame());
  assert(g_sampling_hits == sampling_before + 1);
  assert(s.stats().sampling_callbacks >= 1);

  // IRQ delivery into guest vector handler.
  assert(RegisterPpcFunc(0x80000500u, &IrqHandler));
  ctx.msr = 0x8000; ctx.lr = 0x80003000;
  SetIrqPending(true);
  uint64_t irq_before = g_irq_hits;
  ppc_check_irq(ctx, base);
  assert(g_irq_hits == irq_before + 1);
  assert(GetHookDiagnostics().irq_delivered >= 1);

  // OS context fiber switch: host saves, loads thread, thread
  // runs and loads host back; host resumes with r3=1.
  assert(RegisterPpcFunc(0x80006000u, &ThreadEntry));
  ctx.r[3] = 0x8000B000u; ctx.r[4] = 0x80006000u;
  ctx.r[5] = 0x8000F000u;
  ovr_OSInitContext(ctx, base);
  assert(ld32(base, 0x8000B198u) == 0x80006000u);  // srr0 entry
  ctx.r[3] = 0x8000A000u; ctx.lr = 0x80003000;
  ovr_OSSaveContext(ctx, base);
  assert(ctx.r[3] == 0);
  ctx.r[3] = 0x8000B000u;
  ovr_OSLoadContext(ctx, base);
  assert(ctx.r[3] == 1);                            // resume convention
  assert(ld32(base, 0x80009000u) == 0x600Du);       // thread ran
  assert(GetHookDiagnostics().context_switches >= 2);

  // GX per-draw state decode + TEV pipeline-key separation.
  {
    gx_draw_record rec{};
    rec.vertex_count = 3;
    rec.state.bp[0x40] = 1u | (3u << 1) | 0x10u;   // depth le+update
    // m65 CMODE0: blend|color|alpha upd, dst5<<5, src4<<8.
    rec.state.bp[0x41] = 1u | 0x18u | (5u << 5) | (4u << 8);
    rec.state.bp[0x00] = 2u << 14;                 // cull back
    rec.state.bp[0x20] = (342u << 12) | 342u;      // scissor x0,y0
    rec.state.bp[0x21] = ((342u + 639) << 12) | (342u + 479);
    gx_metal_vertex verts[3] = {};
    for (auto& vtx : verts) { vtx.position[3] = 1; vtx.color[3] = 1; }
    DrawQueue q; VertexLoaderStats vst;
    assert(LoadDraws(&rec, 1, verts, 3, q, vst) == 1);
    const DrawCmd& cmd = q.cmds()[0];
    assert(cmd.depth_test && cmd.depth_update && cmd.depth_func == 3);
    assert(cmd.blend_enable && cmd.blend_src == 4 && cmd.blend_dst == 5);
    assert(cmd.color_update && cmd.alpha_update && !cmd.blend_subtract);
    assert(cmd.cull_mode == 2);
    assert(cmd.scissor[2] == 640 && cmd.scissor[3] == 480);
    DrawCmd other = cmd;
    other.tev.push_back(TevStage{});
    assert(!(KeyFor(cmd) == KeyFor(other)));  // TEV contents in key
  }

  // DOL BSS overlap: data section wins over BSS clear.
  {
    GuestMemory mem;
    std::vector<uint8_t> d2(0x100 + 16, 0);
    std::fill(d2.begin() + 0x100, d2.end(), 0xAB);
    Put32(d2, 0x00, 0x100); Put32(d2, 0x48, 0x80003000);
    Put32(d2, 0x90, 16);
    Put32(d2, 0x1C, 0x100); Put32(d2, 0x64, 0x80004000);
    Put32(d2, 0xAC, 16);
    Put32(d2, 0xD8, 0x80004000); Put32(d2, 0xDC, 0x100);
    Put32(d2, 0xE0, 0x80003000);
    DolLoadStats ds;
    assert(LoadDol(mem, d2.data(), d2.size(), ds) == DolError::kOk);
    uint8_t byte = 0;
    assert(mem.ld8(0x80004000, byte) && byte == 0xAB);
    assert(ds.max_end >= 0x80004100u);
  }

  s.Shutdown();
  assert(GuestBase() == nullptr);
  std::printf("test_milestone37 ok\n");
  return 0;
}
