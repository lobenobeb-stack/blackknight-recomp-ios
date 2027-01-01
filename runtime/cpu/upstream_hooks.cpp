// Upstream runtime hooks (milestone 30). GPL-2.0-only.
// Semantics follow public upstream BlackKnightRecomp @497c652
// (runtime/cpu/cpu.cpp, runtime/hw/mmio.cpp, runtime/input/
// wpad_hle.cpp, runtime/kernel/hle_os.cpp+threads.cpp) adapted to
// this port's seams; no upstream code copied. Counted gates are
// named in upstream_hooks.h. Guest memory access here goes through
// the shim ld/st helpers (masked arena + MMIO trap + fault count).
#include "upstream_hooks.h"
#include <chrono>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <utility>
#include <vector>
#include "../input/wpad_traps.h"
#include "../kernel/guest_memory.h"

extern "C" volatile uint32_t g_ppcIrqPending; volatile uint32_t g_ppcIrqPending = 0;
extern "C" uint32_t g_tasProbe[16]; uint32_t g_tasProbe[16] = {};
extern "C" uint32_t g_cfgFrameRate; uint32_t g_cfgFrameRate = 30;
#ifdef BKR_CALL_COUNTS
extern "C" uint32_t g_callCounts[0x200000] = {};
#endif
// g_ppcRelease/g_ppcDelta/g_ppcDeltaCount/g_ppcRegionCode come from
// generated ppc_regions.cpp in private builds. Public/synthetic
// builds that link generated-shaped TUs without ppc_regions.cpp
// define BKR_HOOKS_DEFINE_REGION_GLOBALS to get single-release
// defaults (release 0 = RENE8P index, no deltas) instead.
#ifdef BKR_HOOKS_DEFINE_REGION_GLOBALS
extern "C" uint32_t g_ppcRelease; uint32_t g_ppcRelease = 0;
extern "C" uint32_t g_ppcDelta[]; uint32_t g_ppcDelta[1] = {};
extern "C" const uint32_t g_ppcDeltaCount; const uint32_t g_ppcDeltaCount = 0;
#endif

namespace {
bkr::HookDiagnostics g_diag;
std::unordered_map<uint32_t, PPCFunc> g_funcs;
bkr::MmioBus* g_mmio = nullptr;
bkr::PadProvider g_pad;
uint32_t g_retrace = 0;
uint64_t g_tb_offset = 0;
uint64_t g_dec_deadline = 0;
bool g_dec_armed = false;
struct PendingCb { uint32_t cb, chan, result; };
std::vector<PendingCb> g_pending;
uint32_t g_sampling_cb[4] = {}, g_connect_cb[4] = {}, g_extension_cb[4] = {};
uint32_t g_data_format[4] = {};
bool g_motor_enabled = true, g_speaker[4] = {}, g_wpad_init = false;
uint64_t HostTb() {
  using namespace std::chrono;
  static const auto t0 = steady_clock::now();
  uint64_t ns = (uint64_t)duration_cast<nanoseconds>(
                    steady_clock::now() - t0).count();
  // 243 MHz / 4 = 60.75 MHz: ticks = ns * 6075 / 100000.
  __uint128_t t = (__uint128_t)ns * 6075u;
  return (uint64_t)(t / 100000u) + g_tb_offset;
}
bool Connected(int chan) {
  return chan == 0 && g_pad && g_pad().connected;
}
void QueueCb(uint32_t cb, uint32_t chan, uint32_t result) {
  if (!cb) return;
  g_pending.push_back({cb, chan, result});
  g_diag.wpad_callbacks_queued++;
}
}  // namespace

