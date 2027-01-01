#!/usr/bin/env python3
"""Cross-compile Gabe's private generated code to an ARM64 iOS
dylib locally on his Windows PC (m45 boot route, no upload).

Why: the public Codemagic IPA links the placeholder dispatch, so
injecting GameData alone cannot boot. The private Mac build links
the 28,819 generated functions, but Gabe has no Mac. This route
keeps generated/private code on his PC the whole time:

  1. clang (LLVM for Windows) cross-compiles the generated TUs +
     generated_adapter.cpp + ppc_regions.cpp to arm64 Mach-O
     objects (-target arm64-apple-ios15.0, shim headers first).
  2. ld64.lld links them into BlackKnightGenerated.dylib with
     -undefined dynamic_lookup: ovr_*/hook symbols resolve at
     dlopen time from the main executable, which the public IPA
     exports (-export_dynamic, ovr anchor in upstream_hooks.cpp).
  3. tools/inject_private.py embeds the dylib into
     Frameworks/ of the private IPA; BKRBridge dlopens it when
     the statically linked module is the placeholder.

Honest status: plumbing is implemented and dry-run tested, but
this exact cross-compile has NOT yet been proven on Gabe's PC.
Known risks, in order: (a) libc++ headers for the iOS target on
Windows LLVM (generated code includes <cstdint>/<cstring> via the
shim; if missing, install LLVM with libc++ headers or point
--cxx-include at them); (b) ld64.lld Mach-O/iOS platform version
acceptance by dyld; (c) SideStore re-signing the injected dylib;
(d) C++ ABI match with the Codemagic-built executable (both
clang/libc++, same headers in this repo). If any step fails, the
private Mac route (tools/private_build_mac.sh) remains the proven
path. Nothing here uploads generated/private code anywhere.

Usage (Windows, LLVM installed):
  python tools\\build_generated_dylib.py ^
    --generated-dir C:\\Users\\Gaber\\Downloads\\BlackKnightRecomp-upstream\\generated\\rene8p ^
    --adapter C:\\Users\\Gaber\\Downloads\\BlackKnight-PrivateInject\\generated_adapter.cpp ^
    --out C:\\Users\\Gaber\\Downloads\\BlackKnight-PrivateInject\\Generated\\BlackKnightGenerated.dylib
Add --dry-run to print every command without running it.
"""
import argparse, pathlib, shutil, subprocess, sys

WRAPPER = """\
// Generated locally by tools/build_generated_dylib.py (m45).
// Exposes the adapter's module to BKRBridge via dlsym.
#include "cpu/generated_link.h"
extern "C" const bkr::GeneratedModule* bkr_generated_module_info() {
  return &bkr::GeneratedModuleInfo();
}
"""


