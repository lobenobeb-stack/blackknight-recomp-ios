// Milestone 30: upstream hooks/shims synthetic test. No game data.
// A generated-shaped TU (PPC_GEN_FUNC via shim header) exercises
// masked-arena ld/st, MMIO trap, indirect dispatch + trampoline,
// SPR/timebase/decrementer, lswi/stswi, ovr_* WPAD/OS seams, and
// counted faults/uncovered/unimplemented diagnostics.
#include <cassert>
#include <cstring>
#include <memory>
#include "cpu/upstream_hooks.h"
#include "input/wpad_traps.h"
#include "kernel/guest_memory.h"
using namespace bkr;
namespace {
void GuestFn(PPCContext& ctx, uint8_t* base) {
  PPC_FUNC_PROLOGUE();
  ea = 0x80003000u;
  st32(base, ea, 0xDEADBEEFu);
  ctx.r[3] = ld32(base, ea);
  st16(base, 0xC0003004u, 0x1234);          // uncached alias
  ctx.r[4] = ld16(base, 0x80003004u);       // cached alias reads it
  ctx.r[5] = ld32(base, 0xC8000000u);       // MMIO trap
  st32(base, 0xC8000004u, 0x77);
  ctx.r[6] = ld32(base, 0x40000000u);       // fault, counted, 0
}
void IndirectTarget(PPCContext& ctx, uint8_t*) { ctx.r[7] = 0xAA; }
}  // namespace
int main() {
  ResetHookDiagnostics();
  auto mem = std::make_unique<GuestMemory>();
  uint8_t* base = mem->raw(0x80000000u);
  assert(base);
  // MMIO bus: block 0xC8000000 read=0x11223344, write recorded.
  MmioBus bus;
  uint32_t mmio_written = 0;
  bus.Register(0xC8000000u,
               [](uint32_t, uint32_t& v) { v = 0x11223344u; return true; },
               [&](uint32_t, uint32_t v) { mmio_written = v; return true; });
  SetMmioBus(&bus);
  PPCContext ctx{};
  GuestFn(ctx, base);
  assert(ctx.r[3] == 0xDEADBEEFu);
  assert(ctx.r[4] == 0x1234u);
  assert(ctx.r[5] == 0x11223344u);
  assert(mmio_written == 0x77u);
  assert(ctx.r[6] == 0);
  const auto& d = GetHookDiagnostics();
  assert(d.mem_faults == 1 && d.last_mem_fault == 0x40000000u);
  assert(d.mmio_reads >= 1 && d.mmio_writes >= 1 && d.mmio_faults == 0);
  // MEM2 alias + dcbz + psq float path.
  st32(base, 0x90001000u, 0x01020304u);
  assert(ld32(base, 0xD0001000u) == 0x01020304u);
  ppc_dcbz(base, 0x8000401Fu);
  assert(ld32(base, 0x80004000u) == 0);
  ctx.gqr[0] = 0;
  stf32(base, 0x80005000u, 1.5f);
  ppc_psq_load(ctx, base, 0x80005000u, 1, 0, 2);
  assert(ctx.f[2].f64 == 1.5 && ctx.f[2].ps1 == 1.0);
  // Indirect dispatch: registered, trampoline, uncovered counted.
  assert(RegisterPpcFunc(0x80006000u, &IndirectTarget));
  assert(!RegisterPpcFunc(0x80006000u, &IndirectTarget));  // dup
  ctx.lr = 0x80006124u;
  ppc_call_indirect(ctx, base, 0x80006000u);
  assert(ctx.r[7] == 0xAA);
  // Trampoline at 0x80007000 -> target 0x80006000.
  const uint32_t tramp[6] = {0x91810004u, 0x3D808000u, 0x398C6000u,
                             0x7D8903A6u, 0x81810004u, 0x4E800420u};
  for (int i = 0; i < 6; i++) st32(base, 0x80007000u + 4 * i, tramp[i]);
  ctx.r[1] = 0x80008000u; ctx.r[12] = 0x55; ctx.r[7] = 0;
  ppc_call_indirect(ctx, base, 0x80007000u);
  assert(ctx.r[7] == 0xAA && ctx.ctr == 0x80006000u);
  assert(ld32(base, 0x80008004u) == 0x55u);
  ppc_call_indirect(ctx, base, 0x80009000u);  // uncovered, counted
  assert(d.indirect_uncovered == 1 && d.last_uncovered_pc == 0x80009000u);
  assert(ppc_lookup(0x80006000u) == &IndirectTarget);
  assert(ppc_lookup(0x80009000u) == nullptr);
  // SPR / timebase / decrementer.
  ctx.sprg[1] = 0x1234;
  assert(ppc_mfspr(ctx, 273) == 0x1234u);
  assert(ppc_mfspr(ctx, 287) == 0x00087102u);  // PVR Broadway
  ppc_mtspr(ctx, base, 1008, 0x99);
  assert(ctx.hid0 == 0x99u);
  assert(ppc_mfspr(ctx, 999) == 0 && d.spr_unhandled == 1);
  SetTimebaseTicks(0x100000000ull);
  assert(ppc_mftb(ctx, 269) == 1u);
  assert(ppc_mftb(ctx, 268) < 1000000u);
  ppc_mtspr(ctx, base, 22, 1000000);  // decrementer armed future
  assert(ppc_mfspr(ctx, 22) > 0 && ppc_mfspr(ctx, 22) <= 1000000u);
  // lswi/stswi round-trip.
  ctx.r[10] = 0xA1B2C3D4u; ctx.r[11] = 0xE5F60708u;
  ppc_stswi(ctx, base, 0x8000A000u, 10, 8);
  ctx.r[20] = ctx.r[21] = 0;
  ppc_lswi(ctx, base, 0x8000A000u, 20, 8);
  assert(ctx.r[20] == 0xA1B2C3D4u && ctx.r[21] == 0xE5F60708u);
  // ovr_* seams: WPAD read packs provider pad; OS/context counted.
  SetPadProvider([] {
    PadState p; p.connected = true; p.buttons = 0x0008;
    p.stick_x = 0.5f; return p;
  });
  ctx.r[3] = 0; ctx.r[4] = 0x8000B000u;
  ovr_WPADRead(ctx, base);
  assert(ld16(base, 0x8000B000u) == 0x0008u);        // buttons BE
  assert(ld8(base, 0x8000B028u) == kWpadDevFreestyle);
  ctx.r[3] = 1; ctx.r[4] = 0x8000B100u;              // chan 1: none
  ovr_WPADRead(ctx, base);
  assert(ld8(base, 0x8000B128u) == 253);
  ctx.r[3] = 0; ctx.r[4] = 0x8000B200u;
  ovr_WPADProbe(ctx, base);
  assert(ctx.r[3] == 0 && ld32(base, 0x8000B200u) == kWpadDevFreestyle);
  SetRetraceCount(4242);
  ovr_VIGetRetraceCount(ctx, base);
  assert(ctx.r[3] == 4242u);
  uint64_t unimpl_before = d.ovr_unimplemented;
  ovr_OSSaveContext(ctx, base);   // fiber gate, counted
  ovr_KPADReadCore(ctx, base);    // original-call gate, counted
  assert(d.ovr_unimplemented == unimpl_before + 2);
  assert(d.last_unimplemented_ovr_pc == 0x80574558u);
  // Async WPAD callback queues and fires into guest code.
  ctx.r[3] = 0; ctx.r[4] = 0x8000B300u; ctx.r[5] = 0x80006000u;
  ovr_WPADGetInfoAsync(ctx, base);
  assert(ctx.r[3] == 0);
  ctx.r[7] = 0;
  assert(PumpWpadCallbacks(ctx, base) == 1);
  assert(d.wpad_callbacks_fired == 1);  // ctx restored after cb
  assert(PumpWpadCallbacks(ctx, base) == 0);
  // Illegal/trap counted, fres/frsqrte host approx sane.
  ppc_illegal(ctx, base, 0x80006124u, 0xFFFFFFFFu);
  assert(d.illegal == 1 && d.last_illegal_pc == 0x80006124u);
  assert(ppc_fres(4.0) == 0.25 && ppc_frsqrte(4.0) == 0.5);
  SetMmioBus(nullptr);
  SetPadProvider(nullptr);
  return 0;
}
