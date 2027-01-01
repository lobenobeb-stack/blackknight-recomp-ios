// HLE-OS / boot seams (milestone 10). GPL-2.0-only.
// KartPad model: NO ISO importer, no emulator. Private GameData is
// injected locally on Windows; at boot the app only validates the
// manifest, checks generated code is linked, and starts at the DOL
// entry the private build supplies. HLE traps (WPAD verified USA
// addresses from Gabe's WiiNative, IOS/DI/FS/VI/AX seams) intercept
// guest PCs before dispatch; a trap with no handler is reported,
// never faked as success.
#pragma once
#include <cstdint>
#include <functional>
#include <unordered_map>
#include "../cpu/cpu_context.h"
#include "../input/wpad_traps.h"
#include "../ios/private_injection.h"

namespace bkr {

enum class BootStage {
  kNoPrivateData,     // manifest empty: spike/launcher only
  kManifestInvalid,   // wrong region / unsafe path / no main.dol
  kBadEntry,          // entry PC outside MEM1 or unaligned
  kNoGeneratedCode,   // placeholder dispatch: cannot boot guest code
  kDolLoadFailed,     // main.dol missing/malformed/entry mismatch (m33)
  kReadyToBoot,       // manifest + entry + generated code + DOL loaded
};

// MEM1 cached window where main.dol text lives (WiiBrew memory map).
inline bool IsPlausibleEntryPc(uint32_t pc) {
  return pc >= 0x80000000u && pc < 0x81800000u && (pc & 3u) == 0;
}

inline BootStage EvaluateBoot(const InjectionManifest& manifest,
                              size_t generated_functions,
                              uint32_t entry_pc) {
  if (manifest.files.empty() && manifest.total_bytes == 0)
    return BootStage::kNoPrivateData;
  if (ValidateManifest(manifest) != InjectionError::kOk)
    return BootStage::kManifestInvalid;
  if (!IsPlausibleEntryPc(entry_pc)) return BootStage::kBadEntry;
  if (generated_functions == 0) return BootStage::kNoGeneratedCode;
  return BootStage::kReadyToBoot;
}

enum class HleKind { kWpad, kIos, kDi, kFs, kVi, kAx, kOs };
enum class HleResult { kHandled, kNoTrap, kNoHandler, kHandlerFailed };

// Handler returns true when it fully serviced the call (including
// setting guest return registers); the registry then returns control
// to LR, matching a guest `blr`. False leaves PC untouched so the
// caller can fall back to generated/interpreter code honestly.
using HleHandler = std::function<bool(CpuContext&)>;

class HleTrapRegistry {
 public:
  void Register(uint32_t pc, HleKind kind, HleHandler handler) {
    traps_[pc] = {kind, std::move(handler)};
  }
  // Register verified WPAD/KPAD trap PCs with one shared handler
  // (handler distinguishes via ctx.pc / FindWpadTrap).
  void RegisterWpadTraps(HleHandler handler) {
    for (const auto& t : kWpadTraps) Register(t.pc, HleKind::kWpad, handler);
  }
  bool HasTrap(uint32_t pc) const { return traps_.count(pc) != 0; }
  size_t size() const { return traps_.size(); }
  uint64_t hits() const { return hits_; }
  uint64_t misses() const { return misses_; }

  HleResult Dispatch(CpuContext& ctx) {
    auto it = traps_.find(ctx.pc);
    if (it == traps_.end()) { misses_++; return HleResult::kNoTrap; }
    if (!it->second.handler) return HleResult::kNoHandler;
    if (!it->second.handler(ctx)) return HleResult::kHandlerFailed;
    hits_++;
    ctx.pc = ctx.lr;  // serviced call returns to caller
    return HleResult::kHandled;
  }

 private:
  struct Trap { HleKind kind; HleHandler handler; };
  std::unordered_map<uint32_t, Trap> traps_;
  uint64_t hits_ = 0, misses_ = 0;
};

// Boot sequence seam: traps first, then generated dispatch. Returns
// false when neither covers ctx.pc (interpreter fallback / stop with
// diagnostics -- never skip guest logic silently).
inline bool StepGuest(CpuContext& ctx, HleTrapRegistry& hle,
                      const DispatchTable& generated) {
  HleResult r = hle.Dispatch(ctx);
  if (r == HleResult::kHandled) return true;
  if (r == HleResult::kHandlerFailed) return false;
  return generated.Call(ctx);
}

}  // namespace bkr
