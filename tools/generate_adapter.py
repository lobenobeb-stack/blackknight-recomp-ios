#!/usr/bin/env python3
"""Generate the private generated_adapter.cpp locally (m25, fixed m29).

GPL-2.0-only. Runs ONLY on Gabe's PC against his private generated
tree (28819 functions from his own USA main.dol). Nothing is
uploaded; stdout/report carry counts/signature kinds only, never
generated contents or symbol lists.

Upstream layout (yunophilia/BlackKnightRecomp tools/recomp.py,
GPL-2.0-only, public source read 2026-12-31; concepts only, no
upstream/generated code copied here) -- this is what Gabe's run
actually produced, and what the m25 parser missed:
  generated/ppc_recomp.h        namespace ppc { PPC_GEN_FUNC(fn_X);
                                  PPC_GEN_FUNC(fn_X_impl);
                                  PPC_FORCEINLINE PPC_GEN_FUNC(fn_X)
                                    { ovr_NAME(ctx, base); } }
                                  PPC_EXTERN_FUNC(ovr_NAME); decls,
                                  #include "ppc_context.h"
  generated/ppc_recomp.N.cpp    namespace ppc { PPC_GEN_FUNC(fn_X) {
                                  PPC_FUNC_PROLOGUE(); ... } }
    fn_X = fn_<8-hex guest PC> (single release), fn_<ns>_<PC>
    (per-release body), fn_X_impl = recompiled original of a
    runtime-overridden function (NOT a separate guest function;
    the mapping points at the fn_X forwarder).
    PPC_GEN_FUNC(x) == void x(PPCContext& ctx, uint8_t* base)
    (runtime/cpu/ppc_context.h upstream).
  generated/rene8p/ppc_func_mapping.cpp
                                namespace rene8p { using namespace ppc;
                                  static const PPCFuncMapping
                                  FuncMappings[] = {
                                    { 0x80006124, fn_80006124 }, ...
                                    { 0, nullptr } }; Originals[]... }
    AUTHORITATIVE guest-PC -> host-function table; parsed first.
  generated/rene8p/ppc_symbols.h
                                #define SYM_<sanitised name> 0x<PC>
    Known-symbol addresses only (no host names); cross-checked
    against the mapping, counted, never registered from here.
  out/RENE8P/functions.json     [{start, end, name?, jt?}, ...]
    (tools/analyze.py) -- starts cross-checked vs mapping.

Fallback (no mapping file): discover PPC_GEN_FUNC / legacy
void name(Ctx&[, base]) declarations, PC from fn_<PC> suffix or
legacy functions.json {pc, name}. _impl and ovr_* are never
registered. Duplicate guest PC / entry / count mismatch vs the
manifest are refused; unrecognised declarations past
--max-unrecognised are refused rather than silently dropped.

Emitted adapter includes ppc_recomp.h when present (private build
must put upstream runtime/cpu on the include path for
ppc_context.h -- a stated private-compile gate) and registers one
thunk per mapping entry calling ::ppc::fn_X through
runtime/cpu/ppc_context_bridge.h.

Usage:
  python tools/generate_adapter.py \
    --generated-dir <upstream/generated> \
    --functions-json <upstream/out/RENE8P/functions.json> \
    --manifest <private/manifest.json> \
    [--out <generated/generated_adapter.cpp>] [--force]
"""
import argparse, collections, json, pathlib, re, sys

GEN_FUNC = re.compile(
    r"(?:PPC_FORCEINLINE\s+)?PPC_GEN_FUNC\s*\(\s*([A-Za-z_]\w*)\s*\)\s*(;|\{)")
EXTERN_FUNC = re.compile(
    r"PPC_EXTERN_FUNC\s*\(\s*([A-Za-z_]\w*)\s*\)\s*;")
LEGACY_DECL = re.compile(
    r"^\s*(?:extern\s+\"C\"\s+)?void\s+([A-Za-z_]\w*)\s*\(\s*"
    r"([A-Za-z_][\w:]*)\s*&\s*(?:__restrict\s*)?\w*\s*"
    r"(?:,\s*(?:const\s+)?(?:uint8_t|u8|unsigned\s+char)\s*"
    r"(?:__restrict\s*)?\*\s*(?:__restrict\s*)?\w*\s*)?"
    r"\)\s*(;|\{)", re.M)
LEGACY_MACRO = re.compile(
    r"^\s*(?:DEFINE_PPC_FUNC|RECOMP_FUNC)\s*\(\s*([A-Za-z_]\w*)\s*\)",
    re.M)
