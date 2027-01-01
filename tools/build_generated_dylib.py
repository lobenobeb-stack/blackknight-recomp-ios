#!/usr/bin/env python3
"""Cross-compile Gabe's private generated code to an ARM64 iOS
dylib locally on his Windows PC (m45 route, m46 hardening; no upload).

Why: the public Codemagic IPA links the placeholder dispatch, so
injecting GameData alone cannot boot ("Can't boot yet"). The
private Mac build links the 28,819 generated functions, but Gabe
has no Mac. This route keeps generated/private code on his PC:

  1. clang (LLVM for Windows) cross-compiles the generated TUs +
     generated_adapter.cpp + ppc_regions.cpp to arm64 Mach-O
     objects (-target arm64-apple-ios15.0, shim headers first).
  2. ld64.lld links BlackKnightGenerated.dylib with
     -undefined dynamic_lookup: ovr_*/hook symbols resolve at
     dlopen time from the main executable, which the public IPA
     exports (-export_dynamic, ovr anchor in upstream_hooks.cpp).
  3. tools/inject_private.py embeds the dylib into Frameworks/
     of the private IPA; BKRBridge dlopens it when the statically
     linked module is the placeholder.

m46 hardening (Gabe: "we're not finished yet"): every path is
optional. With no arguments the script auto-locates, under
Downloads (or --search-root / $BKR_DOWNLOADS):
  generated dir  BlackKnightRecomp-upstream/generated
                 (ppc_recomp.N.cpp TUs + ppc_regions.cpp live
                 there; generated/rene8p only holds the mapping
                 table -- pointing at rene8p auto-walks up)
  adapter        BlackKnightRecomp-upstream/generated/
                 generated_adapter.cpp (or BlackKnight-
                 PrivateInject / Downloads)
  out            BlackKnight-PrivateInject/Generated/
                 BlackKnightGenerated.dylib
clang++/ld64.lld are found on PATH or in the standard Windows
LLVM install (C:\\Program Files\\LLVM\\bin, %ProgramFiles%\\LLVM,
$LLVM_PATH). libc++ headers are discovered relative to clang
(../include/c++/v1) and validated (cstdint/cstring present);
compiles use -nostdinc++ so MSVC's STL is never picked up for
the iOS target. --dry-run validates everything (paths, tools,
headers, adapter vs manifest entry/function count) and prints
the exact commands without compiling; it fails loudly with the
one next step when something is missing. Real builds skip
up-to-date objects, so a retry after a failure is fast.

Honest status: plumbing + validation are implemented and tested
synthetically, but this exact cross-compile has NOT yet been
proven on Gabe's PC. Known risks: (a) libc++ headers for the iOS
target on Windows LLVM; (b) ld64.lld Mach-O/iOS platform version
acceptance by dyld; (c) SideStore re-signing the injected dylib;
(d) C++ ABI match with the Codemagic-built executable. If any
step fails, the private Mac route (tools/private_build_mac.sh)
remains the proven path. Nothing here uploads anything.

Usage (Windows, LLVM installed) -- simplest form:
  python tools\\build_generated_dylib.py --dry-run
  python tools\\build_generated_dylib.py
Explicit paths still work: --generated-dir/--adapter/--out.
"""
import argparse, json, os, pathlib, re, shutil, struct, subprocess, sys

WRAPPER = """\
// Generated locally by tools/build_generated_dylib.py (m45).
// Exposes the adapter's module to BKRBridge via dlsym. m64:
// compiles -fvisibility=hidden, so default visibility + used are
// REQUIRED or -exported_symbol cannot export a private-extern
// symbol (phone 16:48: dlsym no export, audit string-only ok).
#include "cpu/generated_link.h"
extern "C" __attribute__((visibility("default"), used))
const bkr::GeneratedModule* bkr_generated_module_info() {
  return &bkr::GeneratedModuleInfo();
}
"""
DYLIB_NAME = "BlackKnightGenerated.dylib"
LLVM_INSTALL_HINT = (
    "install LLVM for Windows (clang + ld64.lld) from "
    "https://github.com/llvm/llvm-project/releases "
    "(LLVM-*-win64.exe, tick 'Add LLVM to the system PATH'), "
    "then rerun. Generated code stays on this PC; nothing uploads.")