def fail(msg):
    print(f"ERROR: {msg}", file=sys.stderr)
    return 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--generated-dir", required=True,
                    help="dir with ppc_recomp*.cpp + ppc_regions.cpp")
    ap.add_argument("--adapter", required=True,
                    help="generated_adapter.cpp (private, local only)")
    ap.add_argument("--out", required=True,
                    help="BlackKnightGenerated.dylib output path")
    ap.add_argument("--repo", default=str(
        pathlib.Path(__file__).resolve().parent.parent),
        help="blackknight-recomp-ios repo root (shim/runtime headers)")
    ap.add_argument("--clang", default="clang++")
    ap.add_argument("--ld64", default="ld64.lld")
    ap.add_argument("--cxx-include", action="append", default=[],
                    help="extra libc++ include dir (repeatable)")
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args()

    gen = pathlib.Path(a.generated_dir)
    adapter = pathlib.Path(a.adapter)
    repo = pathlib.Path(a.repo)
    out = pathlib.Path(a.out)
    if not gen.is_dir():
        return fail(f"generated dir not found: {gen}")
    sources = sorted(gen.glob("ppc_recomp*.cpp"))
    regions = gen / "ppc_regions.cpp"
    if not sources:
        return fail("no ppc_recomp*.cpp in generated dir")
    if not regions.is_file():
        return fail("ppc_regions.cpp missing in generated dir "
                    "(region globals would be undefined)")
    if not adapter.is_file():
        return fail(f"adapter not found: {adapter}")
    shim = repo / "runtime" / "upstream_shim"
    runtime = repo / "runtime"
    if not (shim / "ppc_context.h").is_file():
        return fail(f"shim header not found under repo: {shim}")
    if out.suffix != ".dylib":
        return fail("--out must end in .dylib")

    work = out.parent / "dylib-build"
    wrapper = work / "bkr_dylib_wrapper.cpp"
    all_sources = sources + [regions, adapter, wrapper]
    objects = [work / (f"{i:04d}-{p.stem}.o")
               for i, p in enumerate(all_sources)]

    compile_cmds = []
    for src, obj in zip(all_sources, objects):
        cmd = [a.clang, "-target", "arm64-apple-ios15.0",
               "-std=gnu++17", "-O2", "-fno-exceptions", "-fno-rtti",
               "-fvisibility=hidden",
               f"-I{shim}", f"-I{runtime}", f"-I{gen}"]
        for inc in a.cxx_include:
            cmd.append(f"-I{inc}")
        cmd += ["-c", str(src), "-o", str(obj)]
        compile_cmds.append(cmd)
    link_cmd = [a.ld64, "-dylib", "-arch", "arm64",
                "-platform_version", "ios", "15.0", "15.0",
                "-undefined", "dynamic_lookup",
                "-exported_symbol", "_bkr_generated_module_info",
                "-install_name",
                "@rpath/BlackKnightGenerated.dylib",
                "-o", str(out)] + [str(o) for o in objects]

    if a.dry_run:
        print(f"# {len(sources)} generated TUs + regions + adapter "
              f"+ wrapper -> {out}")
        for cmd in compile_cmds[:2]:
            print(" ".join(cmd))
        print(f"# ... ({len(compile_cmds) - 2} more compiles)")
        print(" ".join(link_cmd[:12]) + " ...objects...")
        print("# wrapper source:")
        print(WRAPPER)
        return 0

    for tool in (a.clang, a.ld64):
        if shutil.which(tool) is None and not pathlib.Path(tool).is_file():
            return fail(f"{tool} not found: install LLVM for Windows "
                        "(clang + ld64.lld), then rerun. "
                        "Generated code stays on this PC.")
    work.mkdir(parents=True, exist_ok=True)
    out.parent.mkdir(parents=True, exist_ok=True)
    wrapper.write_text(WRAPPER)
    # Compile in small batches; first failure stops with its log.
    for i in range(0, len(compile_cmds), max(1, a.jobs)):
        procs = [(cmd, subprocess.Popen(
            cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            text=True)) for cmd in compile_cmds[i:i + a.jobs]]
        for cmd, proc in procs:
            log, _ = proc.communicate()
            if proc.returncode != 0:
                print(log, file=sys.stderr)
                return fail(f"compile failed: {cmd[-3]} "
                            "(see log above; libc++ headers for "
                            "the iOS target are the usual cause -- "
                            "try --cxx-include)")
        print(f"compiled {min(i + a.jobs, len(compile_cmds))}"
              f"/{len(compile_cmds)}")
    r = subprocess.run(link_cmd, capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout + r.stderr, file=sys.stderr)
        return fail("ld64.lld link failed (see log above)")
    head = out.read_bytes()[:8]
    if head[:4] != b"\xcf\xfa\xed\xfe" or head[4:8] != b"\x0c\x00\x00\x01":
        return fail("output is not an arm64 Mach-O dylib")
    print(f"OK generated dylib written: {out} "
          f"({out.stat().st_size} bytes, contents not printed). "
          "Next: inject_private.py embeds it into Frameworks/.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
