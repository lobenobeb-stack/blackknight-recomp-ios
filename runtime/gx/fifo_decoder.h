// GX FIFO stream decoder (milestone 2). Original, GPL-2.0-only.
// Portable front-end shape: guest writes GX command bytes; decoder emits
// DrawCmd into DrawQueue and counts state-load opcodes. Full BP/CP/XF
// register semantics arrive with adapted upstream gx_fifo (fork step);
// this decoder handles framing so Metal backend work can proceed host-side.
#pragma once
#include <cstddef>
#include <cstdint>
#include "draw_queue.h"
namespace bkr {
// GX opcodes (subset, WiiBrew-documented values).
inline constexpr uint8_t kGxNop = 0x00;
inline constexpr uint8_t kGxLoadCp = 0x08;
inline constexpr uint8_t kGxLoadXf = 0x10;
inline constexpr uint8_t kGxLoadBp = 0x61;
inline constexpr uint8_t kGxDrawTriangles = 0x90;
inline constexpr uint8_t kGxDrawQuads = 0x80;
inline constexpr uint8_t kGxDrawStrip = 0x98;
inline constexpr uint8_t kGxDrawLines = 0xA8;
struct FifoStats {
  uint64_t bytes=0, nops=0, bp_loads=0, cp_loads=0, xf_loads=0, draws=0, unknown=0;
  bool truncated=false;
};
// Wire format for draw in this skeleton: opcode, u16 BE vertex count,
// u8 tev_stages, u8 alpha_test. State loads: opcode + u32 payload (BP),
// opcode + u32 (CP), opcode + u16 count + count*u32 (XF, simplified).
inline FifoStats DecodeFifo(const uint8_t* p, size_t n, DrawQueue& q) {
  FifoStats s; size_t i=0;
  auto need=[&](size_t k){ if(i+k>n){ s.truncated=true; return false;} return true; };
  while(i<n){
    uint8_t op=p[i++];
    if(op==kGxNop){ s.nops++; }
    else if(op==kGxLoadBp){ if(!need(4)) break; i+=4; s.bp_loads++; }
    else if(op==kGxLoadCp){ if(!need(4)) break; i+=4; s.cp_loads++; }
    else if(op==kGxLoadXf){ if(!need(2)) break; uint32_t c=(p[i]<<8)|p[i+1]; i+=2;
      if(!need(c*4)) break; i+=c*4; s.xf_loads++; }
    else if((op&0xF8)==kGxDrawTriangles||(op&0xF8)==kGxDrawQuads||
            (op&0xF8)==kGxDrawStrip||(op&0xF8)==kGxDrawLines){
      // Low 3 bits are the VAT index on real GX draw opcodes.
      if(!need(4)) break;
      DrawCmd c; c.vertex_count=(uint32_t(p[i])<<8)|p[i+1];
      c.ps.tev_stages=p[i+2]?p[i+2]:1; c.ps.alpha_test=p[i+3]!=0; i+=4;
      uint8_t base=op&0xF8;
      c.prim = base==kGxDrawQuads?Primitive::kQuads:base==kGxDrawStrip?Primitive::kTriangleStrip:base==kGxDrawLines?Primitive::kLines:Primitive::kTriangles;
      if(c.vertex_count){ q.Push(c); s.draws++; }
    } else { s.unknown++; }
  }
  s.bytes=i; return s;
}
} // namespace bkr