def fail(msg):
    print(f"ERROR: {msg}", file=sys.stderr)
    return 1


def search_roots(extra):
    roots = [pathlib.Path(p) for p in extra]
    env = os.environ.get("BKR_DOWNLOADS")
    if env:
        roots.append(pathlib.Path(env))
    home = pathlib.Path.home()
    roots += [home / "Downloads", home]
    seen, out = set(), []
    for r in roots:
        if str(r) not in seen:
            seen.add(str(r)); out.append(r)
    return out


def collect_sources(gen):
    """Generated TUs under gen, recursively (m46 Gabe layout fix).

    Real upstream layout: generated/ppc_recomp.N.cpp +
    ppc_regions.cpp + generated_adapter.cpp, with
    generated/rene8p/ holding only ppc_func_mapping.cpp +
    ppc_symbols.h. The first dry-run auto-located rene8p and
    failed "no ppc_recomp*.cpp" -- the TUs are one level up.
    Accept variants too: TUs in subfolders, or differently named
    .cpp files that define PPC_GEN_FUNC bodies. The mapping TU
    is collected separately (find_mapping): generated TUs
    reference rene8p::Code defined there (m61 phone dlopen
    failure __ZN6rene8p4CodeE), so it must link into the dylib
    even though FuncMappings itself is unreferenced."""
    if not gen.is_dir():
        return []
    tus = sorted(p for p in gen.rglob("ppc_recomp*.cpp")
                 if "dylib-build" not in p.parts)
    if tus:
        return tus
    found = []
    for p in sorted(gen.rglob("*.cpp")):
        if "dylib-build" in p.parts or p.name in (
                "ppc_regions.cpp", "ppc_func_mapping.cpp",
                "generated_adapter.cpp"):
            continue
        try:
            head = p.read_text(errors="replace")[:65536]
        except OSError:
            continue
        if "PPC_GEN_FUNC" in head and "{" in head:
            found.append(p)
    return found


def find_mapping(gen):
    for cand in [gen / "rene8p" / "ppc_func_mapping.cpp",
                 gen / "ppc_func_mapping.cpp"]:
        if cand.is_file():
            return cand
    hits = sorted(gen.rglob("ppc_func_mapping.cpp")) if gen.is_dir() else []
    return hits[0] if hits else None


def find_regions(gen):
    for cand in [gen / "ppc_regions.cpp",
                 gen.parent / "ppc_regions.cpp"]:
        if cand.is_file():
            return cand
    hits = sorted(gen.rglob("ppc_regions.cpp")) if gen.is_dir() else []
    return hits[0] if hits else None


def is_generated_dir(p):
    return bool(collect_sources(p))


def find_generated_dir(roots):
    # Known layout first: TUs live in generated/, NOT generated/
    # rene8p (mapping only). Then bounded scan for the folder
    # holding the most generated TUs.
    for root in roots:
        for cand in (root / "BlackKnightRecomp-upstream"
                     / "generated",
                     root / "generated",
                     root / "BlackKnightRecomp-upstream"
                     / "generated" / "rene8p"):
            if collect_sources(cand):
                return cand
    best, best_n = None, 0
    for root in roots:
        if not root.is_dir():
            continue
        for dirpath, dirnames, filenames in os.walk(root):
            depth = len(pathlib.Path(dirpath).relative_to(root).parts)
            if depth > 4:
                dirnames[:] = []
                continue
            dirnames[:] = [d for d in dirnames
                           if d not in ("GameData", "node_modules",
                                        ".git", "dylib-build")]
            n = sum(1 for f in filenames
                    if f.startswith("ppc_recomp")
                    and f.endswith(".cpp"))
            if n > best_n:
                best, best_n = pathlib.Path(dirpath), n
    return best


def find_adapter(roots, gen):
    cands = []
    if gen is not None:
        cands += [gen / "generated_adapter.cpp",
                  gen.parent / "generated_adapter.cpp"]
    for root in roots:
        cands += [root / "BlackKnightRecomp-upstream" / "generated"
                  / "generated_adapter.cpp",
                  root / "BlackKnight-PrivateInject"
                  / "generated_adapter.cpp",
                  root / "generated_adapter.cpp",
                  root / "BlackKnightRecomp-upstream"
                  / "generated_adapter.cpp"]
    for c in cands:
        if c.is_file():
            return c
    return None


