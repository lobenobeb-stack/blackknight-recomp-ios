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

@implementation BKRBridge

+ (NSString *)statusSummary {
  return [NSString stringWithFormat:
      @"BlackKnightRecomp iOS spike (milestone 12). Region %s. "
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
  bp[0x80] = (1 << 4) | (5 << 5);  // mag linear, min lin_mip_lin
  bp[0x88] = (64 - 1) | ((64 - 1) << 10) | (6u << 20);
  bp[0x94] = 0x8000 >> 5;
  auto bp_plan = bkr::PlanTextureUploadBp(bp, 0);
  if (!bp_plan.valid || !bp_plan.filter_decoded ||
      bp_plan.mip_levels != 7) return NO;
  auto chain = bkr::PlanMipChain(bp_plan);
  if (chain.size() != 7) return NO;
  bkr::IndirectStage ind; ind.has_matrix = true;
  float iuv[2] = {0, 0}; float itexel[4] = {1, 1, 0, 1};
  bkr::IndirectStats ist;
  if (!bkr::ApplyIndirectMatrix(ind, iuv, itexel, ist)) return NO;
  if (!bkr::PackIndirect(ind).valid) return NO;
  return YES;
}

@end
