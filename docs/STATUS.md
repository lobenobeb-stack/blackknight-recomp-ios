# Status — 2026-12-31 (milestones 32-33: medieval launcher/icon fix + real DOL boot load; Gabe approved preview, real not demo; no ISO importer)

Honest status: **NOT playable yet. No first-level proof. iPhone
launcher/icon/background reported broken by Gabe on m31 build; m32
fixes wiring, device re-test pending. Placeholder/public build
still refuses guest execution -- final playable IPA needs private
Mac build linking his generated code+adapter, injection, SideStore
boot to title/menu/first level.**

## Done
- Milestones 32-33 (integrated into existing project, Gabe WiiNative
  modules/launcher preserved; no game/generated/artwork data here):
  m32 medieval crimson/gold launcher finalized per approved preview:
  geometry-sized cached injected Artwork/background.jpg|png (no
  overflow), Artwork/icon.png in header + Wii-channel gold disc Play
  tile (standalone native wording, no emulator/ISO importer),
  default medieval AppIcon catalog + loose AppIcon PNGs +
  CFBundleIcons + crimson LaunchColor (white-icon fix),
  inject_private swaps Gabe icon.png into AppIcon files + patches
  plist, verify_injection refuses white-icon IPAs, Play boot-blocked
  medieval panel with exact stage + next-step detail (counts only).
  m33 real boot advance: runtime/kernel/dol_loader.h parses injected
  main.dol (7 text+11 data sections, BSS, entry, BE), validates all
  sections before writing, loads into masked guest arena, zeroes
  BSS; RuntimeSession owns GuestMemory, loads DOL, verifies header
  entry == manifest/module entry, SetGuestBase(arena) for generated
  ctx+base functions, guest stack r1=0x817FFF00, entry dispatch via
  existing HLE-then-generated StepGuest, GX FIFO->Metal queue,
  AX->AI DMA->48k audio, merged touch/controller WPAD, save
  container; BootStage::kDolLoadFailed + DolErrorName diagnostics;
  bridge reads GameData/main.dol bytes, passes to session, detail
  shows DOL sections/bytes/BSS then per-frame frames/steps/FIFO
  draws/audio/presents/uncovered counts. Synthetic DOL test proves
  load+alias+BSS+entry dispatch reading loaded data via guest base;
  malformed/entry-mismatch refusals. Tests: fresh Release ctest
  33/33 (incl. test_milestone33, test_tools icon fixture fixed,
  static_check m33). Swift/Metal/ObjC++ macOS compile CI-gated;
  private generated compile + iPhone boot unproven. NOT playable.
- Milestones 30-31 (final private-build flow; Gabe adapter run
  verified functions=28819 source=mapping unrecognised=0, m29
  pushed 63918c0; still NOT playable, no game/generated data here):
  m30 runtime/upstream_shim/ppc_context.h compatible with generated
  TUs (upstream @497c652 layout/macros/hook decls, GPL concepts)
  but ld/st translate via masked arena CanonAddr (MEM1/MEM2
  aliases, MMIO 0xC8000000 trap, counted faults) instead of 4GiB
  base[ea]; runtime/cpu/upstream_hooks.{h,cpp} defines all hooks
  (ppc_call_indirect/lookup registry + import trampoline,
  ppc_check_irq, mmio_8/16/32 over MmioBus, SPR/timebase/
  decrementer, mtmsr/sc/rfi/trap/illegal, lswi/stswi/lswx/stswx,
  fres/frsqrte host approx, g_ppcIrqPending/g_tasProbe/
  g_cfgFrameRate) and all 33 ovr_* (WPAD/OS/VI; counted gates:
  fiber context switch, KPAD original, motor/speaker-stream,
  interpreter RSO fallback, exact fres tables). g_ppcRelease/
  Delta defined by generated ppc_regions.cpp only. Adapter
  generator now also emits RegisterPpcFunc for every ctx_base
  function (regenerate --force). Wired CMake + ios/project.yml
  (shim-first HEADER_SEARCH_PATHS). Synthetic generated-shaped TU
  compiles/links/runs against shim+hooks; nm shows 33 ovr_*.
  m31 tools/private_build_mac.sh (secure Mac only, refuses
  non-macOS/placeholder/missing generated files/gitignored check,
  host ctest with generated dir, xcodebuild unsigned, arm64 check,
  inject+verify), tools/verify_injection.py (structure/manifest/
  dol-hash/no-disc-image/executable checks, --json diagnostics,
  counts only), prepare_private_build requires ppc_recomp.h+
  ppc_regions.cpp and refuses stray ppc_context.h shadowing shim,
  docs/SIDESTORE_BOOT.md checklist+diagnostics+gates. Bridge
  milestone 31. Tests: fresh Release ctest 32/32. Swift/Metal/
  ObjC++ macOS compile still CI-gated/unproven; private compile
  with real generated set + iPhone boot unproven. NOT playable.