def find_private_dir(roots, adapter):
    for root in roots:
        p = root / "BlackKnight-PrivateInject"
        if p.is_dir():
            return p
    if adapter is not None and adapter.parent.name == \
            "BlackKnight-PrivateInject":
        return adapter.parent
    return None


def find_tool(name, explicit):
    """PATH first, then standard Windows LLVM install locations."""
    if explicit:
        p = pathlib.Path(explicit)
        if p.is_file():
            return str(p)
        return shutil.which(explicit)
    found = shutil.which(name) or shutil.which(name + ".exe")
    if found:
        return found
    bases = [os.environ.get("LLVM_PATH"),
             os.environ.get("ProgramFiles"),
             os.environ.get("ProgramFiles(x86)"),
             r"C:\Program Files", r"C:\Program Files (x86)"]
    for base in bases:
        if not base:
            continue
        for cand in (pathlib.Path(base) / "LLVM" / "bin"
                     / (name + ".exe"),
                     pathlib.Path(base) / "bin" / (name + ".exe"),
                     pathlib.Path(base) / (name + ".exe")):
            if cand.is_file():
                return str(cand)
    return None


def discover_cxx_includes(clang, explicit):
    """libc++ headers relative to clang; validated by cstdint."""
    incs = [pathlib.Path(p) for p in explicit]
    for p in incs:
        if not (p / "cstdint").is_file():
            return None, (f"--cxx-include {p} has no cstdint header; "
                          "point it at libc++'s include/c++/v1")
    if incs:
        return incs, None
    if clang:
        root = pathlib.Path(clang).resolve().parent.parent
        for cand in (root / "include" / "c++/v1",
                     root / "include" / "c++" / "v1",
                     root / "lib" / "c++" / "v1"):
            if (cand / "cstdint").is_file() and \
                    (cand / "cstring").is_file():
                return [cand], None
        # clang resource headers (stddef.h etc.) live separately;
        # libc++ itself may be absent from the Windows installer.
    return [], None  # clang default search; probe/dry-run reports it


def adapter_facts(adapter):
    """Entry PC + function count the adapter claims, if parseable.
    generate_adapter.py emits a GeneratedModule literal; accept the
    hex/dec forms it writes. Unparseable = warn, never guess."""
    text = adapter.read_text(errors="replace")
    facts = {}
    m = re.search(r'"RENE8P"\s*,\s*(0x[0-9a-fA-F]+|\d+)u?\s*,\s*(\d+)',
                  text)
    if m:
        facts["entry_pc"] = int(m.group(1), 0)
        facts["function_count"] = int(m.group(2))
    facts["has_module"] = "GeneratedModuleInfo" in text
    return facts


def manifest_near(adapter, private_dir):
    for cand in ([private_dir / "manifest.json"] if private_dir
                 else []) + [adapter.parent / "manifest.json"]:
        if cand.is_file():
            try:
                return cand, json.loads(cand.read_text())
            except Exception:
                return cand, None
    return None, None


def macho_dylib_info(path):
    """(ok, detail): arm64 Mach-O, MH_DYLIB filetype, iOS platform."""
    data = path.read_bytes()
    if len(data) < 32 or data[:4] != b"\xcf\xfa\xed\xfe":
        return False, "not a 64-bit Mach-O"
    cputype, _sub, filetype, ncmds, sizeofcmds = struct.unpack(
        "<IIIII", data[4:24])
    if cputype != 0x0100000C:
        return False, f"CPU type 0x{cputype:08x} is not arm64"
    if filetype != 6:  # MH_DYLIB
        return False, f"Mach-O filetype {filetype} is not MH_DYLIB (6)"
    off, platform = 32, None
    for _ in range(ncmds):
        if off + 8 > len(data):
            break
        cmd, cmdsize = struct.unpack("<II", data[off:off + 8])
        if cmdsize < 8:
            break
        if cmd == 0x32 and off + 12 <= len(data):  # LC_BUILD_VERSION
            platform = struct.unpack("<I", data[off + 8:off + 12])[0]
        elif cmd == 0x25:  # LC_VERSION_MIN_IPHONEOS
            platform = 2
        off += cmdsize
    if platform is not None and platform != 2:  # PLATFORM_IOS
        return False, f"Mach-O platform {platform} is not iOS (2); " \
                      "dyld on the phone will refuse it"
    if "_bkr_generated_module_info" not in macho_exports(data):
        return False, "bkr_generated_module_info export missing (not in dyld export trie)"
    return True, f"arm64 MH_DYLIB, iOS platform, {len(data)} bytes"


