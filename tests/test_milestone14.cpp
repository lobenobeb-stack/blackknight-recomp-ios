// Milestone 14: TEV-order decode (BP 0x28-0x2F) in Gabe's WiiNative
// gx_metal, wired through vertex_loader so each TEV stage binds its
// real texmap/texcoord. Synthetic only, no game data.
#include <cassert>
#include <cstdio>
#include "gx/vertex_loader.h"
using namespace bkr;
static uint32_t Order(unsigned map, unsigned coord, bool en, unsigned chan) {
  return map | (coord << 3) | ((en ? 1u : 0u) << 6) | (chan << 7);
}
int main() {
  // All 16 stages: two per BP reg, 12 bits each, odd stage <<12.
  gx_fifo_state st{};
  st.bp[0x00] = 15u << 10;  // stage_count 16
  for (unsigned s = 0; s < 16; s++) {
    uint32_t o = Order(s % 8, (s * 3) % 8, s % 2 == 0, s % 8);
    st.bp[0x28 + s / 2] |= o << ((s & 1) ? 12 : 0);
  }
  gx_tev_config cfg;
  assert(gx_tev_config_from_state(&st, &cfg) == 0);
  assert(cfg.stage_count == 16);
  for (unsigned s = 0; s < 16; s++) {
    assert(cfg.stages[s].texmap == s % 8);
    assert(cfg.stages[s].texcoord == (s * 3) % 8);
    assert(cfg.stages[s].tex_enable == (s % 2 == 0));
    assert(cfg.stages[s].color_channel == s % 8);
  }
  // Canonical single stage: map0/coord0/enabled/chan0 = 0x40.
  gx_fifo_state one{}; one.bp[0x28] = 0x40;
  assert(gx_tev_config_from_state(&one, &cfg) == 0);
  assert(cfg.stage_count == 1 && cfg.stages[0].tex_enable);
  assert(cfg.stages[0].texmap == 0 && cfg.stages[0].texcoord == 0);

  // Vertex loader: 3 stages referencing maps 2/5/2, coords 0/1/0;
  // stage1 reads TEXC but tex_enable=0 (counted, not faked).
  gx_draw_record rec{}; rec.vertex_count = 3;
  rec.state.bp[0x00] = 2u << 10;  // 3 stages
  rec.state.bp[0x28] = Order(2, 0, true, 0) |
                       (Order(5, 1, false, 7) << 12);
  rec.state.bp[0x29] = Order(2, 0, true, 1);
  // Stage1 color_d = TEXC (8) at shift 0 of BP 0xC2.
  rec.state.bp[0xc2] = 8;
  gx_metal_vertex verts[3] = {};
  for (auto& v : verts) { v.position[3] = 1; v.color[3] = 1; }
  DrawCmd out; VertexLoaderStats vs;
  assert(ConvertDrawRecord(rec, verts, 3, out, vs));
  assert(out.tev.size() == 3);
  assert(out.tev[0].texture == 2 && out.tev[0].texcoord == 0);
  assert(out.tev[1].texture == 5 && out.tev[1].texcoord == 1);
  assert(out.tev[2].texture == 2 && out.tev[2].texcoord == 0);
  assert(vs.tev_order_applied == 2);
  assert(vs.tev_tex_disabled == 1);
  assert(vs.tev_texcoord_aliased == 1);  // coord1 aliases uv0, counted
  assert(out.ps.texture_count == 3);
  std::printf("milestone14 ok\n");
  return 0;
}
