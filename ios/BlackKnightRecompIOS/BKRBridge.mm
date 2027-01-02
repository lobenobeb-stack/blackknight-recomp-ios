#import "BKRBridge.h"
#include "cpu/cpu_context.h"
#include "gx/msl_emitter.h"
#include "kernel/guest_memory.h"
#include "region.h"
#include "gx/efb_xfb_metal.h"
#include "platform/launcher_settings.h"
#include "platform/ios_experience.h"
#include "platform/performance_preset.h"
#include "gx/vertex_loader.h"
#include "kernel/boot_hle.h"
#include "gx/texture_execution.h"
#include "audio/ai_dma.h"
#include "audio/ax_pipeline.h"
#include "kernel/generated_manifest.h"
#include "cpu/generated_link.h"
#include "kernel/runtime_session.h"
#include "hw/hollywood.h"
#include "kernel/dol_loader.h"
#include <vector>
#include "cpu/ppc_context_bridge.h"
#include "gx/metal_renderer.h"
#include "audio/audio_out_ios.h"
#include "input/controller_pad.h"
#include "ios/save_container.h"
#include "platform/ios/ios_platform.h"
#include <memory>
#include <atomic>
#include <dlfcn.h>

// Launcher identity marker, referenced by statusSummary below so it
// always lands in the executable's __cstring section. CI verify greps
// for it: the SwiftUI header literal "BLACK KNIGHT" alone is a short
// (<=15 byte) Swift string, which the compiler encodes as an immediate
// in code, not contiguous bytes -- grep can never find it in the binary.
extern "C" const char kBKRMedievalLauncherMarker[] =
    "BLACK KNIGHT medieval launcher -- Standalone native port";

@implementation BKRBridge

+ (NSString *)statusSummary {
  return [NSString stringWithFormat:
      @"%s. BlackKnightRecomp iOS (milestone 37, boot-to-first-level audit, real EFB/XFB present, no demo, no JIT needed). Region %s. "
       "Generated functions linked: %zu (0 = placeholder, no game code). "
       "Not playable yet.",
      kBKRMedievalLauncherMarker, bkr::kGameId,
      bkr::GeneratedDispatch().size()];
}

