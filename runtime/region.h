// USA-only region config (milestone 1). Original iOS-port code, GPL-2.0-only.
// Fork is stripped to RENE8P to halve generated-code compile time.
#pragma once
#include <cstdint>
#include <cstring>
namespace bkr {
inline constexpr char kGameId[7] = "RENE8P";
inline constexpr uint32_t kTitleIdLow = 0x52454e45u; // "RENE" save dir
inline bool IsSupportedGameId(const char* id){ return id && std::strncmp(id,kGameId,6)==0 && id[6]=='\0'; }
} // namespace bkr
