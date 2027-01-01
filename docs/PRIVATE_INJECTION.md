# Private injection design (milestone 1, final contract)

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

- Final contract: `inject_private.py` embeds `GameData/` +
  `Artwork/` + `PrivateManifest.json` into a clean unsigned IPA and
  writes atomically (temp + rename; failures leave no corrupt IPA).
  Artwork names are canonicalised (`Background.JPG` ->
  `Artwork/background.jpg`, `Icon.PNG` -> `Artwork/icon.png`,
  `Icon.JPG` -> `Artwork/icon.jpg`) so the
  medieval launcher always finds Gabe's background/icon override;
  without injected art the bundled medieval crimson/gold gradient +
  medieval icon stay (never white/generic). The same supplied
  picture can be both `background.jpg` and `icon.jpg`: a JPEG icon
  is centre-cropped square and converted to PNG by the injector
  (Pillow required: `pip install pillow`) because iOS loose
  AppIcon files must be PNG. Gabe's icon
  (>=120x120, 1024x1024 best) replaces all loose `AppIcon*.png` and
  Info.plist is repointed at them (catalog `CFBundleIconName`
  dropped) so the home-screen icon is his. Refused: overwrite,
  re-injection, symlinks/escaping paths, disc images anywhere in
  the private dir, wrong region/placeholder/implausible entry,
  manifest hash mismatch, bad background header, white/blank icon.
- `verify_injection.py` (run before SideStore, `--json` for the boot
  checklist) refuses: missing/duplicate/unsafe entries, missing
  GameData/manifest/executable, manifest mismatch, disc images,
  missing or white/blank decoded icon (loose AppIcons +
  `Artwork/icon.png|jpg`), plist-referenced icon with no file, invalid
  background header, non-arm64/non-Mach-O executable. Counts and
  hash prefixes only; contents are never printed or uploaded.
