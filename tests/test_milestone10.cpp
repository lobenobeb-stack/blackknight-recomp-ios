// Milestone 10: vertex loader -> Metal encoder queue + HLE-OS/boot
// seams. Synthetic records only; no game data, no ISO importer.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "gx/vertex_loader.h"
#include "kernel/boot_hle.h"
int main() {
  // Transformed triangle (GX clip space z in [-w,0]).
  gx_metal_vertex verts[6] = {};
  const float pos[3][4] = {{-0.5f,-0.5f,-0.5f,1},{0.5f,-0.5f,-0.5f,1},
                           {0,0.5f,-0.25f,1}};
  for (int i = 0; i < 3; i++) {
    std::memcpy(verts[i].position, pos[i], sizeof pos[i]);
    verts[i].color[0] = 1; verts[i].color[3] = 1;
    verts[i].uv[0] = 0.25f; verts[i].uv[1] = 0.75f;
  }
  gx_draw_record rec{};
  rec.vertex_start = 0; rec.vertex_count = 3; rec.primitive = 1;
  rec.state.bp[0xF3] = 0x3F0000;  // alpha always AND always
  // TEV stage0 color: a=TEXC(8)<<12 b=RASC(10)<<8 c=ZERO d=ZERO,
  // clamp bit19; alpha env at 0xC1: a=TEXA(4)<<13? fields a13 b10 c7 d4.
  rec.state.bp[0xC0] = (8u << 12) | (10u << 8) | (1u << 19);
  rec.state.bp[0xC1] = (4u << 13) | (5u << 10) | (1u << 19);
  rec.state.tex0_valid = 1; rec.state.tex0_address = 0x12345000;
  rec.state.tex0_format = 6;
  bkr::DrawQueue q; bkr::VertexLoaderStats st;
  assert(bkr::LoadDraws(&rec, 1, verts, 3, q, st) == 1);
  assert(q.size() == 1 && q.total_vertices() == 3);
  const bkr::DrawCmd& c = q.cmds()[0];
  assert(c.prim == bkr::Primitive::kTriangles && c.vertex_count == 3);
  assert(std::fabs(c.vertices[0].pos[2] - 0.5f) < 1e-6);   // z+w remap
  assert(std::fabs(c.vertices[2].pos[2] - 0.75f) < 1e-6);
  assert(c.vertices[0].uv[0] == 0.25f && c.vertices[0].color[0] == 1);
  assert(c.ps.tev_stages == 1 && c.tev.size() == 1);
  assert(c.tev[0].color_a == bkr::TevColorIn::kTex);
  assert(c.tev[0].color_b == bkr::TevColorIn::kRas);
  assert(c.tev[0].alpha_a == bkr::TevAlphaIn::kTex);
  assert(!c.ps.alpha_test);  // always/always = off, honestly
  assert(c.texture_id == ((uint64_t)0x12345000 << 32 | 6));
  assert(st.draws_out == 1 && st.vertices_out == 3);
  // MSL for converted stage links (emitter accepts mapped inputs).
  std::string fs = bkr::EmitFragmentMSL(c.vs, c.ps, c.tev);
  assert(fs.find("mix(a, b, c)") != std::string::npos);
  // Bad range + non-finite triangle drop counted, never encoded.
  gx_draw_record bad = rec; bad.vertex_start = 2; bad.vertex_count = 3;
  bkr::DrawQueue q2;
  assert(bkr::LoadDraws(&bad, 1, verts, 3, q2, st) == 0);
  assert(st.dropped_bad_range == 1 && q2.size() == 0);
  verts[1].position[0] = NAN;
  assert(bkr::LoadDraws(&rec, 1, verts, 3, q2, st) == 0);
  assert(st.dropped_nonfinite_triangles == 1);
  verts[1].position[0] = 0.5f;
  // Alpha logic representable: AND greater-equal ref 128 / always.
  rec.state.bp[0xF3] = 128u | (6u << 16) | (7u << 19);
  bkr::DrawQueue q3;
  assert(bkr::LoadDraws(&rec, 1, verts, 3, q3, st) == 1);
  assert(q3.cmds()[0].ps.alpha_test);
  assert(q3.cmds()[0].ps.alpha_func == bkr::AlphaFunc::kGreaterEqual);
  assert(std::fabs(q3.cmds()[0].ps.alpha_ref - 128 / 255.0f) < 1e-6);
  // XOR logic is unrepresentable: counted, not faked.
  rec.state.bp[0xF3] = 128u | (6u << 16) | (6u << 19) | (2u << 22);
  bkr::DrawQueue q4;
  assert(bkr::LoadDraws(&rec, 1, verts, 3, q4, st) == 1);
  assert(st.unsupported_alpha_logic == 1);
  // FIFO chunk wiring through Gabe's gx_metal_submit_draws: NOP chunk
  // yields zero draws honestly; null state fails.
  gx_fifo_state state; gx_fifo_state_init(&state);
  uint8_t nop[4] = {0, 0, 0, 0};
  bkr::DrawQueue q5; std::vector<gx_vertex> scratch;
  std::vector<gx_metal_vertex> xf; std::vector<gx_draw_record> recs;
  gx_metal_draw draw{}; bkr::VertexLoaderStats st5;
  assert(bkr::SubmitFifoChunk(&state, nop, 4, q5, scratch, xf, recs,
                              draw, st5));
  assert(q5.size() == 0 && draw.draws == 0);
  assert(!bkr::SubmitFifoChunk(nullptr, nop, 4, q5, scratch, xf, recs,
                               draw, st5));
  gx_fifo_state_free(&state);
  // Boot seam: KartPad model, no ISO importer.
  bkr::InjectionManifest m;
  assert(bkr::EvaluateBoot(m, 0, 0x80003000) ==
         bkr::BootStage::kNoPrivateData);
  m.game_id = "RENE8P"; m.files = {"GameData/main.dol"};
  m.total_bytes = 7569568;
  assert(bkr::EvaluateBoot(m, 0, 0x80003000) ==
         bkr::BootStage::kNoGeneratedCode);
  assert(bkr::EvaluateBoot(m, 30000, 0x80003001) ==
         bkr::BootStage::kBadEntry);
  assert(bkr::EvaluateBoot(m, 30000, 0x80003000) ==
         bkr::BootStage::kReadyToBoot);
  m.game_id = "RENP8P";
  assert(bkr::EvaluateBoot(m, 30000, 0x80003000) ==
         bkr::BootStage::kManifestInvalid);
  // HLE traps: WPAD handler serviced -> return to LR; no-handler and
  // handler-failure are honest, generated fallback via StepGuest.
  bkr::HleTrapRegistry hle;
  hle.RegisterWpadTraps([](bkr::CpuContext& ctx) {
    ctx.gpr[3] = 0; return true;
  });
  bkr::CpuContext ctx; ctx.pc = 0x803D3750; ctx.lr = 0x80004000;
  bkr::DispatchTable gen;
  assert(bkr::StepGuest(ctx, hle, gen));
  assert(ctx.pc == 0x80004000 && ctx.gpr[3] == 0 && hle.hits() == 1);
  ctx.pc = 0x80005000;
  assert(!bkr::StepGuest(ctx, hle, gen));  // uncovered: no silent skip
  gen.Register(0x80005000, [](bkr::CpuContext& c) { c.pc += 4; });
  assert(bkr::StepGuest(ctx, hle, gen) && ctx.pc == 0x80005004);
  bkr::HleTrapRegistry bare;
  bare.Register(0x80006000, bkr::HleKind::kIos, nullptr);
  ctx.pc = 0x80006000;
  assert(bare.Dispatch(ctx) == bkr::HleResult::kNoHandler);
  puts("milestone10 ok"); return 0;
}