- Milestone 29 (adapter fix; Gabe's run of m25 generator failed
  'no generated functions recognised' on his real tree:
  generated/ppc_recomp.N.cpp + rene8p/ppc_func_mapping.cpp 866KB +
  rene8p/ppc_symbols.h 10KB; still NOT playable, no game/generated
  data pulled or uploaded here). Root cause, verified against
  public upstream tools/recomp.py + runtime/cpu/ppc_context.h
  (GPL-2.0-only, concepts only): upstream emits
  PPC_GEN_FUNC(fn_<8-hex PC>) in namespace ppc (not void/PPC_FUNC
  shapes m25 recognised), fn_X_impl originals + PPC_FORCEINLINE
  fn_X forwarders to ovr_* for overridden functions,
  PPC_EXTERN_FUNC(ovr_*) decls, authoritative dispatch in
  rene8p/ppc_func_mapping.cpp FuncMappings[] {0xPC, fn_X},
  ppc_symbols.h #define SYM_<name> 0xPC (addresses only), and
  analyze.py functions.json [{start,end,name}] (name = disc
  symbol, not host name). tools/generate_adapter.py rewritten:
  mapping parsed first/authoritative, symbols + functions.json
  starts cross-checked/counted, PPC_GEN_FUNC/_impl/ovr_* handled
  (impls/overrides never registered), missing mapping hosts and
  unmapped decls refused with counts only, thunks call
  ::ppc::fn_X via bridge, legacy discovery fallback kept.
  runtime/cpu/ppc_context_bridge.h fixed for real upstream
  PPCContext (f[32] PPCFPR f64/ps1 union, cr[32] byte-per-bit,
  xer_so/ov/ca/bc split, no pc -- m25 double->PPCFPR and
  uint32->cr[32] assignments could not compile); CpuContext
  cr/xer PPC bit numbering, pc left unchanged (no pc upstream).
  Tests: ctest 31/31; test_tools synthetic upstream-layout tree
  (mapping/symbols/impl/override) adapter compiles+links+runs,
  legacy fallback, missing-host refusal; test_milestone25
  upstream-shape conversion; synthetic 28819-entry mapping tree
  generates in ~0.3s (not committed). Next on Gabe's PC: rerun
  generate_adapter.py (same command; --force not needed, no
  adapter was written) -- must report functions=28819
  source=mapping. Private-compile gates remain: ppc_recomp.h
  includes ppc_context.h (upstream runtime/cpu include path),
  generated TUs reference upstream runtime hooks
  (ppc_call_indirect/mmio_*/ovr_*/g_ppcRelease...), guest-base
  addressing vs masked arena. Milestone 29 local only, not pushed.
