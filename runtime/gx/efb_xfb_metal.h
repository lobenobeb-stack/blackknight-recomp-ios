// EFB/XFB -> Metal encoder plan (milestone 9). Pure/host-testable:
// describes the textures the .mm encoder must allocate so the plan is
// regression-tested on Linux; no Metal headers here. Source pixels
// come from Gabe's WiiNative gx_softfb EFB/XFB snapshot (m8) until
// the GX vertex loader feeds the encoder directly. GPL-2.0-only.
#pragma once
#include <cstdint>
#include <cstring>
namespace bkr {
struct EfbXfbPlan {
  uint32_t efb_w = 0, efb_h = 0;    // scaled EFB render target
  uint32_t xfb_w = 0, xfb_h = 0;    // presented XFB snapshot
  uint32_t scale = 1;               // 1x or 2x only (launcher)
  uint32_t efb_bytes_per_row = 0;   // BGRA8, 256B-aligned for Metal
  uint32_t xfb_bytes_per_row = 0;
  bool valid = false;
};
inline uint32_t Align256(uint64_t n) {
  return (uint32_t)((n + 255) & ~uint64_t(255));
}
// Wii EFB is 640x528 max; reject absurd dims instead of allocating.
inline EfbXfbPlan PlanEfbXfb(uint32_t guest_w, uint32_t guest_h,
                             uint32_t scale) {
  EfbXfbPlan p;
  if (!guest_w || !guest_h || guest_w > 640 || guest_h > 528) return p;
  if (scale != 1 && scale != 2) return p;
  p.scale = scale;
  p.xfb_w = guest_w; p.xfb_h = guest_h;
  p.efb_w = guest_w * scale; p.efb_h = guest_h * scale;
  p.efb_bytes_per_row = Align256(uint64_t(p.efb_w) * 4);
  p.xfb_bytes_per_row = Align256(uint64_t(p.xfb_w) * 4);
  p.valid = true;
  return p;
}
// Convert softfb XFB RGB888 (+alpha plane, may be null=opaque) into
// the BGRA8 upload buffer the Metal encoder copies into the XFB
// texture. Returns false on any size mismatch; never partial-fakes.
inline bool PackXfbBgra(const uint8_t* rgb, const uint8_t* alpha,
                        uint32_t w, uint32_t h, uint8_t* out,
                        uint32_t out_stride, size_t out_cap) {
  if (!rgb || !out || !w || !h) return false;
  if (out_stride < w * 4) return false;
  if (out_cap < size_t(out_stride) * (h - 1) + size_t(w) * 4)
    return false;
  for (uint32_t y = 0; y < h; y++) {
    const uint8_t* src = rgb + size_t(y) * w * 3;
    uint8_t* dst = out + size_t(y) * out_stride;
    for (uint32_t x = 0; x < w; x++) {
      dst[x * 4 + 0] = src[x * 3 + 2];  // B
      dst[x * 4 + 1] = src[x * 3 + 1];  // G
      dst[x * 4 + 2] = src[x * 3 + 0];  // R
      dst[x * 4 + 3] = alpha ? alpha[size_t(y) * w + x] : 255;
    }
  }
  return true;
}
// Letterbox present rect (widescreen 16:9 or 4:3) inside a drawable.
struct PresentRect { double x, y, w, h; };
inline PresentRect Letterbox(double draw_w, double draw_h,
                             bool widescreen) {
  PresentRect r{0, 0, 0, 0};
  if (draw_w <= 0 || draw_h <= 0) return r;
  double aspect = widescreen ? 16.0 / 9.0 : 4.0 / 3.0;
  r.w = draw_w; r.h = draw_w / aspect;
  if (r.h > draw_h) { r.h = draw_h; r.w = draw_h * aspect; }
  r.x = (draw_w - r.w) / 2; r.y = (draw_h - r.h) / 2;
  return r;
}
}  // namespace bkr
