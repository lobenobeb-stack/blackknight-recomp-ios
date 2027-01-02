# Status — 2027-01-02 (milestone 74: IRQ delivery + touch feed)
Honest: NOT playable yet. m73 iPhone: black, IPC1 disc0 IRQ
delivered 0, PI cause 0x4000 mask 0x40f8, HW flag/mask
0x40000000, MSR 0x9032, IRQchk 4.1B. Pending+EE true but
handler never delivered: exact-vector lookup 0x80000500 is a
runtime-installed low-MEM stub, not a recompiled function,
and no-handler cleared pending forever. m74: level refresh in
ppc_check_irq, handler resolved via SDK exception table
0x80003000[id] / vector stub branch scan, OSContext saved
like the stub, handler(exception, context), pending retained
when no handler (throttled retry), About shows pend/noH/hdlr.
Touch feed verified in test_milestone74 (A/X-swing/B/GUARD/
Z/C/plus/minus/dpad/stick/latch). ctest 54/54. Next: push,
Codemagic, inject existing dylib (no dylib rebuild),
SideStore Play; disc/IPC numbers should move, pause About
names next wall if still black.

# Status — 2027-01-01 (milestone 72: Hollywood IPC alias)
Honest: NOT playable yet. m71b iPhone: black, entry1/0 disc0
IPC0 MMIO r52/w61 IRQ0 retrace935, last w CD000004=1 last r
CD000004=0. Root cause: guest doorbells IOS IPC at CD000000
(PPCMSG/PPCCTRL); runtime serviced only CD800000 and treated
CD000000 as CP mirror. WiiBrew: Hollywood physical 0x0D000000,
AHB mirror 0x0D800000, PPC bit23 forced zero, so CD000000 and
CD800000 alias; legacy CCxxxxxx has no CD mirror. m72 aliases
both Hollywood bases, legacy CC-only, ARMMSG/ARMCTRL views,
Y2 HW IRQ flag, delayed Y1/PI IPC kept. Next: push, Codemagic,
inject existing dylib (no dylib rebuild), SideStore Play;
pause About names next wall if still black.

# Status — 2027-01-01 (milestone 71: WiiNative/KartPad/Qilin boot)
Honest: NOT playable yet. m71 copies WiiNative boot (lowmem
before DOL, stack below FST, delayed IOS Y1 reply -- synchronous
reply raced guest completion bookkeeping) + KartPad/Qilin
standalone data-in-IPA/no-importer pattern (GPL-3 patterns only).
Launcher/touch/pause/editor/FPS kept polished. ctest 51/51.
Next: push, Codemagic, inject existing dylib, SideStore Play;
pause About names next wall if still black.

# Status — 2027-01-01 (milestone 70: restart crash + boot polls)

Honest status: **NOT playable yet, no title/menu/first-level proof
on iPhone. m69: black screen 0 FPS, Restart crashed every time.**
m70 root cause (restart): guest entry spins in MMIO poll and never
returns; Restart built a new session over it, freeing guest fibers/
memory and swapping globals under the live guest (UAF). Fix:
cooperative guest stop (flag checked at MMIO accesses + loop
backedges, longjmp out of -fno-exceptions generated code) and
bridge stop+wait before any teardown/new session; refuse to start
over a guest that does not stop. Boot polls fixed: CP status
read/command idle (was 0 = never idle), VI DPV = display line (was
retrace counter), ARAM DMA fires on length-completing write (hi/lo
lane sequence lost AX ucode DMA), EXI DATA = no device. FPS kept,
boot text only in pause About, touch editor + pause menu kept.
ctest 50/50 incl. test_milestone70. Swift gate is Codemagic.
Next: push, Codemagic, inject existing dylib, SideStore Play;
if still black, pause -> About poll/disc/IPC/FIFO counts name the
next wall. AX voices still silent (cmdlists captured/counted).

# Status — 2027-01-01 (milestone 46: dylib route hardening + IRQ fixes)

Honest status: **NOT playable yet, no first-level proof. Gabe
reports launcher + title/menu booting, first level no; Codemagic
IPA is placeholder (0 generated functions linked), injection alone
cannot boot. Private Mac build linking his 28,819 generated
functions + adapter, then inject + SideStore, remains the boot
gate. Medieval launcher, no emulator/ISO importer/JIT/triangle.**

