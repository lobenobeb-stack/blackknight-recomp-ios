# SideStore boot checklist + diagnostics (milestone 37 final)

Final flow: private Mac build linking generated code + adapter ->
inject GameData/background/manifest -> SideStore -> boot test.
NOT playable until title/menu/first level pass on Gabe's iPhone.
No ISO importer: the app never asks for a disc image; private
files are already inside his private IPA. Never upload the
generated dir, GameData, or the private IPA anywhere.

## 0. Before the Mac build (Windows, done 2026-12-31)

- [x] Generated code: 28,819 functions, 277 files, private on PC.
- [x] Manifest: entry `0x80006124`, placeholder false.
- [x] Adapter: `functions=28819 source=mapping unrecognised=0`.
      (Regenerate after milestone 30 so the adapter also registers
      raw functions for `ppc_call_indirect`: rerun
      `tools/generate_adapter.py ... --force` with the same args.)
- [ ] Public CI Mac build green first (placeholder IPA): proves
      Swift/Metal/ObjC++ compile. Fix errors from that log only.
      Codemagic and GitHub Actions run identical parity steps
      (static check, tool tests, host ctest, fiber asm, XcodeGen,
      unsigned arm64 build, .app medieval-icon/launcher check, IPA
      artifact) and are both manual-only; private GameData/artwork/
      generated code never go to either. Default icon/background
      are medieval crimson/gold; Gabe's injected
      `Artwork/background.jpg|png` + `Artwork/icon.png` override
      them, and verify refuses a white/missing icon before
      SideStore.

## 1. Private Mac build (secure Mac Gabe controls only)

Copy to the Mac himself (drive/local network, never public CI,
Codemagic, or GitHub Actions): this repo, the generated dir, and
the private dir (`GameData/`, `Artwork/background.jpg`,
`manifest.json`). Then:

```sh
tools/private_build_mac.sh <generated-dir> <private-dir> [out-dir]
```

It refuses: non-macOS, missing generated files
(`ppc_recomp.h`/`ppc_regions.cpp`/`generated_adapter.cpp`/
`rene8p/ppc_func_mapping.cpp`), placeholder manifest, generated
dir inside the repo but not gitignored. It runs host ctest with
the generated dir linked, xcodebuild unsigned iphoneos, checks
arm64 Mach-O, injects, and verifies. Outputs
`SonicAndTheBlackKnight.ipa` + `verify.json` (counts only).

Manual equivalent / failure triage:

```sh
python3 tools/prepare_private_build.py --generated-dir <gen> \
  --manifest <private>/manifest.json --force
(cd ios && xcodegen generate --spec project.private.yml)
xcodebuild -project ios/BlackKnightRecompIOS.xcodeproj \
  -scheme BlackKnightRecompIOS -configuration Release \
  -sdk iphoneos -destination 'generic/platform=iOS' \
  CODE_SIGNING_ALLOWED=NO build
python3 tools/inject_private.py --ipa <clean.ipa> \
  --private-dir <private> --out SonicAndTheBlackKnight.ipa
python3 tools/verify_injection.py --ipa SonicAndTheBlackKnight.ipa \
  --manifest <private>/manifest.json --expect-functions 28819
```

Link errors to expect first, in order: missing `ovr_*`/hooks
(fixed m30, report the exact symbol), duplicate
`g_ppcRelease`/`g_ppcDelta` (generated `ppc_regions.cpp` defines
them; hooks TU must not), `ppc_context.h` shadow (generated dir
must not contain one; `runtime/upstream_shim` is first on the
header path), 28,819-function compile time/memory (build Release,
parallel jobs; do not split or drop functions).

## 2. SideStore install

- [ ] Transfer only the final private IPA to the iPhone (local
      transfer; it contains GameData, never share/upload it).
- [ ] SideStore: install `SonicAndTheBlackKnight.ipa`, trust the
      developer profile if iOS asks, keep SideStore refreshed.
- [ ] Launch: medieval launcher appears, private background + icon
      show (not gradient fallback / not white icon), Settings
      self-test PASS, status
      shows milestone 37 and generated module non-placeholder.
- [ ] Play: status label shows honest boot stage. Record exactly:
      stage text, uncovered PC if shown, seconds to first frame,
      any crash (iOS crash log name/time), audio yes/no, touch
      response, controller response.

## 3. Boot gates, in order (do not skip/report ahead)

1. Launcher + self-test on iPhone.
2. Guest entry `0x80006124` executes; first uncovered PC /
   unimplemented override / MMIO fault recorded from diagnostics
   (`HookDiagnostics`: indirect_uncovered, last_uncovered_pc,
   mem_faults, mmio_faults, ovr_unimplemented +
   last_unimplemented_ovr_pc, os_panics/os_fatals).
3. Title screen renders via real EFB/XFB Metal present (no demo triangle; blank medieval panel + detail counts if blocked).
4. Menu navigation with touchscreen (+ controller if paired).
5. Audio audible, saves create/load after relaunch.
6. First level playable; FPS + thermals measured on device.
Only after 6: any playable claim. m37 fixed: WGP width, IOS IPC (/dev/di|fs|es|stm), PI/IRQ
delivery, PE drain, KPADReadCore, guest-thread OS contexts,
boot clocks, texture re-upload, Metal depth/blend/scissor.
Remaining counted gates: interpreter/RSO fallback, exact
fres/frsqrte, WPAD speaker, DSP ucode/AX exactness, EFB YUV422
guest write, paletted mips. Each counted, none faked.

## 4. Diagnostics to send back (no private contents)

- `verify.json` from the Mac build (counts/hashes prefixes only).
- First 30 lines of any xcodebuild/ctest failure (exact symbols).
- On-device: boot stage text, uncovered PC, crash log header,
  Settings self-test result, milestone number shown.
- Never send: generated sources, GameData, main.dol, the IPA,
  screenshots containing game imagery for public posting.
