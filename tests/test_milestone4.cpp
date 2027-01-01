// Milestone 4 regression tests: TEV combiner emitter, index expansion,
// touch-pad mapping, audio ring, hardened validation/memory edges.
#include <cassert>
#include <cstdio>
#include <cstring>
#include "audio/audio_ring.h"
#include "gx/fifo_decoder.h"
#include "gx/metal_mvp.h"
#include "gx/texture_decode.h"
#include "gx/msl_emitter.h"
#include "input/touch_pad.h"
#include "ios/private_injection.h"
#include "kernel/guest_memory.h"
#include "region.h"
using namespace bkr;
static bool Has(const std::string& s, const char* sub) {
  return s.find(sub) != std::string::npos;
}
int main() {
  // TEV: explicit stage with sub op, bias, scale, konst, alpha compare.
  {
    VSKey vs; vs.texcoord_count = 2; vs.fog = true;
    PSKey ps; ps.tev_stages = 2; ps.texture_count = 2; ps.fog = true;
    ps.alpha_test = true; ps.alpha_func = AlphaFunc::kGreater;
    ps.alpha_ref = 0.25f;
    TevStage s0;  // default tex*ras modulation
    TevStage s1;
    s1.color_a = TevColorIn::kPrev; s1.color_b = TevColorIn::kKonst;
    s1.color_c = TevColorIn::kHalf; s1.color_d = TevColorIn::kC0;
    s1.color_op = TevOp::kSub; s1.color_bias = TevBias::kAddHalf;
    s1.color_scale = TevScale::k2; s1.texcoord = 1; s1.texture = 1;
    s1.alpha_a = TevAlphaIn::kPrev; s1.alpha_b = TevAlphaIn::kKonst;
    s1.alpha_c = TevAlphaIn::kRas; s1.alpha_d = TevAlphaIn::kZero;
    std::string f = EmitFragmentMSL(vs, ps, {s0, s1});
    assert(Has(f, "tex1.sample(smp1, in.uv1)"));
    assert(Has(f, "uni.konst.rgb"));
    assert(Has(f, "uni.tev_c0.rgb"));
    assert(Has(f, "float3(0.5)"));
    assert(Has(f, "- mix(a, b, c) + 0.5) * 2.0"));
    assert(Has(f, "if (!(prev.a > 0.250000)) discard_fragment();"));
    assert(Has(f, "mix(uni.fog_color.rgb, prev.rgb, in.fog_factor)"));
    assert(Has(f, "float2 uv1;"));  // VSOut matches vertex key
    // Alpha always = no discard; never = unconditional discard.
    PSKey pa = ps; pa.alpha_func = AlphaFunc::kAlways;
    assert(!Has(EmitFragmentMSL(vs, pa, {}), "discard_fragment"));
    pa.alpha_func = AlphaFunc::kNever;
    assert(Has(EmitFragmentMSL(vs, pa, {}), "if (true) discard_fragment();"));
    // Zero texcoords/textures still emits linkable shader.
    VSKey vz; vz.texcoord_count = 0;
    PSKey pz; pz.texture_count = 0;
    std::string fz = EmitFragmentMSL(vz, pz, {});
    assert(Has(fz, "float4 texel0 = float4(1.0);"));
    assert(!Has(fz, "uv0"));
  }
  // Index expansion: strip winding, quads, lines, base offset.
  {
    auto strip = ExpandIndices(Primitive::kTriangleStrip, 5, 10);
    assert((strip == std::vector<uint32_t>{10,11,12, 12,11,13, 12,13,14}));
    auto quads = ExpandIndices(Primitive::kQuads, 8);
    assert((quads == std::vector<uint32_t>{0,1,2, 0,2,3, 4,5,6, 4,6,7}));
    auto lines = ExpandIndices(Primitive::kLines, 5);
    assert((lines == std::vector<uint32_t>{0,1, 2,3}));
    assert(ExpandIndices(Primitive::kTriangles, 2).empty());
    // Pipeline key distinguishes alpha ref/func (cache correctness).
    DrawCmd a; a.vertex_count = 3; a.ps.alpha_test = true; a.ps.alpha_ref = 0.5f;
    DrawCmd b = a; b.ps.alpha_ref = 0.25f;
    DrawQueue q; q.Push(a); q.Push(b); q.Push(a);
    assert(q.distinct_pipelines() == 2);
    PipelineCache cache(0);
    bool comp = false;
    assert(cache.Get(KeyFor(a), &comp) == 0 && comp);  // zero-capacity safe
    // PlannedDraw carries vertices flag.
    DrawCmd c; c.vertex_count = 3; c.vertices.resize(3);
    DrawQueue q2; q2.Push(c); q2.Push(a);
    PipelineCache cache2;
    auto plan = PlanFrame(q2, cache2);
    assert(plan.size() == 2 && plan[0].has_vertices && !plan[1].has_vertices);
    // Ring overflow guard.
    RingBuffer ring(512);
    assert(ring.Alloc(SIZE_MAX) == SIZE_MAX);
    assert(ring.Alloc(512) == 0);
    assert(ring.Alloc(1) == SIZE_MAX);
  }
  // Touch pad: buttons, guard->B, deadzone, magnitude clamp, swing pulse.
  {
    MotionSynth motion;
    TouchInput t; t.a = true; t.guard = true; t.x = true; t.plus = true;
    t.stick_x = 0.05f; t.stick_y = 0.0f;  // inside deadzone
    PadState p = TouchToPad(t, motion);
    assert(p.buttons == (kBtnA | kBtnB | kBtn1 | kBtnPlus));
    assert(p.stick_x == 0.0f && p.stick_y == 0.0f);
    t = TouchInput{}; t.stick_x = 1.0f; t.stick_y = 1.0f; t.swing = true;
    p = TouchToPad(t, motion);
    float mag = p.stick_x * p.stick_x + p.stick_y * p.stick_y;
    assert(mag <= 1.001f && p.stick_x > 0.6f);
    assert(p.accel_x > 1.5f);  // swing pulse applied
    auto s = PackWpad(p, 0);
    assert(s.connected && s.nunchuk);
  }
  // Audio ring: wrap, underrun silence, overrun drops oldest.
  {
    AudioRing ring(8);
    int16_t in[16], out[16];
    for (int i = 0; i < 8; i++) { in[i*2] = (int16_t)i; in[i*2+1] = (int16_t)-i; }
    assert(ring.Push(in, 8) == 8);
    assert(ring.Pull(out, 4) == 4 && out[0] == 0 && out[6] == 3);
    assert(ring.Push(in, 4) == 4);  // wraps
    assert(ring.Pull(out, 8) == 8 && out[0] == 4 && out[8] == 0);
    std::memset(out, 0x7f, sizeof(out));
    assert(ring.Pull(out, 4) == 0 && out[0] == 0 && out[7] == 0);
    assert(ring.underrun_frames() == 4);
    assert(ring.Push(in, 8) == 8);
    // m63 SPSC: producer never writes read_; overrun drops the
    // incoming tail (queued oldest audio is preserved).
    assert(ring.Push(in, 8) == 0);
    assert(ring.dropped_frames() == 8);
    assert(ring.available() == 8);
    assert(ring.Pull(out, 8) == 8 && out[0] == 0 && out[14] == 7);
  }
  // Hardened validation + memory edges.
  {
    assert(IsSupportedGameId("RENE8P"));
    assert(!IsSupportedGameId("RENE8PX"));
    assert(!IsSupportedGameId("RENP8P"));
    InjectionManifest m; m.game_id = "RENE8P"; m.total_bytes = 10;
    m.files = {"GameData/main.dol", "a\\b.bin"};
    assert(ValidateManifest(m) == InjectionError::kUnsafePath);
    m.files = {"GameData/main.dol", "C:/evil.bin"};
    assert(ValidateManifest(m) == InjectionError::kUnsafePath);
    m.files = {"GameData/main.dol", "data//x.bin"};
    assert(ValidateManifest(m) == InjectionError::kUnsafePath);
    m.files = {"GameData/main.dol", "data/x.bin"};
    assert(ValidateManifest(m) == InjectionError::kOk);
    GuestMemory mem;
    assert(mem.st32(0x80000000u, 0x11223344u));
    // st64 crossing MEM1 end faults with no partial write.
    uint32_t before = 0;
    assert(mem.ld32(24u*1024*1024 - 4, before));
    assert(!mem.st64(24u*1024*1024 - 4, 0xAABBCCDDEEFF0011ull));
    uint32_t after = 0;
    assert(mem.ld32(24u*1024*1024 - 4, after) && after == before);
    assert(!mem.valid_range(0x80000000u, SIZE_MAX));
  }
  // Audit fixes: strict guest segments, GX tile geometry, FIFO VAT bits.
  {
    assert(CanonAddr(0x40000000u) == UINT32_MAX);  // no spurious MEM1 alias
    assert(CanonAddr(0x50000000u) == UINT32_MAX);
    assert(CanonAddr(0x90000000u) == kMem2Offset);  // MEM2 cached alias
    assert(CanonAddr(0xD0000000u) == kMem2Offset);  // MEM2 uncached alias
    assert(TexTileW(TexFormat::kI4) == 8 && TexTileH(TexFormat::kI4) == 8);
    assert(TexTileW(TexFormat::kI8) == 8 && TexTileH(TexFormat::kI8) == 4);
    assert(TexTileW(TexFormat::kIA4) == 8 && TexTileH(TexFormat::kIA4) == 4);
    std::vector<uint8_t> out;
    uint8_t i8[32] = {0}; i8[7] = 99;  // x=7,y=0 in 8x4 tile
    assert(DecodeTexture(TexFormat::kI8, i8, sizeof(i8), 8, 4, out));
    assert(out[7 * 4] == 99);
    // Draw opcode 0x91 = triangles + VAT 1 must decode, not desync.
    uint8_t fifo[] = {0x91, 0x00, 0x03, 0x01, 0x00, 0x00};
    DrawQueue q;
    FifoStats s = DecodeFifo(fifo, sizeof(fifo), q);
    assert(s.draws == 1 && s.unknown == 0 && q.size() == 1);
  }
  puts("milestone4 ok");
  return 0;
}
