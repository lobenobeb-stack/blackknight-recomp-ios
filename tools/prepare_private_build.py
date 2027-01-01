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
import argparse, json, os, pathlib, sys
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
    spec = (root / "ios/project.yml").read_text()
    placeholder = "- path: ../generated_placeholder/generated_dispatch.cpp"
    if placeholder not in spec:
        return fail("placeholder line not found in ios/project.yml")
    rel = os.path.relpath(gen.resolve(), (root / "ios").resolve())
    spec = spec.replace(placeholder, f"- path: {rel}")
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
