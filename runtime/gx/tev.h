// GX TEV combiner model (milestone 4). Original, GPL-2.0-only.
// Portable description of one TEV stage, mirroring GX hardware semantics
// (WiiBrew GX_TEV): out = clamp((d + ((1-c)*a + c*b) + bias) * scale)
// computed independently for color (RGB) and alpha. The MSL emitter turns
// this into Metal code; the adapted upstream shadergen will fill these
// structs from BP registers. No game data here.
#pragma once
#include <cstdint>

namespace bkr {

// Color inputs (GX CC_* subset the emitter supports today).
enum class TevColorIn : uint8_t {
  kPrev,        // previous stage output RGB
  kPrevAlpha,   // previous alpha, replicated
  kC0, kC1, kC2,  // TEV color registers (uniform)
  kC0Alpha, kC1Alpha, kC2Alpha,  // register alpha, replicated (GX A0-A2)
  kTex,         // sampled texture RGB (stage texture)
  kTexAlpha,    // sampled texture alpha, replicated
  kRas,         // rasterized (vertex) color RGB
  kRasAlpha,    // rasterized alpha, replicated
  kKonst,       // constant color (uniform, per stage selection folded in)
  kZero,
  kHalf,        // 0.5
  kOne,
};
// Alpha inputs (GX CA_* subset).
enum class TevAlphaIn : uint8_t {
  kPrev, kC0, kC1, kC2, kTex, kRas, kKonst, kZero,
};
enum class TevOp : uint8_t { kAdd, kSub };
enum class TevBias : uint8_t { kNone, kAddHalf, kSubHalf };
enum class TevScale : uint8_t { k1, k2, k4, kHalf };

struct TevStage {
  TevColorIn color_a = TevColorIn::kZero;
  TevColorIn color_b = TevColorIn::kTex;
  TevColorIn color_c = TevColorIn::kRas;
  TevColorIn color_d = TevColorIn::kZero;
  TevOp color_op = TevOp::kAdd;
  TevBias color_bias = TevBias::kNone;
  TevScale color_scale = TevScale::k1;
  bool color_clamp = true;

  TevAlphaIn alpha_a = TevAlphaIn::kZero;
  TevAlphaIn alpha_b = TevAlphaIn::kTex;
  TevAlphaIn alpha_c = TevAlphaIn::kRas;
  TevAlphaIn alpha_d = TevAlphaIn::kZero;
  TevOp alpha_op = TevOp::kAdd;
  TevBias alpha_bias = TevBias::kNone;
  TevScale alpha_scale = TevScale::k1;
  bool alpha_clamp = true;

  uint32_t texcoord = 0;  // which uv set this stage samples
  uint32_t texture = 0;   // which bound texture this stage samples
};

// Default stage = classic texture * rasterized color modulation.
inline TevStage DefaultTevStage() { return TevStage{}; }

}  // namespace bkr
