// GX texture decode -> RGBA8 (milestone 3). Original, GPL-2.0-only.
// Tiled GX formats decoded on CPU for Metal upload (MTLTexture replaceRegion);
// CMPR/DXT1 included. No game data: caller supplies guest texture bytes.
#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
#include <algorithm>
namespace bkr {
enum class TexFormat : uint8_t { kI4=0,kI8=1,kIA4=2,kIA8=3,kRGB565=4,kRGB5A3=5,kRGBA8=6,kCMPR=14 };
inline uint32_t TexTileW(TexFormat f){
  return f==TexFormat::kI4||f==TexFormat::kI8||f==TexFormat::kIA4||
         f==TexFormat::kCMPR?8:4; }
inline uint32_t TexTileH(TexFormat f){
  return f==TexFormat::kI4||f==TexFormat::kCMPR?8:4; }
inline size_t TexEncodedSize(TexFormat f,uint32_t w,uint32_t h){
  uint32_t tw=TexTileW(f),th=TexTileH(f);
  uint64_t tiles=(uint64_t)((w+tw-1)/tw)*((h+th-1)/th);
  size_t per = f==TexFormat::kI4?32 : f==TexFormat::kRGBA8||f==TexFormat::kCMPR?64:32;
  if(f==TexFormat::kI8||f==TexFormat::kIA4) per=32;
  return (size_t)(tiles*per);
}
inline void Expand565(uint16_t v,uint8_t&o_r,uint8_t&o_g,uint8_t&o_b){
  uint32_t r=(v>>11)&31, g=(v>>5)&63, b=v&31;  // bit-replicate to 8 bits
  o_r=(uint8_t)((r<<3)|(r>>2)); o_g=(uint8_t)((g<<2)|(g>>4)); o_b=(uint8_t)((b<<3)|(b>>2));
}
// Returns false if src too small. out is w*h*4 RGBA.
inline bool DecodeTexture(TexFormat f,const uint8_t*src,size_t src_size,
                          uint32_t w,uint32_t h,std::vector<uint8_t>&out){
  if(!src||!w||!h||w>2048||h>2048||src_size<TexEncodedSize(f,w,h)) return false;
  out.assign((size_t)w*h*4,0);
  auto put=[&](uint32_t x,uint32_t y,uint8_t r,uint8_t g,uint8_t b,uint8_t a){
    if(x<w&&y<h){ size_t o=((size_t)y*w+x)*4; out[o]=r;out[o+1]=g;out[o+2]=b;out[o+3]=a; } };
  uint32_t tw=TexTileW(f),th=TexTileH(f); size_t tile_bytes=TexEncodedSize(f,tw,th);
  for(uint32_t ty=0;ty<h;ty+=th) for(uint32_t tx=0;tx<w;tx+=tw){
    size_t base=((size_t)(ty/th)*((w+tw-1)/tw)+(tx/tw))*tile_bytes;
    const uint8_t*t=src+base;
    if(f==TexFormat::kCMPR){
      // 4 DXT1 sub-blocks (4x4) in 8x8 tile, GX order TL,TR,BL,BR.
      for(int sub=0;sub<4;sub++){
        const uint8_t*s=t+sub*8;
        uint16_t c0=(uint16_t)((s[0]<<8)|s[1]), c1=(uint16_t)((s[2]<<8)|s[3]);
        uint8_t pal[4][4]; Expand565(c0,pal[0][0],pal[0][1],pal[0][2]); pal[0][3]=255;
        Expand565(c1,pal[1][0],pal[1][1],pal[1][2]); pal[1][3]=255;
        if(c0>c1){ for(int i=0;i<3;i++){ pal[2][i]=(uint8_t)((2*pal[0][i]+pal[1][i])/3);
                                       pal[3][i]=(uint8_t)((pal[0][i]+2*pal[1][i])/3);} pal[2][3]=pal[3][3]=255; }
        else { for(int i=0;i<3;i++) pal[2][i]=(uint8_t)((pal[0][i]+pal[1][i])/2);
               pal[2][3]=255; pal[3][0]=pal[3][1]=pal[3][2]=pal[3][3]=0; }
        uint32_t ox=tx+(sub&1)*4, oy=ty+(sub>>1)*4;
        for(int y=0;y<4;y++){ uint8_t row=s[4+y];
          for(int x=0;x<4;x++){ int idx=(row>>(6-2*x))&3;
            put(ox+x,oy+y,pal[idx][0],pal[idx][1],pal[idx][2],pal[idx][3]); } }
      }
      continue;
    }
    for(uint32_t y=0;y<th;y++) for(uint32_t x=0;x<tw;x++){
      uint32_t i=y*tw+x; uint8_t r=0,g=0,b=0,a=255;
      switch(f){
        case TexFormat::kI4:{ uint8_t v=(i&1)?(t[i/2]&15):(t[i/2]>>4); r=g=b=(uint8_t)(v*17); break; }
        case TexFormat::kI8: r=g=b=t[i]; break;
        case TexFormat::kIA4:{ uint8_t v=t[i]; r=g=b=(uint8_t)((v&15)*17); a=(uint8_t)((v>>4)*17); break; }
        case TexFormat::kIA8:{ r=g=b=t[i*2+1]; a=t[i*2]; break; }
        case TexFormat::kRGB565:{ uint16_t v=(uint16_t)((t[i*2]<<8)|t[i*2+1]); Expand565(v,r,g,b); break; }
        case TexFormat::kRGB5A3:{ uint16_t v=(uint16_t)((t[i*2]<<8)|t[i*2+1]);
          if(v&0x8000){ r=(uint8_t)(((v>>10)&31)*255/31); g=(uint8_t)(((v>>5)&31)*255/31); b=(uint8_t)((v&31)*255/31); }
          else { a=(uint8_t)(((v>>12)&7)*255/7); r=(uint8_t)(((v>>8)&15)*17); g=(uint8_t)(((v>>4)&15)*17); b=(uint8_t)((v&15)*17); }
          break; }
        case TexFormat::kRGBA8:{ // AR tile half then GB half, 4x4
          a=t[i*2]; r=t[i*2+1]; g=t[32+i*2]; b=t[32+i*2+1]; break; }
        default: return false;
      }
      put(tx+x,ty+y,r,g,b,a);
    }
  }
  return true;
}
} // namespace bkr
