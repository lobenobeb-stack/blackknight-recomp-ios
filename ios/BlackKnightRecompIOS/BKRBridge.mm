#import "BKRBridge.h"
#include "cpu/cpu_context.h"
#include "gx/msl_emitter.h"
#include "kernel/guest_memory.h"
#include "region.h"
#include "gx/efb_xfb_metal.h"
#include "platform/launcher_settings.h"
#include "gx/vertex_loader.h"
#include "kernel/boot_hle.h"
#include "gx/texture_execution.h"
#include "audio/ai_dma.h"
#include "audio/ax_pipeline.h"
#include "kernel/generated_manifest.h"
#include "cpu/generated_link.h"
#include "kernel/runtime_session.h"
#include "kernel/dol_loader.h"
#include <vector>
#include "cpu/ppc_context_bridge.h"
#include "gx/metal_renderer.h"
#include "audio/audio_out_ios.h"
#include "input/controller_pad.h"
#include "ios/save_container.h"
#include "platform/ios/ios_platform.h"
#include <memory>

@implementation BKRBridge

+ (NSString *)statusSummary {
  return [NSString stringWithFormat:
      @"BlackKnightRecomp iOS spike (milestone 33). Region %s. "
       "Generated functions linked: %zu (0 = placeholder, no game code). "
       "Not playable yet.",
      bkr::kGameId, bkr::GeneratedDispatch().size()];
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
  if (!bkr::IsSafeSaveName("save.bin") || bkr::IsSafeSaveName("../x"))
    return NO;
  return YES;
}

// ---- Play session (m28) -------------------------------------------
namespace {
struct PlayState {
  std::unique_ptr<bkr::IVideoBackend> video;
  std::unique_ptr<bkr::IAudioOut> audio;
  bkr::MergedInputSource input;
  std::unique_ptr<bkr::RuntimeSession> session;
  bkr::DispatchTable table;
  NSInteger scale = 1;
  BOOL native60 = NO;
  BOOL running = NO;
  NSString* stage = @"not started";
  NSString* detail = @"";
};
PlayState& Play() { static PlayState p; return p; }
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

+ (void)configurePlayWithScale:(NSInteger)scale native60:(BOOL)native60 {
  Play().scale = scale == 2 ? 2 : 1;
  Play().native60 = native60;
}
+ (NSString *)attachLayer:(id)layer {
  PlayState& p = Play();
  if (p.running) return p.stage;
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
  const bkr::GeneratedModule& mod = bkr::GeneratedModuleInfo();
  p.table = bkr::DispatchTable();
  bkr::BuildDispatch(mod, p.table);
  p.video.reset(bkr::CreateMetalRenderer());
  p.audio.reset(bkr::CreateIosAudioOut());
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
  p.session.reset(new bkr::RuntimeSession(plat, cfg));
  // m33: real DOL bytes from injected GameData (never imported).
  NSData* dol = [NSData dataWithContentsOfFile:
      [gd stringByAppendingPathComponent:@"main.dol"]];
  bkr::BootStage stage = p.session->Start(
      data, gen, mod, p.table, (__bridge void*)layer,
      (const uint8_t*)dol.bytes, dol.length);
  p.running = stage == bkr::BootStage::kReadyToBoot;
  p.stage = StageName(stage);
  // Honest next-step detail (m32): counts only, never file contents.
  if (stage == bkr::BootStage::kNoGeneratedCode) {
    p.detail = [NSString stringWithFormat:
        @"Game data inside: %zu files. Manifest functions: %llu. "
         "Linked generated functions: %zu (placeholder build). "
         "Next: private Mac build linking your generated code + "
         "adapter, then inject GameData/artwork and SideStore again. "
         "Standalone native port -- no emulator, no ISO importer.",
        data.files.size(), (unsigned long long)gen.function_count,
        p.table.size()];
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
        st.entry_pc, p.table.size(), st.dol_text_sections,
        st.dol_data_sections, (unsigned long long)st.dol_bytes_loaded,
        (unsigned long long)st.dol_bss_bytes];
  } else {
    p.detail = @"";
  }
  return p.stage;
}
+ (NSString *)playStatusSummary { return Play().stage; }
+ (NSString *)playDetailSummary { return Play().detail; }
+ (BOOL)tickPlayFrame {
  PlayState& p = Play();
  if (!p.running || !p.session) return NO;
  BOOL covered = p.session->RunFrame() ? YES : NO;
  const auto& st = p.session->stats();
  p.detail = [NSString stringWithFormat:
      @"frames %llu, guest steps %llu, FIFO draws %llu, "
       "audio frames %llu, presents %llu, uncovered %llu.",
      (unsigned long long)st.frames,
      (unsigned long long)st.guest_steps,
      (unsigned long long)st.fifo_draws,
      (unsigned long long)st.audio_frames_48k,
      (unsigned long long)st.presents,
      (unsigned long long)st.uncovered_pcs];
  if (!covered) {
    p.stage = [NSString stringWithFormat:
        @"guest stopped at uncovered PC 0x%08x",
        p.session->stats().last_uncovered_pc];
  }
  return covered;
}
+ (void)stopPlay {
  PlayState& p = Play();
  if (p.session) p.session->Shutdown();
  p.session.reset(); p.video.reset(); p.audio.reset();
  p.running = NO; p.stage = @"not started"; p.detail = @"";
}
+ (void)setTouchA:(BOOL)a b:(BOOL)b x:(BOOL)x y:(BOOL)y
            swing:(BOOL)swing guard:(BOOL)guard
           stickX:(double)stickX stickY:(double)stickY {
  bkr::TouchInput t;
  t.a = a; t.b = b; t.x = x; t.y = y; t.swing = swing; t.guard = guard;
  t.stick_x = (float)stickX; t.stick_y = (float)stickY;
  Play().input.SetTouch(t);
}
+ (void)setControllerConnected:(BOOL)connected a:(BOOL)a b:(BOOL)b
                             x:(BOOL)x y:(BOOL)y
                  leftShoulder:(BOOL)leftShoulder
                 rightShoulder:(BOOL)rightShoulder
                        stickX:(double)stickX stickY:(double)stickY
                        rightX:(double)rightX rightY:(double)rightY {
  bkr::ControllerInput c;
  c.connected = connected; c.a = a; c.b = b; c.x = x; c.y = y;
  c.left_shoulder = leftShoulder; c.right_shoulder = rightShoulder;
  c.stick_x = (float)stickX; c.stick_y = (float)stickY;
  c.right_x = (float)rightX; c.right_y = (float)rightY;
  Play().input.SetController(c);
}

@end
