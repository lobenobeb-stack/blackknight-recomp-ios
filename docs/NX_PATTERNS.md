# NX native patterns adapted (KartPad + NX)

Sources studied 2027-01-01, patterns only unless noted:
- KartPad (chrissotraidis/kartpad) docs/INSTALL_IPA.md: PadMint
  builds the IPA on the user's computer from their own disc;
  game data is then imported once into the app's own storage
  and every file is checked at start, missing files named.
  We keep Gabe's stricter model instead: GameData injected
  into the bundle on his PC, no importer, tap Play. Bundle
  resources are read-only but readable (Apple File System
  Programming Guide); the phone already enumerated 915
  GameData files. Saves go to Documents (writable), never
  the bundle.
- WiiCompiled/KartPad storage: synthetic FST over extracted
  DATA files/, case-insensitive index. Adapted: disc_fs FST
  children sort case-insensitively (uppercase compare, as
  Dolphin VolumeDirectory mastering order) and guest opens
  fold case per component, because Wii DVD lookup is
  case-insensitive but iOS/Linux host lookup may not be.
- Injector readability guards: Windows extraction case is
  canonicalised for the exact phone lookup names
  (GameData/main.dol, GameData/files/), case/Unicode-folded
  bundle-name collisions are refused (APFS extraction would
  silently drop one file), and empty disc directories are
  preserved as zip directory entries so the synthesized FST
  keeps their dir entries.
- nxnative (seedds/nxnative) / NX2Apple / Gabe's NXFusion
  (lobenobeb-stack/NXFusion, MIT, his own project): AOT
  native code in a standalone IPA built from the user's own
  game, offline shader translation to Metal, no JIT, no
  generic emulator shell. Our equivalents: PPC recompiled
  AOT to ARM64 (private dylib), GX TEV generated as MSL,
  medieval launcher, touch layouts + controller.
- Increased Memory Limit: NX IPAs carry
  com.apple.developer.kernel.increased-memory-limit in an
  ad-hoc placeholder signature inside the unsigned IPA, so
  the sideloader can read/preserve it; an unsigned binary
  has no signature to read it from. Adapted:
  ios/BlackKnightRecompIOS.entitlements + CODE_SIGN_ENTITLEMENTS,
  CI ad-hoc signs the .app with it and greps the result,
  verify_injection reports increased_memory_limit. Whether
  iOS grants it depends on the App ID: SideStore free-ID
  installs may need the one-time GetMoreRam App-ID fix
  (same Apple ID, Add Increased Memory Limit, reinstall
  over the top -- do not delete, saves live in Documents),
  per NX2Apple ENTITLEMENTS.md. The app must and does still
  run without it; no get-task-allow/JIT entitlement ever.
- No zip entry >= 2 GiB (AltServer/sideloader extraction
  limit; NX ports split RomFS/shaders). Ours stays per-file
  GameData + ~198 MB dylib; verify_injection warns at 2 GiB.
- Shader loading: NX compiles shaders offline into
  .metallib/pipeline archives. GX TEV variants are only
  known at draw time, so ours precompiles present/copy
  pipelines during the honest loading state (m62, counted)
  and compiles TEV variants on first use (counted).
  Remaining NX-style step: persist compiled pipelines in an
  MTLBinaryArchive under Library/Caches keyed by TEV key +
  renderer version, loaded at Init, so later launches skip
  first-use compiles; archive is a cache, never required,
  and must be discarded on version/key mismatch.
- NXFusion Studio preflight/ipa_guard/registered-profile
  pattern = our inject/verify gates: refuse wrong region,
  placeholder, disc images, white icon, unusable dylib,
  case collisions before SideStore, never after.

## Verified native-Wii claims (Gabe paste, 2027-01-01)
- WiiCompiled/KartPad: real. Static recompilation, Metal on
  Apple, PadMint builds IPA on user's computer, game data
  imported once into app storage and checked file-by-file.
- nsmbw-native (ShubhxYT): real build kit. Own disc ->
  native macOS/Windows/iPad IPA (LiveContainer/SideStore),
  PPC AOT to C++, GX on Metal, packs IPA with game data +
  icon, saves in Documents/WiiCompiled/NAND. Its BCA fix:
  game hung at disc BCA check waiting for a DI interrupt no
  host raised. Adapted: DI ioctl 0xDA DVDLowReadDiskBca
  completes synchronously with a zeroed 64-byte virtual BCA
  (extracted data has no BCA marks; WiiBrew says zero/dummy
  BCA is accepted). Black Knight predates the BCA
  anti-piracy check, but the path must never hang.
- NWiiRecomp (BlackLineInteractive): real PPC->C++ toolkit
  + custom rasterizer/HLE, virtual disc from extracted
  sys/+files/, IOS HLE /dev/di|fs|es|stm, headless boot
  tests. PC-focused; no iOS IPA route found. Pattern match
  only: extracted-tree virtual disc + IOS HLE, which ours
  already does; headless boot testing is our ctest suite.
- SDL_RunApp: real SDL3 iOS entry (SDL_main.h inline main
  calls SDL_RunApp; UIKit owns the run loop). Not adopted:
  our SwiftUI app owns the loop and guest runs on a
  background queue (m51), which solves the same
  main-thread-starvation problem without SDL.
- Documents-folder assets: nsmbw-native/KartPad/DolphiniOS
  put saves (and KartPad imported data) in Documents.
  Ours: saves in Documents, GameData read-only in bundle
  (no importer, Gabe's model). Both readable on iPhone;
  bundle data survives reinstall only via re-injection,
  Documents saves survive install-over with same tool/ID.

## Camelot / WiiCompiled / aurora / Qilin (2027-01-01)
- Project_Camelot (hyper-weesle): real native PC Black
  Knight port, WiiCompiled fork, GPL-3.0, RENE8P only,
  launcher extracts ~3.5GB GameData on PC, early playable
  claim, 60/120 FPS is frame interpolation (logic 30) --
  not adopted (genuine native FPS rule). No iOS build.
- License wall: WiiCompiled/Camelot are GPL-3.0; our
  runtime derives from BlackKnightRecomp GPL-2.0-only.
  GPL-2.0-only + GPL-3.0 code cannot be combined, so
  Camelot/WiiCompiled code is patterns-only for us.
- aurora (encounter): MIT GX compatibility layer on
  WebGPU/Dawn, D3D12/Vulkan/Metal listed, SDL3. Legally
  reusable with notice, but it is a source-level GX API
  for decompilations, not a FIFO decoder, and Dawn+iOS
  in Codemagic is a large dependency for no boot gain
  over our direct GX->Metal path. Patterns only:
  pipeline caching, MetalFX spatial upscale option.
- QilinRecomp (Qilin1066 Punch-Out!!): real, PAL R7PP01
  rev1, Vulkan/MoltenVK, Mac download builds/installs
  personal iPad/iPhone app from own disc -- same
  build-on-user-computer model as ours/nsmbw-native.
  Deterministic frame+sound hash replays for testing is
  a pattern worth adopting later. Wii Sports claim not
  verified (Wii Fit/Party/BeatTheBeat siblings seen).
- Packaging verdict for Gabe's model: nsmbw-native and
  Qilin pack/build the personal app with data inside on
  the user's computer (no in-app importer); KartPad is
  the importer model. Ours already matches nsmbw/Qilin:
  data inside IPA, tap Play, no importer.
