// Upstream runtime hooks (milestone 30). GPL-2.0-only.
// Semantics follow public upstream BlackKnightRecomp @497c652
// (runtime/cpu/cpu.cpp, runtime/hw/mmio.cpp, runtime/input/
// wpad_hle.cpp, runtime/kernel/hle_os.cpp+threads.cpp) adapted to
// this port's seams; no upstream code copied. Counted gates are
// named in upstream_hooks.h. Guest memory access here goes through
// the shim ld/st helpers (masked arena + MMIO trap + fault count).
#include "upstream_hooks.h"
#include "cpu_context.h"  // m46 bkr_dispatch_register
#include "ppc_context_bridge.h"  // m46 GuestBaseSlot definition
#include <chrono>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <utility>
#include <vector>
#include "../input/wpad_traps.h"
#include "../kernel/guest_memory.h"
#include "../platform/ios/fiber.h"
#include <memory>
#include <atomic>
#include <csetjmp>
// Weak fiber symbols: every real/synthetic link of this TU links
// fiber.cpp (+arm64 asm on arm64) -- CMake OBJECT lib, project.yml,
// and tools/test_tools.py. Weak only lets FiberBackendAvailable()
// probe for a backend; Mach-O does not null-resolve weak
// declarations, so omitting fiber.cpp is an undefined-symbol link
// error on macOS arm64 (Codemagic), not a counted-off fallback.
namespace bkr {
void FiberInit(Fiber&, uint8_t*, size_t, void (*)(void*), void*)
    __attribute__((weak));
void FiberSwitch(Fiber&, Fiber&) __attribute__((weak));
}  // namespace bkr

extern "C" __attribute__((visibility("default"), used)) volatile uint32_t g_ppcIrqPending = 0;
extern "C" __attribute__((visibility("default"), used)) uint32_t g_tasProbe[16] = {};
extern "C" __attribute__((visibility("default"), used)) uint32_t g_cfgFrameRate = 30;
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
uint32_t g_kpad_prev_buttons = 0;
bool g_clock_enabled = false;
// m70 cooperative stop state (see upstream_hooks.h).
std::atomic<bool> g_stop_requested{false};
thread_local std::jmp_buf* g_stop_jmp = nullptr;
void CheckGuestStop() {
  if (g_stop_requested.load(std::memory_order_acquire) && g_stop_jmp)
    std::longjmp(*g_stop_jmp, 1);
}
std::function<void()> g_clock_tick;
uint64_t g_clock_last_ns = 0;
bool g_in_irq = false;
// Guest thread fibers keyed by OSContext guest address (m37).
struct GuestFiber {
  bkr::Fiber fiber;
  std::vector<uint8_t> stack;
  uint32_t ctx_addr = 0;
  PPCContext* ctx_ptr = nullptr;  // live ctx of the running fiber
  uint8_t* base = nullptr;
  bool started = false;
  bool finished = false;
};
std::unordered_map<uint32_t, std::unique_ptr<GuestFiber>> g_fibers;
bkr::Fiber g_host_fiber;          // session/entry host stack
GuestFiber* g_current_fiber = nullptr;  // null = host stack
uint32_t g_resume_ctx_addr = 0;   // context the host stack saved as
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
bool RegisterPpcFuncCore(uint32_t guest_pc, PPCFunc fn) {
  if (!fn || g_funcs.count(guest_pc)) return false;
  g_funcs[guest_pc] = fn;
  return true;
}
size_t PpcFuncCount() { return g_funcs.size(); }
void SetMmioBus(MmioBus* bus) { g_mmio = bus; }
void SetPadProvider(PadProvider p) { g_pad = std::move(p); }
void SetRetraceCount(uint32_t v) {
  // m46 monotonic: the guest self-clock (ppc_check_irq) advances
  // g_retrace at 60Hz while guest code blocks, and RunFrame sets
  // it from its frame counter; an absolute store could move the
  // count backwards, so a guest polling VIGetRetraceCount for a
  // target field could wait forever / see time reverse.
  if (v > g_retrace) g_retrace = v;
}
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
size_t FireSamplingCallback(PPCContext& ctx, uint8_t* base) {
  if (!g_sampling_cb[0] || !Connected(0)) return 0;
  PPCContext saved = ctx;
  ctx.r[3] = 0;
  ppc_call_indirect(ctx, base, g_sampling_cb[0]);
  ctx = saved;
  g_diag.sampling_callbacks_fired++;
  return 1;
}
void SetIrqPending(bool pending) { g_ppcIrqPending = pending ? 1 : 0; }
static std::function<bool()> g_irq_level;
void SetIrqLevelProvider(std::function<bool()> p) { g_irq_level = std::move(p); }
void SetGuestClock(bool enabled, std::function<void()> on_tick) {
  g_clock_enabled = enabled;
  g_clock_tick = std::move(on_tick);
  g_clock_last_ns = 0;
}
void RequestGuestStop() {
  g_stop_requested.store(true, std::memory_order_release);
}
void ClearGuestStop() {
  g_stop_requested.store(false, std::memory_order_release);
}
bool GuestStopRequested() {
  return g_stop_requested.load(std::memory_order_acquire);
}
bool RunGuestGuarded(const std::function<void()>& fn) {
  std::jmp_buf buf;
  std::jmp_buf* prev = g_stop_jmp;
  g_stop_jmp = &buf;
  if (setjmp(buf) != 0) {  // longjmp from a poll/backedge check
    g_stop_jmp = prev;
    g_in_irq = false;
    g_current_fiber = nullptr;  // abandoned fiber: never resumed
    return true;
  }
  fn();
  g_stop_jmp = prev;
  return false;
}
void ResetHookSessionState() {
  ClearGuestStop();
  g_pending.clear();
  for (int i = 0; i < 4; i++) {
    g_sampling_cb[i] = g_connect_cb[i] = g_extension_cb[i] = 0;
    g_data_format[i] = 0;
    g_speaker[i] = false;
  }
  g_wpad_init = false;
  g_motor_enabled = true;
  g_kpad_prev_buttons = 0;
  g_ppcIrqPending = 0;
  g_dec_armed = false;
  g_in_irq = false;
  // Fibers of a previous session hold host stacks into dead guest
  // code; drop them (never switch into one again).
  g_fibers.clear();
  g_current_fiber = nullptr;
  g_resume_ctx_addr = 0;
  SetGuestClock(false, nullptr);
}
}  // namespace bkr

