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

Next step for Gabe: install LLVM for Windows (clang + ld64.lld),
run the script with `--dry-run` first, then for real, re-inject,
verify (`generated_dylib: true`, `artwork_icon: true`), SideStore,
tap Play. Title/menu/first-level on iPhone is the proof; until
then this route is unproven.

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
