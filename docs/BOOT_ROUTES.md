# Boot routes without uploading generated/private code (m45)

Gabe wants the game to boot and has no Mac. Generated code and
GameData must never be uploaded to GitHub/Codemagic/cloud Macs.
Three legal routes were assessed against BlackKnightRecomp
(yunophilia, GPL-2.0-only), Dolphin/DolphiniOS (GPL-2.0-or-later),
WiiBrew documentation, KartPad's standalone-port model, and Gabe's
own WiiNative runtime code already in this repo (GX FIFO/Metal,
WPAD HLE, disc FS). Patterns are adapted with credit in NOTICE;
no closed code, no emulator, no ISO importer, no JIT.

## (a) PPC interpreter fallback in the public IPA

Interpret the injected `main.dol` Broadway code at runtime, enough
for title/menu. Feasibility: **low, not implemented.** A correct
Broadway interpreter (integer/FP/paired-single, GQR quantisation,
MMU/BAT, cache ops, exception vectors) plus the HLE surface this
game needs is a large subsystem; Dolphin's interpreter is years of
work and GPL adaptation still means porting/testing all of it.
Gabe's WiiNative interpreter sources are not in this repo (only
checkpoints/docs were uploaded), so there is nothing to drop in.
A partial interpreter that skips uncovered PCs would fake boot,
which is explicitly not allowed. Revisit only if Gabe supplies his
WiiNative `ppc_cpu`/`boot_harness` sources.

## (b) Cross-compile generated code on Gabe's PC to an ARM64 dylib

**Implemented plumbing, not yet proven on his PC.** This is the
most viable step that needs no Mac and uploads nothing:

1. `tools/build_generated_dylib.py` runs on Gabe's Windows PC:
   clang cross-compiles the generated TUs + adapter +
   `ppc_regions.cpp` to arm64 Mach-O objects
   (`-target arm64-apple-ios15.0`, shim headers first), then
   `ld64.lld -dylib -undefined dynamic_lookup` links
   `BlackKnightGenerated.dylib`, exporting
   `bkr_generated_module_info`.
2. `tools/inject_private.py` embeds
   `Generated/BlackKnightGenerated.dylib` from the private dir
   into `Frameworks/` of the private IPA (arm64 Mach-O checked;
   verifier reports `generated_dylib`).
3. The public IPA exports its runtime/ovr symbols
   (`-export_dynamic` in `ios/project.yml`, ovr anchor in
   `runtime/cpu/upstream_hooks.cpp` so nothing is dead-stripped).
   When the statically linked module is the placeholder,
   `BKRBridge` dlopens the dylib and uses its module/dispatch;
   the same manifest/function-count/entry gates apply.

Risks, honestly: libc++ headers for the iOS target under Windows
LLVM (script accepts `--cxx-include`), ld64.lld platform-version
acceptance by dyld, SideStore re-signing the injected dylib, and
C++ ABI match with the Codemagic-built executable. Each failure is
loud (compile/link log, placeholder stage), never a fake boot.

m46 hardening after Gabe's first dry-run on his PC (LLVM already
installed; adapter at `BlackKnightRecomp-upstream/generated/
generated_adapter.cpp`): the script auto-located
`generated/rene8p` -- which holds only the mapping table -- and
failed "no ppc_recomp*.cpp". Real layout: TUs
(`ppc_recomp.N.cpp`) + `ppc_regions.cpp` + adapter live in
`generated/`; `rene8p/` is mapping/symbols only. Discovery is now
recursive, prefers `generated/`, walks up from `rene8p`, accepts
TU subfolders / PPC_GEN_FUNC-body variants, finds the adapter
beside the TUs, discovers clang/ld64.lld (PATH or
`C:\Program Files\LLVM\bin`) and libc++ headers (validated,
`-nostdinc++` so MSVC STL never leaks in), and `--dry-run`
validates paths/tools/headers/adapter-vs-manifest before
compiling anything. Inject/verify gained `--require-dylib` plus
a real Mach-O gate (arm64, MH_DYLIB, iOS platform, export
present); without a dylib the injector warns loudly that Play
will show "Can't boot yet". The bridge now names the exact
dlopen gate in plain words (missing file / couldn't load +
dlerror / doesn't match this game data) instead of one vague
placeholder line.

Real compile then failed at `ppc_context.h:19: 'cmath' file not
found` -- Windows LLVM has no libc++ headers for the iOS target.
Fix: freestanding shim headers in `runtime/upstream_shim/
freestanding/` (cmath/cstdint/cstring/cstdlib/cstddef/
type_traits/utility/... + layout-identical cpu headers,
static_asserted), compiles always `-nostdinc++` with shims
first, no libc++ needed or allowed across the boundary:
dispatch registration forwards through the executable's exported
`bkr_dispatch_register`, and `GuestBaseSlot` moved out of an
inline static (the dylib would have seen nullptr) into the main
executable. Synthetic generated TU + adapter compile proven
locally with clang `-target arm64-apple-ios15.0 -nostdinc++`
(arm64 Mach-O objects, test_tools).

Next step for Gabe: push m46, Codemagic rebuild (bridge/launcher
diagnostics + exported boundary helpers), then on his PC
`python tools\build_generated_dylib.py --dry-run`, then for
real (277 TUs), re-inject with
`--require-dylib`, verify (`generated_dylib: true`,
`generated_dylib_usable: true`, `artwork_icon: true`), delete
the old app, SideStore, tap Play. Title/menu/first-level on
iPhone is the proof; until then this route is unproven.

## (c) Private Mac route

**Proven path, unchanged.** `tools/private_build_mac.sh` on a Mac
Gabe physically controls links the 28,819 generated functions +
adapter into the app directly, then injection + SideStore. No
upload: generated/private dirs travel on his own drive and are
deleted after the build. If route (b) fails on his PC, this is
the fallback that is known to produce a bootable binary shape.

## Current honest status

Not playable, no boot proof. Public Codemagic IPA = placeholder
(0 generated functions linked); GameData/artwork injection alone
cannot boot. Boot requires route (b) succeeding on Gabe's PC or
route (c) on a private Mac, then iPhone title/menu/first-level
verification. No playable claim before that.
