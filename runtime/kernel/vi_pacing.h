// VI frame pacing (milestone 2). Original, GPL-2.0-only.
// Guest logic runs fixed 60Hz; original render mode presents every other
// frame (30 FPS), native mode presents every frame only if sustained.
#pragma once
#include <cstdint>
namespace bkr {
struct ViPacing {
  bool native60=false;
  uint64_t frame=0;
  bool Advance(){ frame++; return native60 || (frame%2==0); } // true=present
  double presented_fps() const { return native60?60.0:30.0; }
};
} // namespace bkr
