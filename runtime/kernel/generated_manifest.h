// Generated-code privacy manifest (milestone 20). GPL-2.0-only.
// Generated C++ is produced locally from Gabe's own disc and stays
// private/local: it is never committed, uploaded to public CI, or
// shipped in a public IPA. A private build links it in place of
// generated_placeholder/ and embeds only this manifest (hashes and
// counts, no game-derived code/data) so boot can verify the linked
// dispatch matches the injected GameData without exposing either.
#pragma once
#include <cstdint>
#include <string>
#include "../region.h"
#include "boot_hle.h"
namespace bkr {
struct GeneratedManifest {
  std::string game_id;            // RENE8P only
  uint32_t entry_pc = 0;          // main.dol entry, MEM1 cached
  uint64_t function_count = 0;    // recompiled guest functions linked
  std::string dol_sha256;         // 64 lowercase hex, of Gabe's main.dol
  std::string generated_sha256;   // 64 lowercase hex, of generated TU set
  bool placeholder = true;        // true = empty CI dispatch linked
};
enum class GeneratedError {
  kOk, kWrongRegion, kBadEntry, kNoFunctions, kBadHash, kPlaceholder,
  kCountMismatch, kEntryMismatch
};
inline bool IsSha256Hex(const std::string& s) {
  if (s.size() != 64) return false;
  for (char c : s)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  return true;
}
inline GeneratedError ValidateGeneratedManifest(
    const GeneratedManifest& m, size_t linked_functions) {
  if (!IsSupportedGameId(m.game_id.c_str())) return GeneratedError::kWrongRegion;
  if (!IsPlausibleEntryPc(m.entry_pc)) return GeneratedError::kBadEntry;
  if (m.placeholder || linked_functions == 0) return GeneratedError::kPlaceholder;
  if (m.function_count == 0) return GeneratedError::kNoFunctions;
  if (!IsSha256Hex(m.dol_sha256) || !IsSha256Hex(m.generated_sha256))
    return GeneratedError::kBadHash;
  if (m.function_count != linked_functions) return GeneratedError::kCountMismatch;
  return GeneratedError::kOk;
}
// Full boot gate: private data manifest + generated manifest + dispatch.
inline BootStage EvaluateBootEx(const InjectionManifest& data,
                                const GeneratedManifest& gen,
                                size_t linked_functions) {
  BootStage base = EvaluateBoot(data, linked_functions, gen.entry_pc);
  if (base != BootStage::kReadyToBoot) return base;
  return ValidateGeneratedManifest(gen, linked_functions) == GeneratedError::kOk
             ? BootStage::kReadyToBoot
             : BootStage::kNoGeneratedCode;
}
}  // namespace bkr