def macho_exports(data):
    """Real dyld exports (m64): parse LC_DYLD_EXPORTS_TRIE /
    LC_DYLD_INFO_ONLY export trie; fall back to LC_SYMTAB defined
    external non-private symbols. Raw string presence proved
    nothing on Gabe's phone (16:48): the name was in the file as
    a private-extern string but dlsym found no export."""
    import struct
    exports=set()
    if len(data)<32: return exports
    ncmds=struct.unpack("<I",data[16:20])[0]
    off=32; trie=None; symtab=None
    for _ in range(ncmds):
        if off+8>len(data): break
        cmd,cmdsize=struct.unpack("<II",data[off:off+8])
        if cmdsize<8: break
        if cmd==0x80000033 and off+16<=len(data):  # LC_DYLD_EXPORTS_TRIE
            trie=struct.unpack("<II",data[off+8:off+16])
        elif cmd in (0x22,0x80000022) and off+48<=len(data):
            eo,es=struct.unpack("<II",data[off+40:off+48])
            if es: trie=(eo,es)
        elif cmd==0x2 and off+24<=len(data):  # LC_SYMTAB
            symtab=struct.unpack("<IIII",data[off+8:off+24])
        off+=cmdsize
    if trie:
        start,size=trie; end=min(len(data),start+size)
        def uleb(p):
            r=0;s=0
            while p<end:
                b=data[p];p+=1;r|=(b&0x7f)<<s
                if not b&0x80: break
                s+=7
            return r,p
        stack=[(start,"")]; seen=set()
        while stack:
            pos,prefix=stack.pop()
            if pos in seen or pos>=end: continue
            seen.add(pos)
            tsize,p=uleb(pos)
            if tsize: exports.add(prefix)
            p+=tsize
            if p>=end: continue
            nchild=data[p];p+=1
            for _ in range(nchild):
                z=data.find(b"\x00",p,end)
                if z<0: break
                label=data[p:z].decode("utf-8","replace");p=z+1
                delta,p=uleb(p)
                if delta: stack.append((start+delta,prefix+label))
        return exports
    if symtab:
        symoff,nsyms,stroff,strsize=symtab
        for i in range(nsyms):
            p=symoff+i*16
            if p+16>len(data): break
            n_strx,n_type,n_sect,_d,_v=struct.unpack("<IBBH Q".replace(" ",""),data[p:p+16])
            # defined (N_SECT) external, not private-extern (N_PEXT)
            if n_type&0x01 and (n_type&0x0e)==0x0e and not n_type&0x10 and n_strx<strsize:
                z=data.find(b"\x00",stroff+n_strx,stroff+strsize)
                if z>0: exports.add(data[stroff+n_strx:z].decode("utf-8","replace"))
    return exports


