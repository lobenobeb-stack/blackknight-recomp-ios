#include "../runtime/gx/msl_emitter.h"
#include <cassert>
#include <cstdio>
using namespace bkr;
static size_t Count(const std::string& s, const char* sub) {
  size_t n = 0, pos = 0;
  while ((pos = s.find(sub, pos)) != std::string::npos) { n++; pos++; }
  return n;
}
int main() {
  VSKey vs; vs.texcoord_count = 2; vs.fog = true;
  std::string v = EmitVertexMSL(vs);
  assert(v.find("vertex VSOut bkr_vertex") != std::string::npos);
  assert(v.find("uv1") != std::string::npos);
  assert(v.find("fog_factor") != std::string::npos);
  assert(v.find("[[buffer(1)]]") != std::string::npos);  // no stage_in clash
  PSKey ps; ps.tev_stages = 4; ps.alpha_test = true;
  std::string f = EmitFragmentMSL(ps);
  assert(f.find("fragment float4 bkr_fragment") != std::string::npos);
  assert(Count(f, "mix(a, b, c)") == 4);  // real combiner per stage
  assert(f.find("discard_fragment") != std::string::npos);
  PSKey clamp; clamp.tev_stages = 99;
  assert(Count(EmitFragmentMSL(clamp), "mix(a, b, c)") == 16);
  puts("test_msl_emitter OK");
  return 0;
}