## Done
- Milestone 44 (compact medieval touch controls; Gabe: not big,
  medieval lots of things, spear and sword): stick 130->96pt,
  knob 56->42, face buttons 58->44, diamond 170->128, d-pad and
  shoulders tightened, controls pulled toward the corners so the
  game stays visible; Button size slider still scales from there.
  Hand-drawn MedievalIcon set (Canvas, no bundled art): sword on
  A/SWING, shield on B/GUARD/stick knob, spear+pennant on X,
  crown on Y/+START, banner on -, spearhead d-pad tips, crossed
  swords + riveted rim on the stick, rim rivets on face buttons.
  Same WPAD feed/haptics/left-handed/opacity. Preview:
  blackknight-touch-controls-m44-preview.png (controls mock over
  Gabe's artwork, not a gameplay capture). static_check ok (m44)
  guards compact sizes + icon kinds. Boot gate unchanged.
- Milestone 43 (font change + boot sources; Gabe: keep launcher,
  font looks AI, research/steal sources make boot good): launcher
  layout/settings unchanged, typography is now clean native SF Pro
  Rounded semibold/bold everywhere -- serif deleted, every
  .tracking()/letterspacing removed (hero, eyebrows, panel titles,
  touch shoulders), sentence-case eyebrow/panel titles, segmented
  picker in rounded semibold, FPS counter rounded monospaced-digit.
  Static guards ban serif/tracking returning. Preview:
  blackknight-launcher-m43-preview.png. Boot: legal GPL adaptation
  only (docs/BOOT_SOURCES.md -- BlackKnightRecomp GPL-2.0-only,
  Dolphin/DolphiniOS GPL-2.0-or-later, WiiBrew memory map; credit
  in NOTICE, no code copied, no emulator/ISO importer/JIT).
  InstallBootInfo/DI disc-id fixed: binary disc number/revision
  (was ASCII "01"), Wii magic + boot code + apploader version
  (MEM2 size was written over 0x80000024), MEM/IOS heap/IOS53
  current+expected/game-id words, FST high in MEM1 with arena
  below it past the DOL (arena previously started above the FST,
  a heap sliver). New test_milestone43; tests ctest 40/40,
  static_check ok (m43), test_tools ok. Boot gate unchanged:
  placeholder public IPA cannot boot; private Mac generated link
  + injection + SideStore first-level proof still required.
- Milestone 42 (launcher redesign; Gabe: looks trash and AI):
  poster layout deleted -- no giant gold disc duplicating the art,
  no header bar, no letterspaced serif on every label, no grey
  segmented controls. New premium native-port layout: slim icon
  rail (Home/Display/Controls/Settings, gold active marker),
  supplied artwork behind a left-to-right scrim (recognisable on
  the right, near-black under the type; heavier scrim on settings
  pages), serif reserved for "The Black Knight" hero + page
  headings, one crimson Play button, preset/resolution/FPS summary
  chips, grouped settings cards with hairline row dividers, chip
  selectors, preset cards with plain descriptions, quiet blocked
  card. All settings/presets/wiring unchanged (same AppStorage
  keys, configurePlay path); static_check m42 guards ban the
  disc/poster look returning. Preview:
  blackknight-launcher-m42-preview.png. Tests ctest 39/39,
  static_check ok (m42), test_tools ok. Swift compile CI-gated;
  boot gate unchanged (placeholder CI IPA, private Mac build).
- Milestone 41 (font fix + premium controls + boot audit):
  MedievalTypography.swift one type scale -- system-serif
  (New York) heavy display/headings with tracking, clean sans
  body/labels, footnote floor (old caption2/0.6-opacity
  footnotes gone), Dynamic Type styles, gold segmented-picker
  styling at App launch. Premium medieval touch controls:
  crimson-glass/gold-rim stick with shield knob, face/d-pad and
  SWING/GUARD/+START/- pills, pressed gold glow + scale, same
  functional WPAD feed. Boot audit vs DolphiniOS session
  lifecycle: attachLayer tears down a blocked session before
  rebuilding; prepare_private_build lists generated .cpp TUs
  explicitly (folder source swept functions.json/headers into
  the IPA as resources), adds generated header path after the
  shim, and fails in seconds when adapter entry/function_count
  disagree with the manifest (stale adapter = Play refusal).
  Still placeholder in public CI; private Mac build linking
  28,819 generated functions remains the boot gate.
- Milestone 40 (performance presets + final launcher polish):
  Low/Balanced/High/Ultra presets in Display, every lever wired to
  a real path (EFB resolution 1x/2x/3x, Original30/Native60 VI
  present, anisotropy 1-16x sampler override, texture filter
  Game/Smooth/Sharp, mip cap, screen filter Smooth/Sharp present
  sampler, heat guard Strict/Balanced/Performance thermal caps,
  audio latency 10-100ms AVAudioSession buffer, touch size/
  opacity/haptics). Manual edit relabels preset Custom. Shadow
  detail follows resolution (GX draws shadows as geometry; no
  fake shadow toggle). Whole-launcher gold frame/border clutter
  and panel/tab strokes removed; supplied Sonic sword art stays
  private icon/background injection only. Dolphin/DolphiniOS
  enhancement + WiiBrew GX/AX patterns, GPL credit in NOTICE,
  docs/PERFORMANCE.md. Video GX FIFO->EFB->XFB->Metal, audio
  AX/AI DMA->SRC->AVAudioEngine unchanged. Tests ctest 39/39
  (new test_milestone40).
- Milestone 37 (final audit part B: runtime/**, BKRBridge,
  CMakeLists, test_milestone37; root causes found in code):
  - **WGP width corruption**: MMIO was 32-bit RMW, so every guest
    st8/st16 to the GX write-gather pipe emitted 4 FIFO bytes.
    Bus is width-aware end to end; WGP appends exactly 1/2/4 BE
    bytes, other regs lane-merge without RMW side effects.
  - **IOS IPC never serviced**: CD000000 aliased CP status (read
    0), so IOS_Open(/dev/di|/dev/fs) polled ack forever; no IPC
    parser existed. Hollywood IPC mailbox (MSG/CTRL/ARMMSG) now
    synchronously services requests via new runtime/ios/ios_hle.h:
    /dev/di DVDLowRead/cover/status/partition/disc-id, /dev/fs
    ISFS over the NAND save container (open/read/write/seek/
    create/delete/readdir/getusage ioctl+ioctlv), /dev/es title
    id, /dev/stm; unknown counted with real IOS errors.
  - **PI cause never asserted**: PI was a generic store. Cause is
    now recomputed from device levels (DI/VI/PE token+finish/CP/
    AI/DSP/IPC), mask stored, ack clears deasserted lines,
    g_ppcIrqPending driven; ppc_check_irq delivers into the guest
    0x80000500/0x80000900 vector when recompiled (was: clear +
    count). VI DI0-3 status, PE token/finish regs, CP token,
    DSP mailbox busy-ack + control + ARAM DMA, AI AICR/AISCNT/
    AIIT, DI disc-id/seek/unknown-DEINT all backed. Guest
    self-clocking retrace in ppc_check_irq (60Hz wall) so a guest
    blocked in one generated call waiting VI still progresses.
  - **PE events never drained**: session now drains Gabe gx_fifo
    pe_events in order into PI lines (GXSetDrawDone/token sync).
    **EFB copies**: ordered ring in gx_fifo; every copy in a chunk
    executes (was last-copy only).
  - **KPAD/WPAD input gates**: KPADReadCore was a counted no-op
    (stale buttons); now fills KPADStatus hold/trig/release/accel/
    stick/dev/valid + Nunchuk C/Z (PadState gained C/Z; guard=Z).
    Connect/extension callback channel bug (read after overwrite)
    fixed; session pumps queued + sampling callbacks per frame
    (sampling was stored, never fired).
  - **Guest threads never ran**: OSInit/Save/LoadContext were
    counted no-ops. Now OSContext serialization + host fiber per
    guest context, PPCContext snapshot/restore around switches,
    r3=1 resume convention; weak fiber symbols + CMake OBJECT
    library so the backend actually links. CpuContext carries
    msr/fpscr/GQR/SPRG/ps1 across adapter calls (was reset to 0,
    EE off); entry msr = EE|FP|ME|IR|DR|RI.
  - **Boot info**: MEM1/MEM2 size + bus/core clocks installed
    (zero clocks break OS time/DVD timeouts); FST placement
    avoids DOL sections/BSS; DOL BSS cleared before sections so
    overlap cannot wipe data; zero-length guest transfers ok.
  - **Textures**: content-hash re-upload when guest texels change
    under the same identity + invalidation on DI/FS DMA (level
    load address reuse was stale). AI PCM partial-tail carry.
  - **Metal per-draw state**: BP depth/blend/cull/scissor + XF
    viewport decoded into DrawCmd; depth target + depth/blend/
    scissor/viewport/cull encoded; TEV reg/konst/fog colors real
    (were hardcoded 1.0); pipeline key hashes TEV stage contents
    + blend (same stage count shared wrong shader before).
  - Restart hygiene: hook callbacks/fibers, Hollywood regs, FIFO
    snapshots, texture identities reset on Play; failed-Start
    cleanup in Shutdown. Bridge detail adds KPAD/IPC/PE/IRQ +
    ovr-unimpl (excl. KPAD approx gate) + last ovr PC; bridge
    self-test covers WGP width/IPC/PI. Medieval blank preserved.
  - Tests: fresh Release ctest 37/37 (new test_milestone37:
    WGP width, boot clocks, PI/VI ack, IPC DI/FS save/readdir/
    getusage/ES/unknown, PE drain + 2 EFB copies/chunk, texture
    re-upload, KPAD trig, connect/sampling callbacks, IRQ vector
    delivery, OS context fiber switch, GX state/TEV key, DOL BSS).
  - Remaining gaps (honest): Swift/Metal/ObjC++ macOS compile
    CI-gated (depth/blend encode unproven on device); KPAD exact
    filtering/orientation/DPD counted approx; TEV dest-reg +
    per-stage konst selection approximated (stage-0 konst);
    DSP ucode handshake/AX voice mixing via mailbox not exact
    (AI DMA PCM path real); EFB copy to guest RAM YUV422 not
    written; paletted mips level-0; interpreter/RSO fallback
    counted; private generated build + first-level iPhone proof
    pending: push -> CI -> inject -> SideStore -> title -> A/+ ->
    story/first level, report detail line if it stalls.
- Milestone 36 (DolphiniOS study: OatmealDome/dolphin-ios public
  repo + release notes; patterns only, no code copied; standalone
  medieval launcher kept, no emulator/ISO importer/JIT/triangle):
  Game Mode plist keys (GCSupportsGameMode + LSSupportsGameMode),
  CADisableMinimumFrameDurationOnPhone, full-screen, games
  category; 60Hz FramePacer (120Hz displays don't double-run
  guest, catch-up cap 3 with counted drops, VI-skip style);
  scenePhase pause/resume keeping last XFB; thermal/low-power
  quality cap at Play (serious heat -> 1x + original-30);
  FPS/diagnostics overlay toggle; touch haptics toggle;
  AVAudioSession interruption/route/engine-config observers
  restart audio (previously only a comment claimed this);
  docs/DOLPHINIOS_PATTERNS.md adapted-vs-rejected table + why
  AOT/no-JIT/tap-Play is the value vs DolphiniOS JIT enablers.
  Rejected: JIT/Cached Interpreter, software list/disc/NAND
  import, save-state slots (not serializable, never faked).
  Tests: ctest 36/36 (new test_milestone36 pacer/thermal).
- Milestone 35 (everything audit + real present; research: WiiBrew
  Hardware/GX Blitting Processor -- BP 0x49/0x4a EFB rect, 0x4b XFB
  dest addr>>5, 0x4d stride, 0x52 copy control bit14 execute /
  bit11 clear; Dolphin GX model -- FIFO draws -> EFB, EFB copy ->
  XFB, VI scans XFB out):
  - **No triangle**: MetalSpikeView.swift deleted; GameMetalView
    ticks the guest frame and clears deep medieval crimson only
    when boot is blocked/guest stopped. Static check bans
    spike_vertex/spike_fragment/MetalSpikeView/demo draws in app.
  - **Real EFB/XFB Metal present**: FIFO draws encode into a scaled
    EFB texture (accumulate, clear only first frame / after
    clear-after-copy with BP clear color), BP 0x52 CopyEfbToXfb
    copies the rect to the XFB texture, VI PresentXFB scans XFB
    letterboxed 16:9/4:3 (launcher widescreen now actually wired
    through bridge->session->renderer). No copy yet + queued draws
    = counted EFB fallback present; no XFB/draws = blank medieval.
  - **Pending-draw bug fixed**: BeginFrame cleared pending draws,
    dropping every other frame under original-30 VI pacing.
  - **Texture upload wired**: session decodes guest texels per map
    plan (Gabe gx_decode_rgba8 mip chains; paletted level-0 via
    TLUT bound decode) and uploads once per identity; previously
    UploadTexture was never called, every textured draw white-
    fell-back. FIFO guest_read/guest_write callbacks wired to the
    masked arena (indexed geometry/display lists/TLUT/textures
    previously failed guest reads).
  - **FPS honest**: wall-interval between RunFrame starts + VI
    present-interval EMA (was RunFrame duration = inflated).
    Bridge detail shows fps/present-fps/EFB copies/XFB size/tex
    uploads+errors alongside m34 counts.
  - Input: held controller swing pulses once (edge), not every
    frame. Audio: AVAudioSession playback category (silent switch
    no longer mutes game). Saves: crashed-write .tmp orphans
    cleaned on session start, real saves untouched. Loading: DI
    zero-length transfer no longer errors. Static check error
    exit moved after m33-m35 checks (they previously never failed
    the build). CMake target renamed bkr_spike -> bkr_runtime.
  - Tests: fresh Release ctest 35/35 (new test_milestone35:
    present decision, copy clamp/clear decode, session FIFO draw
    + BP texture upload + BP copy -> XFB present, blank/fallback
    present, swing edge, FPS intervals, save orphan cleanup).
  - Remaining gaps (honest): Swift/Metal macOS compile CI-gated;
    depth/blend/scissor/viewport per-draw state not yet encoded
    in Metal pipeline (TEV/alpha/fog are); paletted mip chains
    level-0 only; EFB copy to guest RAM YUV422 not written (XFB
    texture present only); exact DSP timing/filter simplified;
    private generated build + first-level iPhone proof pending.
- Milestone 34 (first-level gate; root causes found in code, not
  guessed: session never called SetPadProvider/SetMmioBus/
  SetRetraceCount, disc_fs was never opened, no FST/boot-info in
  guest RAM, GX FIFO write-gather pipe had no MMIO block, touch UI
  had no +/START/-/dpad, controller menu/dpad/triggers unfed):
  runtime/hw/hollywood.h registers CP/PE/VI/PI/MI/DSP/DI/WGP blocks
  (CC+CD mirrors) -- WGP words accumulate BE -> session FIFO->Metal
  flush/frame, DI DICMDBUF/DIMAR/DILENGTH/DICR DVDLowRead 0x71 DMA
  from injected GameData extents into guest RAM (DISR complete/
  error bits, counted), DSP DMA AI PCM BE s16 32k -> SRC 48k ->
  AVAudioEngine, CP status drained, generic regs store/read counted
  (no MMIO fault-stall). Session opens GameData/files via Gabe
  disc_fs + synthesized FST, installs FST at 0x81600000 + low-mem
  disc-id/arena/FST words, wires pad provider (cached per-frame
  pad) + MMIO bus + retrace, A/+ edge counts, measured FPS EMA,
  counted DI/FS reads + save write/read/probe service (missing =
  NOT_FOUND). Touch + START/-/dpad added; controller menu=+,
  options=-, dpad, triggers guard/swing. Bridge passes
  GameData/files root, detail line shows fps/frames/steps/FIFO
  draws+WGP/presents/audio/DI/disc/FST/saves/A/+/WPAD/MMIO/ovr-
  unimpl/uncovered. Tests: fresh Release ctest 34/34 (new
  test_milestone34 synthetic disc tree: FST low-mem, DI DMA, FS
  level read, WGP, AI PCM, edges, FPS, saves). Swift/Metal macOS
  compile CI-gated; first level still needs Gabe device re-test:
  push -> Codemagic -> inject -> SideStore -> title -> A/+ ->
  story/first level, report detail line if it stalls.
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
  MTKView attaches layer + ticks guest frame per draw (blank medieval clear only when session not running), TouchControls feed the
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
  CMake bkr_runtime (was bkr_spike) and ios/project.yml app target (verified).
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
  "C" guards in both headers), compiled into CMake bkr_runtime (was bkr_spike) + iOS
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
  gx_fifo.h), compiled into CMake bkr_runtime (was bkr_spike) + iOS app target,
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
  CMake bkr_runtime (was bkr_spike) and the iOS app target (project.yml), regression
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

## Milestone 38 — clean launcher/Play (Gabe iPhone photo, 2027-01-01)
- Removed Play-screen diagnostics clutter: no top stage/detail text,
  FPS counter off by default (tiny "NN FPS" only if enabled in
  Graphics), boot-blocked panel is shield + "Can't boot yet" + one
  plain line ("This build has no game code linked yet." for the
  placeholder build) + Back. Detail counts stay internal.
- Launcher cleaned: no header status text, no long home paragraph /
  warning box, no Settings diagnostics section; supplied background
  shows with lighter overlay. Medieval crimson/gold + disc Play kept.
- Supplied Sonic sword artwork contract: same picture as
  `Artwork/background.jpg` + `Artwork/icon.jpg` in the private dir;
  injector centre-crops/converts JPEG icon to 1024 PNG AppIcon
  (Pillow), launcher loads icon.jpg for header/disc. Artwork stays
  private/local, never committed (Artwork/ gitignored).
- Boot gate unchanged and honest: Codemagic IPA is placeholder
  (0 generated functions linked), injection alone cannot boot.
  Actual boot requires the private Mac build
  (tools/private_build_mac.sh) linking Gabe's 28,819 generated
  functions + adapter on a Mac he controls; generated code must
  never be uploaded to GitHub/Codemagic/Actions/cloud Mac.
  No playable/first-level claim until iPhone first level passes.

## Milestone 39 (launcher/settings functional, supplied art)
- Premium medieval launcher: Home/Display/Controls/Settings (duplicate
  Graphics tab + grey system Form removed), dark crimson/gold panels.
- Resolution actually wired end-to-end 1x 640p / 2x 1280p / 3x 1920p
  (upstream PC 3x default, reverse-engineered): PlanEfbXfb,
  launcher_settings, thermal caps (nominal 3x, fair 2x, serious 1x),
  bridge clamp, renderer. Aspect 16:9/4:3 letterbox, frame rate
  original-30/native-60 VI present, FPS counter now shows presented
  FPS (was guest 60 even in original-30).
- Game volume slider -> bridge -> IAudioOut::SetVolume ->
  AVAudioEngine mainMixer outputVolume. Button size slider ->
  touch overlay scale. Opacity/left-handed/haptics/controller kept.
- Supplied Sonic sword art: private injection only, same picture as
  Artwork/background.jpg + Artwork/icon.jpg (injector converts icon
  to PNG AppIcon, Pillow on Windows); never committed/zipped.
- Boot gate unchanged/honest: Codemagic IPA links placeholder (0
  generated functions) and cannot boot gameplay. Legitimate boot =
  private Mac build (tools/private_build_mac.sh) linking Gabe's
  28,819 generated functions + adapter on a Mac he controls, then
  inject + SideStore. Interpreter fallback would need Gabe's WiiNative
  ppc_cpu/boot_harness sources (not in this repo/workspace; only
  checkpoints/docs uploaded) and would still need a Mac compile --
  it does not remove the Mac gate. No fake boot.
- Tests: ctest 38/38, static_check ok, test_tools ok.

## Milestone 45 (clean controls, launcher polish, boot audit)
- Gabe: m44 controls/launcher "looks like ai and not good"; launcher
  direction okay, make it look good; boot really important.
- Controls redesigned clean/restrained: small translucent dark-glass
  stick (88pt) / face buttons (40pt plain letters) / chevron d-pad /
  capsule shoulders, hairline rims, crimson pressed state. Sword
  glyph only on SWING, shield only on GUARD. Rivets, crossed swords,
  crown/banner/spear icons and gold gradients deleted. Same WPAD
  feed, multitouch, haptics, left-handed, opacity/size sliders.
- Launcher kept (rail/scrim/Play/cards) and polished: muted gold,
  softer rail pill/chips, calm crimson gradient Play, spacing.
- Boot audit fixes (patterns vs BlackKnightRecomp/Dolphin/WiiBrew,
  GPL credit in NOTICE + docs/BOOT_SOURCES.md; no emulator, no ISO
  importer, no JIT, no fake gameplay):
  1. DOL section/BSS in MEM2 set max_end past MEM1, clamping the
     guest arena to zero size. Arena/FST now use MEM1 max end only.
  2. DI ioctl disc-id wrote ASCII "RENE8P01"; now binary RENE8P\0\0
     (the m43 boot-info fix had missed this path).
  3. EFB->XFB copy now presents immediately; a guest blocked inside
     the recompiled entry call never reaches RunFrame VI present,
     so a booted game could stay on a blank screen.
  4. WPAD/KPAD pad provider polls live input (8ms cache) instead of
     the RunFrame snapshot; A/+START are seen while guest blocks.
  5. CP/PE/PI status reads flush the write-gather FIFO first; a
     guest polling for draw-done/token deadlocked on <32KiB of
     buffered FIFO bytes while RunFrame was not running.
  6. PI ack of PE token/finish clears the PE status latch; it
     previously re-pended the PE interrupt after every handler.
- Honest gate unchanged: public Codemagic IPA is placeholder
  (0 generated functions linked), injection alone cannot boot.
  Actual boot = private Mac build (tools/private_build_mac.sh)
  linking Gabe's 28,819 generated functions + adapter on a Mac he
  controls, then inject + SideStore title/menu/first-level proof.
  Not playable, no boot proof claimed.
- Icon/blocked-screen fix (Gabe iPhone photo 2027-01-01 02:26 EST:
  red solid screen, "Can't boot yet", icon unchanged): injector now
  falls back to Artwork/background.jpg|png as the icon source when
  icon.png|jpg is missing (Pillow centre-crop to PNG AppIcon, writes
  Artwork/icon.jpg into the bundle, prints "icon=yours (from
  background)", verifier artwork_icon true). Blocked screen now
  shows Gabe's supplied background artwork behind a dark scrim with
  the clean panel, not solid red. Panel wording stays one plain
  line: "This build has no game code linked yet."
- Boot routes assessed (docs/BOOT_ROUTES.md): (a) PPC interpreter
  fallback -- low feasibility, WiiNative interpreter sources not in
  repo, not implemented, no skipping uncovered PCs; (b) cross-
  compile generated code on Gabe's PC to an ARM64 iOS dylib --
  plumbing implemented (tools/build_generated_dylib.py clang +
  ld64.lld dynamic_lookup, injector Frameworks/ embedding, bridge
  dlopen, -export_dynamic + ovr anchor), dry-run/tool tested, NOT
  yet proven on his PC (libc++ headers, dyld platform version,
  SideStore dylib re-sign, C++ ABI are the named risks); (c)
  private Mac build -- proven path, unchanged. No upload of
  generated/private code in any route. Still not playable, no
  boot proof until iPhone title/menu/first level.

## Milestone 46 (route-b hardening, Gabe dry-run layout fix, IRQ audit)
- Gabe dry-ran build_generated_dylib.py on his PC (LLVM installed,
  adapter at BlackKnightRecomp-upstream/generated/
  generated_adapter.cpp): ERROR no ppc_recomp*.cpp in
  generated\rene8p. Root cause: auto-locate preferred rene8p,
  which holds only ppc_func_mapping.cpp/ppc_symbols.h; the
  ppc_recomp.N.cpp TUs + ppc_regions.cpp + adapter live in
  generated/. Discovery now recursive, prefers generated/, walks
  up from rene8p, accepts TU subfolders/PPC_GEN_FUNC variants,
  adapter beside TUs, clang/ld64.lld + libc++ header discovery
  (-nostdinc++), dry-run validates adapter vs manifest, clearer
  one-next-step errors, up-to-date object skipping.
- Inject/verify: --require-dylib gates + Mach-O validation
  (arm64 MH_DYLIB, iOS platform, bkr_generated_module_info
  export); no-dylib inject warns Play will show "Can't boot yet".
- Bridge dlopen diagnostics in plain words (missing / couldn't
  load + dlerror / doesn't match game data), validated-module
  caching only, blocked screen shows the actual reason.
- Boot audit IRQ-latch fixes (test_milestone46): VI line asserted
  every retrace forever, CP read-idle latched, DISR/AICR status
  bits not write-1-to-clear (DI/AI lines re-pended after ack),
  retrace count could move backwards vs guest self-clock.
- Real dylib compile (277 TUs, dry-run ok) then failed
  ppc_context.h 'cmath' file not found: Windows LLVM has no
  libc++ for iOS. Freestanding shim headers shipped
  (runtime/upstream_shim/freestanding/, -nostdinc++, layout-
  asserted cpu headers, bkr_dispatch_register C boundary,
  GuestBaseSlot moved into main executable); synthetic TU +
  adapter arm64 iOS freestanding compile proven in test_tools.
- Still not playable / no boot proof: Codemagic IPA placeholder;
  route (b) dylib build on Gabe's PC or private Mac route, then
  inject + SideStore first-level proof, remains the gate.

## Milestone 66 (early-poll black screen + NX controls + pause menu)
- Phone 2027-01-01 18:53 EST: entry 1/0, frames/draws/FIFO/
  copies/presents/disc/IPC 0, MMIO r290936288/w16, IRQ 0,
  retrace 271. Guest spun polling before GX/disc/IPC.
- Root-cause class fixed (no init skipped): EXI TSTART/TCINT
  (SRAM/RTC DMA completes, zeros = SDK defaults, no fake device
  ID), SI SICOMCSR TSTART/TCINT+W1C (no GC pad, type 0), DSPCR
  RES release queues ROM boot mail DCD10000, Hollywood HW regs
  (GPIO/clocks/resets) store+read back (AHBPROT full access,
  RESETS self-clear), ARAM DMA busy bit clears, DICVR cover
  closed, PI SI/EXI levels. Poll instrumentation: boot overlay
  now names top polled register + last read/write addr/value.
- Controls: one set only (one stick/dpad/A/B/X/Y/Z/C/GUARD/
  +/-/pause), small NX native-port translucent style, medieval
  tint only. Layout per Gabe: A prominent JUMP (bottom), X left
  with sword = swing (shake mapped to X), B right = guard
  trigger, Y top, Z/C small near B, GUARD top row moved up.
  Boot overlay below top row, no longer covers controls.
- Pause button opens pause menu: Resume/Controls/Graphics/
  Audio/Display/Save/Quit, wired to launcher AppStorage.
  Controls/volume live; graphics/display next Play (stated).
  Save section lists real Documents saves. Play shows Building
  shaders state; warm-up pipeline count shown while booting.
- Tests: ctest 47/47 (new test_milestone66), static_check,
  test_tools. Shell/runtime change: Codemagic rebuild needed.
  No generated-code header change: dylib rebuild NOT needed,
  reuse existing BlackKnightGenerated.dylib + re-inject.
- Still not boot-proven/playable until iPhone title/menu/first
  level verified. If still black, overlay poll line names the
  exact register.

- m68: DSP boot mail DCD10000 posts on unhalt (phone poll CC005004, last w DSPCR=0); mailbox hi peek/lo pop; boot text removed from game screen, diagnostics in pause About, FPS kept.
- m69: touch layout editor -- drag/resize every control (stick/dpad/A jump/B guard/X swing/Y/Z/C/GUARD/+/-), selected-size + opacity sliders, reset, Done/Cancel, persisted AppStorage touchLayoutV1; edit from launcher Controls and pause Controls. FPS kept, no boot text.

- m76: PI IPC ack drains Y1/Y2+HW flag (m75 IRQ storm 575M, poll CC003000=0x4000); HW/Y ack paths likewise; last IPC msg/result in pause About for err audit.