def main():
    ap = argparse.ArgumentParser(
        description="Build BlackKnightGenerated.dylib locally "
                    "(no upload). All paths auto-locate under "
                    "Downloads when omitted.")
    ap.add_argument("--generated-dir",
                    help="dir with ppc_recomp*.cpp + ppc_regions.cpp "
                         "(default: auto-locate under Downloads)")
    ap.add_argument("--adapter",
                    help="generated_adapter.cpp (private, local only; "
                         "default: auto-locate)")
    ap.add_argument("--out",
                    help="BlackKnightGenerated.dylib output path "
                         "(default: BlackKnight-PrivateInject/"
                         "Generated/BlackKnightGenerated.dylib)")
    ap.add_argument("--repo", default=str(
        pathlib.Path(__file__).resolve().parent.parent),
        help="blackknight-recomp-ios repo root (shim/runtime headers)")
    ap.add_argument("--clang", help="clang++ path (default: PATH or "
                                    "C:\\Program Files\\LLVM\\bin)")
    ap.add_argument("--ld64", help="ld64.lld path (default: PATH or "
                                   "C:\\Program Files\\LLVM\\bin)")
    ap.add_argument("--cxx-include", action="append", default=[],
                    help="extra libc++ include dir (repeatable)")
    ap.add_argument("--search-root", action="append", default=[],
                    help="extra folder to auto-locate in (repeatable)")
    ap.add_argument("--jobs", type=int, default=0,
                    help="parallel compiles (default: CPU count)")
    ap.add_argument("--allow-missing-tools", action="store_true",
                    help="dry-run only: print commands even if LLVM "
                         "is not installed yet")
    ap.add_argument("--dry-run", action="store_true",
                    help="validate everything + print commands, "
                         "compile nothing")
    a = ap.parse_args()
    roots = search_roots(a.search_root)
    repo = pathlib.Path(a.repo)

    gen = pathlib.Path(a.generated_dir) if a.generated_dir \
        else find_generated_dir(roots)
    if gen is None:
        return fail("generated code not found under "
                    + ", ".join(str(r) for r in roots)
                    + ". Expected BlackKnightRecomp-upstream\\"
                      "generated\\ with ppc_recomp.N.cpp + "
                      "ppc_regions.cpp (run the recompiler first), "
                      "or pass --generated-dir.")
    if not gen.is_dir():
        return fail(f"generated dir not found: {gen}")
    sources = collect_sources(gen)
    if not sources and collect_sources(gen.parent):
        # Pointed at generated/rene8p (mapping only): TUs are in
        # the parent generated/ folder. Walk up instead of failing.
        print(f"note: no generated TUs in {gen}; using parent "
              f"{gen.parent} (rene8p holds only the mapping table)")
        gen = gen.parent
        sources = collect_sources(gen)
    if not sources:
        nearby = sorted(p.name for p in gen.rglob("*.cpp"))[:8] \
            if gen.is_dir() else []
        return fail(
            f"no generated TUs under {gen} (looked recursively "
            "for ppc_recomp*.cpp and PPC_GEN_FUNC bodies; found "
            f".cpp nearby: {nearby or 'none'}). Expected "
            "BlackKnightRecomp-upstream\\generated with "
            "ppc_recomp.N.cpp files -- rerun the recompiler, or "
            "pass --generated-dir pointing at that folder.")
    regions = find_regions(gen)
    if regions is None:
        return fail(f"ppc_regions.cpp missing under {gen} (region "
                    "globals would be undefined); rerun the "
                    "recompiler so the generated folder is complete.")
    adapter = pathlib.Path(a.adapter) if a.adapter \
        else find_adapter(roots, gen)
    if adapter is None or not adapter.is_file():
        return fail("generated_adapter.cpp not found (looked in "
                    "BlackKnight-PrivateInject and Downloads). "
                    "Generate it first: python tools\\"
                    "generate_adapter.py --help, or pass --adapter.")
    private_dir = find_private_dir(roots, adapter)
    out = pathlib.Path(a.out) if a.out else (
        (private_dir / "Generated" / DYLIB_NAME) if private_dir
        else adapter.parent / "Generated" / DYLIB_NAME)
    if out.name != DYLIB_NAME:
        return fail(f"--out must be named {DYLIB_NAME} (the app "
                    f"dlopens Frameworks/{DYLIB_NAME}); got {out.name}")
    shim = repo / "runtime" / "upstream_shim"
    freestanding = shim / "freestanding"
    if not (freestanding / "cmath").is_file():
        return fail(f"freestanding shim headers missing: "
                    f"{freestanding} (update the repo checkout)")
    runtime = repo / "runtime"
    if not (shim / "ppc_context.h").is_file():
        return fail(f"shim header not found under repo: {shim} "
                    "(run from the blackknight-recomp-ios folder "
                    "or pass --repo)")

    # Adapter vs manifest agreement: a stale adapter links fine
    # then refuses at Play, so catch it here in seconds.
    facts = adapter_facts(adapter)
    if not facts["has_module"]:
        return fail(f"{adapter} does not define GeneratedModuleInfo; "
                    "regenerate it with tools/generate_adapter.py.")
    man_path, man = manifest_near(adapter, private_dir)
    if man_path is not None and man is None:
        return fail(f"{man_path} is not valid JSON; regenerate the "
                    "manifest (tools/make_manifest.py).")
    if man is not None:
        if man.get("game_id") != "RENE8P" or man.get("placeholder"):
            return fail("manifest is not a real RENE8P build "
                        f"({man_path}); regenerate it before "
                        "building the dylib.")
        for key in ("entry_pc", "function_count"):
            if key in facts and facts[key] != man.get(key):
                return fail(
                    f"adapter {key}={facts[key]} but manifest "
                    f"{key}={man.get(key)}: stale adapter/manifest "
                    "pairing would refuse at Play. Regenerate the "
                    "adapter + manifest from the same generated "
                    "code, then rerun.")

    clang = find_tool("clang++", a.clang) or \
        find_tool("clang", a.clang)
    ld64 = find_tool("ld64.lld", a.ld64)
    missing = [n for n, p in (("clang++", clang), ("ld64.lld", ld64))
               if not p]
    # Freestanding shims are the default; libc++ headers are only
    # searched when explicitly passed (ABI: no libc++ type may
    # cross the dlopen boundary).
    cxx_incs, inc_err = discover_cxx_includes(
        None, a.cxx_include)
    if inc_err:
        return fail(inc_err)
    jobs = a.jobs if a.jobs > 0 else (os.cpu_count() or 4)

    include_dirs = []
    for cand in [gen, gen / "rene8p", adapter.parent,
                 regions.parent] + [p.parent for p in sources]:
        if cand.is_dir() and cand not in include_dirs:
            include_dirs.append(cand)
    work = out.parent / "dylib-build"
    wrapper = work / "bkr_dylib_wrapper.cpp"
    mapping = find_mapping(gen)
    all_sources = sources + [regions] + ([mapping] if mapping else []) + [adapter, wrapper]
    objects = [work / (f"{i:04d}-{p.stem}.o")
               for i, p in enumerate(all_sources)]
    compile_cmds = []
    for src, obj in zip(all_sources, objects):
        cmd = [clang or "clang++", "-target", "arm64-apple-ios15.0",
               "-std=gnu++17", "-O2", "-fno-exceptions", "-fno-rtti",
               "-fvisibility=hidden",
               # m46: no libc++ on Windows LLVM for iOS target.
               # Freestanding shims first, -nostdinc++ always so
               # MSVC's STL never leaks into an iOS compile.
               "-nostdinc++", f"-I{freestanding}"]
        for inc in cxx_incs:
            cmd.append(f"-I{inc}")
        cmd += [f"-I{shim}", f"-I{runtime}"]
        for inc in include_dirs:
            cmd.append(f"-I{inc}")
        cmd += ["-c", str(src), "-o", str(obj)]
        compile_cmds.append(cmd)
    link_cmd = [ld64 or "ld64.lld", "-dylib", "-arch", "arm64",
                "-platform_version", "ios", "15.0", "15.0",
                "-undefined", "dynamic_lookup", "-no_fixup_chains",
                "-u", "_bkr_generated_module_info",
                "-exported_symbol", "_bkr_generated_module_info",
                "-install_name", f"@rpath/{DYLIB_NAME}",
                "-o", str(out)] + [str(o) for o in objects]

    print(f"generated dir : {gen} ({len(sources)} TUs)")
    print(f"adapter       : {adapter}"
          + (f" (entry 0x{facts['entry_pc']:08x}, "
             f"{facts['function_count']} functions)"
             if "entry_pc" in facts else ""))
    print(f"out           : {out}")
    print(f"clang++       : {clang or 'NOT FOUND'}")
    print(f"ld64.lld      : {ld64 or 'NOT FOUND'}")
    print(f"headers       : freestanding shims ({freestanding}), "
          "no libc++ needed"
          + (f" + {', '.join(str(p) for p in cxx_incs)}"
             if cxx_incs else ""))
    if missing and not (a.dry_run and a.allow_missing_tools):
        return fail(f"{' + '.join(missing)} not found: "
                    + LLVM_INSTALL_HINT)
    if a.dry_run:
        print(f"# dry run: {len(sources)} generated TUs + regions "
              f"+ {'mapping + ' if mapping else ''}adapter + wrapper "
              f"-> {out} (jobs={jobs})")
        for cmd in compile_cmds[:2]:
            print(" ".join(cmd))
        print(f"# ... ({len(compile_cmds) - 2} more compiles)")
        print(" ".join(link_cmd[:12]) + " ...objects...")
        print("# wrapper source:")
        print(WRAPPER)
        if missing:
            print("# NOTE: LLVM not installed yet -- "
                  + LLVM_INSTALL_HINT)
        else:
            print("# validation ok: paths, tools, headers, "
                  "adapter/manifest agreement. Rerun without "
                  "--dry-run to compile.")
        return 0

    work.mkdir(parents=True, exist_ok=True)
    out.parent.mkdir(parents=True, exist_ok=True)
    wrapper.write_text(WRAPPER)
    # Skip up-to-date objects so retries after a failure are fast.
    todo = [(cmd, src, obj) for cmd, src, obj
            in zip(compile_cmds, all_sources, objects)
            if not (obj.is_file()
                    and obj.stat().st_mtime >= src.stat().st_mtime)]
    if len(todo) < len(compile_cmds):
        print(f"skipping {len(compile_cmds) - len(todo)} "
              "up-to-date objects")
    done = len(compile_cmds) - len(todo)
    for i in range(0, len(todo), jobs):
        batch = todo[i:i + jobs]
        procs = [(cmd, subprocess.Popen(
            cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            text=True)) for cmd, _s, _o in batch]
        for cmd, proc in procs:
            log, _ = proc.communicate()
            if proc.returncode != 0:
                print(log, file=sys.stderr)
                hint = ("a header the freestanding shims do not "
                        "cover yet -- tell Muse the exact "
                        "'file not found' name so a shim can be "
                        "added (do not install libc++ for this)"
                        if "file not found" in log else
                        "see log above")
                return fail(f"compile failed: {cmd[-3]} ({hint}). "
                            "Fix that one thing and rerun; "
                            "finished objects are kept.")
        done += len(batch)
        print(f"compiled {done}/{len(compile_cmds)}")
    r = subprocess.run(link_cmd, capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout + r.stderr, file=sys.stderr)
        return fail("ld64.lld link failed (see log above). "
                    "Undefined ovr_*/hook symbols are expected to "
                    "resolve at dlopen time via dynamic_lookup; "
                    "anything else is a real link error to fix.")
    # m61: audit undefined symbols so one phone dlopen failure
    # cannot hide the next. Game/runtime names must resolve from
    # ios/exported_symbols.txt; libc/libm/system names are fine.
    nm = find_tool("llvm-nm", None)
    if nm:
        r = subprocess.run([nm, "-u", str(out)],
                           capture_output=True, text=True)
        exported = set()
        exp_file = repo / "ios" / "exported_symbols.txt"
        if exp_file.is_file():
            exported = {ln.strip() for ln in
                        exp_file.read_text().splitlines()
                        if ln.strip() and not ln.startswith("#")}
        bad = []
        for ln in r.stdout.splitlines():
            sym = ln.strip().split()[-1] if ln.strip() else ""
            if not sym or sym in exported:
                continue
            if any(k in sym for k in ("rene8p", "3bkr", "_ppc_",
                                      "_ovr_", "_mmio_", "_g_",
                                      "PPCContext")):
                bad.append(sym)
        if bad:
            return fail("undefined game/runtime symbols would fail "
                        "dlopen on phone: " + ", ".join(sorted(set(bad))))
        print("undefined-symbol audit ok (game/runtime names all "
              "exported by the app shell)")
        r2 = subprocess.run([nm, "-gU", str(out)],
                            capture_output=True, text=True)
        if "_bkr_generated_module_info" not in r2.stdout:
            return fail("defined-export audit: _bkr_generated_module_info "
                        "not in llvm-nm -gU output; dlsym would fail on phone")
        print("defined-export audit ok (_bkr_generated_module_info exported)")
    ok, detail = macho_dylib_info(out)
    if not ok:
        return fail(f"built file is not a usable iOS dylib: {detail}")
    print(f"OK generated dylib written: {out} ({detail}, contents "
          "not printed). Next: inject with --require-dylib, "
          "verify generated_dylib: true, SideStore, Play.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
