# BlackKnightRecomp iOS — milestones 0-5

**Status: NOT playable. No game code, no game data, nothing phone-tested yet.**
This is the spike skeleton from `BlackKnightRecomp-iOS-Plan.md`: it proves the
three iOS platform unknowns before forking the full runtime.

## What's here
- `runtime/platform/ios/fiber_arm64.S` + `fiber.{h,cpp}` — AAPCS64 fiber
  switch (x19–x28, fp/lr, d8–d15, FPCR/FPSR). Linux host builds use a
  ucontext fallback with the same API for logic tests; iOS uses the asm.
- `runtime/kernel/guest_memory.h` — masked guest-memory arena
  (`ea & 0x3FFFFFFF`, MEM1 24 MiB + MEM2 64 MiB in 320 MiB arena),
  big-endian `ld*/st*` helpers, MMIO/locked-cache faults.
- `runtime/gx/msl_emitter.{h,cpp}` — MSL shader emitter stub (VSKey/PSKey,
  TEV stage count, alpha test). Exact TEV semantics land in milestone 3.
- `runtime/gx/metal_renderer.{h,mm}` — Metal backend skeleton
  (device/queue/CAMetalLayer clear+present). Draw path is milestone 3.
- `runtime/platform/ios/ios_platform.{h,mm}` — Documents/Bundle paths,
  `mach_absolute_time`, mmap fiber stacks with guard page.
- `ios/` — SwiftUI spike shell (landscape, Metal triangle, runtime MSL
  compile), XcodeGen spec, bundle `com.gabe.blackknightrecomp`, min iOS 15.
- CI: `.github/workflows/ios.yml` + `codemagic.yaml` — host tests, ARM64 asm
  check, unsigned IPA artifact. Manual trigger only.

## Tests (host)
```sh
cmake -S . -B build && cmake --build build -j && ctest --test-dir build
clang --target=arm64-apple-ios15.0 -c runtime/platform/ios/fiber_arm64.S -o /tmp/fiber.o
```

## Rules
- No game data / ISO / generated code in this repo, ever. Generated C++ from
  Gabe's own disc stays private; CI privacy route is a hard gate (plan step 2).
- No ISO importer in the final app; private data injected locally on Windows.
- GPL-2.0-only route with credit — see NOTICE. Upstream:
  `yunophilia/BlackKnightRecomp` (GPL-2.0-only), Dolphin-derived parts
  GPL-2.0-or-later. Adapted files get per-file notices + modification marks.

## Next
1. Gabe pushes this as a **private** repo, runs iOS workflow, SideStore-tests
   the unsigned spike IPA (triangle + "not playable" label = success).
2. Adapt upstream runtime USA-only under GPL; generated-code privacy
   decision before generated sources transit to CI (plan step 2).

## Milestone 1 (2026-12-28)
USA-only (RENE8P) fork/strip structure: dispatch-table interface + empty
generated-code placeholder, private-injection manifest validation, GX
draw queue -> Metal pipeline keys, input/audio interfaces. See
`docs/FORK_STRIP.md` (upstream copy blocked by execution-risk check,
needs Gabe approval) and `docs/PRIVATE_INJECTION.md`. Still NOT playable.

## Milestone 2 (2026-12-28)
GX FIFO stream decoder framing (NOP/BP/CP/XF/draw -> DrawQueue), VI pacing
(original 30 / native 60 present), synthesized sword-swing motion pulse,
NAND save-path helpers (RENE title). Host-tested. Still NOT playable;
upstream runtime adaptation + Metal MVP + phone test remain.

## Milestone 3 (2026-12-28)
Metal MVP host half: GX texture decode (I4/I8/IA4/IA8/RGB565/RGB5A3/RGBA8/
CMPR -> RGBA8), pipeline-cache LRU + primitive expansion + vertex ring
planner wired into metal_renderer.mm SubmitFIFO, AX voice mixer (pitch/
pan/loop/clip -> 48kHz stereo), WPAD HLE status packing + callback queue
(pumped, never re-entrant). Host-tested. Still NOT playable; adapted
upstream runtime, on-device Metal encoder draws, macOS CI compile and
SideStore phone test remain.

## Milestone 4 (2026-12-31) — big update, launcher + phone build path
Gabe's medieval crimson/gold horizontal SwiftUI launcher is now the app
shell: Home / Display / Graphics / Controls / Settings, Play surface with
dark-glass touchscreen overlay (stick, A/B/X/Y, SWING/GUARD, opacity,
left-handed), private-data detection (reports injected vs not, never
imports an ISO), and a Settings status/self-test page wired through an
Objective-C++ bridge into the real C++ runtime. The C++ runtime sources
now compile **into the app target**, so CI proves arm64 iOS compilation
of the runtime, not just Swift. XcodeGen spec gained the explicit shared
scheme `xcodebuild -scheme` requires; CI verifies the .app + executable
exist before packaging the unsigned IPA.

Runtime advance: real GX TEV combiner MSL emission (color/alpha
a/b/c/d inputs, add/sub, bias, scale, clamp, konst/TEV registers,
per-stage texture/texcoord, alpha-test function+reference, fog mix),
Metal encoder draw path (cached pipeline states compiled from the
emitter, vertex/index ring buffers, indexed draws for commands carrying
vertex data — skeleton FIFO draws are counted, never faked),
touchscreen->WPAD mapping with deadzone/swing pulse, AVAudioEngine
output backend over a lock-free stereo ring, GPL-2.0 LICENSE file added,
and hardened validation (exact game-id match, path traversal, no partial
64-bit guest writes, mixer/texture/ring bounds). Host tests: **7/7**.

Upstream re-checked 2026-12-31: `yunophilia/BlackKnightRecomp` HEAD is
still `497c6526` (2026-11-16), GPL-2.0-only, no new commits since the
plan audit; plan stands. Upstream looks dormant, so fork maintenance
and its inherited bug tail are ours.

Still NOT playable: no adapted upstream runtime, no generated code, no
game data in this build, no CI run or SideStore phone test yet. Next
gate is unchanged: private-repo push -> iOS workflow -> SideStore test
(launcher + spike triangle + self-test PASS = success), then generated-
code privacy route + upstream adaptation toward first level.

## Milestone 5 (2026-12-31) — upstream adaptation slice
Upstream tree audited @497c6526 and mapped module-by-module in
`docs/UPSTREAM_MAP.md`. New runtime slices: PI interrupt controller
(level-triggered), Hollywood MMIO bus dispatch, Wii IOS IPC device
routing with FS ReadDir count-probe/packed-names and GetUsage vector
semantics, verified USA WPAD/KPAD trap addresses + big-endian
0x36-byte WPADData packing (accel 100/g) from Gabe's WiiNative
source, and a deterministic guest scheduler core (idle = wait, not
fatal). Host tests 8/8. Still NOT playable; CI/SideStore gate,
generated-code privacy route, and boot remain.
