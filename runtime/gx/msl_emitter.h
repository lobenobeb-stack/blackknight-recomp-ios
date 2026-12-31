// MSL shader emitter (milestone 4). Upstream shadergen.cpp emits HLSL for
// D3D11; iOS retargets the same VSKey/PSKey + TEV logic to Metal Shading
// Language. Generates real TEV combiner math (see tev.h), alpha-test
// compare with configurable function/reference, and fog mixing. Indirect
// texturing and per-vertex lighting channels arrive with the adapted
// upstream shadergen; keys carry the flags so pipeline-cache keys stay
// correct. GPL-2.0-only.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "tev.h"

namespace bkr {

struct VSKey {
  uint32_t texcoord_count = 1;
  bool lighting = false;
  bool fog = false;
  bool operator==(const VSKey& o) const {
    return texcoord_count == o.texcoord_count && lighting == o.lighting &&
           fog == o.fog;
  }
  bool operator!=(const VSKey& o) const { return !(*this == o); }
};

enum class AlphaFunc : uint8_t {
  kNever, kLess, kEqual, kLessEqual, kGreater, kNotEqual, kGreaterEqual,
  kAlways,
};

struct PSKey {
  uint32_t tev_stages = 1;  // GX supports up to 16
  bool alpha_test = false;
  AlphaFunc alpha_func = AlphaFunc::kGreaterEqual;
  float alpha_ref = 0.5f;  // normalized 0..1 (GX ref byte / 255)
  bool indirect = false;
  uint32_t texture_count = 1;
  bool fog = false;
  bool operator==(const PSKey& o) const {
    return tev_stages == o.tev_stages && alpha_test == o.alpha_test &&
           alpha_func == o.alpha_func && alpha_ref == o.alpha_ref &&
           indirect == o.indirect && texture_count == o.texture_count &&
           fog == o.fog;
  }
  bool operator!=(const PSKey& o) const { return !(*this == o); }
};

std::string EmitVertexMSL(const VSKey& key);
// Full form: explicit TEV stages (count clamped to 1..16; missing stages
// fall back to DefaultTevStage). Fragment VSOut matches the vertex key's
// texcoord count so the pair always links.
std::string EmitFragmentMSL(const VSKey& vs, const PSKey& ps,
                            const std::vector<TevStage>& stages);
// Convenience: default modulation stages, 1 texcoord.
std::string EmitFragmentMSL(const PSKey& key);

}  // namespace bkr