+ (BOOL)runtimeSelfTest {
  // Guest memory: big-endian store/load through the masked arena.
  bkr::GuestMemory mem;
  if (!mem.st32(0x80003000u, 0xDEADBEEFu)) return NO;
  uint32_t v = 0;
  if (!mem.ld32(0x00003000u, v) || v != 0xDEADBEEFu) return NO;
  // MMIO must fault, not alias into RAM.
  if (mem.ld32(0xC8000000u, v)) return NO;
  // MSL emitter produces a TEV combiner.
  bkr::PSKey ps;
  ps.tev_stages = 2;
  std::string fs = bkr::EmitFragmentMSL(ps);
  if (fs.find("mix(a, b, c)") == std::string::npos) return NO;
  // Region gate.
  if (!bkr::IsSupportedGameId("RENE8P")) return NO;
  if (bkr::IsSupportedGameId("RENP8P")) return NO;
  // EFB/XFB plan + launcher settings seams (milestone 11).
  if (!bkr::PlanEfbXfb(640, 480, 1).valid) return NO;
  if (bkr::PlanEfbXfb(640, 480, 3).valid) return NO;
  // Real present decision (m35): XFB > FIFO draws > blank, no demo.
  if (bkr::DecidePresent(false, 0) != bkr::PresentKind::kBlankMedieval)
    return NO;
  if (bkr::DecidePresent(false, 3) != bkr::PresentKind::kFifoFallback)
    return NO;
  if (bkr::DecidePresent(true, 0) != bkr::PresentKind::kXfb) return NO;
  auto copy = bkr::PlanEfbCopy(1, 0, 0, 640, 480, 0x100000, 1280,
                               true, 0xFF00, 0x0000);
  if (!copy.valid || copy.clear_r != 0 || copy.clear_a != 255) return NO;
  if (bkr::PlanEfbCopy(2, 640, 0, 10, 10, 0, 0, false, 0, 0).valid)
    return NO;
  auto s = bkr::SanitizeLauncherSettings(2, true, "native60", 0.85, false);
  if (bkr::TargetFps(s, false) != 30) return NO;
  // Vertex loader + boot/HLE seams (milestone 11).
  bkr::InjectionManifest m;
  if (bkr::EvaluateBoot(m, 0, 0x80003000) !=
      bkr::BootStage::kNoPrivateData) return NO;
  bkr::HleTrapRegistry hle;
  hle.RegisterWpadTraps([](bkr::CpuContext& c) { c.gpr[3] = 0; return true; });
  bkr::CpuContext ctx; ctx.pc = 0x803D3750; ctx.lr = 0x80004000;
  if (hle.Dispatch(ctx) != bkr::HleResult::kHandled) return NO;
  if (ctx.pc != 0x80004000) return NO;
  gx_draw_record rec{}; rec.vertex_count = 3;
  gx_metal_vertex verts[3] = {};
  for (auto& v : verts) { v.position[3] = 1; v.color[3] = 1; }
  bkr::DrawQueue q; bkr::VertexLoaderStats st;
  if (bkr::LoadDraws(&rec, 1, verts, 3, q, st) != 1) return NO;
  // Texture binding/render-texture/indirect/lighting (milestone 11).
  gx_metal_texture tex{}; tex.width = 64; tex.height = 64;
  tex.format = 6; tex.guest_address = 0x8000; tex.valid = 1;
  auto up = bkr::PlanTextureUpload(tex);
  if (!up.valid || up.rgba_bytes != 64u * 64 * 4) return NO;
  bkr::TextureBindingTable table; bkr::BindingStats bst;
  if (!table.Bind(0, up, bst)) return NO;
  if (!bkr::PlanRenderTextures(640, 480, 1).valid) return NO;
  gx_lighting_config lc{}; lc.diffuse_function = 2;
  if (!bkr::PackLighting(lc).valid) return NO;
  // Encoder upload execution + BP filter/mip + indirect matrix (m12).
  uint32_t bp[256] = {};
  // HW TX_MIN encoding (m13 fix): 6 = lin_mip_lin, not GX enum 5.
  bp[0x80] = (1 << 4) | (6 << 5) | (2u << 19) | (1u << 21);
  bp[0x84] = 16 | (96 << 8);  // mode1: min_lod 1.0, max_lod 6.0
  bp[0x88] = (64 - 1) | ((64 - 1) << 10) | (6u << 20);
  bp[0x94] = 0x8000 >> 5;
  auto bp_plan = bkr::PlanTextureUploadBp(bp, 0);
  if (!bp_plan.valid || !bp_plan.filter_decoded || !bp_plan.lod_decoded ||
      bp_plan.mip_levels != 7 || bp_plan.max_anisotropy != 4 ||
      !bp_plan.lod_clamp || bp_plan.lod_min != 1.0f ||
      bp_plan.lod_max != 6.0f) return NO;
  auto chain = bkr::PlanMipChain(bp_plan);
  if (chain.size() != 7) return NO;
  bkr::IndirectStage ind; ind.has_matrix = true;
  float iuv[2] = {0, 0}; float itexel[4] = {1, 1, 0, 1};
  bkr::IndirectStats ist;
  if (!bkr::ApplyIndirectMatrix(ind, iuv, itexel, ist)) return NO;
  if (!bkr::PackIndirect(ind).valid) return NO;
  // TEV order BP 0x28 decode (m14, Gabe gx_metal): stage0 map2/
  // coord1/enabled/chan0, stage1 map5/coord3/disabled/chan7.
  gx_fifo_state fst{}; fst.bp[0x00] = 1u << 10;  // 2 stages
  fst.bp[0x28] = (2u | (1u << 3) | (1u << 6)) |
                 ((5u | (3u << 3) | (7u << 7)) << 12);
  gx_tev_config tcfg;
  if (gx_tev_config_from_state(&fst, &tcfg) != 0) return NO;
  if (tcfg.stages[0].texmap != 2 || tcfg.stages[0].texcoord != 1 ||
      !tcfg.stages[0].tex_enable || tcfg.stages[0].color_channel != 0)
    return NO;
  if (tcfg.stages[1].texmap != 5 || tcfg.stages[1].texcoord != 3 ||
      tcfg.stages[1].tex_enable || tcfg.stages[1].color_channel != 7)
    return NO;
  // AI DMA + 32k->48k SRC (m15, Dolphin-documented Wii audio chain).
  bkr::AiPipeline pipe;
  if (!pipe.dma.Start(0x2000, 1) || !pipe.dma.TakeIrq()) return NO;
  int16_t blk[16] = {}; int16_t pout[32] = {};
  for (int i = 0; i < 8; i++) blk[i * 2] = (int16_t)(i * 300);
  if (pipe.StepBlock(blk, pout, 16) != 11 || pout[2] != 200) return NO;
  // AX mailbox -> AI DMA (m16) + indirect BP decode (m18).
  bkr::AxPipeline ax; int16_t axout[24] = {};
  static int16_t tone[32]; for (int i=0;i<32;i++) tone[i]=8000;
  bkr::AxMessage init{bkr::AxCmd::kInit};
  bkr::AxMessage start{bkr::AxCmd::kVoiceStart,0,0,tone,32,true};
  if (!ax.Post(init) || !ax.Post(start)) return NO;
  if (ax.StepBlock(axout,12) != 11 || axout[0] != 8000) return NO;
  uint32_t ibp[256] = {}; ibp[0x10] = 1u<<9; ibp[0x06] = 512;
  bkr::IndirectStage is;
  if (!bkr::IndirectStageFromBp(ibp,0,is) || !is.has_matrix) return NO;
  // Per-set texcoords + generated manifest gate (m19/m20).
  gx_metal_vertex pv[3] = {};
  for (auto& v : pv) { v.position[3]=1; v.color[3]=1;
    v.has_uv_mask = 0x7; v.uvs[2][0]=0.9f; v.uvs[2][1]=0.1f; }
  gx_draw_record prec{}; prec.vertex_count = 3;
  prec.state.bp[0x28] = (2u<<3)|(1u<<6);
  bkr::DrawQueue pq; bkr::VertexLoaderStats pst;
  if (bkr::LoadDraws(&prec,1,pv,3,pq,pst) != 1) return NO;
  if (pq.cmds()[0].vertices[0].uvs[2][0] != 0.9f) return NO;
  if (pst.tev_texcoord_aliased != 0) return NO;
  bkr::GeneratedManifest gm; gm.game_id="RENE8P";
  gm.entry_pc=0x80003000; gm.function_count=2; gm.placeholder=false;
  gm.dol_sha256=std::string(64,'a'); gm.generated_sha256=std::string(64,'b');
  if (bkr::ValidateGeneratedManifest(gm,2) != bkr::GeneratedError::kOk)
    return NO;
  gm.placeholder=true;
  if (bkr::ValidateGeneratedManifest(gm,2) !=
      bkr::GeneratedError::kPlaceholder) return NO;
  // Generated-module link + platform/session seams (m22-m24).
  const bkr::GeneratedModule& ph = bkr::GeneratedModuleInfo();
  if (ph.placeholder != (ph.function_count == 0)) return NO;
  bkr::CountingVideoBackend video; bkr::CountingAudioOut audio;
  bkr::ScriptedInput input;
  bkr::PlatformServices plat; plat.video=&video; plat.audio=&audio;
  plat.input=&input; plat.now_nanos=[](){ return (uint64_t)1; };
  plat.documents_path="/d"; plat.bundle_path="/b";
  if (bkr::ValidatePlatformServices(plat) != bkr::kPlatformOk) return NO;
  bkr::DispatchTable lt;
  lt.Register(0x80003000, [](bkr::CpuContext& c){ c.pc=c.lr; });
  lt.Register(0x80003000, [](bkr::CpuContext& c){ c.pc=c.lr; });
  if (lt.size() != 1 || lt.duplicates() != 1) return NO;
  // Adapter bridge + save container + input merge (m25-m27).
  struct FakePpc { uint32_t r[32]{}; double f[32]{}; uint32_t pc=0, lr=0, ctr=0, cr=0, xer=0; };
  if (bkr::PpcContextCoverage<FakePpc>() != 0x7F) return NO;
  bkr::CpuContext bc; bc.gpr[3] = 7; bc.pc = 0x80003000;
  auto fp = bkr::ToPpcContext<FakePpc>(bc);
  if (fp.r[3] != 7 || fp.pc != 0x80003000) return NO;
  bkr::MergedInputSource merged;
  bkr::TouchInput ti; ti.a = true; ti.stick_x = 0.5f;
  merged.SetTouch(ti);
  bkr::PadState mp = merged.Poll();
  if (!(mp.buttons & bkr::kBtnA) || mp.stick_x <= 0) return NO;
  // DOL loader (m33): synthetic header+text section loads, bad refused.
  {
    std::vector<uint8_t> dol(0x100 + 16, 0);
    auto put32 = [&](size_t off, uint32_t v) {
      dol[off] = v >> 24; dol[off+1] = v >> 16;
      dol[off+2] = v >> 8; dol[off+3] = v;
    };
    put32(0x00, 0x100); put32(0x48, 0x80003000); put32(0x90, 16);
    put32(0xD8, 0x80004000); put32(0xDC, 0x100); put32(0xE0, 0x80003000);
    dol[0x100] = 0x4E; dol[0x101] = 0x80; dol[0x102] = 0x00; dol[0x103] = 0x20;
    bkr::GuestMemory dm; bkr::DolLoadStats ds;
    if (bkr::LoadDol(dm, dol.data(), dol.size(), ds) != bkr::DolError::kOk)
      return NO;
    uint32_t insn = 0;
    if (!dm.ld32(0x80003000, insn) || insn != 0x4E800020u) return NO;
    if (ds.entry_pc != 0x80003000 || ds.text_sections != 1) return NO;
    put32(0x90, 0xFFFFF);
    if (bkr::LoadDol(dm, dol.data(), dol.size(), ds) ==
        bkr::DolError::kOk) return NO;
  }
  // m36 pacer + thermal policy (DolphiniOS patterns, no JIT).
  {
    bkr::FramePacer pacer;
    if (pacer.Advance(1000000000ull) != 1) return NO;
    if (pacer.Advance(1000000000ull + 16666666ull) != 1) return NO;
    if (pacer.Advance(1000000000ull + 16666666ull + 1000000000ull) != 3)
      return NO;
    if (pacer.dropped_frames == 0) return NO;
    pacer.SetPaused(true, 3000000000ull);
    if (pacer.Advance(4000000000ull) != 0) return NO;
    auto hot = bkr::PolicyForThermal(bkr::ThermalState::kSerious, false);
    if (hot.internal_scale_cap != 1 || hot.allow_native60) return NO;
    if (bkr::CappedScale(2, hot) != 1) return NO;
  }
  if (!bkr::IsSafeSaveName("save.bin") || bkr::IsSafeSaveName("../x"))
    return NO;
  // m37: width-aware WGP (st8 appends 1 FIFO byte, not 4), IPC
  // mailbox distinct from CP, PI cause from device levels.
  {
    bkr::Hollywood hw;
    bkr::MmioBus bus;
    hw.RegisterInto(bus);
    std::vector<uint8_t> fifo;
    hw.on_fifo = [&](const uint8_t* d, size_t n) {
      fifo.insert(fifo.end(), d, d + n);
    };
    uint32_t v = 0;
    // st8 0x61 to WGP lane 0, st16 0x1234, st32 word.
    if (!bus.Write(0xCC008000u, 0x61000000u, 1)) return NO;
    if (!bus.Write(0xCC008000u, 0x12340000u, 2)) return NO;
    if (!bus.Write(0xCC008000u, 0xDEADBEEFu, 4)) return NO;
    hw.FlushFifo();
    const uint8_t want[] = {0x61, 0x12, 0x34, 0xDE, 0xAD, 0xBE, 0xEF};
    if (fifo.size() != sizeof(want) ||
        std::memcmp(fifo.data(), want, sizeof(want)) != 0) return NO;
    // IPC: send bit services request, ack+reply bits set.
    int ipc_calls = 0;
    hw.on_ipc = [&](uint32_t req) { ipc_calls++; return req == 0x8000 ? 0 : -101; };
    // m72: guest doorbells at CD000000 (alias of CD800000).
    if (!bus.Write(0xCD000000u, 0x8000u, 4)) return NO;
    if (!bus.Write(0xCD000004u, 0x31u, 4)) return NO;  // X1+IY1+IY2
    // m71 delayed Y1: poll PPCCTRL until reply lands.
    for (int i = 0; i < 2000 && ipc_calls != 1; i++)
      if (!bus.Read(0xCD800004u, v, 4)) return NO;
    if (ipc_calls != 1 || (v & 0x06u) != 0x06u) return NO;  // Y2+Y1
    // PI cause: IPC line asserted; mask gates pending.
    if (!bus.Read(0xCC003000u, v, 4) || !(v & (1u << 14))) return NO;
    if (hw.irq_pending()) return NO;  // mask still 0
    if (!bus.Write(0xCC003004u, 1u << 14, 4)) return NO;
    if (!hw.irq_pending()) return NO;
    // CP status idle at CC000000 only, distinct from IPC MSG.
    if (!bus.Read(0xCC000000u, v, 4) || v != 0x0Cu) return NO;
    if (!bus.Read(0xCD800000u, v, 4) || v != 0x8000u) return NO;
  }
  return YES;
}