- Milestones 25-28 (this run; Gabe wants final product. Facts: his
  generated code private on Windows, 28819 functions, manifest entry
  0x80006124 placeholder false; 22-24 pushed 19d144c; still NOT
  playable, no game/generated data pulled or uploaded here):
  m25 private adapter generator tools/generate_adapter.py: runs only
  on Gabe's PC, discovers real generated signatures (ctx / ctx+base /
  PPC_FUNC macro) in his generated headers/sources + functions.json,
  emits generated_adapter.cpp into his private generated dir (one
  thunk per guest PC, GeneratedDispatch/GeneratedModuleInfo),
  refuses overwrite/duplicate PC/entry-or-count mismatch vs manifest
  (must discover exactly 28819) and unrecognised declarations past
  threshold; stdout/report counts+signature kinds only, symbol names
  stay local. runtime/cpu/ppc_context_bridge.h converts CpuContext
  <-> discovered PPC context type via member detection (r/gpr, f/fpr,
  pc/lr/ctr/cr/xer) + guest-base slot for ctx+base signatures.
  Synthetic adapter compiles/links/runs in test_tools.
  m26 Metal GX present wiring: IVideoBackend::SubmitDrawQueue
  (MetalRenderer queues PlannedDraws for PresentXFB encode; counting
  backend captures), RuntimeSession owns gx_fifo_state+scratch and
  SubmitFifo now decodes real FIFO via Gabe gx_metal vertex loader
  into DrawQueue -> video (skeleton bytes counted via SubmitFIFO,
  drops counted), EFB/XFB plan validated at Start, Start takes the
  CAMetalLayer pointer. Synthetic FIFO triangle reaches backend.
  m27 save container + input merge: runtime/ios/save_container.h
  (Documents NAND title dir, atomic tmp+rename writes, safe names,
  16MiB/file + 128MiB total quota, list+checksum, .tmp orphans
  ignored) wired into RuntimeSession::saves(); runtime/input/
  controller_pad.h ControllerInput mapping (shoulders guard/swing,
  right-stick tilt), MergePads (buttons OR, stronger stick, swing
  accel wins), MergedInputSource for the session.
  m28 play-session bridge + CI risk: BKRBridge owns RuntimeSession
  (Metal renderer + AVAudioEngine + merged input + saves), scans
  injected GameData + PrivateManifest.json, builds dispatch from
  linked module, attachLayer/tickPlayFrame/stopPlay + touch and
  GameController feeds; Swift Play configures scale/native60,
  MTKView attaches layer + ticks guest frame per draw (spike
  triangle only when session not running), TouchControls feed the
  bridge, GameView polls GCController at 60Hz, status label shows
  honest stage/uncovered PC. static_check extended (tools present,
  no generated_adapter.cpp in repo, GameController framework,
  bridge play symbols, new headers); bridge status milestone 28 +
  self-test covers m25-m27 seams.
  Tests: fresh Release ctest 31/31 (milestones 1-20,22-27,
  test_tools incl. synthetic adapter compile/link/run + manifest/
  private-spec, static_check); headers standalone; YAML/plist parse;
  ARM64 fiber asm compiles. Swift/Metal/ObjC++ macOS compile still
  CI-gated/unproven. Milestones 25-28 local only, not pushed.
- Milestones 22-24 (previous run; Gabe generated code locally on Windows
  2026-12-31: upstream 497c652, 28819 functions, 277 files, private,
  never uploaded/pulled here; still NOT playable):
  m22 generated dispatch linking contract: runtime/cpu/generated_link.h
  GeneratedModule {game_id, entry_pc, function_count, placeholder,
  register_all} + GeneratedModuleInfo() defined by placeholder TU in
  public CI / private generated_adapter.cpp in private builds (only TU
  knowing generated signatures, thunks to CpuContext&); DispatchTable
  Register now reports duplicates (first wins, counted), Contains();
  ValidateLinkedModule cross-checks module vs manifest vs table
  (region/entry/count/duplicates hard-refuse). CMake BKR_GENERATED_DIR
  globs private generated TUs in place of placeholder (synthetic
  adapter build verified linking here, no game code).
  m23 iOS platform layer seams compatible with upstream split
  (docs/UPSTREAM_MAP.md, concepts/credit, no upstream code copied):
  runtime/platform/upstream_platform.h PlatformServices
  (Metal video/AVAudio audio/touch+controller input/clock/paths) +
  ValidatePlatformServices + counting/scripted host stubs;
  runtime/kernel/runtime_session.h orchestrates boot gate -> entry,
  per-frame input poll/WPAD pack/callback pump, HLE-then-generated
  stepping with budget + uncovered-PC counted stop, AX->AI DMA 4kHz
  cadence rational accumulator -> 48k platform audio, VI-paced
  present (30 original / native60), FIFO submit passthrough.
  m24 manifest + private-build tooling: tools/make_manifest.py hashes
  main.dol + generated TU set (path+size+content), counts functions
  from functions.json or explicit count (must agree), reads DOL entry
  at header 0xE0, refuses overwrite/wrong region/implausible entry,
  prints counts/hash prefixes only; tools/prepare_private_build.py
  validates manifest + adapter presence and writes gitignored
  ios/project.private.yml swapping placeholder for generated dir;
  docs/PRIVATE_BUILD.md exact local steps. .gitignore covers
  project.private.yml/manifest.json; static_check enforces.
  Bridge status milestone 24 + self-test covers link/platform seams.
  Tests: fresh Release ctest 28/28 (milestones 1-20,22-24, test_tools
  incl. synthetic manifest/private-spec, static_check); headers
  standalone; YAML/plist parse. Swift/Metal/ObjC++ macOS compile
  still CI-gated/unproven. Milestones 13-24: 13-21 pushed by Gabe
  (72df48c, repo now public by his choice); 22-24 local only.
