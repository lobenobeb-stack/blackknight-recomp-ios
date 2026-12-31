#include "msl_emitter.h"
#include <algorithm>
#include <cstdio>

namespace bkr {
namespace {

uint32_t Texcoords(const VSKey& k) { return std::min(k.texcoord_count, 8u); }

std::string FloatLit(float v) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.6f", (double)std::clamp(v, 0.0f, 1.0f));
  return buf;
}

const char* BiasLit(TevBias b) {
  switch (b) {
    case TevBias::kAddHalf: return " + 0.5";
    case TevBias::kSubHalf: return " - 0.5";
    default: return "";
  }
}
const char* ScaleLit(TevScale s) {
  switch (s) {
    case TevScale::k2: return " * 2.0";
    case TevScale::k4: return " * 4.0";
    case TevScale::kHalf: return " * 0.5";
    default: return "";
  }
}

// `tex` is the stage's sampled float4 variable name.
std::string ColorIn(TevColorIn in, const std::string& tex) {
  switch (in) {
    case TevColorIn::kPrev: return "prev.rgb";
    case TevColorIn::kPrevAlpha: return "float3(prev.a)";
    case TevColorIn::kC0: return "uni.tev_c0.rgb";
    case TevColorIn::kC1: return "uni.tev_c1.rgb";
    case TevColorIn::kC2: return "uni.tev_c2.rgb";
    case TevColorIn::kC0Alpha: return "float3(uni.tev_c0.a)";
    case TevColorIn::kC1Alpha: return "float3(uni.tev_c1.a)";
    case TevColorIn::kC2Alpha: return "float3(uni.tev_c2.a)";
    case TevColorIn::kTex: return tex + ".rgb";
    case TevColorIn::kTexAlpha: return "float3(" + tex + ".a)";
    case TevColorIn::kRas: return "in.color.rgb";
    case TevColorIn::kRasAlpha: return "float3(in.color.a)";
    case TevColorIn::kKonst: return "uni.konst.rgb";
    case TevColorIn::kZero: return "float3(0.0)";
    case TevColorIn::kHalf: return "float3(0.5)";
    case TevColorIn::kOne: return "float3(1.0)";
  }
  return "float3(0.0)";
}
std::string AlphaIn(TevAlphaIn in, const std::string& tex) {
  switch (in) {
    case TevAlphaIn::kPrev: return "prev.a";
    case TevAlphaIn::kC0: return "uni.tev_c0.a";
    case TevAlphaIn::kC1: return "uni.tev_c1.a";
    case TevAlphaIn::kC2: return "uni.tev_c2.a";
    case TevAlphaIn::kTex: return tex + ".a";
    case TevAlphaIn::kRas: return "in.color.a";
    case TevAlphaIn::kKonst: return "uni.konst.a";
    case TevAlphaIn::kZero: return "0.0";
  }
  return "0.0";
}

}  // namespace

std::string EmitVertexMSL(const VSKey& key) {
  uint32_t tc = Texcoords(key);
  std::string s =
      "#include <metal_stdlib>\nusing namespace metal;\n"
      "struct VSIn { float4 pos [[attribute(0)]]; float4 color [[attribute(1)]];";
  for (uint32_t i = 0; i < tc; i++)
    s += " float2 uv" + std::to_string(i) + " [[attribute(" +
         std::to_string(2 + i) + ")]];";
  s += " };\nstruct VSOut { float4 pos [[position]]; float4 color;";
  for (uint32_t i = 0; i < tc; i++)
    s += " float2 uv" + std::to_string(i) + ";";
  s += " float fog_factor; };\n"
       "struct VSUniforms { float4x4 mvp; float4 fog_params; };\n"
       "vertex VSOut bkr_vertex(VSIn in [[stage_in]],"
       " constant VSUniforms& uni [[buffer(1)]]) {\n"
       "  VSOut out; float4 view = uni.mvp * in.pos; out.pos = view;"
       " out.color = in.color;\n";
  for (uint32_t i = 0; i < tc; i++)
    s += "  out.uv" + std::to_string(i) + " = in.uv" + std::to_string(i) + ";\n";
  if (key.fog)
    // fog_params: x=start, y=end (view-space depth, linear GX fog approx;
    // exact GX fog types arrive with adapted shadergen).
    s += "  float depth = max(view.w, 0.0);\n"
         "  out.fog_factor = clamp((uni.fog_params.y - depth) /"
         " max(uni.fog_params.y - uni.fog_params.x, 0.0001), 0.0, 1.0);\n";
  else
    s += "  out.fog_factor = 1.0;\n";
  if (key.lighting)
    s += "  // GX per-vertex lighting channels: adapted shadergen (fork)\n";
  s += "  return out;\n}\n";
  return s;
}

