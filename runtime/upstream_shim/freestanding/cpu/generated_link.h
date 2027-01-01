// Freestanding shim header (m46). Windows LLVM ships clang +
// ld64.lld but no libc++ headers for the iOS target, so Gabe's
// real dylib compile died at ppc_context.h: 'cmath' file not
// found. These minimal headers let the generated TUs + adapter
// compile with -nostdinc++ and NO libc++ at all. ABI safety:
// only C types, C library functions (resolved from libSystem /
// the main executable via dynamic_lookup at dlopen), compiler
// builtins, and layout-identical structs (static_asserted) are
// used -- no std::string/unordered_map or any libc++ type ever
// crosses the dylib boundary. GPL-2.0-only, original.
#pragma once

#include <cstdint>
#include "cpu_context.h"
// Layout MUST match runtime/cpu/generated_link.h GeneratedModule.
namespace bkr {
struct GeneratedModule {
  const char* game_id = "";
  uint32_t entry_pc = 0;
  uint64_t function_count = 0;
  bool placeholder = true;
  void (*register_all)(DispatchTable&) = nullptr;
};
static_assert(sizeof(GeneratedModule) == 40,
              "GeneratedModule layout drift");
const GeneratedModule& GeneratedModuleInfo();
}  // namespace bkr
