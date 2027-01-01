# Final sequence — milestone 37 (one path, in order)

Medieval crimson/gold launcher/background/icon throughout.
Standalone native port: no emulator, no ISO importer, no JIT,
no triangle. Private GameData/artwork/generated code/IPA never
go to GitHub, Codemagic, or Actions. NOT playable until first
level passes on Gabe's iPhone.

## 1. Push (Windows PowerShell, Gabe)
```powershell
Expand-Archive -Force $env:USERPROFILE\Downloads\blackknight-milestone37.zip -DestinationPath $env:USERPROFILE\Downloads\blackknight-recomp-ios-milestone12
cd $env:USERPROFILE\Downloads\blackknight-recomp-ios-milestone12
git add -A; git commit -m "Milestone 37 final"; git push
```

## 2. Mac compile proof (manual, free route)
Codemagic: Start build, branch `main`, workflow
"BlackKnightRecomp iOS (unsigned IPA)" — or GitHub Actions:
workflow "iOS unsigned IPA", Run workflow, `main`.
Both run identical parity: static check, tool tests, host
ctest 37/37, fiber asm, XcodeGen, unsigned arm64 build,
.app medieval icon/launcher verification, IPA artifact.
Red = send first error lines; fix from that log only.

## 3. Private build (secure Mac Gabe controls only)
Generated code + adapter link here, never public CI:
```sh
tools/private_build_mac.sh <generated-dir> <private-dir> [out-dir]
```
Private dir = `GameData/` + `Artwork/background.jpg|png` +
`Artwork/icon.png|jpg` (same supplied picture can be both;
JPEG icon is centre-cropped/converted by the injector) +
`manifest.json` (28819 functions,
placeholder false). Script builds, injects medieval
background/icon + GameData, verifies (white/missing icon,
wrong region/hash/placeholder refused), outputs
`SonicAndTheBlackKnight.ipa` + `verify.json`.
Placeholder-CI-IPA + injection alone does NOT boot the game;
the generated-code link in this step is required.

## 4. SideStore + test gates (iPhone)
Install private IPA via SideStore. Check in order:
medieval icon (not white) -> launcher background -> Play
Wii-disc tile -> title -> menu -> A/+START -> story/first
level -> controls/audio/saves -> FPS/thermals.
Play screen is clean: no diagnostics text. If boot is blocked
it shows one plain line (e.g. placeholder build = no game code
linked yet); that is the honest gate, not gameplay.
Only first-level pass = playable claim.
