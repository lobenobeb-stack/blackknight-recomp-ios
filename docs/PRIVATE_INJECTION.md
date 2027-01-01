# Private injection design (milestone 1)

- No ISO importer in IPA. No game data / generated code in repo or public CI.
- Gabe generates code on Windows from his own USA (RENE8P) disc data;
  generated C++ + extracted GameData + artwork stay on his PC / private CI.
- CI (public/private skeleton) builds with `generated_placeholder/` empty
  dispatch table -> links, boots to launcher/log only, NOT playable.
- Real build: private generated TU replaces placeholder, GameData injected
  locally into IPA on Windows, manifest validated by
  `runtime/ios/private_injection.h` (region, main.dol, safe paths).
- Hard gate before milestone 2: Gabe chooses private repo vs Codemagic
  secure files for generated sources in transit.

- KartPad model (milestone 9): like other native Wii ports, the IPA
  has no ISO importer and no emulator; Gabe's own extracted data is
  injected locally, never uploaded/committed/distributed. FS/DI
  slices (runtime/ios/ios_fs_di.h) serve only that embedded tree.

- Milestone 20 implemented: `tools/inject_private.py --ipa clean.ipa
  --private-dir <dir> --out private.ipa` on Gabe's PC only. Private
  dir: `GameData/main.dol`, optional `Artwork/background.jpg|png`,
  `manifest.json` {game_id RENE8P, entry_pc, function_count,
  dol_sha256, generated_sha256, placeholder:false}. Tool refuses
  overwrite/re-injection/wrong-region/placeholder/hash-mismatch and
  uploads nothing. App validates via GeneratedManifest/EvaluateBootEx
  (runtime/kernel/generated_manifest.h). No ISO importer anywhere.
