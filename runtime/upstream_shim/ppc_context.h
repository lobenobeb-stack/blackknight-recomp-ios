// ppc_context.h shim for generated TUs (milestone 30). GPL-2.0-only.
// Generated code (Gabe's, private) includes "ppc_recomp.h", which
// includes "ppc_context.h". Upstream BlackKnightRecomp
// (yunophilia, GPL-2.0-only, @497c652) puts its runtime/cpu on the
// include path and maps guest RAM 1:1 into a 4 GiB reservation
// (base[ea]). iOS cannot reserve that, so this compatible header --
// same PPCContext layout, macros and hook declarations the
// generated code was emitted against (verified from public upstream
// tools/recomp.py + runtime/cpu/ppc_context.h, concepts/layout only)
// -- routes every ld/st helper through the masked arena
// (kernel/guest_memory.h CanonAddr: MEM1/MEM2 aliases collapse,
// MMIO 0xC8000000..0xCDFFFFFF traps to mmio_*, anything else is a
// counted fault via bkr_ppc_mem_fault, never a wild host access).
// `base` handed to generated functions is the arena pointer.
// Private build puts runtime/upstream_shim FIRST on the header
// search path (tools/prepare_private_build.py); public CI compiles
// this header + hooks with zero generated code.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include "kernel/guest_memory.h"

#define PPC_FORCEINLINE inline __attribute__((always_inline))
#define ppc_bswap16 __builtin_bswap16
#define ppc_bswap32 __builtin_bswap32
#define ppc_bswap64 __builtin_bswap64
inline uint32_t ppc_rotl32(uint32_t v, int n) {
  n &= 31;
  return n ? (v << n) | (v >> (32 - n)) : v;
}

union PPCFPR {
  struct {
    union {
      double f64;
      uint64_t u64;
    };
    double ps1;
  };
};

struct PPCContext {
  uint32_t r[32];
  PPCFPR f[32];
  uint32_t lr;
  uint32_t ctr;
  uint8_t cr[32];  // one byte per CR bit: [4n]=LT [4n+1]=GT [4n+2]=EQ [4n+3]=SO
  uint8_t xer_so, xer_ov, xer_ca, xer_bc;
  uint32_t msr;
  uint32_t fpscr;
  uint32_t gqr[8];
  uint32_t sr[16];
  uint32_t srr0, srr1;
  uint32_t sprg[4];
  uint32_t hid0, hid1, hid2, hid4, wpar, dma_u, dma_l, l2cr, dar, dsisr, ear;
  uint32_t mmcr0, mmcr1, pmc[4], thrm[3], ictc;
  uint32_t reserve, reserve_addr;
};

typedef void (*PPCFunc)(PPCContext& __restrict ctx, uint8_t* __restrict base);
struct PPCFuncMapping {
  uint32_t guest;
  PPCFunc host;
};
struct PPCRegionCode {
  const char* gameId;
  uint32_t release;
  const PPCFuncMapping* funcs;
  const PPCFunc* originals;
  uint32_t addrCount;
  const uint32_t* deltas;
  uint32_t rsoTextBegin, rsoTextEnd;
  uint64_t rsoTextHash;
};

#define PPC_EXTERN_FUNC(x) \
  extern "C" void x(PPCContext& __restrict ctx, uint8_t* __restrict base)
#define PPC_FUNC(x) \
  extern "C" void x(PPCContext& __restrict ctx, uint8_t* __restrict base)
#define PPC_GEN_FUNC(x) void x(PPCContext& __restrict ctx, uint8_t* __restrict base)
#define PPC_FUNC_PROLOGUE() uint32_t ea; (void)ea
#ifdef BKR_CALL_COUNTS
extern "C" uint32_t g_callCounts[0x200000];
#define PPC_COUNT_CALL(a) \
  do { if ((a) - 0x80000000u < 0x00800000u) g_callCounts[((a) - 0x80000000u) >> 2]++; } while (0)
#else
#define PPC_COUNT_CALL(a) ((void)0)
#endif
#define PPC_NOP() ((void)0)

