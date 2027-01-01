#!/usr/bin/env python3
"""Prepare private iOS build spec (milestone 24). GPL-2.0-only.
Writes ios/project.private.yml: identical to ios/project.yml except
the placeholder dispatch TU is replaced by Gabe's private generated
dir (generated TUs + generated_adapter.cpp defining
GeneratedDispatch/GeneratedModuleInfo, runtime/cpu/generated_link.h).
Validates the private manifest first; refuses placeholder/mismatch.
The generated dir must live outside the repo or under gitignored
generated/ -- this tool copies nothing and prints no contents.
Usage:
  python tools/prepare_private_build.py \
    --generated-dir <upstream/generated> \
    --manifest <private-dir/manifest.json>
Then: (cd ios && xcodegen generate --spec project.private.yml)"""
import argparse, json, os, pathlib, re, sys
root = pathlib.Path(__file__).resolve().parent.parent

def fail(msg): print(f"ERROR: {msg}", file=sys.stderr); return 1

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--generated-dir", required=True)
    ap.add_argument("--manifest", required=True)
    ap.add_argument("--out", default=str(root / "ios/project.private.yml"))
    ap.add_argument("--force", action="store_true")
    a = ap.parse_args()
    gen, man_p, out = map(pathlib.Path, (a.generated_dir, a.manifest, a.out))
    if out.name == "project.yml":
        return fail("refusing to overwrite public ios/project.yml")
    if out.exists() and not a.force:
        return fail("output exists; refusing to overwrite (use --force)")
    if not gen.is_dir(): return fail("generated dir not found")
    # m46: generated/rene8p holds only the mapping table; the
    # ppc_recomp.N.cpp TUs + adapter live in generated/ (Gabe's
    # layout). Pointing at rene8p walks up instead of failing.
    if not list(gen.glob("ppc_recomp*.cpp")) and \
            list(gen.parent.glob("ppc_recomp*.cpp")):
        print(f"note: no TUs in {gen}; using parent {gen.parent}")
        gen = gen.parent
    cpps = [p for p in gen.rglob("*") if p.is_file() and p.suffix == ".cpp"]
    if not cpps: return fail("no generated .cpp files in generated dir")
    if not any(p.name == "generated_adapter.cpp" for p in cpps):
        return fail("generated_adapter.cpp missing in generated dir "
                    "(private TU defining GeneratedDispatch/"
                    "GeneratedModuleInfo; see docs/PRIVATE_BUILD.md)")
    # m30/m31: real upstream layout. ppc_recomp.h includes
    # "ppc_context.h" -> runtime/upstream_shim must precede any
    # upstream runtime/cpu on the search path (project.yml already
    # puts upstream_shim first; the generated dir itself must not
    # contain a stray ppc_context.h shadowing the shim).
    for name in ("ppc_recomp.h", "ppc_regions.cpp"):
        if not (gen / name).is_file():
            return fail(f"{name} missing in generated dir "
                        "(rerun upstream build_generated.py)")
    if (gen / "ppc_context.h").is_file():
        return fail("generated dir contains ppc_context.h, which "
                    "would shadow runtime/upstream_shim/ppc_context.h "
                    "(masked-arena ld/st); remove it from the "
                    "generated dir copy used for the private build")
    if not man_p.is_file(): return fail("manifest.json not found")
    man = json.loads(man_p.read_text())
    if man.get("game_id") != "RENE8P": return fail("game_id must be RENE8P")
    if man.get("placeholder"): return fail("placeholder manifest cannot boot")
    if not man.get("function_count"): return fail("function_count missing/0")
    for k in ("dol_sha256", "generated_sha256"):
        v = man.get(k, "")
        if len(v) != 64 or any(c not in "0123456789abcdef" for c in v):
            return fail(f"{k} must be 64 lowercase hex")
    # m41 boot audit: adapter must agree with the manifest before a
    # long Mac compile. A stale adapter (old entry/function count)
    # links fine, then ValidateLinkedModule refuses at Play -- the
    # exact "can't boot yet" Gabe saw. Fail here, in seconds.
    adapter = (gen / "generated_adapter.cpp").read_text(
        errors="replace")
    m = re.search(r'GeneratedModule mod\{"RENE8P",\s*'
                  r'(0x[0-9a-fA-F]+)u,\s*(\d+),\s*false', adapter)
    if not m:
        return fail("generated_adapter.cpp has no RENE8P "
                    "GeneratedModuleInfo (regenerate with "
                    "generate_adapter.py)")
    if int(m.group(1), 16) != man.get("entry_pc"):
        return fail("adapter entry PC does not match manifest "
                    "entry_pc (regenerate adapter + manifest "
                    "from the same main.dol)")
    if int(m.group(2)) != man.get("function_count"):
        return fail("adapter function_count does not match "
                    "manifest function_count (regenerate adapter "
                    "+ manifest from the same generated dir)")
    if not list(gen.glob("ppc_recomp*.cpp")):
        return fail("no ppc_recomp*.cpp generated TUs in "
                    "generated dir (rerun build_generated.py)")
    spec = (root / "ios/project.yml").read_text()
    placeholder = "- path: ../generated_placeholder/generated_dispatch.cpp"
    if placeholder not in spec:
        return fail("placeholder line not found in ios/project.yml")
    # m41: list generated .cpp TUs explicitly. A folder source made
    # XcodeGen sweep functions.json/headers/text into the app as
    # resources (private disc symbols in the IPA, bloat) and gave
    # no header search path for ppc_recomp.h from subdir TUs.
    ios_dir = (root / "ios").resolve()
    rel = os.path.relpath(gen.resolve(), ios_dir)
    lines = []
    for cpp in sorted(cpps):
        lines.append("      - path: " +
                     os.path.relpath(cpp.resolve(), ios_dir))
    spec = spec.replace(placeholder, "\n".join(lines))
    runtime_hdr = '          - "$(SRCROOT)/../runtime"'
    if runtime_hdr not in spec:
        return fail("HEADER_SEARCH_PATHS runtime line not found")
    # Generated dir AFTER shim+runtime so ppc_context.h still
    # resolves to runtime/upstream_shim (masked arena), never a
    # stray upstream copy.
    spec = spec.replace(runtime_hdr,
                        runtime_hdr + f'\n          - "{rel}"', 1)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(spec)
    print(f"OK private spec written: {out} generated_cpp={len(cpps)} "
          f"functions={man['function_count']} (contents not printed)")
    print("Next: tools/private_build_mac.sh <generated-dir> "
          "<private-dir>  (secure Mac only, never public CI)")
    print(f"CMake host check: cmake -S . -B build-private "
          f"-DBKR_GENERATED_DIR={gen}")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