namespace bkr {
const HookDiagnostics& GetHookDiagnostics() { return g_diag; }
void ResetHookDiagnostics() { g_diag = HookDiagnostics{}; }
bool RegisterPpcFunc(uint32_t guest_pc, PPCFunc fn) {
  if (!fn || g_funcs.count(guest_pc)) return false;
  g_funcs[guest_pc] = fn;
  return true;
}
size_t PpcFuncCount() { return g_funcs.size(); }
void SetMmioBus(MmioBus* bus) { g_mmio = bus; }
void SetPadProvider(PadProvider p) { g_pad = std::move(p); }
void SetRetraceCount(uint32_t v) { g_retrace = v; }
uint32_t RetraceCount() { return g_retrace; }
void SetTimebaseTicks(uint64_t v) { g_tb_offset = v - (HostTb() - g_tb_offset); }
uint64_t TimebaseTicks() { return HostTb(); }
void SetDecrementer(uint32_t v) {
  g_dec_deadline = HostTb() + (int64_t)(int32_t)v;
  g_dec_armed = !(v & 0x80000000u);
  if (g_dec_armed && (int64_t)(HostTb() - g_dec_deadline) >= 0)
    g_ppcIrqPending = 1;
}
uint32_t Decrementer() {
  return (uint32_t)(int64_t)(g_dec_deadline - HostTb());
}
size_t PumpWpadCallbacks(PPCContext& ctx, uint8_t* base) {
  size_t n = 0;
  std::vector<PendingCb> due;
  due.swap(g_pending);
  for (auto& p : due) {
    PPCContext saved = ctx;
    ctx.r[3] = p.chan;
    ctx.r[4] = p.result;
    ppc_call_indirect(ctx, base, p.cb);
    ctx = saved;
    g_diag.wpad_callbacks_fired++;
    n++;
  }
  return n;
}
}  // namespace bkr