// Runtime hooks (runtime/cpu/upstream_hooks.cpp). g_ppcRelease/
// g_ppcDelta/g_ppcDeltaCount/g_ppcRegionCode are DEFINED by the
// generated ppc_regions.cpp in private builds (single-release USA
// build: release 0, delta count 0); declaring them here matches
// upstream. Do not define them in the hooks TU or linking the real
// generated set duplicates symbols.
extern "C" {
extern volatile uint32_t g_ppcIrqPending;
extern uint32_t g_tasProbe[16];
extern uint32_t g_cfgFrameRate;
extern uint32_t g_ppcRelease;
extern uint32_t g_ppcDelta[];
extern const uint32_t g_ppcDeltaCount;
PPCFunc ppc_lookup(uint32_t addr);
void ppc_call_indirect(PPCContext& ctx, uint8_t* base, uint32_t addr);
void ppc_check_irq(PPCContext& ctx, uint8_t* base);
uint32_t mmio_read8(uint32_t ea);
uint32_t mmio_read16(uint32_t ea);
uint32_t mmio_read32(uint32_t ea);
void mmio_write8(uint32_t ea, uint32_t v);
void mmio_write16(uint32_t ea, uint32_t v);
void mmio_write32(uint32_t ea, uint32_t v);
uint32_t ppc_mfspr(PPCContext& ctx, uint32_t spr);
void ppc_mtspr(PPCContext& ctx, uint8_t* base, uint32_t spr, uint32_t v);
uint32_t ppc_mftb(PPCContext& ctx, uint32_t tbr);
void ppc_mtmsr(PPCContext& ctx, uint8_t* base, uint32_t v);
void ppc_sc(PPCContext& ctx, uint8_t* base, uint32_t addr);
void ppc_rfi(PPCContext& ctx, uint8_t* base);
void ppc_trap(PPCContext& ctx, uint8_t* base, uint32_t addr, uint32_t to,
              uint32_t a, uint32_t b);
void ppc_illegal(PPCContext& ctx, uint8_t* base, uint32_t addr, uint32_t insn);
void ppc_lswi(PPCContext& ctx, uint8_t* base, uint32_t ea, uint32_t rd,
              uint32_t nb);
void ppc_stswi(PPCContext& ctx, uint8_t* base, uint32_t ea, uint32_t rs,
               uint32_t nb);
void ppc_lswx(PPCContext& ctx, uint8_t* base, uint32_t ea, uint32_t rd);
void ppc_stswx(PPCContext& ctx, uint8_t* base, uint32_t ea, uint32_t rs);
double ppc_fres(double v);
double ppc_frsqrte(double v);
// Counted guest-memory fault (diagnostics; load returns 0, store drops).
void bkr_ppc_mem_fault(uint32_t ea, int is_write);
}
#define PPC_CALL_INDIRECT(addr) ppc_call_indirect(ctx, base, (addr))
// m65: unconditional. Gating on g_ppcIrqPending meant the guest
// self-clock inside ppc_check_irq never ran while the guest polled
// VIGetRetraceCount / a RAM flag with no IRQ pending -- retrace
// froze, the wait never ended, black screen (phone 17:13).
// ppc_check_irq throttles its clock check internally.
#define PPC_CHECK_IRQ() ppc_check_irq(ctx, base)