- Milestones 19-21 (this run, toward first level, still NOT playable):
  m19 FIFO per-set texcoords end-to-end: Gabe gx_fifo parse_vertex
  now surfaces tex0-7 (uvs[8][2], has_uv_mask, tex_matrix_index[8]
  incl. per-vertex VCD_LO matrix bytes; non-finite set rejected),
  gx_metal_vertex carries sets+mask (texgen0 writes set0), and
  vertex_loader uses real sets -- tev_texcoord_aliased now counts
  only stages whose set no vertex carried. Synthetic FIFO test
  (CP VCD/VAT + triangles, distinct tex0/1/2) proves decode.
  m20 generated-code privacy route implemented in code:
  runtime/kernel/generated_manifest.h (region/entry/count/sha256/
  placeholder/count-mismatch validation, EvaluateBootEx full gate)
  + tools/inject_private.py local Windows injection (clean unsigned
  IPA + private GameData/Artwork/manifest.json -> private IPA;
  refuses overwrite, re-injection, wrong region, placeholder, dol
  hash mismatch; uploads nothing, prints no contents). Generated
  code stays private/local, linked in place of placeholder only in
  private builds; manifest embeds hashes/counts only.
  m21 CI compile-risk reduction: tools/static_check.py (project.yml
  sources exist, Swift<->BKRBridge symbols, Info.plist parses, no
  fileImporter/documentPicker ISO-importer UI, placeholder dispatch
  empty, .gitignore private coverage, CI ctest+xcodebuild present,
  brace balance) wired into GitHub + Codemagic before build and
  into ctest. Bridge self-test covers m19/m20, status milestone 21.
  Tests: fresh Release build ctest 25/25 (incl. test_tools synthetic
  injection + static_check). Swift/Metal/ObjC++ macOS compile still
  CI-gated/unproven. Milestones 13-21 local only, not pushed.
- Milestones 16-18 (this run, toward playable, still NOT playable):
  m16 runtime/audio/ax_pipeline.h: bounded DSP-mailbox-style HLE
  queue (init/voice start-stop/volume/pan/pitch/master, pre-init
  and invalid rejected counted) -> AxMixer 32kHz block -> AI DMA
  -> SRC 48kHz; exact DSP mailbox timing not claimed.
  m17 per-set texcoords: GxVertex uvs[8] + normal (stride 120),
  vertex_loader populates all sets + texcoord_count from TEV
  stages, Metal vertex descriptor offsets 40+i*8. Source
  gx_metal_vertex still carries one uv set, so sets start equal
  and aliasing remains counted (FIFO per-set decode is a gate).
  m18 indirect BP packed decode (0x06-0x0E matrices 11-bit/1024 +
  scale_exp-17, TEV indirect 0x10+, RAS1_IREF 0x27, RAS1_SS
  scales; public libogc/mkwiiki layouts, concepts only), format
  truncation 8/5/4/3-bit, IndirectStageFromBp, and
  EvaluateLightingEx cos/distance attenuation + Blinn specular
  host reference. Bridge self-test covers m16/m18.
  Launcher addendum verified: medieval crimson/gold horizontal
  Home/Display/Graphics/Controls/Settings, persisted settings,
  touchscreen overlay, private GameData detection, and now
  private background detection (Artwork/background.jpg|png in
  bundle, gradient fallback stated in header; no artwork pulled).
  All integrated WiiNative modules (wpad_hle, gx_texture,
  gx_fifo, disc_fs, gx_metal, gx_softfb) are wired in BOTH
  CMake bkr_spike and ios/project.yml app target (verified).
  Unavailable/coupled honestly: only other WiiNative source on
  this machine is workspace/wiinative-fix/game_session.c (+tests,
  duplicate wpad_hle.c) without game_session.h/disc_fs.h/
  ios_ipc.h/interpreter deps, so it cannot compile self-contained
  and was not integrated; larger WiiNative files (ios_ipc,
  wii_hle, ppc_cpu, boot_harness, LauncherApp.swift) are not on
  this machine. Milestones 13-18 local only, not pushed.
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
- Host regression tests 21/21 (guest memory, fiber, MSL, milestones 1-18).
- Milestone 15: Gabe said take stuff from internet about how Wii
  emulators do video/audio, no ISO importer. Research (public docs,
  concepts only, no closed code copied): Dolphin write-ups describe
  DSP/AX mixing at 32 kHz, AI DMA feeding 32 bytes at a time (8
  stereo s16 frames, 4 kHz cadence), hardware SRC 32->48 kHz before
  DAC (delroth.net/posts/emulating-gamecube-audio-dolphin/; Dolphin
  GPLv2+ HW/DSP + AudioCommon/Mixer descriptions); WiiBrew Hardware/GX
  confirms EFB->XFB copy via BP 0x49/0x4A/0x4B/0x4D/0x52, copy
  filters 0x01-0x04 (0x666666 plain), EFB max 640x528, VI NTSC
  720x480 -- already covered by m8/m9 softfb + efb_xfb_metal seams,
  so audio was the real gap (mixer jumped straight to 48 kHz).
  New runtime/audio/ai_dma.h: AiDma latch/irq-at-start/address
  +32/block/remaining/underrun-counted silence, Src32To48 exact 2:3
  phase-continuous linear SRC (hardware filter simplified, stated),
  AiPipeline block->12 frames @48k (first block 11, lookahead).
  Bridge self-test covers it. test_milestone15 synthetic only.
  Metal/ObjC++ compile still CI-gated. No private data pulled.
