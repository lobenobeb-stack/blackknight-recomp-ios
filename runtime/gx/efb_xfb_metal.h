// EFB/XFB -> Metal present plan (milestone 9, real present m35).
// Pure/host-testable: describes the textures the .mm encoder must
// allocate so the plan is regression-tested on Linux; no Metal
// headers here. Hardware model (WiiBrew Hardware/GX Blitting
// Processor; Dolphin GX present): FIFO draws render into the EFB,
// BP copy-control 0x52 copies an EFB rect to the XFB in guest RAM
// (RGB->YCbCr + optional clear), VI scans the XFB out. The Metal
// backend mirrors that: draws -> EFB texture, copy -> XFB texture,
// VI present -> drawable letterboxed. No demo geometry ever: with
// no copy and no XFB yet, present is a blank medieval clear only.
// GPL-2.0-only.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
namespace bkr {
struct EfbXfbPlan {
  uint32_t efb_w = 0, efb_h = 0;    // scaled EFB render target
  uint32_t xfb_w = 0, xfb_h = 0;    // presented XFB snapshot
  uint32_t scale = 1;               // 1x/2x/3x (upstream PC default 3x)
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
  if (scale < 1 || scale > 3) return p;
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
// One BP 0x52 EFB->XFB copy trigger, decoded by Gabe's gx_fifo
// snapshot (runtime/wiinative/gx_fifo.h gx_efb_copy_snapshot).
struct EfbCopyRequest {
  uint64_t sequence = 0;
  uint32_t src_x = 0, src_y = 0, width = 0, height = 0;
  uint32_t dest_address = 0;       // guest physical XFB (BP 0x4b<<5)
  uint32_t dest_stride_bytes = 0;  // BP 0x4d << 5
  bool clear_enable = false;       // BP 0x52 bit11
  uint8_t clear_r = 0, clear_g = 0, clear_b = 0, clear_a = 255;
  bool valid = false;
};
// Validate/clamp a copy rect against the 640x528 EFB. Rects fully
// outside or empty are invalid (counted by caller, never presented
// as a fake frame); partial rects clamp like gx_softfb_efb_copy.
inline EfbCopyRequest PlanEfbCopy(uint64_t sequence, uint32_t src_x,
                                  uint32_t src_y, uint32_t width,
                                  uint32_t height,
                                  uint32_t dest_address,
                                  uint32_t dest_stride_bytes,
                                  bool clear_enable, uint32_t clear_ar,
                                  uint32_t clear_gb) {
  EfbCopyRequest r;
  r.sequence = sequence; r.src_x = src_x; r.src_y = src_y;
  r.dest_address = dest_address;
  r.dest_stride_bytes = dest_stride_bytes;
  r.clear_enable = clear_enable;
  // BP 0x4f clear AR, 0x50 clear GB (gx_softfb_efb_copy_to_guest).
  r.clear_r = (uint8_t)(clear_ar & 0xffu);
  r.clear_a = (uint8_t)((clear_ar >> 8) & 0xffu);
  r.clear_g = (uint8_t)((clear_gb >> 8) & 0xffu);
  r.clear_b = (uint8_t)(clear_gb & 0xffu);
  if (!width || !height || src_x >= 640 || src_y >= 528) return r;
  r.width = width > 640 - src_x ? 640 - src_x : width;
  r.height = height > 528 - src_y ? 528 - src_y : height;
  r.valid = r.width && r.height;
  return r;
}
// m63 guest-RAM XFB writeback: backend readback of the copied
// rect (BGRA8, guest-size). Session encodes YUV422 into guest RAM
// at dest_address so guest code reading its XFB (effects, capture,
// VI origin double-buffer) sees the frame hardware would have
// written. Invalid = backend cannot read back (counted, not faked).
struct XfbPixels {
  std::vector<uint8_t> bgra;
  uint32_t width = 0, height = 0, stride_bytes = 0;
  bool valid = false;
};
// BGRA8 rect -> RGB888 packed (gx_yuv422_encode input). Odd width
// duplicates last pixel (hardware YUV422 pair), matching softfb.
inline bool BgraToRgb(const XfbPixels& px, std::vector<uint8_t>& rgb,
                      uint32_t& even_width) {
  if (!px.valid || !px.width || !px.height) return false;
  if (px.stride_bytes < px.width * 4) return false;
  if (px.bgra.size() < size_t(px.stride_bytes) * (px.height - 1) +
                           size_t(px.width) * 4) return false;
  even_width = px.width + (px.width & 1);
  rgb.assign(size_t(even_width) * px.height * 3, 0);
  for (uint32_t y = 0; y < px.height; y++)
    for (uint32_t x = 0; x < even_width; x++) {
      uint32_t sx = x < px.width ? x : px.width - 1;
      const uint8_t* s = &px.bgra[size_t(y) * px.stride_bytes + sx * 4];
      uint8_t* d = &rgb[(size_t(y) * even_width + x) * 3];
      d[0] = s[2]; d[1] = s[1]; d[2] = s[0];
    }
  return true;
}
enum class PresentKind : uint8_t {
  kBlankMedieval,  // no XFB yet: clear only, medieval panel explains
  kXfb,            // VI scanout of the last EFB->XFB copy
  kFifoFallback,   // draws queued but no copy seen: EFB -> present
};
// Present decision (m35): a real XFB always wins (VI scans it even
// on frames with no new copy); queued FIFO draws with no copy yet
// present from the EFB so a missed copy decode cannot black-screen
// a booting title; otherwise blank. Never demo geometry.
inline PresentKind DecidePresent(bool xfb_valid, uint64_t queued_draws) {
  if (xfb_valid) return PresentKind::kXfb;
  if (queued_draws) return PresentKind::kFifoFallback;
  return PresentKind::kBlankMedieval;
}
}  // namespace bkr
