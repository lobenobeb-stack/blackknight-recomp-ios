#!/usr/bin/env python3
"""Generate the private generated_adapter.cpp locally (milestone 25).

GPL-2.0-only. Runs ONLY on Gabe's PC against his private generated
tree (28819 functions / 277 files from his own USA main.dol). It
reads generated headers/sources + functions.json there, discovers
the real generated signatures, and emits generated_adapter.cpp into
that same private dir: the one TU defining bkr::GeneratedDispatch()
+ bkr::GeneratedModuleInfo() (runtime/cpu/generated_link.h),
registering one thunk per guest PC through
runtime/cpu/ppc_context_bridge.h. Nothing is uploaded; stdout and
the optional report carry counts/signature kinds only, never
generated contents or symbol lists.

Recognised shapes (discovered, not assumed -- anything else is
counted as unrecognised and, past --max-unrecognised, refused):
  void name(PPCContext& ctx)                -> ctx
  void name(PPCContext& ctx, uint8_t* base) -> ctx_base
  PPC_FUNC(name) / DEFINE_PPC_FUNC(name)    -> macro (ctx_base)
Guest PC comes from a trailing 8-hex-digit name suffix
(func_80006124 / sub_80006124) or from functions.json
(list of {pc|address, name} or {name: pc} mapping). Declarations
in headers win over definitions; duplicates by PC are refused.

Usage:
  python tools/generate_adapter.py \
    --generated-dir <upstream/generated> \
    --functions-json <upstream/out/RENE8P/functions.json> \
    --manifest <private/manifest.json> \
    [--out <generated/generated_adapter.cpp>] [--force]
"""
import argparse, collections, json, pathlib, re, sys

DECL = re.compile(
    r"^\s*(?:extern\s+\"C\"\s+)?void\s+([A-Za-z_]\w*)\s*\(\s*"
    r"([A-Za-z_][\w:]*)\s*&\s*\w*\s*"
    r"(?:,\s*(?:const\s+)?(?:uint8_t|u8|unsigned\s+char)\s*\*\s*\w*\s*)?"
    r"\)\s*(;|\{)", re.M)
MACRO = re.compile(
    r"^\s*(?:PPC_FUNC|DEFINE_PPC_FUNC|RECOMP_FUNC)\s*\(\s*([A-Za-z_]\w*)\s*\)",
    re.M)
PC_SUFFIX = re.compile(r"([0-9a-fA-F]{8})$")
INCLUDE = re.compile(r'^\s*#include\s*"([^"]+)"', re.M)


def fail(msg):
    print(f"ERROR: {msg}", file=sys.stderr)
    return 1