- Milestone 14: Gabe said use my WiiNative. Original WiiNative
  source beyond integrated modules on this machine is only
  workspace/wiinative-fix/game_session.c (4796 lines) without its
  game_session.h/interpreter deps, so it cannot be integrated
  whole; instead deepened integrated gx_metal: TEV-order decode
  BP 0x28-0x2F (two stages/reg, 12 bits each: texmap 0-2,
  texcoord 3-5, enable 6, color channel 7-9) into
  gx_tev_stage_config, vertex_loader now sets stage.texture/
  texcoord from it (encoder slot i binds the real map), counted
  stats tev_order_applied/tev_tex_disabled (TEXC/TEXA with
  enable=0)/tev_texcoord_aliased (texcoord>0 aliases uv0, one
  uv set in GxVertex -- stated gap). Bridge self-test covers
  decode. test_milestone14 synthetic only (all 16 stages +
  loader maps 2/5/2). Metal .mm compile still CI-gated. No
  private data pulled.
- Milestone 13: BP LOD decode + multi-map binding. Real bug fixed:
  milestone 12 decoded mode0 min_filter as GXTexFilter enum order,
  but BP carries hardware TX_MIN code (SDK GX2HWFiltConv
  {0,4,1,5,2,6}): bit2 linear base, low2 mip mode (0 none,
  1 mip_near, 2 mip_lin, 3 invalid/rejected). PlanTextureUploadBp
  now also decodes mode0 lod_bias (bits 9-16 signed /32),
  max_aniso (bits 19-20, 1/2/4/8), lod_clamp (bit 21), and mode1
  (0x84+map) min/max LOD (/16); mip chain capped at
  floor(max_lod)+1 levels. Sampler execution command + SamplerKey
  carry LOD window (capped to chain, min<=max), bias, aniso;
  metal_renderer.mm sets maxAnisotropy and lodBias under
  @available(iOS 26) (older iOS keeps bias 0 -- stated gap).
  Multi-map encoder binding beyond slot 0: DrawCmd carries
  map_texture_ids[8], vertex_loader fills every valid BP map plan
  (maps_bound/maps_unbound counted) and sizes fragment slots to
  TEV stages (cap 8); encoder slot i binds map tev[i].texture,
  white fallback counted on miss. TEV-order texmap decode
  (BP 0x28) still a gate, so stage.texture defaults to map 0.
  Bridge self-test covers LOD/aniso/clamp. test_milestone13
  synthetic only. Metal .mm compile still CI-gated. No private
  data pulled.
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
1. Push milestones 30-31 (m29 pushed 63918c0), then first successful CI run (Codemagic
   or GitHub Actions Mac, repo public clean code only): unsigned
   IPA + SideStore launcher/self-test/play-stage verification.
   macOS compile of Swift/Metal/ObjC++ unproven until then; fix
   compile errors from that log, do not guess.
2. On Gabe's PC: adapter verified 28819 source=mapping; regenerate
   with --force after m30 so RegisterPpcFunc raw registration is
   emitted; must still report functions=28819 source=mapping.
3. Private build linking generated dir + adapter (private Mac or
   secure CI with the generated dir present, never public CI):
   tools/private_build_mac.sh on a secure Mac (hooks/shims m30,
   verify_injection m31), SideStore install per
   docs/SIDESTORE_BOOT.md. Proven only by that private
   compile+boot; counted gates named there.
4. Adapt upstream runtime (cpu/kernel/hw/Wii-IOS/GX front-end/AX/WPAD)
   under GPL with per-file notices; per-set texcoord FIFO decode done m19,
   indirect packed decode + specular/attenuation done m18
   (multi-map + BP LOD m13; lodBias needs
   iOS 26 sampler API, older iOS samples with bias 0).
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