MAPPING_ENTRY = re.compile(
    r"\{\s*0x([0-9a-fA-F]{1,8})[uU]?\s*,\s*"
    r"(?:&?\s*)?((?:[A-Za-z_]\w*::)?[A-Za-z_]\w*)\s*\}")
SYMBOL = re.compile(
    r"^\s*#define\s+SYM_([A-Za-z_]\w*)\s+0x([0-9a-fA-F]{1,8})[uU]?\s*$",
    re.M)
# fn_80006124 / fn_rene8p_80006124 / fn_80006124_impl / func_80006124
PC_IN_NAME = re.compile(
    r"(?:^|_)([0-9a-fA-F]{8})(?:_impl)?$")
INCLUDE = re.compile(r'^\s*#include\s*"([^"]+)"', re.M)
NAMESPACE_PPC = re.compile(r"\bnamespace\s+ppc\s*\{")


def fail(msg):
    print(f"ERROR: {msg}", file=sys.stderr)
    return 1


def plausible_pc(pc):
    # MEM1 cached 0x80000000-0x81800000, MEM2 cached 0x90000000-
    # 0x94000000 (HOME-menu RSO link area); 4-aligned.
    return (pc & 3) == 0 and (0x80000000 <= pc < 0x81800000
                              or 0x90000000 <= pc < 0x94000000)


def load_functions_json(path):
    """Return (starts:set, name->pc) for analyze.py + legacy shapes."""
    data = json.loads(pathlib.Path(path).read_text())
    starts, name_pc = set(), {}
    items = data if isinstance(data, list) else data.get("functions", [])
    if isinstance(data, dict) and not items:
        for name, pc in data.items():
            if isinstance(pc, (int, str)):
                pc = int(pc, 0) if isinstance(pc, str) else pc
                name_pc[name] = pc
                starts.add(pc)
        return starts, name_pc
    for it in items:
        if not isinstance(it, dict):
            continue
        pc = it.get("start", it.get("pc",
                     it.get("address", it.get("addr"))))
        if pc is None:
            continue
        pc = int(pc, 0) if isinstance(pc, str) else int(pc)
        starts.add(pc)
        # analyze.py "name" is the disc symbol name, NOT the host
        # fn_<PC> name; only trust it as a host name in legacy
        # {pc, name} files (no "start"/"end" keys).
        name = it.get("name") or it.get("symbol")
        if name and "start" not in it:
            name_pc[name] = pc
    return starts, name_pc


def parse_mapping(gen, game_id):
    """(pc -> host, mapping_path) from <ns>/ppc_func_mapping.cpp."""
    cands = sorted(gen.rglob("ppc_func_mapping.cpp"))
    if not cands:
        return {}, None
    ns = (game_id or "RENE8P").lower()
    pick = next((p for p in cands if p.parent.name == ns), cands[0])
    text = pick.read_text(errors="replace")
    block = text
    m = re.search(r"FuncMappings\s*\[\s*\]\s*=\s*\{(.*?)\n\};",
                  text, re.S)
    if m:
        block = m.group(1)
    mapping = {}
    for hexpc, host in MAPPING_ENTRY.findall(block):
        pc = int(hexpc, 16)
        if pc == 0:
            continue  # { 0, nullptr } terminator (nullptr not matched)
        if pc in mapping and mapping[pc] != host:
            raise ValueError(
                f"duplicate guest PC 0x{pc:08x} in mapping "
                f"({mapping[pc]} vs {host})")
        mapping[pc] = host
    return mapping, pick


