// M20 generated-code privacy manifest + full boot gate. Synthetic only.
#include <cassert>
#include <cstdio>
#include "kernel/generated_manifest.h"
int main(){
  using namespace bkr;
  GeneratedManifest g; g.game_id="RENE8P"; g.entry_pc=0x80003000;
  g.function_count=30000; g.placeholder=false;
  g.dol_sha256=std::string(64,'a'); g.generated_sha256=std::string(64,'0');
  assert(ValidateGeneratedManifest(g,30000)==GeneratedError::kOk);
  assert(ValidateGeneratedManifest(g,0)==GeneratedError::kPlaceholder);
  assert(ValidateGeneratedManifest(g,29999)==GeneratedError::kCountMismatch);
  auto bad=g; bad.placeholder=true;
  assert(ValidateGeneratedManifest(bad,30000)==GeneratedError::kPlaceholder);
  bad=g; bad.dol_sha256="XYZ";
  assert(ValidateGeneratedManifest(bad,30000)==GeneratedError::kBadHash);
  bad=g; bad.game_id="RENP8P";
  assert(ValidateGeneratedManifest(bad,30000)==GeneratedError::kWrongRegion);
  bad=g; bad.entry_pc=0x80003001;
  assert(ValidateGeneratedManifest(bad,30000)==GeneratedError::kBadEntry);
  InjectionManifest m; m.game_id="RENE8P";
  m.files={"GameData/main.dol"}; m.total_bytes=7569568;
  assert(EvaluateBootEx(m,g,30000)==BootStage::kReadyToBoot);
  assert(EvaluateBootEx(m,g,0)==BootStage::kNoGeneratedCode);
  bad=g; bad.generated_sha256=std::string(63,'b');
  assert(EvaluateBootEx(m,bad,30000)==BootStage::kNoGeneratedCode);
  puts("milestone20 ok"); return 0;
}
