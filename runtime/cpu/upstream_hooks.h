// Upstream runtime hooks for generated TUs (milestone 30).
// GPL-2.0-only. Generated code calls the extern "C" hooks declared
// in upstream_shim/ppc_context.h (ppc_call_indirect, mmio_*,
// ppc_mfspr/mtspr/mftb/mtmsr/sc/rfi/trap/illegal, lswi/stswi/lswx/
// stswx, fres/frsqrte, g_ppcIrqPending/g_tasProbe/g_cfgFrameRate)
// and the 33 ovr_* overrides declared in generated ppc_recomp.h.
// upstream_hooks.cpp defines all of them against this port's seams
// (MmioBus, WPAD packing, masked arena). Anything not yet backed by
// a real subsystem is COUNTED in HookDiagnostics and reported --
// never silently faked as success. Known counted gates: guest
// thread context switch (OSSave/Load/InitContext fiber semantics),
// interpreter fallback for non-recompiled code (HOME-menu RSO),
// exact fres/frsqrte Gekko tables (host 1/x, 1/sqrt approx here),
// WPAD speaker stream decode, MMIO device blocks not registered.
#pragma once
#include <cstdint>
#include <functional>
#include "../hw/mmio.h"
#include "../input/input.h"
#include "../upstream_shim/ppc_context.h"
namespace bkr {
struct HookDiagnostics {
  uint64_t indirect_calls = 0, indirect_uncovered = 0;
  uint32_t last_uncovered_pc = 0, last_uncovered_lr = 0;
  uint64_t mem_faults = 0;
  uint32_t last_mem_fault = 0;
  uint64_t mmio_reads = 0, mmio_writes = 0, mmio_faults = 0;
  uint32_t last_mmio_fault = 0;
  uint64_t irq_checks = 0, irq_delivered = 0;
  uint64_t spr_reads = 0, spr_writes = 0, spr_unhandled = 0;
  uint32_t last_unhandled_spr = 0;
  uint64_t traps = 0, illegal = 0, sc_calls = 0, rfi_calls = 0;
  uint32_t last_illegal_pc = 0, last_illegal_insn = 0;
  uint64_t ovr_calls = 0, ovr_unimplemented = 0;
  uint32_t last_unimplemented_ovr_pc = 0;  // guest PC of the override
  uint64_t os_reports = 0, os_panics = 0, os_fatals = 0;
  uint64_t wpad_reads = 0, wpad_callbacks_queued = 0,
           wpad_callbacks_fired = 0;
};
const HookDiagnostics& GetHookDiagnostics();
void ResetHookDiagnostics();
// Raw generated-function registry for ppc_call_indirect/ppc_lookup.
// The private adapter registers every fn_X here (generate_adapter.py
// emits RegisterPpcFunc calls when the decl header is ppc_recomp.h);
// public builds register none, so indirect calls count uncovered.
bool RegisterPpcFunc(uint32_t guest_pc, PPCFunc fn);
size_t PpcFuncCount();
// MMIO: session registers Hollywood blocks; unregistered = fault.
void SetMmioBus(MmioBus* bus);  // nullptr clears
// Input provider for ovr_WPADRead/KPADReadCore (channel 0 only;
// other channels report no controller, counted via wpad_reads).
using PadProvider = std::function<PadState()>;
void SetPadProvider(PadProvider p);
// VI retrace count for ovr_VIGetRetraceCount (session bumps/frame).
void SetRetraceCount(uint32_t v);
uint32_t RetraceCount();
// Timebase: Wii TB = 243MHz/4. Host clock by default; tests inject.
void SetTimebaseTicks(uint64_t v);       // set absolute (offset adj)
uint64_t TimebaseTicks();
void SetDecrementer(uint32_t v);
uint32_t Decrementer();
// Fire queued WPAD async callbacks (connect/extension/info/dpd/
// extension-control/speaker) into guest code. Returns count fired.
size_t PumpWpadCallbacks(PPCContext& ctx, uint8_t* base);
}  // namespace bkr

// The 33 ovr_* overrides (defined in upstream_hooks.cpp).
PPC_EXTERN_FUNC(ovr_OSSaveContext);
PPC_EXTERN_FUNC(ovr_OSLoadContext);
PPC_EXTERN_FUNC(ovr_OSInitContext);
PPC_EXTERN_FUNC(ovr_OSEnableInterrupts);
PPC_EXTERN_FUNC(ovr_OSReport);
PPC_EXTERN_FUNC(ovr_OSPanic);
PPC_EXTERN_FUNC(ovr_OSFatal);
PPC_EXTERN_FUNC(ovr_VIGetRetraceCount);
PPC_EXTERN_FUNC(ovr_WPADInit);
PPC_EXTERN_FUNC(ovr_WPADGetStatus);
PPC_EXTERN_FUNC(ovr_WPADGetRadioSensitivity);
PPC_EXTERN_FUNC(ovr_WPADGetAccGravityUnit);
PPC_EXTERN_FUNC(ovr_WPADDisconnect);
PPC_EXTERN_FUNC(ovr_WPADProbe);
PPC_EXTERN_FUNC(ovr_WPADSetSamplingCallback);
PPC_EXTERN_FUNC(ovr_WPADSetConnectCallback);
PPC_EXTERN_FUNC(ovr_WPADSetExtensionCallback);
PPC_EXTERN_FUNC(ovr_WPADGetDataFormat);
PPC_EXTERN_FUNC(ovr_WPADSetDataFormat);
PPC_EXTERN_FUNC(ovr_WPADGetInfoAsync);
PPC_EXTERN_FUNC(ovr_WPADControlMotor);
PPC_EXTERN_FUNC(ovr_WPADEnableMotor);
PPC_EXTERN_FUNC(ovr_WPADIsMotorEnabled);
PPC_EXTERN_FUNC(ovr_WPADRead);
PPC_EXTERN_FUNC(ovr_WPADIsSpeakerEnabled);
PPC_EXTERN_FUNC(ovr_WPADControlSpeaker);
PPC_EXTERN_FUNC(ovr_WPADGetSpeakerVolume);
PPC_EXTERN_FUNC(ovr_WPADCanSendStreamData);
PPC_EXTERN_FUNC(ovr_WPADSendStreamData);
PPC_EXTERN_FUNC(ovr_WPADIsDpdEnabled);
PPC_EXTERN_FUNC(ovr_WPADControlDpd);
PPC_EXTERN_FUNC(ovr_WPADControlExtension);
PPC_EXTERN_FUNC(ovr_KPADReadCore);
