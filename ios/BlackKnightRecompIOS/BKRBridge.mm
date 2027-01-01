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

@implementation BKRBridge

+ (NSString *)statusSummary {
  return [NSString stringWithFormat:
      @"BlackKnightRecomp iOS spike (milestone 24). Region %s. "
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
  if (!ph.placeholder || ph.function_count != 0) return NO;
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
  return YES;
}

@end