extern "C" __attribute__((visibility("default"), used)) void bkr_ppc_mem_fault(uint32_t ea, int) {
  g_diag.mem_faults++;
  g_diag.last_mem_fault = ea;
}
extern "C" __attribute__((visibility("default"), used)) PPCFunc ppc_lookup(uint32_t addr) {
  auto it = g_funcs.find(addr);
  return it == g_funcs.end() ? nullptr : it->second;
}
extern "C" __attribute__((visibility("default"), used)) void ppc_call_indirect(PPCContext& ctx, uint8_t* base,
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
namespace bkr {
void TickGuestClock(PPCContext* ctx, uint8_t* base) {
  // m37/m65 guest self-clocking retrace: a guest blocked inside
  // one generated call polling VIGetRetraceCount / VI MMIO / a
  // RAM flag must still see time pass; RunFrame never runs while
  // the guest call is blocked. Advance at 60Hz wall time here.
  // Session callback flushes FIFO + bumps Hollywood VI/PI.
  if (g_clock_enabled) {
    using namespace std::chrono;
    uint64_t ns = (uint64_t)duration_cast<nanoseconds>(
                      steady_clock::now().time_since_epoch()).count();
    if (!g_clock_last_ns) g_clock_last_ns = ns;
    while (ns - g_clock_last_ns >= 16666666ull) {
      g_clock_last_ns += 16666666ull;
      g_retrace++;
      g_diag.retrace_clock_ticks++;
      if (g_clock_tick) g_clock_tick();
      // m62: WPAD async/sampling callbacks starved while the
      // guest blocked inside one generated call (RunFrame never
      // returned to pump them, KPADReadCore may never be called
      // before title). Pump per retrace from the guest clock,
      // reentrancy-guarded; ctx is saved/restored by the pump.
      static thread_local bool pumping = false;
      if (!pumping && ctx && base && (ctx->msr & 0x8000u)) {
        pumping = true;
        bkr::PumpWpadCallbacks(*ctx, base);
        bkr::FireSamplingCallback(*ctx, base);
        pumping = false;
      }
      if (ns - g_clock_last_ns > 250000000ull) {
        g_clock_last_ns = ns;  // long hitch: don't burst-catch-up
        break;
      }
    }
  }
}
}  // namespace bkr
// m74 handler resolution. iPhone m73: PI cause 0x4000 mask
// 0x40f8, HW flag/mask bit30, MSR 0x9032 (EE set), IRQchk
// 4.1B, IRQ delivered 0. Pending+EE were true, so delivery
// itself failed: the only lookup was the exact vector
// 0x80000500, but that is a low-MEM1 stub the SDK installs at
// runtime (below DOL text) -- no recompiled function is
// registered there, and the no-handler path cleared pending
// forever despite the level staying asserted. Resolution
// order now: exact vector, SDK exception-handler table at
// 0x80003000 (WiiBrew Revolution OS: handler array, external
// id 4, decrementer id 8), then a branch target scanned from
// the guest vector stub itself.
static PPCFunc ResolveIrqHandler(uint8_t* base, uint32_t vector,
                                 uint32_t exc_id, uint32_t& out_pc) {
  out_pc = 0;
  if (PPCFunc f = ppc_lookup(vector)) { out_pc = vector; return f; }
  if (PPCFunc f = ppc_lookup(vector & 0x7FFFFFFFu)) {
    out_pc = vector & 0x7FFFFFFFu; return f;
  }
  if (!base) return nullptr;
  uint32_t table = ld32n(base, 0x80003000u + 4 * exc_id);
  if (table && ppc_lookup(table)) { out_pc = table; return ppc_lookup(table); }
  // Scan the 0x100-byte vector stub for a branch / lis-ori-mtctr
  // target that is a recompiled function.
  uint32_t reg[32] = {};
  for (uint32_t off = 0; off < 0x100; off += 4) {
    uint32_t w = ld32n(base, vector + off);
    uint32_t op = w >> 26;
    if (op == 18 && !(w & 1u)) {  // b/ba, not bl
      int32_t imm = (int32_t)(w & 0x03FFFFFCu);
      if (imm & 0x02000000) imm -= 0x04000000;
      uint32_t t = (w & 2u) ? (uint32_t)imm : vector + off + (uint32_t)imm;
      if (ppc_lookup(t)) { out_pc = t; return ppc_lookup(t); }
    } else if (op == 15 && ((w >> 16) & 31) == 0) {  // lis rD
      reg[(w >> 21) & 31] = w << 16;
    } else if (op == 24 || op == 14) {  // ori/addi rA,rS,imm
      uint32_t rs = (w >> 21) & 31, ra = (w >> 16) & 31;
      uint32_t v = reg[rs] + (op == 24 ? (w & 0xFFFFu)
                                        : (uint32_t)(int32_t)(int16_t)w);
      reg[ra] = v;
      if (ppc_lookup(v)) { out_pc = v; return ppc_lookup(v); }
    }
  }
  if (table) out_pc = table;  // diagnostics: table entry, uncovered
  return nullptr;
}
// m74: the vector stub saves essential regs into the current
// OSContext before branching to the SDK handler; skipping the
// stub must do the same or the handler reads stale context.
// Layout: gpr 0x00, cr 0x80, lr 0x84, ctr 0x88, xer 0x8C,
// srr0 0x198, srr1 0x19C, state 0x1A2 (bit1 = GPRs saved).
static uint32_t SaveExceptionContext(PPCContext& ctx, uint8_t* base) {
  if (!base) return 0;
  uint32_t addr = ld32n(base, 0x800000D8u);  // current ctx (translated)
  if (!addr || (addr & 3u) || bkr::CanonAddr(addr) == UINT32_MAX)
    addr = ld32n(base, 0x800000C0u);         // current ctx (real mode)
  if (!addr || (addr & 3u) || bkr::CanonAddr(addr) == UINT32_MAX)
    return 0;
  if (addr < 0x80000000u) addr |= 0x80000000u;
  for (int i = 0; i < 32; i++) st32n(base, addr + 4 * i, ctx.r[i]);
  st32n(base, addr + 0x80, ppc_get_cr(ctx));
  st32n(base, addr + 0x84, ctx.lr);
  st32n(base, addr + 0x88, ctx.ctr);
  st32n(base, addr + 0x8C, ppc_get_xer(ctx));
  st32n(base, addr + 0x198, ctx.srr0);
  st32n(base, addr + 0x19C, ctx.srr1);
  uint32_t state = ld32n(base, addr + 0x1A0);
  st32n(base, addr + 0x1A0, state | 0x00020000u);
  return addr;
}
extern "C" __attribute__((visibility("default"), used)) void ppc_check_irq(PPCContext& ctx, uint8_t* base) {
  CheckGuestStop();  // m70: loop backedges are stop points
  g_diag.irq_checks++;
  g_diag.last_msr = ctx.msr;
  bool dec = g_dec_armed && (int64_t)(HostTb() - g_dec_deadline) >= 0;
  // m74: refresh pending from the device level every check.
  // on_irq is edge wiring; if it was ever missed/cleared while
  // PI/HW levels stayed asserted (m73 photo), pending must
  // still assert here instead of stranding a sleeping guest.
  if (!g_ppcIrqPending && bkr::g_irq_level && bkr::g_irq_level())
    g_ppcIrqPending = 1;
  g_diag.irq_pending_flag = g_ppcIrqPending;
  static thread_local uint32_t throttle = 0;
  if (g_ppcIrqPending || dec || ((++throttle & 0xFFFu) == 0))
    bkr::TickGuestClock(&ctx, base);
  if (!(g_ppcIrqPending || dec) || !(ctx.msr & 0x8000u) || g_in_irq)
    return;
  bool ext = g_ppcIrqPending != 0;
  uint32_t vector = ext ? 0x80000500u : 0x80000900u;
  uint32_t exc_id = ext ? 4u : 8u;
  uint32_t handler_pc = 0;
  PPCFunc handler = ResolveIrqHandler(base, vector, exc_id, handler_pc);
  g_diag.last_irq_handler = handler_pc;
  if (!handler) {
    // m74: do NOT clear pending. The level is still asserted;
    // clearing it stranded the guest polling a completion flag
    // for billions of checks (m73). Throttle the retry/count
    // so a not-yet-installed handler table is re-read later
    // without burning the loop on lookups.
    static thread_local uint64_t last_no_handler_check = 0;
    if (g_diag.irq_checks - last_no_handler_check >= (1u << 20) ||
        last_no_handler_check == 0) {
      last_no_handler_check = g_diag.irq_checks;
      g_diag.irq_no_handler++;
      g_diag.ovr_unimplemented++;
    }
    return;
  }
  g_ppcIrqPending = 0;
  if (dec && !ext) g_dec_armed = false;
  uint32_t saved_lr = ctx.lr, saved_msr = ctx.msr;
  uint32_t saved_r3 = ctx.r[3], saved_r4 = ctx.r[4];
  ctx.srr0 = ctx.lr;             // return address approximation:
  ctx.srr1 = ctx.msr;            // generated code has no guest PC
  uint32_t osctx = SaveExceptionContext(ctx, base);
  ctx.r[3] = exc_id;             // SDK handler(exception, context)
  ctx.r[4] = osctx;
  ctx.msr &= ~0x8000u;           // EE off inside handler
  g_in_irq = true;
  handler(ctx, base);
  g_in_irq = false;
  ctx.lr = saved_lr;
  ctx.msr = saved_msr;
  ctx.r[3] = saved_r3;
  ctx.r[4] = saved_r4;
  g_diag.irq_delivered++;
  // m73 level-triggered re-pend (kept): still-asserted device
  // line must re-fire, not vanish.
  if (bkr::g_irq_level && bkr::g_irq_level()) g_ppcIrqPending = 1;
  g_diag.irq_pending_flag = g_ppcIrqPending;
}
// MMIO: width-aware bus seam (m37). 8/16-bit accesses go to the
// bus as lanes; the old RMW form emitted 4 FIFO bytes for every
// st8 to the write-gather pipe and re-triggered side-effect
// registers on the read half of every narrow write.
static uint32_t MmioRead(uint32_t ea, int width) {
  CheckGuestStop();  // m70: MMIO polls are stop points
  g_diag.mmio_reads++;
  bkr::TickGuestClock(nullptr, nullptr);  // m65 poll-wait clock
  uint32_t v = 0;
  if (!g_mmio || !g_mmio->Read(ea, v, width)) {
    g_diag.mmio_faults++;
    g_diag.last_mmio_fault = ea;
    return 0;
  }
  return (v & bkr::MmioLaneMask(ea, width)) >>
         bkr::MmioLaneShift(ea, width);
}
static void MmioWrite(uint32_t ea, uint32_t v, int width) {
  CheckGuestStop();
  g_diag.mmio_writes++;
  uint32_t lane = (v << bkr::MmioLaneShift(ea, width)) &
                  bkr::MmioLaneMask(ea, width);
  if (!g_mmio || !g_mmio->Write(ea, lane, width)) {
    g_diag.mmio_faults++;
    g_diag.last_mmio_fault = ea;
  }
}
extern "C" __attribute__((visibility("default"), used)) uint32_t mmio_read32(uint32_t ea) { return MmioRead(ea, 4); }
extern "C" __attribute__((visibility("default"), used)) uint32_t mmio_read16(uint32_t ea) { return MmioRead(ea, 2); }
extern "C" __attribute__((visibility("default"), used)) uint32_t mmio_read8(uint32_t ea) { return MmioRead(ea, 1); }
extern "C" __attribute__((visibility("default"), used)) void mmio_write32(uint32_t ea, uint32_t v) {
  MmioWrite(ea, v, 4);
}
extern "C" __attribute__((visibility("default"), used)) void mmio_write16(uint32_t ea, uint32_t v) {
  MmioWrite(ea, v, 2);
}
extern "C" __attribute__((visibility("default"), used)) void mmio_write8(uint32_t ea, uint32_t v) {
  MmioWrite(ea, v, 1);
}
extern "C" __attribute__((visibility("default"), used)) uint32_t ppc_mftb(PPCContext&, uint32_t tbr) {
  uint64_t tb = HostTb();
  return tbr == 269 ? (uint32_t)(tb >> 32) : (uint32_t)tb;
}
extern "C" __attribute__((visibility("default"), used)) uint32_t ppc_mfspr(PPCContext& ctx, uint32_t spr) {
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
extern "C" __attribute__((visibility("default"), used)) void ppc_mtspr(PPCContext& ctx, uint8_t* base, uint32_t spr,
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
extern "C" __attribute__((visibility("default"), used)) void ppc_mtmsr(PPCContext& ctx, uint8_t* base, uint32_t v) {
  uint32_t old = ctx.msr;
  ctx.msr = v;
  if ((v & 0x8000u) && !(old & 0x8000u) && g_ppcIrqPending)
    ppc_check_irq(ctx, base);
}
extern "C" __attribute__((visibility("default"), used)) void ppc_sc(PPCContext&, uint8_t*, uint32_t) {
  g_diag.sc_calls++;  // SDK cache-sync syscall: nothing to do
}
extern "C" __attribute__((visibility("default"), used)) void ppc_rfi(PPCContext& ctx, uint8_t* base) {
  g_diag.rfi_calls++;
  ctx.msr = ctx.srr1;
  uint32_t t = ctx.srr0;
  if (t < 0x80000000u) t |= 0x80000000u;
  if (t == ctx.lr) { if (g_ppcIrqPending) ppc_check_irq(ctx, base); return; }
  if (PPCFunc f = ppc_lookup(t)) { f(ctx, base); return; }
  g_diag.indirect_uncovered++;
  g_diag.last_uncovered_pc = t;
  g_diag.last_uncovered_lr = ctx.lr;
}
extern "C" __attribute__((visibility("default"), used)) void ppc_trap(PPCContext&, uint8_t*, uint32_t, uint32_t to,
                         uint32_t a, uint32_t b) {
  int32_t sa = (int32_t)a, sb = (int32_t)b;
  if (((to & 16) && sa < sb) || ((to & 8) && sa > sb) ||
      ((to & 4) && sa == sb) || ((to & 2) && a < b) ||
      ((to & 1) && a > b))
    g_diag.traps++;
}
extern "C" __attribute__((visibility("default"), used)) void ppc_illegal(PPCContext&, uint8_t*, uint32_t addr,
                            uint32_t insn) {
  g_diag.illegal++;
  g_diag.last_illegal_pc = addr;
  g_diag.last_illegal_insn = insn;
}
extern "C" __attribute__((visibility("default"), used)) void ppc_lswi(PPCContext& ctx, uint8_t* base, uint32_t ea,
                         uint32_t rd, uint32_t nb) {
  if (nb == 0) nb = 32;
  uint32_t r = rd - 1, i = 0;
  while (nb > 0) {
    if (i == 0) { r = (r + 1) & 31; ctx.r[r] = 0; }
    ctx.r[r] |= ld8(base, ea) << (24 - i);
    i = (i + 8) & 31; ea++; nb--;
  }
}
extern "C" __attribute__((visibility("default"), used)) void ppc_stswi(PPCContext& ctx, uint8_t* base, uint32_t ea,
                          uint32_t rs, uint32_t nb) {
  if (nb == 0) nb = 32;
  uint32_t r = rs - 1, i = 0;
  while (nb > 0) {
    if (i == 0) r = (r + 1) & 31;
    st8(base, ea, (ctx.r[r] >> (24 - i)) & 0xFF);
    i = (i + 8) & 31; ea++; nb--;
  }
}
extern "C" __attribute__((visibility("default"), used)) void ppc_lswx(PPCContext& ctx, uint8_t* base, uint32_t ea,
                         uint32_t rd) {
  for (uint32_t k = 0; k < ctx.xer_bc; k++) {
    uint32_t reg = (rd + k / 4) & 31;
    if ((k & 3) == 0) ctx.r[reg] = 0;
    ctx.r[reg] |= ld8(base, ea + k) << (24 - 8 * (k & 3));
  }
}
extern "C" __attribute__((visibility("default"), used)) void ppc_stswx(PPCContext& ctx, uint8_t* base, uint32_t ea,
                          uint32_t rs) {
  for (uint32_t k = 0; k < ctx.xer_bc; k++) {
    uint32_t reg = (rs + k / 4) & 31;
    st8(base, ea + k, (ctx.r[reg] >> (24 - 8 * (k & 3))) & 0xFF);
  }
}
// Host approximations; exact Gekko estimate tables are a stated
// gate (upstream cpu.cpp tables, Dolphin-derived).
extern "C" __attribute__((visibility("default"), used)) double ppc_fres(double v) { return 1.0 / v; }
extern "C" __attribute__((visibility("default"), used)) double ppc_frsqrte(double v) { return 1.0 / std::sqrt(v); }

// ------------------------------------------------------------- ovr_*
// The 33 overrides generated ppc_recomp.h declares for RENE8P.
// Guest PCs (USA) from upstream game_addrs.inc, for diagnostics.
#define OVR(name, pc) \
  extern "C" __attribute__((visibility("default"), used)) void ovr_##name([[maybe_unused]] PPCContext& ctx, uint8_t* base)
namespace {
void Unimplemented(uint32_t pc) {
  g_diag.ovr_unimplemented++;
  g_diag.last_unimplemented_ovr_pc = pc;
}
void WriteGuest(uint8_t* base, uint32_t ea, const uint8_t* p, size_t n) {
  for (size_t i = 0; i < n; i++) st8(base, ea + (uint32_t)i, p[i]);
}
}  // namespace
// --- Guest thread contexts (m37) ---------------------------------
// Before m37 these were counted no-ops: a loading thread created
// with OSCreateThread/OSInitContext and scheduled via
// OSSaveContext/OSLoadContext never ran, so work queued on it
// (level loading) stalled while the main thread kept the menu up.
// Now: OSContext regs serialize to/from guest RAM (SDK layout:
// gpr 0x00, cr 0x80, lr 0x84, ctr 0x88, xer 0x8C, fpr 0x90,
// fpscr 0x194, srr0 0x198, srr1 0x19C, gqr 0x1A4, psf 0x1C8),
// and each guest context runs on a host fiber. The shared
// PPCContext is snapshotted before every switch and restored on
// resume (r3=1, matching OSLoadContext's resume convention), so
// generated call frames on each fiber see their own registers.
namespace {
void SaveCtxToGuest(PPCContext& ctx, uint8_t* base, uint32_t addr) {
  for (int i = 0; i < 32; i++) st32(base, addr + 4 * i, ctx.r[i]);
  st32(base, addr + 0x80, ppc_get_cr(ctx));
  st32(base, addr + 0x84, ctx.lr);
  st32(base, addr + 0x88, ctx.ctr);
  st32(base, addr + 0x8C, ppc_get_xer(ctx));
  for (int i = 0; i < 32; i++) {
    uint64_t u;
    double d = ctx.f[i].f64;
    std::memcpy(&u, &d, 8);
    st32(base, addr + 0x90 + 8 * i, (uint32_t)(u >> 32));
    st32(base, addr + 0x94 + 8 * i, (uint32_t)u);
    double ps = ctx.f[i].ps1;
    std::memcpy(&u, &ps, 8);
    st32(base, addr + 0x1C8 + 8 * i, (uint32_t)(u >> 32));
    st32(base, addr + 0x1CC + 8 * i, (uint32_t)u);
  }
  st32(base, addr + 0x194, ctx.fpscr);
  st32(base, addr + 0x198, ctx.lr);   // srr0 = resume address
  st32(base, addr + 0x19C, ctx.msr);  // srr1
  for (int i = 0; i < 8; i++) st32(base, addr + 0x1A4 + 4 * i, ctx.gqr[i]);
}
void LoadCtxFromGuest(PPCContext& ctx, uint8_t* base, uint32_t addr) {
  for (int i = 0; i < 32; i++) ctx.r[i] = ld32(base, addr + 4 * i);
  ppc_set_cr(ctx, ld32(base, addr + 0x80));
  ctx.lr = ld32(base, addr + 0x84);
  ctx.ctr = ld32(base, addr + 0x88);
  ppc_set_xer(ctx, ld32(base, addr + 0x8C));
  for (int i = 0; i < 32; i++) {
    uint64_t u = ((uint64_t)ld32(base, addr + 0x90 + 8 * i) << 32) |
                 ld32(base, addr + 0x94 + 8 * i);
    std::memcpy(&ctx.f[i].f64, &u, 8);
    u = ((uint64_t)ld32(base, addr + 0x1C8 + 8 * i) << 32) |
        ld32(base, addr + 0x1CC + 8 * i);
    std::memcpy(&ctx.f[i].ps1, &u, 8);
  }
  ctx.fpscr = ld32(base, addr + 0x194);
  ctx.srr0 = ld32(base, addr + 0x198);
  ctx.srr1 = ld32(base, addr + 0x19C);
  if (ctx.srr1) ctx.msr = ctx.srr1;
  for (int i = 0; i < 8; i++) ctx.gqr[i] = ld32(base, addr + 0x1A4 + 4 * i);
}
bool FiberBackendAvailable() {
#if defined(__aarch64__) || defined(BKR_FIBER_UCONTEXT)
  return &bkr::FiberSwitch != nullptr && &bkr::FiberInit != nullptr;
#else
  return false;
#endif
}
void GuestFiberEntry(void* arg) {
  GuestFiber* gf = (GuestFiber*)arg;
  PPCContext& ctx = *gf->ctx_ptr;
  LoadCtxFromGuest(ctx, gf->base, gf->ctx_addr);
  uint32_t entry = ctx.srr0;
  ppc_call_indirect(ctx, gf->base, entry);
  gf->finished = true;
  // Thread function returned: switch back to the host stack. The
  // guest scheduler normally never lets this happen (OSThread
  // exit goes through OSLoadContext), so count it honestly.
  g_diag.ovr_unimplemented++;
  GuestFiber* self = g_current_fiber;
  g_current_fiber = nullptr;
  bkr::FiberSwitch(self->fiber, g_host_fiber);
  std::abort();  // unreachable: finished fibers are never resumed
}
}  // namespace
OVR(OSSaveContext, 0x8053DAB0) {
  g_diag.ovr_calls++;
  uint32_t addr = ctx.r[3];
  if (!addr || (addr & 3u) || bkr::CanonAddr(addr) == UINT32_MAX) {
    Unimplemented(0x8053DAB0u);  // unservicable context address
    ctx.r[3] = 0;
    return;
  }
  {
    SaveCtxToGuest(ctx, base, addr);
    if (g_current_fiber) g_current_fiber->ctx_addr = addr;
    else g_resume_ctx_addr = addr;
  }
  ctx.r[3] = 0;  // first return; resume path sets r3=1
}
OVR(OSLoadContext, 0x8053DB30) {
  g_diag.ovr_calls++;
  uint32_t addr = ctx.r[3];
  if (!addr || !FiberBackendAvailable()) {
    Unimplemented(0x8053DB30u);
    return;
  }
  GuestFiber* cur = g_current_fiber;
  uint32_t cur_addr = cur ? cur->ctx_addr : g_resume_ctx_addr;
  if (addr == cur_addr && cur) return;  // loading self: no-op
  // Snapshot the shared PPCContext for whoever we are leaving;
  // restored verbatim when this stack is resumed.
  PPCContext snapshot = ctx;
  if (cur && addr == g_resume_ctx_addr) {
    // Target is the host/entry stack saved via OSSaveContext.
    g_diag.context_switches++;
    g_current_fiber = nullptr;
    bkr::FiberSwitch(cur->fiber, g_host_fiber);
    g_current_fiber = cur;
    ctx = snapshot;
    ctx.r[3] = 1;
    return;
  }
  auto it = g_fibers.find(addr);
  GuestFiber* target = nullptr;
  if (it != g_fibers.end() && !it->second->finished) {
    target = it->second.get();
  } else {
    auto gf = std::make_unique<GuestFiber>();
    gf->ctx_addr = addr;
    gf->ctx_ptr = &ctx;
    gf->base = base;
    gf->stack.assign(1024 * 1024, 0);
    bkr::FiberInit(gf->fiber, gf->stack.data(), gf->stack.size(),
                   &GuestFiberEntry, gf.get());
    target = gf.get();
    g_fibers[addr] = std::move(gf);
    g_diag.context_creates++;
  }
  target->ctx_ptr = &ctx;
  target->base = base;
  g_diag.context_switches++;
  g_current_fiber = target;
  if (cur) bkr::FiberSwitch(cur->fiber, target->fiber);
  else bkr::FiberSwitch(g_host_fiber, target->fiber);
  // Resumed: another context loaded us back. Restore our registers
  // (the shared PPCContext currently holds the other thread's).
  g_current_fiber = cur;
  ctx = snapshot;
  ctx.r[3] = 1;  // OSSaveContext resume convention
}
OVR(OSInitContext, 0x8053DC94) {
  g_diag.ovr_calls++;
  uint32_t addr = ctx.r[3], pc = ctx.r[4], stack = ctx.r[5];
  if (!addr) return;
  for (uint32_t i = 0; i < 0x2C8; i += 4) st32(base, addr + i, 0);
  st32(base, addr + 4, stack);        // gpr[1]
  st32(base, addr + 0x198, pc);       // srr0 entry
  st32(base, addr + 0x19C, 0xB032u);  // srr1: EE|FP|ME|IR|DR|RI
  // A re-initialized context must not resume a stale fiber.
  g_fibers.erase(addr);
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
  g_diag.ovr_calls++;
  bkr::TickGuestClock(&ctx, base);  // m65: polling retrace advances it
  ctx.r[3] = g_retrace;
  if (g_ppcIrqPending) ppc_check_irq(ctx, base);  // m73 wake point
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
  // m37 bug: channel was read from ctx.r[3] AFTER overwriting it
  // with the old callback address, so the queued connect callback
  // fired with channel = old_cb & 3 (only accidentally 0 first time).
  uint32_t chan = ctx.r[3] & 3, cb = ctx.r[4];
  uint32_t old = g_connect_cb[chan];
  g_connect_cb[chan] = cb;
  ctx.r[3] = old;
  if (cb) QueueCb(cb, chan, 0);
}
OVR(WPADSetExtensionCallback, 0x803D4CF4) {
  (void)base; g_diag.ovr_calls++;
  uint32_t chan = ctx.r[3] & 3, cb = ctx.r[4];
  uint32_t old = g_extension_cb[chan];
  g_extension_cb[chan] = cb;
  ctx.r[3] = old;
  if (cb) QueueCb(cb, chan, 0);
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
  // m37: was a counted no-op returning without touching the
  // KPADStatus buffer or r3 -- a game reading input through KPAD
  // (Black Knight sword/guard path) saw stale/zero buttons, so
  // A/+ could register in WPADRead yet never advance past title.
  // Fill KPADStatus (WiiBrew layout): hold/trig/release u32,
  // acc vec3 f32, acc_speed, acc_diff vec3, pos vec2, vec vec2,
  // orient vec3, dev_type u8, wpad_err s8, dpd_valid u8,
  // data_valid u8, ex_status nunchuk {stick vec2, acc vec3,
  // acc_speed, acc_diff vec3}. Returns samples read (1 or 0).
  g_diag.ovr_calls++;
  g_diag.kpad_reads++;
  // Exact KPAD filtering/orientation/DPD processing is still a
  // counted approximation gate (buttons/accel/stick are real).
  Unimplemented(0x80574558u);
  bkr::PumpWpadCallbacks(ctx, base);
  int chan = (int)ctx.r[3];
  uint32_t buf = ctx.r[4];
  if (chan != 0 || !buf || !Connected(0)) {
    if (buf) {
      for (uint32_t i = 0; i < 0x6C; i += 4) st32(base, buf + i, 0);
      st8(base, buf + 0x45, 0xFF);  // wpad_err = -1 no controller
    }
    ctx.r[3] = 0;
    return;
  }
  bkr::PadState pad = g_pad();
  uint32_t hold = pad.buttons | (pad.nunchuk_c ? 0x4000u : 0) |
                  (pad.nunchuk_z ? 0x2000u : 0);
  uint32_t trig = hold & ~g_kpad_prev_buttons;
  uint32_t release = g_kpad_prev_buttons & ~hold;
  g_kpad_prev_buttons = hold;
  auto putf = [&](uint32_t off, float v) {
    uint32_t u;
    std::memcpy(&u, &v, 4);
    st32(base, buf + off, u);
  };
  for (uint32_t i = 0; i < 0x6C; i += 4) st32(base, buf + i, 0);
  st32(base, buf + 0x00, hold);
  st32(base, buf + 0x04, trig);
  st32(base, buf + 0x08, release);
  putf(0x0C, pad.accel_x); putf(0x10, pad.accel_y);
  putf(0x14, pad.accel_z);
  float dev = std::fabs(pad.accel_x) + std::fabs(pad.accel_y) +
              std::fabs(pad.accel_z - 1.0f);
  putf(0x18, dev);  // acc_speed (swing magnitude proxy, real accel)
  putf(0x48, pad.stick_x);                 // ex nunchuk stick x
  putf(0x4C, pad.stick_y);                 // ex nunchuk stick y
  putf(0x58, 1.0f);                        // ex nunchuk acc z = 1g
  st8(base, buf + 0x44, bkr::kWpadDevFreestyle);  // dev_type
  st8(base, buf + 0x45, 0);                       // wpad_err
  st8(base, buf + 0x46, 0);                       // dpd_valid_fg
  st8(base, buf + 0x47, 1);                       // data_valid_fg
  ctx.r[3] = 1;
}
#undef OVR

// m45 generated-dylib route: generated code (cross-compiled locally
// on Gabe's PC into BlackKnightGenerated.dylib, injected privately,
// never uploaded) resolves ovr_*/hook symbols from the main
// executable via dynamic lookup. Anchor every override so the
// linker cannot dead-strip them from the public IPA, and export
// them with -export_dynamic (ios/project.yml).
// m46 dylib boundary helpers (exported via -export_dynamic +
// anchor below): the freestanding adapter in the generated dylib
// registers thunks and reads the guest base through these, so no
// libc++ type (DispatchTable/unordered_map) crosses dlopen.
// m57-m59: Xcode LTO internalized the C++ definitions of
// bkr::GuestBaseSlot/RegisterPpcFunc and asm-labelled mangled
// symbols did not resolve on Mach-O. The dylib boundary is now
// plain C only (bkr_guest_base_slot / bkr_register_ppc_func);
// C++ names are inline wrappers over these cores. The private
// adapter + dylib must be regenerated/rebuilt for m59.
namespace {
uint8_t* g_guest_base_slot = nullptr;
}  // namespace
extern "C" __attribute__((visibility("default"), used))
uint8_t** bkr_guest_base_slot() { return &g_guest_base_slot; }
extern "C" __attribute__((visibility("default"), used))
bool bkr_register_ppc_func(uint32_t pc, void* fn) {
  return bkr::RegisterPpcFuncCore(pc, (PPCFunc)fn);
}
extern "C" __attribute__((visibility("default"), used)) bool bkr_dispatch_register(void* table, uint32_t pc,
                                      void* fn) {
  if (!table || !fn) return false;
  return ((bkr::DispatchTable*)table)->Register(
      pc, (bkr::GuestFn)fn);
}
extern "C" __attribute__((used, visibility("default")))
void* const bkr_ovr_anchor[] = {
    (void*)&bkr_dispatch_register,
    (void*)&bkr_guest_base_slot,
    (void*)&bkr_register_ppc_func,
    // m47: every hook/global generated code references. The first
    // on-phone dlopen failed with _bkr_ppc_mem_fault not found:
    // -export_dynamic only exports symbols the linker kept, and
    // unreferenced hooks were dead-stripped. Anchor them all.
    (void*)&bkr_ppc_mem_fault,
    (void*)&ppc_lookup,
    (void*)&ppc_call_indirect,
    (void*)&ppc_check_irq,
    (void*)&mmio_read8,
    (void*)&mmio_read16,
    (void*)&mmio_read32,
    (void*)&mmio_write8,
    (void*)&mmio_write16,
    (void*)&mmio_write32,
    (void*)&ppc_mftb,
    (void*)&ppc_mfspr,
    (void*)&ppc_mtspr,
    (void*)&ppc_mtmsr,
    (void*)&ppc_sc,
    (void*)&ppc_rfi,
    (void*)&ppc_trap,
    (void*)&ppc_illegal,
    (void*)&ppc_lswi,
    (void*)&ppc_stswi,
    (void*)&ppc_lswx,
    (void*)&ppc_stswx,
    (void*)&ppc_fres,
    (void*)&ppc_frsqrte,
    (void*)&g_ppcIrqPending,
    (void*)g_tasProbe,
    (void*)&g_cfgFrameRate,
#ifdef BKR_CALL_COUNTS
    (void*)g_callCounts,
#endif
    (void*)&ovr_OSSaveContext,
    (void*)&ovr_OSLoadContext,
    (void*)&ovr_OSInitContext,
    (void*)&ovr_OSEnableInterrupts,
    (void*)&ovr_OSReport,
    (void*)&ovr_OSPanic,
    (void*)&ovr_OSFatal,
    (void*)&ovr_VIGetRetraceCount,
    (void*)&ovr_WPADInit,
    (void*)&ovr_WPADGetStatus,
    (void*)&ovr_WPADGetRadioSensitivity,
    (void*)&ovr_WPADGetAccGravityUnit,
    (void*)&ovr_WPADDisconnect,
    (void*)&ovr_WPADProbe,
    (void*)&ovr_WPADSetSamplingCallback,
    (void*)&ovr_WPADSetConnectCallback,
    (void*)&ovr_WPADSetExtensionCallback,
    (void*)&ovr_WPADGetDataFormat,
    (void*)&ovr_WPADSetDataFormat,
    (void*)&ovr_WPADGetInfoAsync,
    (void*)&ovr_WPADControlMotor,
    (void*)&ovr_WPADEnableMotor,
    (void*)&ovr_WPADIsMotorEnabled,
    (void*)&ovr_WPADRead,
    (void*)&ovr_WPADIsSpeakerEnabled,
    (void*)&ovr_WPADControlSpeaker,
    (void*)&ovr_WPADGetSpeakerVolume,
    (void*)&ovr_WPADCanSendStreamData,
    (void*)&ovr_WPADSendStreamData,
    (void*)&ovr_WPADIsDpdEnabled,
    (void*)&ovr_WPADControlDpd,
    (void*)&ovr_WPADControlExtension,
    (void*)&ovr_KPADReadCore,
};
extern "C" __attribute__((visibility("default"), used)) const size_t bkr_ovr_anchor_count =
    sizeof(bkr_ovr_anchor) / sizeof(bkr_ovr_anchor[0]);