extern "C" void bkr_ppc_mem_fault(uint32_t ea, int) {
  g_diag.mem_faults++;
  g_diag.last_mem_fault = ea;
}
extern "C" PPCFunc ppc_lookup(uint32_t addr) {
  auto it = g_funcs.find(addr);
  return it == g_funcs.end() ? nullptr : it->second;
}
extern "C" void ppc_call_indirect(PPCContext& ctx, uint8_t* base,
                                  uint32_t addr) {
  g_diag.indirect_calls++;
  if (PPCFunc f = ppc_lookup(addr)) { f(ctx, base); return; }
  // Module import trampoline (stw r12,4(r1); lis/addi r12,target;
  // mtctr r12; lwz r12,4(r1); bctr) -> jump to recompiled target.
  // Read through shim helpers so a bad addr faults counted, not wild.
  if (!(addr & 3) && bkr::CanonAddr(addr) != UINT32_MAX) {
    uint32_t w[6];
    for (int i = 0; i < 6; i++) w[i] = ld32n(base, addr + 4 * i);
    if (w[0] == 0x91810004u && (w[1] >> 16) == 0x3D80u &&
        (w[2] >> 16) == 0x398Cu && w[3] == 0x7D8903A6u &&
        w[4] == 0x81810004u && w[5] == 0x4E800420u) {
      uint32_t target =
          (w[1] << 16) + (uint32_t)(int32_t)(int16_t)(w[2] & 0xFFFF);
      st32n(base, ctx.r[1] + 4, ctx.r[12]);
      ctx.ctr = target;
      if (ppc_lookup(target)) { ppc_call_indirect(ctx, base, target); return; }
    }
  }
  // No interpreter fallback yet (HOME-menu RSO gate): count + return.
  // Caller continues at lr; session diagnostics name the PC. This is
  // a stated gate, not faked execution of the uncovered function.
  g_diag.indirect_uncovered++;
  g_diag.last_uncovered_pc = addr;
  g_diag.last_uncovered_lr = ctx.lr;
}
extern "C" void ppc_check_irq(PPCContext& ctx, uint8_t*) {
  g_diag.irq_checks++;
  bool dec = g_dec_armed && (int64_t)(HostTb() - g_dec_deadline) >= 0;
  if ((g_ppcIrqPending || dec) && (ctx.msr & 0x8000u)) {
    // Delivery into guest exception vectors needs fiber/thread
    // context semantics (counted gate); clear pending so generated
    // PPC_CHECK_IRQ does not spin, record that it happened.
    g_diag.irq_delivered++;
    g_diag.ovr_unimplemented++;
    g_ppcIrqPending = 0;
    g_dec_armed = false;
  }
}
// MMIO: 32-bit bus seam; 8/16-bit are lanes of the 32-bit register
// (upstream read16/write16 RMW semantics for non-16-bit blocks).
extern "C" uint32_t mmio_read32(uint32_t ea) {
  g_diag.mmio_reads++;
  uint32_t v = 0;
  if (!g_mmio || !g_mmio->Read32(ea & ~3u, v)) {
    g_diag.mmio_faults++;
    g_diag.last_mmio_fault = ea;
    return 0;
  }
  return v;
}
extern "C" uint32_t mmio_read16(uint32_t ea) {
  uint32_t v = mmio_read32(ea & ~3u);
  return (ea & 2) ? (v & 0xFFFF) : (v >> 16);
}
extern "C" uint32_t mmio_read8(uint32_t ea) {
  uint32_t v = mmio_read16(ea & ~1u);
  return (ea & 1) ? (v & 0xFF) : (v >> 8);
}
extern "C" void mmio_write32(uint32_t ea, uint32_t v) {
  g_diag.mmio_writes++;
  if (!g_mmio || !g_mmio->Write32(ea & ~3u, v)) {
    g_diag.mmio_faults++;
    g_diag.last_mmio_fault = ea;
  }
}
extern "C" void mmio_write16(uint32_t ea, uint32_t v) {
  uint32_t cur = mmio_read32(ea & ~3u);
  if (ea & 2) cur = (cur & 0xFFFF0000u) | (v & 0xFFFF);
  else cur = (cur & 0xFFFFu) | (v << 16);
  mmio_write32(ea & ~3u, cur);
}
extern "C" void mmio_write8(uint32_t ea, uint32_t v) {
  uint32_t cur = mmio_read16(ea & ~1u);
  if (ea & 1) cur = (cur & 0xFF00u) | (v & 0xFF);
  else cur = (cur & 0xFFu) | ((v & 0xFF) << 8);
  mmio_write16(ea & ~1u, cur);
}
extern "C" uint32_t ppc_mftb(PPCContext&, uint32_t tbr) {
  uint64_t tb = HostTb();
  return tbr == 269 ? (uint32_t)(tb >> 32) : (uint32_t)tb;
}
extern "C" uint32_t ppc_mfspr(PPCContext& ctx, uint32_t spr) {
  g_diag.spr_reads++;
  switch (spr) {
    case 18: return ctx.dsisr;
    case 19: return ctx.dar;
    case 22: return bkr::Decrementer();
    case 26: return ctx.srr0;
    case 27: return ctx.srr1;
    case 268: case 269: return ppc_mftb(ctx, spr);
    case 272: case 273: case 274: case 275: return ctx.sprg[spr - 272];
    case 282: return ctx.ear;
    case 287: return 0x00087102u;  // PVR: Broadway
    case 920: return ctx.hid2;
    case 921: return ctx.wpar;
    case 922: return ctx.dma_u;
    case 923: return ctx.dma_l;
    case 936: case 952: return ctx.mmcr0;
    case 956: return ctx.mmcr1;
    case 953: case 954: case 957: case 958: return 0;
    case 1008: return ctx.hid0;
    case 1009: return ctx.hid1;
    case 1011: return ctx.hid4;
    case 1017: return ctx.l2cr;
    case 1019: return ctx.ictc;
    case 1020: case 1021: case 1022: return ctx.thrm[spr - 1020];
    default:
      g_diag.spr_unhandled++;
      g_diag.last_unhandled_spr = spr;
      return 0;
  }
}
extern "C" void ppc_mtspr(PPCContext& ctx, uint8_t* base, uint32_t spr,
                          uint32_t v) {
  g_diag.spr_writes++;
  switch (spr) {
    case 18: ctx.dsisr = v; break;
    case 19: ctx.dar = v; break;
    case 22: bkr::SetDecrementer(v); break;
    case 26: ctx.srr0 = v; break;
    case 27: ctx.srr1 = v; break;
    case 284:
      bkr::SetTimebaseTicks((HostTb() & 0xFFFFFFFF00000000ull) | v); break;
    case 285:
      bkr::SetTimebaseTicks((HostTb() & 0xFFFFFFFFull) | ((uint64_t)v << 32));
      break;
    case 272: case 273: case 274: case 275: ctx.sprg[spr - 272] = v; break;
    case 282: ctx.ear = v; break;
    case 920: ctx.hid2 = v; break;
    case 921: ctx.wpar = v; break;
    case 922: ctx.dma_u = v; break;
    case 923: {
      ctx.dma_l = v;
      if (v & 2) {  // locked-cache DMA trigger
        uint32_t mem = ctx.dma_u & ~31u, lc = v & ~31u;
        uint32_t len = (((ctx.dma_u & 0x1F) << 2) | ((v >> 2) & 3));
        if (len == 0) len = 128;
        len *= 32;
        // Locked cache (0xE0000000) is not arena-backed here: counted
        // gate unless both ends translate into RAM.
        uint32_t src = (v & 0x10) ? mem : lc, dst = (v & 0x10) ? lc : mem;
        if (bkr::CanonAddr(src) != UINT32_MAX &&
            bkr::CanonAddr(dst) != UINT32_MAX &&
            bkr::CanonAddr(src + len - 1) != UINT32_MAX &&
            bkr::CanonAddr(dst + len - 1) != UINT32_MAX) {
          std::memmove(base + bkr::CanonAddr(dst),
                       base + bkr::CanonAddr(src), len);
        } else {
          g_diag.ovr_unimplemented++;
          bkr_ppc_mem_fault(lc, 1);
        }
        ctx.dma_l &= ~2u;
      }
      break;
    }
    case 936: case 952: ctx.mmcr0 = v; break;
    case 956: ctx.mmcr1 = v; break;
    case 953: case 954: case 957: case 958: break;
    case 1008: ctx.hid0 = v; break;
    case 1009: ctx.hid1 = v; break;
    case 1011: ctx.hid4 = v; break;
    case 1017: ctx.l2cr = v; break;
    case 1019: ctx.ictc = v; break;
    case 1020: case 1021: case 1022: ctx.thrm[spr - 1020] = v; break;
    default:
      if (spr >= 528 && spr <= 575) break;  // BATs: no MMU emulation
      g_diag.spr_unhandled++;
      g_diag.last_unhandled_spr = spr;
      break;
  }
}
extern "C" void ppc_mtmsr(PPCContext& ctx, uint8_t* base, uint32_t v) {
  uint32_t old = ctx.msr;
  ctx.msr = v;
  if ((v & 0x8000u) && !(old & 0x8000u) && g_ppcIrqPending)
    ppc_check_irq(ctx, base);
}
extern "C" void ppc_sc(PPCContext&, uint8_t*, uint32_t) {
  g_diag.sc_calls++;  // SDK cache-sync syscall: nothing to do
}
extern "C" void ppc_rfi(PPCContext& ctx, uint8_t* base) {
  g_diag.rfi_calls++;
  ctx.msr = ctx.srr1;
  uint32_t t = ctx.srr0;
  if (t < 0x80000000u) t |= 0x80000000u;
  if (t == ctx.lr) return;
  if (PPCFunc f = ppc_lookup(t)) { f(ctx, base); return; }
  g_diag.indirect_uncovered++;
  g_diag.last_uncovered_pc = t;
  g_diag.last_uncovered_lr = ctx.lr;
}
extern "C" void ppc_trap(PPCContext&, uint8_t*, uint32_t, uint32_t to,
                         uint32_t a, uint32_t b) {
  int32_t sa = (int32_t)a, sb = (int32_t)b;
  if (((to & 16) && sa < sb) || ((to & 8) && sa > sb) ||
      ((to & 4) && sa == sb) || ((to & 2) && a < b) ||
      ((to & 1) && a > b))
    g_diag.traps++;
}
extern "C" void ppc_illegal(PPCContext&, uint8_t*, uint32_t addr,
                            uint32_t insn) {
  g_diag.illegal++;
  g_diag.last_illegal_pc = addr;
  g_diag.last_illegal_insn = insn;
}
extern "C" void ppc_lswi(PPCContext& ctx, uint8_t* base, uint32_t ea,
                         uint32_t rd, uint32_t nb) {
  if (nb == 0) nb = 32;
  uint32_t r = rd - 1, i = 0;
  while (nb > 0) {
    if (i == 0) { r = (r + 1) & 31; ctx.r[r] = 0; }
    ctx.r[r] |= ld8(base, ea) << (24 - i);
    i = (i + 8) & 31; ea++; nb--;
  }
}
extern "C" void ppc_stswi(PPCContext& ctx, uint8_t* base, uint32_t ea,
                          uint32_t rs, uint32_t nb) {
  if (nb == 0) nb = 32;
  uint32_t r = rs - 1, i = 0;
  while (nb > 0) {
    if (i == 0) r = (r + 1) & 31;
    st8(base, ea, (ctx.r[r] >> (24 - i)) & 0xFF);
    i = (i + 8) & 31; ea++; nb--;
  }
}
extern "C" void ppc_lswx(PPCContext& ctx, uint8_t* base, uint32_t ea,
                         uint32_t rd) {
  for (uint32_t k = 0; k < ctx.xer_bc; k++) {
    uint32_t reg = (rd + k / 4) & 31;
    if ((k & 3) == 0) ctx.r[reg] = 0;
    ctx.r[reg] |= ld8(base, ea + k) << (24 - 8 * (k & 3));
  }
}
extern "C" void ppc_stswx(PPCContext& ctx, uint8_t* base, uint32_t ea,
                          uint32_t rs) {
  for (uint32_t k = 0; k < ctx.xer_bc; k++) {
    uint32_t reg = (rs + k / 4) & 31;
    st8(base, ea + k, (ctx.r[reg] >> (24 - 8 * (k & 3))) & 0xFF);
  }
}
// Host approximations; exact Gekko estimate tables are a stated
// gate (upstream cpu.cpp tables, Dolphin-derived).
extern "C" double ppc_fres(double v) { return 1.0 / v; }
extern "C" double ppc_frsqrte(double v) { return 1.0 / std::sqrt(v); }