def load_functions_json(path):
    """name -> pc from the shapes analyze.py-style tools emit."""
    data = json.loads(pathlib.Path(path).read_text())
    out = {}
    items = data if isinstance(data, list) else data.get("functions", [])
    if isinstance(data, dict) and not items:
        for name, pc in data.items():
            if isinstance(pc, (int, str)):
                out[name] = int(pc, 0) if isinstance(pc, str) else pc
        return out
    for it in items:
        if not isinstance(it, dict):
            continue
        name = it.get("name") or it.get("symbol")
        pc = it.get("pc", it.get("address", it.get("addr")))
        if name and pc is not None:
            out[name] = int(pc, 0) if isinstance(pc, str) else int(pc)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--generated-dir", required=True)
    ap.add_argument("--functions-json")
    ap.add_argument("--manifest")
    ap.add_argument("--out")
    ap.add_argument("--report")
    ap.add_argument("--max-unrecognised", type=int, default=0)
    ap.add_argument("--force", action="store_true")
    a = ap.parse_args()
    gen = pathlib.Path(a.generated_dir)
    if not gen.is_dir():
        return fail("generated dir not found")
    out = pathlib.Path(a.out) if a.out else gen / "generated_adapter.cpp"
    if out.exists() and not a.force:
        return fail("adapter exists; refusing to overwrite (use --force)")
    name_pc = load_functions_json(a.functions_json) if a.functions_json else {}
    man = {}
    if a.manifest:
        man = json.loads(pathlib.Path(a.manifest).read_text())
        if man.get("game_id") != "RENE8P" or man.get("placeholder"):
            return fail("manifest must be RENE8P non-placeholder")

    funcs = {}          # pc -> (name, kind, ctx_type)
    kinds = collections.Counter()
    ctx_types = collections.Counter()
    includes = collections.Counter()
    unrecognised = 0
    scanned = 0
    for p in sorted(gen.rglob("*")):
        if not p.is_file() or p.suffix not in (".h", ".hpp", ".cpp", ".cc"):
            continue
        if p.resolve() == out.resolve():
            continue
        scanned += 1
        text = p.read_text(errors="replace")
        for inc in INCLUDE.findall(text):
            includes[inc] += 1
        found = []
        for m in DECL.finditer(text):
            name, ctx = m.group(1), m.group(2)
            kind = "ctx_base" if "," in m.group(0).split("(", 1)[1] else "ctx"
            found.append((name, kind, ctx))
        for m in MACRO.finditer(text):
            found.append((m.group(1), "macro_ctx_base", "PPCContext"))
        for name, kind, ctx in found:
            pc = name_pc.get(name)
            if pc is None:
                suf = PC_SUFFIX.search(name)
                pc = int(suf.group(1), 16) if suf else None
            if pc is None or not (0x80000000 <= pc < 0x81800000) or pc & 3:
                unrecognised += 1
                continue
            if pc in funcs:
                if funcs[pc][0] != name:
                    return fail(f"duplicate guest PC 0x{pc:08x} "
                                f"({funcs[pc][0]} vs {name})")
                continue  # declaration + definition of same function
            funcs[pc] = (name, kind, ctx)
            kinds[kind] += 1
            ctx_types[ctx] += 1
    if not funcs:
        return fail("no generated functions recognised; check generated dir")
    if unrecognised > a.max_unrecognised:
        return fail(f"{unrecognised} unrecognised declarations "
                    f"(> --max-unrecognised {a.max_unrecognised}); "
                    "adapter would silently drop guest functions")
    if len(ctx_types) != 1:
        return fail(f"expected one context type, found {dict(ctx_types)}")
    ctx_type = next(iter(ctx_types))
    entry = man.get("entry_pc")
    if entry is not None and entry not in funcs:
        return fail(f"manifest entry 0x{entry:08x} not in generated set")
    if man.get("function_count") and man["function_count"] != len(funcs):
        return fail(f"function count mismatch: manifest "
                    f"{man['function_count']} vs discovered {len(funcs)}")
    if entry is None:
        entry = min(funcs)

    # Header that declares the generated functions: the most-included
    # local header, else declare them ourselves (names stay local).
    decl_header = None
    for inc, _ in includes.most_common():
        if (gen / inc).exists() or list(gen.rglob(pathlib.Path(inc).name)):
            decl_header = inc
            break
    lines = [
        "// PRIVATE generated adapter -- emitted locally by",
        "// tools/generate_adapter.py from Gabe's own generated tree.",
        "// Never commit/upload/distribute. GPL-2.0-only (adapter code);",
        "// generated functions are Gabe's private disc-derived code.",
        f"// functions={len(funcs)} entry=0x{entry:08x} ctx={ctx_type}",
        '#include "cpu/generated_link.h"',
        '#include "cpu/ppc_context_bridge.h"',
    ]
    if decl_header:
        lines.append(f'#include "{decl_header}"')
    else:
        lines.append(f"struct {ctx_type};  // fwd; definitions link privately")
        for pc in sorted(funcs):
            name, kind, _ = funcs[pc]
            sig = f"{ctx_type}&" + (", uint8_t*" if "base" in kind else "")
            lines.append(f"void {name}({sig});")
    lines += ["namespace bkr {", "namespace {"]
    for pc in sorted(funcs):
        name, kind, _ = funcs[pc]
        call = ("CallGeneratedCtxBase" if "base" in kind
                else "CallGeneratedCtx")
        lines.append(
            f"void Thunk_{pc:08x}(CpuContext& c) "
            f"{{ {call}<{ctx_type}>(&{name}, c); }}")
    lines += ["void RegisterAll(DispatchTable& t) {"]
    for pc in sorted(funcs):
        lines.append(f"  t.Register(0x{pc:08x}u, &Thunk_{pc:08x});")
    lines += [
        "}",
        "}  // namespace",
        "const DispatchTable& GeneratedDispatch() {",
        "  static const DispatchTable table = [] {",
        "    DispatchTable t; RegisterAll(t); return t; }();",
        "  return table;",
        "}",
        "const GeneratedModule& GeneratedModuleInfo() {",
        f'  static const GeneratedModule mod{{"RENE8P", 0x{entry:08x}u, '
        f"{len(funcs)}, false, &RegisterAll}};",
        "  return mod;",
        "}",
        "}  // namespace bkr",
        "",
    ]
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text("\n".join(lines))
    report = {"functions": len(funcs), "entry_pc": entry,
              "ctx_type": ctx_type, "kinds": dict(kinds),
              "unrecognised": unrecognised, "files_scanned": scanned,
              "decl_header": decl_header}
    if a.report:
        pathlib.Path(a.report).write_text(json.dumps(report, indent=2))
    print(f"OK adapter written: {out} functions={len(funcs)} "
          f"entry=0x{entry:08x} ctx={ctx_type} kinds={dict(kinds)} "
          f"unrecognised={unrecognised} (contents not printed)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
