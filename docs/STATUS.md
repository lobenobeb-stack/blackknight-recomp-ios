# Status — 2026-12-31 (milestone 12: encoder MTLTexture upload/binding execution + GX mip/BP filter + indirect matrix, no ISO importer)

Honest status: **NOT playable. No first-level proof. No iPhone proof.**
This build is the launcher shell + runtime skeleton; Play shows the
Metal spike and touchscreen test, and says so on screen.

## Done
- Medieval crimson/gold horizontal SwiftUI launcher (Home/Display/
  Graphics/Controls/Settings), touchscreen overlay, persisted settings,
  private-data detection, runtime status + self-test via ObjC++ bridge.
- C++ runtime linked into the app target; XcodeGen shared scheme; CI
  (GitHub + Codemagic) host tests -> ARM64 asm check -> unsigned IPA
  with .app/executable verification before packaging.
- TEV combiner MSL emitter, Metal encoder draw path with pipeline cache
  and ring buffers, touch->WPAD mapping, AVAudioEngine backend + ring.
- GPL-2.0 LICENSE + NOTICE credit (yunophilia/BlackKnightRecomp,
  Dolphin-derived parts GPL-2.0-or-later). No game data/generated code.
- Host regression tests 15/15 (guest memory, fiber, MSL, milestones 1-12).
- Milestone 12: encoder execution seams
  (runtime/gx/texture_execution.h + metal_renderer.mm):
  PlanUploadExecution validates decoded mip-level buffers exact and
  emits allocate/replaceRegion-per-level/sampler commands the .mm
  executes as real MTLTexture upload + sampler (wrap/filter/LOD
  clamp), texture cache keyed by unified BP plan id (vertex_loader
  now emits it), slot-0 bind of uploaded texture with counted white
  fallback, PlanStageBindings per-stage execution (stages >8 counted
  rejected). GX BP filter decode PlanTextureUploadBp (mode0 wrap/
  mag/min GXTexFilter/diag_lod; invalid filter rejected; BP LOD
  clamp/bias fields honestly undecoded), mip-filtered modes plan
  full guest mip chain (PlanMipChain sequential tiled levels via
  Gabe gx_texture_size), filter/mips in upload identity. Indirect
  matrix form ApplyIndirectMatrix/PackIndirect host reference +
  uniform pack (2x3 matrix, scale_exp, bias mask; BP 0x06-0x0E
  packed decode + format truncation/wrap/add-prev unmodelled).
  Bridge self-test covers it. test_milestone12 synthetic only.
  Metal .mm compile still CI-gated. No private data pulled.
- Milestone 11: texture upload/binding + render-texture +
  indirect/lighting seams (runtime/gx/texture_binding.h) over Gabe's
  gx_metal BP texture decode/cache + lighting config: upload plan
  (<=1024 dims, wrap sampler, 256B stride, identity hash, mip=1 and
  filter-undecoded stated honestly), cache-entry exact-match gate,
  8-map binding table with counted white fallback, EFB render
  texture (render-target+shader-read, Depth32Float, 1 sample) +
  XFB present, EFB-copy plan (32B-aligned dest, rect inside EFB),
  indirect offset host reference (matrix forms counted unsupported),
  lighting uniform pack + host evaluation of Gabe's simplified term
  (attenuation counted unsupported). Bridge self-test covers it.
  test_milestone11 synthetic only. No private data pulled.
- Milestone 10: vertex loader -> Metal encoder bridge
  (runtime/gx/vertex_loader.h): Gabe's gx_metal_submit_draws records
  + transformed vertices convert to DrawCmd/GxVertex for the encoder
  (GX clip z [-w,0] remapped to Metal [0,w], per-draw TEV stages from
  record BP snapshot via his gx_tev_config_from_state incl. A0-A2
  inputs, alpha-test/fog/lighting keys, tex0 identity; bad ranges and
  non-finite triangles drop counted, unrepresentable alpha logic
  counted not faked). SubmitFifoChunk wires FIFO chunk -> queue.
  HLE-OS/boot seams (runtime/kernel/boot_hle.h): KartPad model, NO
  ISO importer; EvaluateBoot gates manifest/entry/generated-code,
  HleTrapRegistry (verified WPAD traps, return-to-LR on serviced
  call, no-handler/failure honest), StepGuest traps-then-generated,
  uncovered PC never silently skipped. Bridge self-test covers both.
  test_milestone10 synthetic only. No private data pulled.
- Milestone 9: KartPad model reaffirmed — NO ISO importer, no
  emulator; private GameData injected locally on Windows only.
  New runtime/ios/ios_fs_di.h: ISFS-style open/read/seek/size/close
  + DI DVDLowRead over Gabe's WiiNative disc_fs (m7), full
  disc->FS error mapping, save-dir probe (missing = NOT_FOUND,
  count probe succeeds). New runtime/gx/efb_xfb_metal.h: EFB/XFB
  Metal texture plan (1x/2x, 640x528 cap, 256B-aligned BGRA8 rows),
  softfb XFB RGB+alpha -> BGRA8 pack, 16:9/4:3 letterbox. New
  runtime/platform/launcher_settings.h: sanitized launcher settings
  contract (scale/opacity clamp, native60 only if sustained, no
  frame generation), wired into bridge self-test (milestone 9).
  test_milestone9 covers all three on a synthetic tree. Headers
  compile host-side; ARM64/iOS SDK compile still CI-gated (no SDK
  libc++ on this box). No private data pulled.