def parse_symbols(gen, mapping_path, game_id):
    """SYM_* addresses from <ns>/ppc_symbols.h (count/cross-check)."""
    cands = []
    if mapping_path is not None:
        cands.append(mapping_path.parent / "ppc_symbols.h")
    ns = (game_id or "RENE8P").lower()
    cands += [gen / ns / "ppc_symbols.h"]
    cands += sorted(gen.rglob("ppc_symbols.h"))
    for p in cands:
        if p.is_file():
            return {int(h, 16) for _, h in
                    SYMBOL.findall(p.read_text(errors="replace"))}
    return set()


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
    fj_starts, name_pc = (load_functions_json(a.functions_json)
                          if a.functions_json else (set(), {}))
    man = {}
    if a.manifest:
        man = json.loads(pathlib.Path(a.manifest).read_text())
        if man.get("game_id") != "RENE8P" or man.get("placeholder"):
            return fail("manifest must be RENE8P non-placeholder")
    game_id = man.get("game_id", "RENE8P")

    try:
        mapping, mapping_path = parse_mapping(gen, game_id)
    except ValueError as e:
        return fail(str(e))
    symbol_pcs = parse_symbols(gen, mapping_path, game_id)

    # Scan declarations/definitions.
    declared = {}       # host name -> (kind, ctx_type, qualified)
    impls = set()       # fn_X_impl originals (never registered)
    overrides = set()   # ovr_* externs (runtime, never registered)
    includes = collections.Counter()
    scanned = 0
    for p in sorted(gen.rglob("*")):
        if not p.is_file() or p.suffix not in (".h", ".hpp", ".cpp", ".cc"):
            continue
        if p.resolve() == out.resolve() or p == mapping_path:
            continue
        if p.name == "ppc_symbols.h":
            continue
        scanned += 1
        text = p.read_text(errors="replace")
        for inc in INCLUDE.findall(text):
            includes[inc] += 1
        in_ppc = bool(NAMESPACE_PPC.search(text))
        for name in EXTERN_FUNC.findall(text):
            overrides.add(name)
        found = [(n, "ctx_base", "PPCContext", in_ppc)
                 for n, _ in GEN_FUNC.findall(text)]
        for m in LEGACY_DECL.finditer(text):
            kind = "ctx_base" if "," in m.group(0).split("(", 1)[1] \
                else "ctx"
            found.append((m.group(1), kind, m.group(2), in_ppc))
        for name in LEGACY_MACRO.findall(text):
            found.append((name, "ctx_base", "PPCContext", in_ppc))
        for name, kind, ctx, qual in found:
            if name.startswith("ovr_"):
                overrides.add(name)
                continue
            if name.endswith("_impl"):
                impls.add(name)
                continue
            prev = declared.get(name)
            if prev is None or (qual and not prev[2]):
                declared[name] = (kind, ctx, qual)

    funcs = {}          # pc -> (host, kind, ctx_type, qualified)
    unrecognised = 0
    if mapping:
        source = "mapping"
        missing = []
        for pc, host in sorted(mapping.items()):
            bare = host.split("::")[-1]
            if not plausible_pc(pc):
                unrecognised += 1
                continue
            decl = declared.get(bare)
            if decl is None:
                missing.append(bare)
                continue
            kind, ctx, qual = decl
            funcs[pc] = (bare, kind, ctx, qual or "::" in host)
        if missing:
            return fail(f"{len(missing)} mapping host functions have "
                        "no PPC_GEN_FUNC declaration/definition in "
                        "generated tree (first counts only; check "
                        "ppc_recomp.h / ppc_recomp.*.cpp present)")
        # Declared guest functions the mapping never references:
        # _impl/ovr_ already excluded; anything else would be
        # silently dropped, so count it unrecognised.
        mapped_hosts = {h.split("::")[-1] for h in mapping.values()}
        for name in declared:
            if name not in mapped_hosts:
                unrecognised += 1
    else:
        source = "discovery"
        for name, (kind, ctx, qual) in sorted(declared.items()):
            pc = name_pc.get(name)
            if pc is None:
                suf = PC_IN_NAME.search(name)
                pc = int(suf.group(1), 16) if suf else None
            if pc is None or not plausible_pc(pc):
                unrecognised += 1
                continue
            if pc in funcs and funcs[pc][0] != name:
                return fail(f"duplicate guest PC 0x{pc:08x} "
                            f"({funcs[pc][0]} vs {name})")
            funcs[pc] = (name, kind, ctx, qual)

    if not funcs:
        return fail("no generated functions recognised; check generated "
                    "dir (expected ppc_recomp.h + ppc_recomp.*.cpp "
                    "PPC_GEN_FUNC(fn_<PC>) and/or "
                    "rene8p/ppc_func_mapping.cpp FuncMappings)")
    if unrecognised > a.max_unrecognised:
        return fail(f"{unrecognised} unrecognised declarations "
                    f"(> --max-unrecognised {a.max_unrecognised}); "
                    "adapter would silently drop guest functions")
    ctx_types = {v[2] for v in funcs.values()}
    if len(ctx_types) != 1:
        return fail(f"expected one context type, found {sorted(ctx_types)}")
    ctx_type = next(iter(ctx_types))
    kinds = collections.Counter(v[1] for v in funcs.values())
    entry = man.get("entry_pc")
    if entry is not None and entry not in funcs:
        return fail(f"manifest entry 0x{entry:08x} not in generated set "
                    f"(discovered {len(funcs)} via {source})")
    if man.get("function_count") and man["function_count"] != len(funcs):
        return fail(f"function count mismatch: manifest "
                    f"{man['function_count']} vs discovered "
                    f"{len(funcs)} via {source} "
                    f"(mapping={len(mapping)} "
                    f"functions_json={len(fj_starts)})")
    if entry is None:
        entry = min(funcs)

    # Header declaring the generated functions: ppc_recomp.h at the
    # generated root (upstream), else most-included local header.
    decl_header = None
    if (gen / "ppc_recomp.h").is_file():
        decl_header = "ppc_recomp.h"
    else:
        for inc, _ in includes.most_common():
            if (gen / inc).exists() or list(gen.rglob(pathlib.Path(inc).name)):
                decl_header = inc
                break
    lines = [
        "// PRIVATE generated adapter -- emitted locally by",
        "// tools/generate_adapter.py from Gabe's own generated tree.",
        "// Never commit/upload/distribute. GPL-2.0-only (adapter code);",
        "// generated functions are Gabe's private disc-derived code.",
        f"// functions={len(funcs)} entry=0x{entry:08x} ctx={ctx_type} "
        f"source={source}",
        "// NOTE: ppc_recomp.h includes \"ppc_context.h\"; the private",
        "// build puts runtime/upstream_shim first on the header",
        "// search path (masked-arena ld/st + hooks, milestone 30),",
        "// NOT upstream runtime/cpu (4 GiB base[ea] reservation).",
        '#include "cpu/generated_link.h"',
        '#include "cpu/ppc_context_bridge.h"',
    ]
    if decl_header:
        lines.append(f'#include "{decl_header}"')
    else:
        lines.append(f"struct {ctx_type};  // fwd; definitions link privately")
        if any(v[3] for v in funcs.values()):
            lines.append("namespace ppc {")
        seen = set()
        for pc in sorted(funcs):
            name, kind, _, _ = funcs[pc]
            if name in seen:
                continue
            seen.add(name)
            sig = f"{ctx_type}&" + (", uint8_t*" if "base" in kind else "")
            lines.append(f"void {name}({sig});")
        if any(v[3] for v in funcs.values()):
            lines.append("}  // namespace ppc")
    raw = [pc for pc in sorted(funcs)
           if funcs[pc][1] == "ctx_base" and funcs[pc][2] == "PPCContext"]
    if raw:
        # ppc_call_indirect registry (runtime/cpu/upstream_hooks.cpp).
        # m59: plain C boundary only. The C++ mangled name could not
        # be exported reliably from the iOS executable (LTO
        # internalization + asm-label mismatch on Mach-O), so the
        # adapter calls bkr_register_ppc_func like every other hook.
        lines += ['extern "C" bool bkr_register_ppc_func(uint32_t, void*);']
    lines += ["namespace bkr {", "namespace {"]
    for pc in sorted(funcs):
        name, kind, _, qual = funcs[pc]
        call = ("CallGeneratedCtxBase" if "base" in kind
                else "CallGeneratedCtx")
        target = f"::ppc::{name}" if qual else f"::{name}"
        lines.append(
            f"void Thunk_{pc:08x}(CpuContext& c) "
            f"{{ {call}<{ctx_type}>(&{target}, c); }}")
    lines += ["void RegisterAll(DispatchTable& t) {"]
    for pc in sorted(funcs):
        lines.append(f"  t.Register(0x{pc:08x}u, &Thunk_{pc:08x});")
    for pc in raw:
        name, _, _, qual = funcs[pc]
        target = f"::ppc::{name}" if qual else f"::{name}"
        lines.append(f"  bkr_register_ppc_func(0x{pc:08x}u, (void*)&{target});")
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
              "source": source, "mapping_entries": len(mapping),
              "symbols": len(symbol_pcs),
              "symbols_in_mapping": len(symbol_pcs & set(funcs)),
              "impls": len(impls), "overrides": len(overrides),
              "functions_json_starts": len(fj_starts),
              "functions_json_in_mapping": len(fj_starts & set(funcs)),
              "unrecognised": unrecognised, "files_scanned": scanned,
              "decl_header": decl_header}
    if a.report:
        pathlib.Path(a.report).write_text(json.dumps(report, indent=2))
    print(f"OK adapter written: {out} functions={len(funcs)} "
          f"entry=0x{entry:08x} ctx={ctx_type} kinds={dict(kinds)} "
          f"source={source} mapping={len(mapping)} "
          f"symbols={len(symbol_pcs)} impls={len(impls)} "
          f"overrides={len(overrides)} unrecognised={unrecognised} "
          f"(contents not printed)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