std::string EmitFragmentMSL(const VSKey& vs, const PSKey& ps,
                            const std::vector<TevStage>& stages_in) {
  uint32_t tc = Texcoords(vs);
  uint32_t stages = std::clamp(ps.tev_stages, 1u, 16u);
  uint32_t textures = std::clamp(ps.texture_count, 0u, 8u);
  std::string s =
      "#include <metal_stdlib>\nusing namespace metal;\n"
      "struct VSOut { float4 pos [[position]]; float4 color;";
  for (uint32_t i = 0; i < tc; i++) s += " float2 uv" + std::to_string(i) + ";";
  s += " float fog_factor; };\n"
       "struct PSUniforms { float4 tev_c0; float4 tev_c1; float4 tev_c2;"
       " float4 konst; float4 fog_color; };\n"
       "fragment float4 bkr_fragment(VSOut in [[stage_in]],"
       " constant PSUniforms& uni [[buffer(0)]]";
  for (uint32_t i = 0; i < textures; i++)
    s += ", texture2d<float> tex" + std::to_string(i) + " [[texture(" +
         std::to_string(i) + ")]], sampler smp" + std::to_string(i) +
         " [[sampler(" + std::to_string(i) + ")]]";
  s += ") {\n  float4 prev = in.color;\n";
  for (uint32_t i = 0; i < stages; i++) {
    TevStage st = i < stages_in.size() ? stages_in[i] : DefaultTevStage();
    std::string tex = "texel" + std::to_string(i);
    uint32_t t = textures ? std::min(st.texture, textures - 1) : 0;
    uint32_t uv = tc ? std::min(st.texcoord, tc - 1) : 0;
    if (textures && tc)
      s += "  float4 " + tex + " = tex" + std::to_string(t) + ".sample(smp" +
           std::to_string(t) + ", in.uv" + std::to_string(uv) + ");\n";
    else
      s += "  float4 " + tex + " = float4(1.0);\n";
    // GX combiner: out = clamp((d +/- ((1-c)*a + c*b) + bias) * scale)
    std::string cop = st.color_op == TevOp::kSub ? " - " : " + ";
    std::string aop = st.alpha_op == TevOp::kSub ? " - " : " + ";
    s += "  { float3 a = " + ColorIn(st.color_a, tex) +
         "; float3 b = " + ColorIn(st.color_b, tex) +
         "; float3 c = " + ColorIn(st.color_c, tex) +
         "; float3 d = " + ColorIn(st.color_d, tex) +
         "; float3 rgb = (d" + cop + "mix(a, b, c)" +
         BiasLit(st.color_bias) + ")" + ScaleLit(st.color_scale) + ";\n";
    s += "    float aa = " + AlphaIn(st.alpha_a, tex) +
         "; float ab = " + AlphaIn(st.alpha_b, tex) +
         "; float ac = " + AlphaIn(st.alpha_c, tex) +
         "; float ad = " + AlphaIn(st.alpha_d, tex) +
         "; float al = (ad" + aop + "mix(aa, ab, ac)" +
         BiasLit(st.alpha_bias) + ")" + ScaleLit(st.alpha_scale) + ";\n";
    if (st.color_clamp) s += "    rgb = clamp(rgb, 0.0, 1.0);\n";
    if (st.alpha_clamp) s += "    al = clamp(al, 0.0, 1.0);\n";
    s += "    prev = float4(rgb, al); }\n";
  }
  if (ps.indirect)
    s += "  // Indirect texturing: adapted shadergen (fork step)\n";
  if (ps.fog)
    s += "  prev.rgb = mix(uni.fog_color.rgb, prev.rgb, in.fog_factor);\n";
  if (ps.alpha_test && ps.alpha_func != AlphaFunc::kAlways) {
    std::string ref = FloatLit(ps.alpha_ref);
    std::string expr;
    switch (ps.alpha_func) {
      case AlphaFunc::kNever: expr = "true"; break;
      case AlphaFunc::kLess: expr = "!(prev.a < " + ref + ")"; break;
      case AlphaFunc::kEqual: expr = "!(prev.a == " + ref + ")"; break;
      case AlphaFunc::kLessEqual: expr = "!(prev.a <= " + ref + ")"; break;
      case AlphaFunc::kGreater: expr = "!(prev.a > " + ref + ")"; break;
      case AlphaFunc::kNotEqual: expr = "!(prev.a != " + ref + ")"; break;
      case AlphaFunc::kGreaterEqual: expr = "!(prev.a >= " + ref + ")"; break;
      case AlphaFunc::kAlways: expr = "false"; break;
    }
    s += "  if (" + expr + ") discard_fragment();\n";
  }
  s += "  return prev;\n}\n";
  return s;
}

std::string EmitFragmentMSL(const PSKey& key) {
  VSKey vs;
  vs.texcoord_count = key.texture_count ? 1 : 0;
  vs.fog = key.fog;
  return EmitFragmentMSL(vs, key, {});
}

}  // namespace bkr