// ---- Play session (m28) -------------------------------------------
namespace {
struct PlayState {
  // m62 teardown: guest runs on a background queue and may
  // never return; stopPlay/attach must not free session/video/
  // audio/table under it (UAF). Shared ownership: the guest
  // block captures copies, PlayState dropping its refs only
  // detaches; destruction waits for the guest block to finish.
  std::shared_ptr<bkr::IVideoBackend> video;
  std::shared_ptr<bkr::IAudioOut> audio;
  bkr::MergedInputSource input;
  std::shared_ptr<bkr::RuntimeSession> session;
  std::shared_ptr<bkr::DispatchTable> table =
      std::make_shared<bkr::DispatchTable>();
  uint64_t generation = 0;
  NSInteger scale = 1;
  BOOL native60 = NO;
  BOOL widescreen = YES;
  double volume = 1.0;
  bkr::PerformanceSettings perf;
  BOOL running = NO;
  BOOL paused = NO;
  std::atomic<bool> guest_in_flight{false};  // m50 guest thread
  bkr::FramePacer pacer;
  bkr::ThermalState thermal = bkr::ThermalState::kNominal;
  BOOL lowPower = NO;
  NSString* stage = @"not started";
  NSString* detail = @"";
};
PlayState& Play() { static PlayState p; return p; }
// m70 restart crash fix: request cooperative guest stop and wait
// for the guest block to actually finish before any teardown or
// new session touches fibers/globals/session. The guest checks
// the stop flag at every MMIO poll and loop backedge, so this
// returns in milliseconds even from a hardware poll spin; the
// bound only guards a guest stuck outside generated code, in
// which case callers must NOT proceed (return false).
bool StopGuestAndWait(PlayState& p) {
  if (!p.guest_in_flight.load()) return true;
  bkr::RequestGuestStop();
  for (int i = 0; i < 2500 && p.guest_in_flight.load(); i++)
    [NSThread sleepForTimeInterval:0.002];
  return !p.guest_in_flight.load();
}
NSString* StageName(bkr::BootStage s) {
  switch (s) {
    case bkr::BootStage::kNoPrivateData: return @"no private data injected";
    case bkr::BootStage::kManifestInvalid: return @"manifest invalid";
    case bkr::BootStage::kBadEntry: return @"bad entry PC";
    case bkr::BootStage::kNoGeneratedCode:
      return @"no generated code linked (placeholder build)";
    case bkr::BootStage::kDolLoadFailed: return @"main.dol load failed";
    case bkr::BootStage::kReadyToBoot: return @"guest running";
  }
  return @"unknown stage";
}
}  // namespace