- Milestone 8: Gabe's actual WiiNative runtime/gx/gx_softfb.c/.h
  (software EFB raster, TEV/PE-lite, EFB->XFB snapshot, YUV422 guest
  copy, VI scanout) and its dependency gx_metal.c/.h (XF transform,
  TEV config, alpha-test decode, pipeline-from-BP, texture cache)
  copied verbatim into runtime/wiinative/ (only adaptation: extern
  "C" guards in both headers), compiled into CMake bkr_spike + iOS
  app target, regression test_milestone8 (alpha-test canonical
  0x3F0000, legacy triangle raster, EFB copy, guest YUV422 copy with
  unwritten row padding, VI scanout round-trip, bad-write failure,
  ios_ipc DI DVDLowRead 0x71 + disc->FS error mapping). Both C files
  compile to Mach-O arm64 (arm64-apple-ios15.0, stub libc; full SDK
  compile CI-gated). Next seams: ios_ipc FS/DI slices (193KB
  interpreter-coupled), launcher settings/touch. No private data pulled.
- Milestone 7: Gabe's actual WiiNative runtime/gx/gx_fifo.c/.h (FIFO
  decode, CP/BP/XF, draw records, viewport/scissor) and
  runtime/game/disc_fs.c/.h (DI/FS backing: traversal-safe resolve,
  handles, synthesized FST + virtual-offset reads) copied verbatim
  into runtime/wiinative/ (only adaptation: extern "C" guard in
  gx_fifo.h), compiled into CMake bkr_spike + iOS app target,
  regression test_milestone7 (viewport/scissor/NOP/truncated FIFO;
  synthetic-tree disc open/read/FST/offset, traversal rejected).
  Both compile to Mach-O arm64 (arm64-apple-ios15.0, stub libc;
  full SDK compile CI-gated). Next seams: gx_softfb, ios_ipc FS/DI
  slices, launcher settings/touch. No private data pulled.
- Milestone 6: Gabe said "just use the codes in my files" — his actual
  WiiNative runtime/game/wpad_hle.c/.h and runtime/gx/gx_texture.c/.h
  copied verbatim into runtime/wiinative/ (only adaptations: include
  path to extracted wii_hle_input.h button/input struct from his
  wii_hle.h, extern "C" guard in gx_texture.h), compiled into both
  CMake bkr_spike and the iOS app target (project.yml), regression
  test_milestone6 (traps/pack/swing/dispatch/probe, I8/CMPR/C4-TLUT).
  Both C files compile to Mach-O arm64 (arm64-apple-ios15.0,
  freestanding stub libc; full SDK compile still CI-gated). Larger
  WiiNative files (game_session/ios_ipc/gx_fifo/gx_metal/wii_hle,
  50-210KB each, interpreter-seam coupled) not yet ported — next
  slices. No ISO/GameData/artwork/checkpoints/captures/saves pulled.
- Milestone 5: upstream module map (docs/UPSTREAM_MAP.md, tree audit
  @497c6526 via GitHub read tools) + PI interrupt controller, Hollywood
  MMIO bus, Wii IOS IPC routing/FS ReadDir+GetUsage semantics, verified
  USA WPAD trap table + 0x36 WPADData packing (from Gabe's WiiNative
  non-private source), guest scheduler core. No private game data pulled.
- Upstream re-check: HEAD still 497c6526 (2026-11-16), dormant.

## Not done / remaining gates
1. Private-repo push + first CI run (macOS compile of Swift/Metal/ObjC++
   is unproven until then).
2. SideStore install + on-phone launcher/spike/self-test verification.
3. Generated-code privacy route decision (private repo vs secure files).
4. Adapt upstream runtime (cpu/kernel/hw/Wii-IOS/GX front-end/AX/WPAD)
   under GPL with per-file notices; multi-map encoder binding beyond
   slot 0, BP LOD clamp/bias + indirect packed decode, specular/
   attenuation (execution/filter/mip/matrix seams done, m12).
5. Private generated code + GameData injection on Windows, boot to
   title/menu, input/audio/saves, first level, FPS/thermals on iPhone.
   Only after that: playable claim.

## Audit fixes (2026-12-31, static audit + upstream re-check)
- CI runners were dead labels (macos-14 retired, mac_mini_m1 dropped):
  now macos-15 / mac_mini_m2, timeout + permissions + arm64 verify.
- Release+NDEBUG made CI tests vacuous: test targets now build -UNDEBUG.
- CMake declares ASM (+OBJCXX on Apple) so fiber asm/.mm actually build
  on mac-arm64; generated TU swappable via BKR_GENERATED_SRC cache var.
- GX texture tile geometry corrected (I4 8x8, I8/IA4 8x4); guest-memory
  segment validation strict (no spurious aliases), arena demand-zero;
  FIFO draw opcodes mask VAT bits; NaN/bounds guards in mixer/WPAD;
  ARC enabled; .gitignore covers dol/elf/wad/saves/signing/logs/etc.
