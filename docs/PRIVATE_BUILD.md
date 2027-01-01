# Private build: generated code -> iOS (milestones 22-29)

Generated code and GameData are Gabe's, produced locally from his own
USA disc (upstream `tools/build_generated.py`: 28819 functions, 277
files on 2026-12-31). They are never committed, uploaded to CI, or
distributed. Public CI links `generated_placeholder/` only.

## Linking contract (runtime/cpu/generated_link.h)

Exactly one TU defines `bkr::GeneratedDispatch()` and
`bkr::GeneratedModuleInfo()`:

- public builds: `generated_placeholder/generated_dispatch.cpp`
  (empty table, `placeholder=true`, boot refuses guest execution);
- private builds: `generated_adapter.cpp` in Gabe's generated dir.
  It is the only TU that knows the generated functions' native
  signatures; it registers one thunk per guest PC adapting each
  generated function to `void(CpuContext&)`, and reports
  `{game_id="RENE8P", entry_pc, function_count, placeholder=false}`.
  Duplicate registrations are counted and fail validation.

## Steps on Gabe's PC (Windows + Mac CI/local Mac for IPA)

1. Generate (done 2026-12-31): upstream `python tools/build_generated.py`
   with his extracted DATA in `game/extracted/DATA`.
2. Generate the private adapter TU locally (m25, fixed m29 for the
   real upstream layout: PPC_GEN_FUNC(fn_<PC>) in namespace ppc,
   rene8p/ppc_func_mapping.cpp FuncMappings authoritative,
   ppc_symbols.h SYM_* cross-checked, fn_X_impl/ovr_* never
   registered; counts only on stdout, refuses count/entry mismatch
   vs manifest, missing mapping hosts, unrecognised declarations):
   `python tools/generate_adapter.py
   --generated-dir <upstream>/generated
   --functions-json <upstream>/out/RENE8P/functions.json
   --manifest <private>/manifest.json`
   Emits `<upstream>/generated/generated_adapter.cpp` (thunks call
   ::ppc::fn_X via runtime/cpu/ppc_context_bridge.h, which handles
   the real upstream PPCContext: PPCFPR f64/ps1, cr byte-per-bit,
   split xer_*, no pc). Expected: functions=28819 source=mapping.
   Manifest first if not done:
   Gabe's manifest exists (entry 0x80006124, 28819, placeholder
   false, 2026-12-31), so adapter must discover exactly 28819.
3. Manifest (hashes/counts only, contents never printed):
   `python tools/make_manifest.py --dol <private>/GameData/main.dol
   --generated-dir <upstream>/generated
   --functions-json <upstream>/out/RENE8P/functions.json
   --out <private>/manifest.json`
4. Private XcodeGen spec (placeholder swapped for generated dir):
   `python tools/prepare_private_build.py
   --generated-dir <upstream>/generated --manifest <private>/manifest.json`
   then `cd ios && xcodegen generate --spec project.private.yml`.
   Host CMake equivalent: `-DBKR_GENERATED_DIR=<upstream>/generated`.
   NOTE: this build must run where the generated dir is -- a private
   Mac/CI with secure files, never public CI.
5. Inject GameData/Artwork/manifest into the unsigned IPA locally:
   `python tools/inject_private.py --ipa <clean.ipa>
   --private-dir <private> --out SonicAndTheBlackKnight.ipa`
6. SideStore install; launcher Play (m28 bridge) scans injected
   GameData + PrivateManifest.json, builds dispatch from the linked
   module, starts RuntimeSession with the MTKView CAMetalLayer
   (Metal GX present m26, AVAudioEngine, merged touch/GameController
   input m27, save container in Documents), ticks one guest frame
   per MTKView draw, and shows the honest boot stage / uncovered PC.
   No ISO importer anywhere.

## Honest gates

Adapter thunk signature, upstream runtime device behaviour, Metal/
AVAudio/touch on iPhone, title/menu, input/audio/saves, first level,
FPS/thermals: all unproven until the private IPA runs on Gabe's
iPhone. Synthetic tests prove wiring only. NOT playable yet.
