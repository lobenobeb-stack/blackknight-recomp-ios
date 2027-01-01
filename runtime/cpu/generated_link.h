// Generated-code linking contract (milestone 22). GPL-2.0-only.
// Concepts/credit: upstream BlackKnightRecomp (yunophilia, GPL-2.0-only)
// emits ~30k plain C++ guest functions (277 TUs for Gabe's USA build,
// 28819 functions) with no OS calls; its runtime dispatches by guest PC.
// No upstream or generated code is copied here. The private adapter TU
// on Gabe's PC (generated_adapter.cpp, never committed/uploaded) is the
// ONLY TU that knows the generated functions' native signatures: it
// defines GeneratedDispatch() + GeneratedModuleInfo() below, registers
// one thunk per guest PC adapting the generated signature to
// CpuContext&, and links in place of generated_placeholder/ together
// with the generated TUs (CMake BKR_GENERATED_DIR / private XcodeGen
// spec from tools/prepare_private_build.py). Public CI links the
// placeholder, whose module is empty and placeholder=true, so boot
// refuses guest execution instead of faking it.
#pragma once
#include <cstdint>
#include "cpu_context.h"
#include "../kernel/generated_manifest.h"
namespace bkr {
struct GeneratedModule {
  const char* game_id = "";       // RENE8P only
  uint32_t entry_pc = 0;          // main.dol entry (MEM1 cached)
  uint64_t function_count = 0;    // guest functions register_all adds
  bool placeholder = true;        // true only for public-CI placeholder
  void (*register_all)(DispatchTable&) = nullptr;
};
// Defined by placeholder TU in public builds, by the private adapter
// TU in private builds. Exactly one definition links.
const GeneratedModule& GeneratedModuleInfo();
// Build a dispatch table from a module. Returns functions registered;
// duplicates/null thunks are counted in table.duplicates(), not hidden.
inline size_t BuildDispatch(const GeneratedModule& mod, DispatchTable& table) {
  if (mod.register_all) mod.register_all(table);
  return table.size();
}
// Cross-check linked module vs private manifest vs actual table.
// Any mismatch is a hard boot refusal (wrong disc/generated pairing).
inline GeneratedError ValidateLinkedModule(const GeneratedModule& mod,
                                           const GeneratedManifest& man,
                                           const DispatchTable& table) {
  if (!IsSupportedGameId(mod.game_id)) return GeneratedError::kWrongRegion;
  if (mod.placeholder || man.placeholder || table.size() == 0)
    return GeneratedError::kPlaceholder;
  if (!IsPlausibleEntryPc(mod.entry_pc) || mod.entry_pc != man.entry_pc)
    return GeneratedError::kEntryMismatch;
  if (mod.function_count != man.function_count ||
      mod.function_count != table.size() || table.duplicates() != 0)
    return GeneratedError::kCountMismatch;
  return ValidateGeneratedManifest(man, table.size());
}
}  // namespace bkr