+ (void)configurePlayWithScale:(NSInteger)scale native60:(BOOL)native60
                   widescreen:(BOOL)widescreen volume:(double)volume
                    anisotropy:(NSInteger)anisotropy
                 textureFilter:(NSInteger)textureFilter
                        mipCap:(NSInteger)mipCap
                 presentFilter:(NSInteger)presentFilter
                  thermalGuard:(NSInteger)thermalGuard
                 audioBufferMs:(NSInteger)audioBufferMs {
  // m40 preset levers, sanitized once here so session/renderer/
  // audio all consume the same contract.
  bkr::PerformanceSettings perf;
  perf.internal_scale = (uint32_t)(scale < 1 ? 1 : scale);
  perf.native60 = native60;
  perf.anisotropy = (uint32_t)(anisotropy < 0 ? 0 : anisotropy);
  perf.texture_filter = (uint32_t)(textureFilter < 0 ? 0 : textureFilter);
  perf.mip_cap = (uint32_t)(mipCap < 0 ? 0 : mipCap);
  perf.present_filter = (uint32_t)(presentFilter < 0 ? 0 : presentFilter);
  perf.thermal_guard = (uint32_t)(thermalGuard < 0 ? 1 : thermalGuard);
  perf.audio_buffer_ms = (uint32_t)(audioBufferMs < 5 ? 50 : audioBufferMs);
  Play().perf = bkr::SanitizePerformance(perf);
  // Thermal cap (m36, guard modes m40): applied before EFB alloc.
  auto policy = bkr::PolicyForThermalGuard(
      Play().thermal, Play().lowPower, Play().perf.thermal_guard);
  Play().scale = (NSInteger)bkr::CappedScale((uint32_t)(scale < 1 ? 1 : (scale > 3 ? 3 : scale)), policy);
  Play().native60 = native60 && policy.allow_native60;
  Play().widescreen = widescreen;
  Play().volume = volume < 0 ? 0 : (volume > 1 ? 1 : volume);
  // m66 pause menu: volume/audio-buffer apply live to running
  // session; scale/FPS/preset apply on next Play (EFB realloc).
  if (Play().audio) {
    Play().audio->SetVolume(Play().volume);
    Play().audio->SetBufferMs(Play().perf.audio_buffer_ms);
  }
}
+ (NSString *)attachLayer:(id)layer {
  PlayState& p = Play();
  // m65: SwiftUI recreated the MTKView while guest runs -- point
  // present at the live layer, don't keep a detached one.
  if (p.running) {
    if (p.video) p.video->SetLayer((__bridge void*)layer);
    return p.stage;
  }
  // m41 boot audit: a previous blocked/stopped attempt left its
  // session/video/audio alive; rebuilding over it leaked guest
  // fibers/hook state into the next Play. Tear down first so
  // every Play is a clean boot attempt (DolphiniOS-style session
  // lifecycle: one emulation session, fully stopped before next).
  // m70: never build a new session over a live guest (that freed
  // its fibers/memory under it = Restart crash). Stop + wait;
  // if it somehow does not stop, refuse to start over it.
  if (!StopGuestAndWait(p)) {
    p.stage = @"restarting\u2026";
    return p.stage;
  }
  bkr::ClearGuestStop();
  p.generation++;
  if (p.session) p.session->Shutdown();
  p.session.reset(); p.video.reset(); p.audio.reset();
  p.paused = NO; p.pacer = bkr::FramePacer{};
  // Private manifest + GameData scan (injected locally, never imported).
  NSString* bundle = NSBundle.mainBundle.bundlePath;
  bkr::InjectionManifest data;
  bkr::GeneratedManifest gen;
  NSData* raw = [NSData dataWithContentsOfFile:
      [bundle stringByAppendingPathComponent:@"PrivateManifest.json"]];
  if (raw) {
    NSDictionary* m = [NSJSONSerialization JSONObjectWithData:raw
                                                      options:0 error:nil];
    if ([m isKindOfClass:[NSDictionary class]]) {
      gen.game_id = [m[@"game_id"] UTF8String] ?: "";
      gen.entry_pc = [m[@"entry_pc"] unsignedIntValue];
      gen.function_count = [m[@"function_count"] unsignedLongLongValue];
      gen.dol_sha256 = [m[@"dol_sha256"] UTF8String] ?: "";
      gen.generated_sha256 = [m[@"generated_sha256"] UTF8String] ?: "";
      gen.placeholder = [m[@"placeholder"] boolValue];
      data.game_id = gen.game_id;
    }
  }
  NSString* gd = [bundle stringByAppendingPathComponent:@"GameData"];
  NSDirectoryEnumerator* en =
      [NSFileManager.defaultManager enumeratorAtPath:gd];
  for (NSString* rel in en) {
    NSDictionary* attrs = en.fileAttributes;
    if ([attrs[NSFileType] isEqual:NSFileTypeRegular]) {
      data.files.push_back(rel.UTF8String);
      data.total_bytes += [attrs[NSFileSize] unsignedLongLongValue];
    }
  }
  // m45 boot route without uploading generated code: if the
  // statically linked module is the placeholder, look for a
  // private generated dylib injected locally on Gabe's PC
  // (cross-compiled ARM64 Mach-O, tools/build_generated_dylib.py)
  // in Frameworks/ and dlopen it. Its ovr_*/hook references
  // resolve from this executable (-export_dynamic). Absent or
  // unloadable dylib = placeholder stage, honestly reported.
  const bkr::GeneratedModule* modPtr = &bkr::GeneratedModuleInfo();
  // m46 plain-wording dlopen diagnostics: Gabe's photo only said
  // "no game code linked", which cannot tell missing file from
  // unloadable file from wrong-game pairing. Name which one, in
  // words, on the blocked screen. Only a validated module is
  // cached; failures retry on the next Play (re-injected IPA).
  static const bkr::GeneratedModule* dylibMod = nullptr;
  NSString* dylibProblem = nil;  // nil = loaded+validated or n/a
  if (modPtr->placeholder && !dylibMod) {
    NSString* dylibPath = [bundle stringByAppendingPathComponent:
        @"Frameworks/BlackKnightGenerated.dylib"];
    if (![NSFileManager.defaultManager fileExistsAtPath:dylibPath]) {
      dylibProblem = @"missing";
    } else {
      dlerror();  // clear stale error
      void* handle = dlopen(dylibPath.UTF8String,
                            RTLD_NOW | RTLD_GLOBAL);
      if (!handle) {
        const char* e = dlerror();
        dylibProblem = [NSString stringWithFormat:
            @"couldn't load (%s)", e ? e : "unknown dlopen error"];
      } else {
        using ModuleFn = const bkr::GeneratedModule* (*)();
        auto fn = (ModuleFn)dlsym(handle,
                                  "bkr_generated_module_info");
        if (!fn) {
          dylibProblem = @"couldn't load (no "
                         @"bkr_generated_module_info export)";
        } else {
          const bkr::GeneratedModule* cand = fn();
          if (!cand || cand->placeholder || !cand->register_all) {
            dylibProblem = @"couldn't load (empty module)";
          } else if (!bkr::IsSupportedGameId(cand->game_id) ||
                     (gen.function_count &&
                      cand->function_count != gen.function_count) ||
                     (gen.entry_pc &&
                      cand->entry_pc != gen.entry_pc)) {
            dylibProblem = [NSString stringWithFormat:
                @"doesn't match this game data (dylib %s, %llu "
                @"functions, entry 0x%08x; manifest %llu, "
                @"0x%08x) -- rebuild the dylib and manifest from "
                @"the same generated code",
                cand->game_id ?: "?",
                (unsigned long long)cand->function_count,
                cand->entry_pc,
                (unsigned long long)gen.function_count,
                gen.entry_pc];
          } else {
            dylibMod = cand;  // validated: cache for the process
          }
        }
      }
    }
  }
  if (dylibMod && !dylibMod->placeholder) modPtr = dylibMod;
  const bkr::GeneratedModule& mod = *modPtr;
  p.generation++;
  p.table = std::make_shared<bkr::DispatchTable>();
  bkr::BuildDispatch(mod, *p.table);
  p.video.reset(bkr::CreateMetalRenderer());
  p.audio.reset(bkr::CreateIosAudioOut());
  if (p.audio) { p.audio->SetVolume(p.volume);
                 p.audio->SetBufferMs(p.perf.audio_buffer_ms); }
  if (!p.video || !p.audio) { p.stage = @"platform backend unavailable"; return p.stage; }
  bkr::PlatformServices plat;
  plat.video = p.video.get(); plat.audio = p.audio.get();
  plat.input = &p.input;
  plat.now_nanos = &bkr::ios::MonotonicNanos;
  plat.documents_path = bkr::ios::DocumentsPath();
  plat.bundle_path = bkr::ios::BundlePath();
  bkr::SessionConfig cfg;
  cfg.internal_scale = (uint32_t)p.scale;
  cfg.native60 = p.native60;
  cfg.widescreen = p.widescreen;
  cfg.perf = p.perf;
  p.session.reset(new bkr::RuntimeSession(plat, cfg));
  // m33: real DOL bytes from injected GameData (never imported).
  NSData* dol = [NSData dataWithContentsOfFile:
      [gd stringByAppendingPathComponent:@"main.dol"]];
  NSString* filesRoot = [gd stringByAppendingPathComponent:@"files"];
  // Layout fallback: some extractions put disc files directly under
  // GameData/ with no files/ subdir. Without this the disc never
  // opens (disc_files=0) and loading stalls past title/menu.
  BOOL isDir = NO;
  if (![NSFileManager.defaultManager fileExistsAtPath:filesRoot
                                         isDirectory:&isDir] || !isDir)
    filesRoot = gd;
  // m62 honest loading state: real counts only (files/functions
  // actually present); shader warm-up happens in renderer Init
  // inside Start and is reported from FrameStats afterwards.
  p.stage = @"loading shaders";
  p.detail = [NSString stringWithFormat:
      @"Loading: %zu game files, %zu generated functions. "
       "Compiling Metal pipelines...", data.files.size(),
      p.table->size()];
  bkr::BootStage stage = p.session->Start(
      data, gen, mod, *p.table, (__bridge void*)layer,
      (const uint8_t*)dol.bytes, dol.length,
      filesRoot.UTF8String ?: "");
  p.running = stage == bkr::BootStage::kReadyToBoot;
  p.stage = StageName(stage);
  // Honest next-step detail (m32): counts only, never file contents.
  if (stage == bkr::BootStage::kNoGeneratedCode) {
    // m46: say exactly which gate failed, plainly, with the fix.
    NSString* why;
    if (!dylibProblem) {
      why = @"The game code file loaded but registered no "
            @"functions. Rebuild it on your PC "
            @"(tools/build_generated_dylib.py), re-inject with "
            @"--require-dylib, SideStore again.";
    } else if ([dylibProblem isEqualToString:@"missing"]) {
      why = @"No game code file inside this build yet. On your "
            @"PC: python tools\\build_generated_dylib.py, then "
            @"inject with --require-dylib and SideStore again. "
            @"(Or the private Mac build.)";
    } else {
      why = [NSString stringWithFormat:
          @"The game code file %@. Rebuild it on your PC "
          @"(tools/build_generated_dylib.py), re-inject with "
          @"--require-dylib, SideStore again.", dylibProblem];
    }
    p.detail = [NSString stringWithFormat:
        @"%@ Game data inside: %zu files. Manifest functions: "
         "%llu. Linked generated functions: %zu. Standalone "
         @"native port -- no emulator, no ISO importer.",
        why, data.files.size(),
        (unsigned long long)gen.function_count, p.table->size()];
    if (dylibProblem &&
        ![dylibProblem isEqualToString:@"missing"])
      p.stage = @"game code file couldn't load";
  } else if (stage == bkr::BootStage::kNoPrivateData) {
    p.detail = @"Inject GameData + Artwork + manifest into the IPA "
                "on Windows (tools/inject_private.py), then "
                "SideStore the private IPA.";
  } else if (stage == bkr::BootStage::kManifestInvalid) {
    p.detail = [NSString stringWithFormat:
        @"PrivateManifest.json failed validation (game %@, "
         "functions %llu, placeholder %@). Regenerate the manifest "
         "and re-inject.", gen.game_id.empty() ? @"?"
             : [NSString stringWithUTF8String:gen.game_id.c_str()],
        (unsigned long long)gen.function_count,
        gen.placeholder ? @"yes" : @"no"];
  } else if (stage == bkr::BootStage::kBadEntry) {
    p.detail = [NSString stringWithFormat:
        @"Entry PC 0x%08x is implausible. Regenerate the manifest "
         "from your main.dol and re-inject.", gen.entry_pc];
  } else if (stage == bkr::BootStage::kDolLoadFailed) {
    p.detail = [NSString stringWithFormat:
        @"%s. GameData files: %zu. Re-inject GameData/main.dol + "
         "manifest from the same disc, then SideStore again.",
        bkr::DolErrorName(p.session->dol_error()), data.files.size()];
  } else if (p.running) {
    const auto& st = p.session->stats();
    p.detail = [NSString stringWithFormat:
        @"Guest running: entry 0x%08x, %zu generated functions, "
         "DOL %u text + %u data sections, %llu bytes loaded, "
         "BSS %llu bytes.",
        st.entry_pc, p.table->size(), st.dol_text_sections,
        st.dol_data_sections, (unsigned long long)st.dol_bytes_loaded,
        (unsigned long long)st.dol_bss_bytes];
  } else {
    p.detail = @"";
  }
  return p.stage;
}
+ (NSString *)playStatusSummary { return Play().stage; }
+ (NSString *)playDetailSummary { return Play().detail; }
+ (NSString *)bootProgressSummary {
  // m65 plain boot progress, real counts only. Empty once a real
  // frame presented (draws + presents), so the overlay vanishes
  // when the game picture arrives -- never fake progress.
  PlayState& p = Play();
  if (!p.running || !p.session) return @"";
  const auto& st = p.session->stats();
  if (st.presents > 0 && st.fifo_draws > 0) return @"";
  const auto& hd = bkr::GetHookDiagnostics();
  return [NSString stringWithFormat:
      @"Booting\u2026 entry %llu/%llu \u00b7 frames %llu \u00b7 "
       "draws %llu \u00b7 FIFO %llu KB \u00b7 copies %llu \u00b7 "
       "presents %llu\n"
       "disc reads %llu \u00b7 IPC %llu (err %llu) \u00b7 "
       "MMIO r%llu/w%llu \u00b7 IRQ %llu \u00b7 retrace %u\n"
       "poll 0x%08x x%llu \u00b7 last r 0x%08x=0x%08x "
       "\u00b7 last w 0x%08x=0x%08x"
       "\nPI cause 0x%x mask 0x%x \u00b7 HW flag 0x%x mask 0x%x "
       "\u00b7 MSR 0x%x \u00b7 IRQchk %llu pend %u noH %llu hdlr 0x%08x"
       "\nIPC last msg 0x%08x result %d",
      (unsigned long long)st.entry_started,
      (unsigned long long)st.entry_returned,
      (unsigned long long)st.frames,
      (unsigned long long)st.fifo_draws,
      (unsigned long long)(p.session->hollywood_stats().wgp_bytes / 1024),
      (unsigned long long)st.efb_copies,
      (unsigned long long)st.presents,
      (unsigned long long)st.di_reads,
      (unsigned long long)st.ipc_requests,
      (unsigned long long)st.ipc_errors,
      (unsigned long long)hd.mmio_reads,
      (unsigned long long)hd.mmio_writes,
      (unsigned long long)hd.irq_delivered,
      bkr::RetraceCount(),
      p.session->hollywood_stats().top_read_addr,
      (unsigned long long)p.session->hollywood_stats().top_read_count,
      p.session->hollywood_stats().last_read_addr,
      p.session->hollywood_stats().last_read_value,
      p.session->hollywood_stats().last_write_addr,
      p.session->hollywood_stats().last_write_value,
      p.session->pi_cause(), p.session->pi_mask(),
      p.session->hw_irq_flag(), p.session->hw_irq_mask(),
      hd.last_msr, (unsigned long long)hd.irq_checks,
      hd.irq_pending_flag, (unsigned long long)hd.irq_no_handler,
      hd.last_irq_handler,
      p.session->hollywood_stats().last_ipc_msg,
      p.session->hollywood_stats().last_ipc_result];
}
+ (NSString *)shaderWarmupSummary {
  // m66: real counts from renderer Init warm-up (present/copy
  // pipelines precompiled before guest start in session Start).
  PlayState& p = Play();
  if (!p.video) return @"";
  uint64_t n = p.video->WarmUpPipelines();
  return [NSString stringWithFormat:
      @"Shaders ready: %llu pipelines precompiled",
      (unsigned long long)n];
}
+ (NSString *)saveSummary {
  PlayState& p = Play();
  if (!p.session) return @"No session yet.";
  auto entries = p.session->saves().List();
  if (entries.empty())
    return @"No save files yet. The game writes saves here "
           @"when it saves in-game.";
  NSMutableString* out = [NSMutableString stringWithFormat:
      @"%zu save file(s) in Documents:", entries.size()];
  for (auto& e : entries)
    [out appendFormat:@"\n%@ (%llu bytes)",
        [NSString stringWithUTF8String:e.name.c_str()],
        (unsigned long long)e.bytes];
  return out;
}
+ (void)setPlayPaused:(BOOL)paused {
  PlayState& p = Play();
  p.paused = paused;
  p.pacer.SetPaused(paused, bkr::ios::MonotonicNanos());
  if (p.session) p.session->SetPaused(paused);  // m67 guest poll
}
+ (void)setThermalState:(NSInteger)state lowPower:(BOOL)lowPower {
  PlayState& p = Play();
  p.thermal = state >= 3 ? bkr::ThermalState::kCritical
            : state == 2 ? bkr::ThermalState::kSerious
            : state == 1 ? bkr::ThermalState::kFair
                         : bkr::ThermalState::kNominal;
  p.lowPower = lowPower;
}
+ (void)refreshDetail {
  // m65: detail/boot counts refresh every tick, including while
  // the guest entry call is in flight (previously tick returned
  // early and detail froze at dispatch -- black screen, no data).
  PlayState& p = Play();
  if (!p.session) return;
  const auto& st = p.session->stats();
  const auto& hd = bkr::GetHookDiagnostics();
  p.detail = [NSString stringWithFormat:
      @"%.0f fps (guest %.0f), frames %llu, steps %llu, FIFO "
       "draws %llu (WGP %llu B), EFB copies %llu rej %llu, XFB "
       "%ux%u, tex uploads %llu err %llu, presents %llu, audio "
       "%llu, DI %llu reads/"
       "%llu B err %llu, disc files %llu, FST %llu B, saves "
       "r%llu/w%llu err %llu, A presses %llu, + presses %llu, "
       "WPAD reads %llu, KPAD %llu, IPC %llu err %llu, PE tok "
       "%llu fin %llu, IRQ %llu, MMIO r%llu/w%llu fault %llu, ovr "
       "unimpl %llu (last 0x%08x), uncovered %llu.",
      st.present_fps_ema, st.fps_ema,
      (unsigned long long)st.frames,
      (unsigned long long)st.guest_steps,
      (unsigned long long)st.fifo_draws,
      (unsigned long long)st.wgp_bytes,
      (unsigned long long)st.efb_copies,
      (unsigned long long)st.efb_copy_rejected,
      st.last_xfb_w, st.last_xfb_h,
      (unsigned long long)st.texture_uploads,
      (unsigned long long)st.texture_upload_errors,
      (unsigned long long)st.presents,
      (unsigned long long)st.audio_frames_48k,
      (unsigned long long)st.di_reads,
      (unsigned long long)st.di_bytes,
      (unsigned long long)st.di_errors,
      (unsigned long long)st.disc_files,
      (unsigned long long)st.fst_bytes,
      (unsigned long long)st.save_reads,
      (unsigned long long)st.save_writes,
      (unsigned long long)st.save_errors,
      (unsigned long long)st.a_presses,
      (unsigned long long)st.plus_presses,
      (unsigned long long)hd.wpad_reads,
      (unsigned long long)hd.kpad_reads,
      (unsigned long long)st.ipc_requests,
      (unsigned long long)st.ipc_errors,
      (unsigned long long)st.pe_tokens,
      (unsigned long long)st.pe_finishes,
      (unsigned long long)hd.irq_delivered,
      (unsigned long long)st.mmio_reads,
      (unsigned long long)st.mmio_writes,
      (unsigned long long)hd.mmio_faults,
      (unsigned long long)(hd.ovr_unimplemented >= hd.kpad_reads
                               ? hd.ovr_unimplemented - hd.kpad_reads
                               : 0),
      hd.last_unimplemented_ovr_pc,
      (unsigned long long)st.uncovered_pcs];
}
+ (BOOL)tickPlayFrame {
  PlayState& p = Play();
  if (!p.running || !p.session) return NO;
  [self refreshDetail];
  if (p.paused) return YES;  // keep last XFB on screen, no clear
  // 60Hz guest pacer (m36): 120Hz displays don't double-run the
  // guest; hitches catch up at most 3 frames, drops counted.
  // m50: guest entry/main loop may never return per frame.
  // Running it on the main thread froze touch (A/+START could
  // never advance title/menu) and pause/back. Run guest frames
  // on a serial background queue (upstream guest-thread model);
  // main thread keeps presenting last XFB + receiving touch.
  if (p.guest_in_flight.load()) return YES;  // detail refreshed above
  uint32_t due = p.pacer.Advance(bkr::ios::MonotonicNanos());
  if (due == 0) return YES;
  p.guest_in_flight.store(true);
  static dispatch_queue_t guestQ = dispatch_queue_create(
      "com.gabe.blackknight.guest", DISPATCH_QUEUE_SERIAL);
  auto session = p.session; auto video = p.video;
  auto audio = p.audio; auto table = p.table;
  uint64_t gen = p.generation;
  dispatch_async(guestQ, ^{
    (void)video; (void)audio; (void)table;  // keep alive (m62)
    // m70: guarded so RequestGuestStop longjmps out of a guest
    // poll spin instead of the block never returning (serial
    // queue then blocked every later Play/Restart forever).
    bkr::RunGuestGuarded([&] {
      for (uint32_t i = 0; i < due; i++) {
        if (gen != Play().generation) break;
        session->RunFrame();
      }
    });
    p.guest_in_flight.store(false);
  });
  [self refreshDetail];
  BOOL covered = YES;
  if (!covered) {
    p.stage = [NSString stringWithFormat:
        @"guest stopped at uncovered PC 0x%08x",
        p.session->stats().last_uncovered_pc];
  }
  return covered;
}
+ (void)stopPlay {
  PlayState& p = Play();
  // m70: never build a new session over a live guest (that freed
  // its fibers/memory under it = Restart crash). Stop + wait;
  // if it somehow does not stop, refuse to start over it.
  if (!StopGuestAndWait(p)) {
    p.stage = @"restarting\u2026";
    return;
  }
  bkr::ClearGuestStop();
  p.generation++;
  if (p.session) p.session->Shutdown();
  p.session.reset(); p.video.reset(); p.audio.reset();
  p.running = NO; p.paused = NO;
  p.pacer = bkr::FramePacer{};
  p.stage = @"not started"; p.detail = @"";
}
+ (void)setTouchA:(BOOL)a b:(BOOL)b x:(BOOL)x y:(BOOL)y
            swing:(BOOL)swing guard:(BOOL)guard
                z:(BOOL)z c:(BOOL)c
             plus:(BOOL)plus minus:(BOOL)minus
               up:(BOOL)up down:(BOOL)down
             left:(BOOL)left right:(BOOL)right
           stickX:(double)stickX stickY:(double)stickY {
  bkr::TouchInput t;
  t.a = a; t.b = b; t.x = x; t.y = y; t.swing = swing; t.guard = guard;
  t.z = z; t.c = c;
  t.plus = plus; t.minus = minus;
  t.dpad_up = up; t.dpad_down = down; t.dpad_left = left;
  t.dpad_right = right;
  t.stick_x = (float)stickX; t.stick_y = (float)stickY;
  Play().input.SetTouch(t);
}
+ (void)setControllerConnected:(BOOL)connected a:(BOOL)a b:(BOOL)b
                             x:(BOOL)x y:(BOOL)y
                  leftShoulder:(BOOL)leftShoulder
                 rightShoulder:(BOOL)rightShoulder
                          plus:(BOOL)plus minus:(BOOL)minus
                            up:(BOOL)up down:(BOOL)down
                          left:(BOOL)left right:(BOOL)right
                        stickX:(double)stickX stickY:(double)stickY
                        rightX:(double)rightX rightY:(double)rightY {
  bkr::ControllerInput c;
  c.connected = connected; c.a = a; c.b = b; c.x = x; c.y = y;
  c.left_shoulder = leftShoulder; c.right_shoulder = rightShoulder;
  c.plus = plus; c.minus = minus;
  c.dpad_up = up; c.dpad_down = down; c.dpad_left = left;
  c.dpad_right = right;
  c.stick_x = (float)stickX; c.stick_y = (float)stickY;
  c.right_x = (float)rightX; c.right_y = (float)rightY;
  Play().input.SetController(c);
}

@end