// ------------------------------------------------------------- ovr_*
// The 33 overrides generated ppc_recomp.h declares for RENE8P.
// Guest PCs (USA) from upstream game_addrs.inc, for diagnostics.
#define OVR(name, pc) \
  extern "C" void ovr_##name([[maybe_unused]] PPCContext& ctx, uint8_t* base)
namespace {
void Unimplemented(uint32_t pc) {
  g_diag.ovr_unimplemented++;
  g_diag.last_unimplemented_ovr_pc = pc;
}
void WriteGuest(uint8_t* base, uint32_t ea, const uint8_t* p, size_t n) {
  for (size_t i = 0; i < n; i++) st8(base, ea + (uint32_t)i, p[i]);
}
}  // namespace
OVR(OSSaveContext, 0x8053DAB0) {
  (void)base; g_diag.ovr_calls++; Unimplemented(0x8053DAB0u);
  ctx.r[3] = 0;  // fiber context switch gate; see header
}
OVR(OSLoadContext, 0x8053DB30) {
  (void)base; g_diag.ovr_calls++; Unimplemented(0x8053DB30u);
}
OVR(OSInitContext, 0x8053DC94) {
  (void)base; g_diag.ovr_calls++; Unimplemented(0x8053DC94u);
}
OVR(OSEnableInterrupts, 0x80541740) {
  g_diag.ovr_calls++;
  uint32_t old = ctx.msr;
  ctx.msr |= 0x8000u;
  ctx.r[3] = (old & 0x8000u) ? 1 : 0;
  if (g_ppcIrqPending) ppc_check_irq(ctx, base);
}
OVR(OSReport, 0x8053E07C) {
  (void)base; g_diag.ovr_calls++; g_diag.os_reports++;
  // Format string stays in guest memory; diagnostics count only,
  // contents are not copied out (private-data hygiene).
}
OVR(OSPanic, 0x8053E10C) {
  (void)base; g_diag.ovr_calls++; g_diag.os_panics++;
  Unimplemented(0x8053E10Cu);
}
OVR(OSFatal, 0x8054024C) {
  (void)base; g_diag.ovr_calls++; g_diag.os_fatals++;
  Unimplemented(0x8054024Cu);
}
OVR(VIGetRetraceCount, 0x80554C58) {
  (void)base; g_diag.ovr_calls++; ctx.r[3] = g_retrace;
}
OVR(WPADInit, 0x803D3750) {
  (void)base; g_diag.ovr_calls++; g_wpad_init = true;
}
OVR(WPADGetStatus, 0x803D37D0) {
  (void)base; g_diag.ovr_calls++; ctx.r[3] = 3;  // WPAD_STATE_SETUP
}
OVR(WPADGetRadioSensitivity, 0x803D37D4) {
  (void)base; g_diag.ovr_calls++; ctx.r[3] = 100;
}
OVR(WPADGetAccGravityUnit, 0x803D4910) {
  g_diag.ovr_calls++;
  if (ctx.r[5]) {
    st16(base, ctx.r[5], 100);
    st16(base, ctx.r[5] + 2, 100);
    st16(base, ctx.r[5] + 4, 100);
  }
}
OVR(WPADDisconnect, 0x803D4A0C) {
  (void)base; g_diag.ovr_calls++; ctx.r[3] = 0;
}
OVR(WPADProbe, 0x803D4B58) {
  g_diag.ovr_calls++;
  int chan = (int)ctx.r[3];
  if (chan < 0 || chan > 3 || !Connected(chan)) {
    if (ctx.r[4]) st32(base, ctx.r[4], 253);  // WPAD_DEV_NOT_FOUND-ish
    ctx.r[3] = (uint32_t)-1;                  // WPAD_ERR_NO_CONTROLLER
    return;
  }
  if (ctx.r[4]) st32(base, ctx.r[4], bkr::kWpadDevFreestyle);
  ctx.r[3] = 0;
}
OVR(WPADSetSamplingCallback, 0x803D4BE4) {
  (void)base; g_diag.ovr_calls++;
  uint32_t old = g_sampling_cb[ctx.r[3] & 3];
  g_sampling_cb[ctx.r[3] & 3] = ctx.r[4];
  ctx.r[3] = old;
}
OVR(WPADSetConnectCallback, 0x803D4C6C) {
  (void)base; g_diag.ovr_calls++;
  uint32_t old = g_connect_cb[ctx.r[3] & 3];
  g_connect_cb[ctx.r[3] & 3] = ctx.r[4];
  ctx.r[3] = old;
  if (ctx.r[4]) QueueCb(ctx.r[4], ctx.r[3] & 3, 0);
}
OVR(WPADSetExtensionCallback, 0x803D4CF4) {
  (void)base; g_diag.ovr_calls++;
  uint32_t old = g_extension_cb[ctx.r[3] & 3];
  g_extension_cb[ctx.r[3] & 3] = ctx.r[4];
  ctx.r[3] = old;
  if (ctx.r[4]) QueueCb(ctx.r[4], ctx.r[3] & 3, 0);
}
OVR(WPADGetDataFormat, 0x803D4D50) {
  (void)base; g_diag.ovr_calls++; ctx.r[3] = g_data_format[ctx.r[3] & 3];
}
OVR(WPADSetDataFormat, 0x803D4D94) {
  (void)base; g_diag.ovr_calls++;
  int chan = (int)ctx.r[3];
  if (chan < 0 || chan > 3 || !Connected(chan)) {
    ctx.r[3] = (uint32_t)-1;
    return;
  }
  g_data_format[chan] = ctx.r[4];
  ctx.r[3] = 0;
}
OVR(WPADGetInfoAsync, 0x803D4EA0) {
  g_diag.ovr_calls++;
  int chan = (int)ctx.r[3];
  if (chan < 0 || chan > 3 || !Connected(chan)) {
    ctx.r[3] = (uint32_t)-1;
    return;
  }
  if (ctx.r[4]) {
    uint32_t info = ctx.r[4];
    st32(base, info + 0, 1); st32(base, info + 4, 0);
    st32(base, info + 8, 1); st32(base, info + 12, 0);
    st32(base, info + 16, 0);
    st8(base, info + 20, 4);
    st8(base, info + 21, (uint8_t)(1 << chan));
    st8(base, info + 22, 0); st8(base, info + 23, 0);
  }
  QueueCb(ctx.r[5], (uint32_t)chan, 0);
  ctx.r[3] = 0;
}
OVR(WPADControlMotor, 0x803D50C0) {
  (void)base; g_diag.ovr_calls++; Unimplemented(0x803D50C0u);
}
OVR(WPADEnableMotor, 0x803D518C) {
  (void)base; g_diag.ovr_calls++; g_motor_enabled = ctx.r[3] != 0;
}
OVR(WPADIsMotorEnabled, 0x803D51C0) {
  (void)base; g_diag.ovr_calls++; ctx.r[3] = g_motor_enabled ? 1 : 0;
}
OVR(WPADRead, 0x803D5488) {
  g_diag.ovr_calls++; g_diag.wpad_reads++;
  int chan = (int)ctx.r[3];
  if (chan < 0 || chan > 3 || !ctx.r[4]) return;
  bkr::PadState pad{}; pad.connected = false;
  if (chan == 0 && g_pad) pad = g_pad();
  uint8_t out[bkr::kWpadDataSize];
  bkr::PackWpadData(pad, out);
  WriteGuest(base, ctx.r[4], out, sizeof(out));
}
OVR(WPADIsSpeakerEnabled, 0x803D58E0) {
  (void)base; g_diag.ovr_calls++;
  ctx.r[3] = g_speaker[ctx.r[3] & 3] ? 1 : 0;
}
OVR(WPADControlSpeaker, 0x803D5924) {
  (void)base; g_diag.ovr_calls++;
  if (!Connected((int)ctx.r[3])) { ctx.r[3] = (uint32_t)-1; return; }
  if (ctx.r[4] == 0) g_speaker[ctx.r[3] & 3] = false;
  else if (ctx.r[4] == 1) g_speaker[ctx.r[3] & 3] = true;
  QueueCb(ctx.r[5], ctx.r[3], 0);
  ctx.r[3] = 0;
}
OVR(WPADGetSpeakerVolume, 0x803D6F40) {
  (void)base; g_diag.ovr_calls++; ctx.r[3] = 0x58;
}
OVR(WPADCanSendStreamData, 0x803D70FC) {
  (void)base; g_diag.ovr_calls++;
  ctx.r[3] = Connected((int)ctx.r[3]) ? 1 : 0;
}
OVR(WPADSendStreamData, 0x803D7180) {
  (void)base; g_diag.ovr_calls++; Unimplemented(0x803D7180u);
  ctx.r[3] = 0;  // speaker ADPCM decode gate, counted above
}
OVR(WPADIsDpdEnabled, 0x803D73C4) {
  (void)base; g_diag.ovr_calls++; ctx.r[3] = 1;
}
OVR(WPADControlDpd, 0x803D7498) {
  (void)base; g_diag.ovr_calls++;
  QueueCb(ctx.r[5], ctx.r[3], 0);
  ctx.r[3] = 0;
}
OVR(WPADControlExtension, 0x803D8518) {
  (void)base; g_diag.ovr_calls++;
  QueueCb(ctx.r[5], ctx.r[3], 0);
  ctx.r[3] = 0;
}
OVR(KPADReadCore, 0x80574558) {
  // Upstream pumps WPAD then calls the recompiled original. The
  // original (fn_80574558_impl) is not registered in the dispatch
  // table (adapter registers the ovr forwarder), so calling the
  // original here is a counted gate until originals are wired.
  g_diag.ovr_calls++;
  bkr::PumpWpadCallbacks(ctx, base);
  Unimplemented(0x80574558u);
}
#undef OVR
