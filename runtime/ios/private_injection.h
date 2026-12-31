// Private-injection manifest validation (milestone 1). Original, GPL-2.0-only.
// Final app has NO ISO importer: Gabe injects extracted GameData/artwork
// locally on Windows into the IPA. App only verifies manifest shape at boot.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../region.h"
namespace bkr {
struct InjectionManifest {
  std::string game_id;            // must be RENE8P
  std::vector<std::string> files; // relative paths inside GameData/
  uint64_t total_bytes=0;
};
enum class InjectionError { kOk, kWrongRegion, kEmpty, kUnsafePath, kMissingMainDol };
inline InjectionError ValidateManifest(const InjectionManifest& m){
  if(!IsSupportedGameId(m.game_id.c_str())) return InjectionError::kWrongRegion;
  if(m.files.empty() || m.total_bytes==0) return InjectionError::kEmpty;
  bool dol=false;
  for(const auto& f: m.files){
    if(f.empty() || f[0]=='/' || f[0]=='\\' ||
       f.find("..")!=std::string::npos ||
       f.find('\\')!=std::string::npos ||
       f.find("//")!=std::string::npos ||
       (f.size()>1 && f[1]==':')) return InjectionError::kUnsafePath;
    if(f=="main.dol" || f=="GameData/main.dol") dol=true;
  }
  return dol?InjectionError::kOk:InjectionError::kMissingMainDol;
}
} // namespace bkr