// Masked-arena memory helpers. Upstream ld*n are the MMIO-safe-base
// variants (base register proven RAM); here they still translate,
// because base is the arena, not a 4 GiB reservation.
PPC_FORCEINLINE bool ppc_is_mmio(uint32_t ea) {
  return (uint32_t)(ea - 0xC8000000u) < 0x06000000u;
}
namespace bkr_shim {
inline uint8_t* Translate(uint8_t* base, uint32_t ea, uint32_t n,
                          int is_write) {
  uint32_t off = bkr::CanonAddr(ea);
  if (!base || off == UINT32_MAX ||
      bkr::CanonAddr(ea + n - 1) == UINT32_MAX ||
      (off < bkr::kMem1Size && off + n > bkr::kMem1Size)) {
    bkr_ppc_mem_fault(ea, is_write);
    return nullptr;
  }
  return base + off;
}
}  // namespace bkr_shim
PPC_FORCEINLINE uint32_t ld8n(uint8_t* base, uint32_t ea) {
  uint8_t* p = bkr_shim::Translate(base, ea, 1, 0);
  return p ? *p : 0;
}
PPC_FORCEINLINE uint32_t ld16n(uint8_t* base, uint32_t ea) {
  uint8_t* p = bkr_shim::Translate(base, ea, 2, 0);
  uint16_t v = 0;
  if (p) std::memcpy(&v, p, 2);
  return ppc_bswap16(v);
}
PPC_FORCEINLINE uint32_t ld32n(uint8_t* base, uint32_t ea) {
  uint8_t* p = bkr_shim::Translate(base, ea, 4, 0);
  uint32_t v = 0;
  if (p) std::memcpy(&v, p, 4);
  return ppc_bswap32(v);
}
PPC_FORCEINLINE void st8n(uint8_t* base, uint32_t ea, uint32_t v) {
  uint8_t* p = bkr_shim::Translate(base, ea, 1, 1);
  if (p) *p = (uint8_t)v;
}
PPC_FORCEINLINE void st16n(uint8_t* base, uint32_t ea, uint32_t v) {
  uint8_t* p = bkr_shim::Translate(base, ea, 2, 1);
  uint16_t s = ppc_bswap16((uint16_t)v);
  if (p) std::memcpy(p, &s, 2);
}
PPC_FORCEINLINE void st32n(uint8_t* base, uint32_t ea, uint32_t v) {
  uint8_t* p = bkr_shim::Translate(base, ea, 4, 1);
  uint32_t s = ppc_bswap32(v);
  if (p) std::memcpy(p, &s, 4);
}
PPC_FORCEINLINE uint32_t ld8(uint8_t* base, uint32_t ea) {
  return ppc_is_mmio(ea) ? mmio_read8(ea) : ld8n(base, ea);
}
PPC_FORCEINLINE uint32_t ld16(uint8_t* base, uint32_t ea) {
  return ppc_is_mmio(ea) ? mmio_read16(ea) : ld16n(base, ea);
}
PPC_FORCEINLINE uint32_t ld32(uint8_t* base, uint32_t ea) {
  return ppc_is_mmio(ea) ? mmio_read32(ea) : ld32n(base, ea);
}
PPC_FORCEINLINE void st8(uint8_t* base, uint32_t ea, uint32_t v) {
  if (ppc_is_mmio(ea)) mmio_write8(ea, v); else st8n(base, ea, v);
}
PPC_FORCEINLINE void st16(uint8_t* base, uint32_t ea, uint32_t v) {
  if (ppc_is_mmio(ea)) mmio_write16(ea, v); else st16n(base, ea, v);
}
PPC_FORCEINLINE void st32(uint8_t* base, uint32_t ea, uint32_t v) {
  if (ppc_is_mmio(ea)) mmio_write32(ea, v); else st32n(base, ea, v);
}
PPC_FORCEINLINE uint64_t ld64(uint8_t* base, uint32_t ea) {
  if (ppc_is_mmio(ea))
    return ((uint64_t)mmio_read32(ea) << 32) | mmio_read32(ea + 4);
  return ((uint64_t)ld32n(base, ea) << 32) | ld32n(base, ea + 4);
}
PPC_FORCEINLINE void st64(uint8_t* base, uint32_t ea, uint64_t v) {
  if (ppc_is_mmio(ea)) {
    mmio_write32(ea, (uint32_t)(v >> 32));
    mmio_write32(ea + 4, (uint32_t)v);
    return;
  }
  st32n(base, ea, (uint32_t)(v >> 32));
  st32n(base, ea + 4, (uint32_t)v);
}
PPC_FORCEINLINE float ldf32(uint8_t* base, uint32_t ea) {
  uint32_t u = ld32(base, ea);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
PPC_FORCEINLINE void stf32(uint8_t* base, uint32_t ea, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  st32(base, ea, u);
}
PPC_FORCEINLINE void ppc_dcbz(uint8_t* base, uint32_t ea) {
  ea &= ~31u;
  if (ppc_is_mmio(ea)) return;
  uint8_t* p = bkr_shim::Translate(base, ea, 32, 1);
  if (p) std::memset(p, 0, 32);
}
PPC_FORCEINLINE void ppc_dcbi(uint8_t*, uint32_t) {}

// Integer / CR / XER helpers (PPC semantics).
#define PPC_CMPS(f, a, b) \
  do { int32_t a_ = (a), b_ = (b); ctx.cr[4*(f)] = a_ < b_; \
       ctx.cr[4*(f)+1] = a_ > b_; ctx.cr[4*(f)+2] = a_ == b_; \
       ctx.cr[4*(f)+3] = ctx.xer_so; } while (0)
#define PPC_CMPU(f, a, b) \
  do { uint32_t a_ = (a), b_ = (b); ctx.cr[4*(f)] = a_ < b_; \
       ctx.cr[4*(f)+1] = a_ > b_; ctx.cr[4*(f)+2] = a_ == b_; \
       ctx.cr[4*(f)+3] = ctx.xer_so; } while (0)
#define PPC_CR0(v) PPC_CMPS(0, (int32_t)(v), 0)
#define PPC_CR1() \
  do { ctx.cr[4] = (ctx.fpscr >> 31) & 1; ctx.cr[5] = (ctx.fpscr >> 30) & 1; \
       ctx.cr[6] = (ctx.fpscr >> 29) & 1; ctx.cr[7] = (ctx.fpscr >> 28) & 1; } while (0)
#define PPC_FCMP(f, a, b) \
  do { double a_ = (a), b_ = (b); ctx.cr[4*(f)] = a_ < b_; \
       ctx.cr[4*(f)+1] = a_ > b_; ctx.cr[4*(f)+2] = a_ == b_; \
       ctx.cr[4*(f)+3] = (a_ != a_) || (b_ != b_); \
       ctx.fpscr = (ctx.fpscr & ~0xF000u) | ((uint32_t)ctx.cr[4*(f)] << 15) | \
                   ((uint32_t)ctx.cr[4*(f)+1] << 14) | \
                   ((uint32_t)ctx.cr[4*(f)+2] << 13) | \
                   ((uint32_t)ctx.cr[4*(f)+3] << 12); } while (0)
PPC_FORCEINLINE uint32_t ppc_divw(uint32_t a, uint32_t b) {
  int32_t sa = (int32_t)a, sb = (int32_t)b;
  if (sb == 0 || (sa == INT32_MIN && sb == -1)) return sa < 0 ? 0xFFFFFFFFu : 0;
  return (uint32_t)(sa / sb);
}
PPC_FORCEINLINE uint32_t ppc_divwu(uint32_t a, uint32_t b) {
  return b == 0 ? 0 : a / b;
}
PPC_FORCEINLINE uint32_t ppc_cntlzw(uint32_t v) {
  return v ? (uint32_t)__builtin_clz(v) : 32u;
}
PPC_FORCEINLINE uint32_t ppc_sraw(PPCContext& ctx, uint32_t s, uint32_t b) {
  uint32_t n = b & 0x3F;
  int32_t v = (int32_t)s;
  if (n >= 32) { ctx.xer_ca = v < 0; return (uint32_t)(v >> 31); }
  if (n == 0) { ctx.xer_ca = 0; return s; }
  ctx.xer_ca = (v < 0) && (s & ((1u << n) - 1));
  return (uint32_t)(v >> n);
}
PPC_FORCEINLINE uint32_t ppc_get_xer(PPCContext& ctx) {
  return ((uint32_t)ctx.xer_so << 31) | ((uint32_t)ctx.xer_ov << 30) |
         ((uint32_t)ctx.xer_ca << 29) | ctx.xer_bc;
}
PPC_FORCEINLINE void ppc_set_xer(PPCContext& ctx, uint32_t v) {
  ctx.xer_so = (v >> 31) & 1; ctx.xer_ov = (v >> 30) & 1;
  ctx.xer_ca = (v >> 29) & 1; ctx.xer_bc = v & 0x7F;
}
PPC_FORCEINLINE uint32_t ppc_get_cr(PPCContext& ctx) {
  uint32_t v = 0;
  for (int i = 0; i < 32; i++) v |= (uint32_t)(ctx.cr[i] & 1) << (31 - i);
  return v;
}
PPC_FORCEINLINE void ppc_set_cr(PPCContext& ctx, uint32_t v) {
  for (int i = 0; i < 32; i++) ctx.cr[i] = (v >> (31 - i)) & 1;
}
PPC_FORCEINLINE void ppc_mtcrf(PPCContext& ctx, uint32_t v, uint32_t crm) {
  for (int f = 0; f < 8; f++)
    if (crm & (0x80 >> f))
      for (int b = 0; b < 4; b++)
        ctx.cr[4 * f + b] = (v >> (31 - (4 * f + b))) & 1;
}
PPC_FORCEINLINE uint64_t ppc_fctiwz(double v) {
  int32_t r;
  if (v != v) r = INT32_MIN;
  else if (v >= 2147483647.0) r = INT32_MAX;
  else if (v <= -2147483648.0) r = INT32_MIN;
  else r = (int32_t)v;
  return 0xFFF8000000000000ull | (uint32_t)r;
}
PPC_FORCEINLINE uint64_t ppc_fctiw(PPCContext& ctx, double v) {
  double rv;
  switch (ctx.fpscr & 3) {
    case 0: rv = std::nearbyint(v); break;
    case 1: rv = std::trunc(v); break;
    case 2: rv = std::ceil(v); break;
    default: rv = std::floor(v); break;
  }
  return ppc_fctiwz(rv);
}
PPC_FORCEINLINE void ppc_mtfsf(PPCContext& ctx, uint32_t fm, uint32_t v) {
  uint32_t m = 0;
  for (int i = 0; i < 8; i++) if (fm & (1u << i)) m |= 0xFu << (4 * i);
  ctx.fpscr = (ctx.fpscr & ~m) | (v & m);
}
// Paired-single quantised load/store (GQR types 4-7; else float).
PPC_FORCEINLINE float ppc_dequant(uint32_t raw, uint32_t type, int scale_bits) {
  float f;
  switch (type) {
    case 4: f = (float)(uint8_t)raw; break;
    case 5: f = (float)(uint16_t)raw; break;
    case 6: f = (float)(int8_t)raw; break;
    case 7: f = (float)(int16_t)raw; break;
    default: std::memcpy(&f, &raw, 4); return f;
  }
  int sb = scale_bits & 63;  // upstream table: sb<32 -> 2^-sb, else 2^sb
  return std::ldexp(f, sb < 32 ? -sb : sb);
}
PPC_FORCEINLINE uint32_t ppc_quant(float v, uint32_t type, int scale_bits) {
  if (type == 0) { uint32_t u; std::memcpy(&u, &v, 4); return u; }
  int sb = scale_bits & 63;
  float s = std::ldexp(v, sb < 32 ? sb : -sb);
  float lo = 0, hi = 0;
  switch (type) {
    case 4: lo = 0; hi = 255; break;
    case 5: lo = 0; hi = 65535; break;
    case 6: lo = -128; hi = 127; break;
    case 7: lo = -32768; hi = 32767; break;
    default: break;
  }
  if (!(s > lo)) s = lo;
  if (s > hi) s = hi;
  return (uint32_t)(int32_t)s;
}
PPC_FORCEINLINE void ppc_psq_load(PPCContext& ctx, uint8_t* base, uint32_t ea,
                                  uint32_t w, uint32_t i, uint32_t d) {
  uint32_t gqr = ctx.gqr[i & 7];
  uint32_t type = (gqr >> 16) & 7;
  int scale = (gqr >> 24) & 0x3F;
  float p0, p1;
  switch (type) {
    case 4: case 6:
      p0 = ppc_dequant(ld8(base, ea), type, scale);
      p1 = w ? 1.0f : ppc_dequant(ld8(base, ea + 1), type, scale); break;
    case 5: case 7:
      p0 = ppc_dequant(ld16(base, ea), type, scale);
      p1 = w ? 1.0f : ppc_dequant(ld16(base, ea + 2), type, scale); break;
    default:
      p0 = ldf32(base, ea);
      p1 = w ? 1.0f : ldf32(base, ea + 4); break;
  }
  ctx.f[d].f64 = (double)p0;
  ctx.f[d].ps1 = (double)p1;
}
PPC_FORCEINLINE void ppc_psq_store(PPCContext& ctx, uint8_t* base, uint32_t ea,
                                   uint32_t w, uint32_t i, uint32_t s) {
  uint32_t gqr = ctx.gqr[i & 7];
  uint32_t type = gqr & 7;
  int scale = (gqr >> 8) & 0x3F;
  float p0 = (float)ctx.f[s].f64, p1 = (float)ctx.f[s].ps1;
  switch (type) {
    case 4: case 6:
      st8(base, ea, ppc_quant(p0, type, scale));
      if (!w) st8(base, ea + 1, ppc_quant(p1, type, scale));
      break;
    case 5: case 7:
      st16(base, ea, ppc_quant(p0, type, scale));
      if (!w) st16(base, ea + 2, ppc_quant(p1, type, scale));
      break;
    default:
      stf32(base, ea, p0);
      if (!w) stf32(base, ea + 4, p1);
      break;
  }
}
