#!/usr/bin/env python3
"""Synthetic tests for inject_private.py (no game data)."""
import hashlib, json, pathlib, struct, subprocess, sys, tempfile, zipfile, zlib
root = pathlib.Path(__file__).resolve().parent

def make_png(w, h, rgb):
    def chunk(t, d):
        return (struct.pack(">I", len(d)) + t + d
                + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF))
    raw = b"".join(b"\x00" + bytes(rgb) * w for _ in range(h))
    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))

MEDIEVAL_PNG = make_png(180, 180, (115, 8, 20))   # crimson, not white
WHITE_PNG = make_png(180, 180, (255, 255, 255))
# Real 180x180 crimson JPEG (m45 icon-from-background fallback
# decodes it with Pillow; a fake header no longer suffices).
import base64 as _b64
JPEG = _b64.b64decode(
    "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAUDBAQEAwUEBAQFBQUGBwwIBwcHBw8LCwkMEQ8SEhEPERETFhwXExQaFRERGCEYGh0dHx8fExciJCIeJBweHx7/2wBDAQUFBQcGBw4ICA4eFBEUHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh7/wAARCAC0ALQDASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwD50ooorzD9VCiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooAKKKKACiiigAooooA/9k=")
ARM64_EXE = b"\xcf\xfa\xed\xfe" + struct.pack("<I", 0x0100000C) + b"x" * 64
def make_dylib(platform=2, filetype=6, export=True, string_only=False):
    # m64: real LC_DYLD_EXPORTS_TRIE. string_only = name bytes in
    # file but NO trie entry (Gabe phone 16:48 regression: old
    # string check said usable, dlsym found nothing).
    name = b"_bkr_generated_module_info"
    # trie: root(0 term,1 child label=name -> node2), node2(term
    # flags=0 addr=0x1000, 0 children)
    node2 = bytes([2, 0, 0x80, 0x20, 0])
    root_node = bytes([0, 1]) + name + b"\x00"
    root_node += bytes([len(root_node) + 1])  # uleb offset to node2
    trie = root_node + node2 if export else b""
    hdr_len = 32 + 24 + (16 if export else 0)
    hdr = b"\xcf\xfa\xed\xfe" + struct.pack(
        "<IIIIIII", 0x0100000C, 0, filetype,
        2 if export else 1, 24 + (16 if export else 0), 0, 0)
    cmd = struct.pack("<IIIIII", 0x32, 24, platform, 0xF0000, 0xF0000, 0)
    trie_cmd = struct.pack("<IIII", 0x80000033, 16, hdr_len, len(trie)) if export else b""
    tail = (name + b"\x00") if string_only else b""
    return hdr + cmd + trie_cmd + trie + tail + b"\x00" * 64
ARM64_DYLIB = make_dylib()
with tempfile.TemporaryDirectory() as td:
    td = pathlib.Path(td)
    ipa = td / "in.ipa"
    with zipfile.ZipFile(ipa, "w") as z:
        z.writestr("Payload/Test.app/Test", b"fake-exec")
        import plistlib as _pl0
        z.writestr("Payload/Test.app/Info.plist", _pl0.dumps(
            {"CFBundleIdentifier": "com.gabe.blackknightrecomp",
             "CFBundleExecutable": "Test"}))
    priv = td / "priv"; (priv / "GameData").mkdir(parents=True)
    (priv / "Artwork").mkdir()
    dol = b"SYNTHETIC-DOL"; (priv / "GameData/main.dol").write_bytes(dol)
    (priv / "Artwork/background.jpg").write_bytes(JPEG)
    man = {"game_id": "RENE8P", "entry_pc": 0x80003000,
           "function_count": 30000, "placeholder": False,
           "dol_sha256": hashlib.sha256(dol).hexdigest(),
           "generated_sha256": "b" * 64}
    (priv / "manifest.json").write_text(json.dumps(man))
    out = td / "out.ipa"
    r = subprocess.run([sys.executable, str(root / "inject_private.py"),
                        "--ipa", str(ipa), "--private-dir", str(priv),
                        "--out", str(out)], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    with zipfile.ZipFile(out) as z:
        names = z.namelist()
    assert "Payload/Test.app/GameData/main.dol" in names
    assert "Payload/Test.app/Artwork/background.jpg" in names
    assert "Payload/Test.app/PrivateManifest.json" in names
    # Refuse overwrite + refuse re-injection + refuse bad hash.
    r = subprocess.run([sys.executable, str(root / "inject_private.py"),
                        "--ipa", str(ipa), "--private-dir", str(priv),
                        "--out", str(out)], capture_output=True, text=True)
    assert r.returncode != 0
    out2 = td / "out2.ipa"
    r = subprocess.run([sys.executable, str(root / "inject_private.py"),
                        "--ipa", str(out), "--private-dir", str(priv),
                        "--out", str(out2)], capture_output=True, text=True)
    assert r.returncode != 0 and not out2.exists()
    man["dol_sha256"] = "a" * 64
    (priv / "manifest.json").write_text(json.dumps(man))
    r = subprocess.run([sys.executable, str(root / "inject_private.py"),
                        "--ipa", str(ipa), "--private-dir", str(priv),
                        "--out", str(out2)], capture_output=True, text=True)
    assert r.returncode != 0

# --- m24: make_manifest + prepare_private_build (synthetic) ---
with tempfile.TemporaryDirectory() as td:
    td = pathlib.Path(td)
    dol = bytearray(0x100); struct.pack_into(">I", dol, 0xE0, 0x80003000)
    (td / "main.dol").write_bytes(bytes(dol))
    gen = td / "generated"; gen.mkdir()
    (gen / "gen_000.cpp").write_text("// synthetic\n")
    (gen / "ppc_recomp.h").write_text("#pragma once\n")
    (gen / "ppc_regions.cpp").write_text("// synthetic\n")
    (gen / "generated_adapter.cpp").write_text(
        'static const GeneratedModule mod{"RENE8P", 0x80003000u, '
        '2, false, &RegisterAll};\n')
    (gen / "ppc_recomp.0.cpp").write_text("// synthetic\n")
    (gen / "functions.json").write_text("[]")  # must not enter spec
    (td / "functions.json").write_text(json.dumps([{"pc": 1}, {"pc": 2}]))
    man_out = td / "priv/manifest.json"
    cmd = [sys.executable, str(root / "make_manifest.py"),
           "--dol", str(td / "main.dol"), "--generated-dir", str(gen),
           "--functions-json", str(td / "functions.json"),
           "--out", str(man_out)]
    r = subprocess.run(cmd, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    assert "synthetic" not in r.stdout  # contents never printed
    man = json.loads(man_out.read_text())
    assert man["entry_pc"] == 0x80003000 and man["function_count"] == 2
    assert man["placeholder"] is False and len(man["dol_sha256"]) == 64
    assert len(man["generated_sha256"]) == 64
    r = subprocess.run(cmd, capture_output=True, text=True)  # overwrite
    assert r.returncode != 0
    cmd2 = cmd[:-1] + [str(td / "m2.json")] + ["--function-count", "3"]
    r = subprocess.run(cmd2, capture_output=True, text=True)  # mismatch
    assert r.returncode != 0
    # Hash changes when a generated file changes.
    (gen / "gen_000.cpp").write_text("// synthetic v2\n")
    r = subprocess.run(cmd + ["--force"], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    man2 = json.loads(man_out.read_text())
    assert man2["generated_sha256"] != man["generated_sha256"]
    # prepare_private_build: spec swaps placeholder for generated dir.
    spec_out = td / "project.private.yml"
    r = subprocess.run([sys.executable,
                        str(root / "prepare_private_build.py"),
                        "--generated-dir", str(gen),
                        "--manifest", str(man_out),
                        "--out", str(spec_out)],
                       capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    spec = spec_out.read_text()
    assert "generated_placeholder" not in spec and "generated" in spec
    # m41: explicit .cpp sources only + generated header path;
    # functions.json/headers never become app resources.
    assert "generated_adapter.cpp" in spec
    assert "ppc_recomp.0.cpp" in spec and "functions.json" not in spec
    assert "HEADER_SEARCH_PATHS" in spec
    # Missing adapter + placeholder manifest refuse.
    (gen / "generated_adapter.cpp").unlink()
    r = subprocess.run([sys.executable,
                        str(root / "prepare_private_build.py"),
                        "--generated-dir", str(gen),
                        "--manifest", str(man_out),
                        "--out", str(td / "p2.yml")],
                       capture_output=True, text=True)
    assert r.returncode != 0
print("test_tools ok")

# --- m25/m29: generate_adapter, upstream layout (synthetic, compiles) ---
# Mirrors yunophilia/BlackKnightRecomp tools/recomp.py output shape
# (public GPL source, concepts only): PPC_GEN_FUNC(fn_<PC>) in
# namespace ppc, fn_X_impl + ovr_* for an overridden function,
# rene8p/ppc_func_mapping.cpp FuncMappings authoritative,
# rene8p/ppc_symbols.h SYM_* defines, analyze.py functions.json
# [{start,end,name}]. No game/generated data.
with tempfile.TemporaryDirectory() as td:
    td = pathlib.Path(td)
    gen = td / "generated"; (gen / "rene8p").mkdir(parents=True)
    (gen / "ppc_context.h").write_text(
        "#pragma once\n#include <cstdint>\n"
        "union PPCFPR { struct { union { double f64; uint64_t u64; };"
        " double ps1; }; };\n"
        "struct PPCContext { uint32_t r[32]{}; PPCFPR f[32]{};"
        " uint32_t lr=0, ctr=0; uint8_t cr[32]{};"
        " uint8_t xer_so=0,xer_ov=0,xer_ca=0,xer_bc=0; };\n"
        "#define PPC_GEN_FUNC(x) void x(PPCContext& ctx, uint8_t* base)\n"
        "#define PPC_EXTERN_FUNC(x) extern \"C\" void x(PPCContext& ctx, uint8_t* base)\n"
        "#define PPC_FORCEINLINE inline\n"
        "#define PPC_FUNC_PROLOGUE() uint32_t ea; (void)ea\n")
    (gen / "ppc_recomp.h").write_text(
        '#pragma once\n#include "ppc_context.h"\n'
        "PPC_EXTERN_FUNC(ovr_SyntheticOverride);\n"
        "namespace ppc {\n"
        "PPC_GEN_FUNC(fn_80006124);\n"
        "PPC_GEN_FUNC(fn_80004000_impl); "
        "PPC_FORCEINLINE PPC_GEN_FUNC(fn_80004000) "
        "{ ovr_SyntheticOverride(ctx, base); }\n"
        "PPC_GEN_FUNC(fn_80005000);\n"
        "}  // namespace ppc\n")
    (gen / "ppc_recomp.0.cpp").write_text(
        '#include "ppc_recomp.h"\nnamespace ppc {\n'
        "PPC_GEN_FUNC(fn_80006124) { PPC_FUNC_PROLOGUE();"
        " ctx.r[3]=1; ctx.f[1].f64=2.5; ctx.cr[0]=1; ctx.xer_ca=1; }\n"
        "PPC_GEN_FUNC(fn_80004000_impl) { PPC_FUNC_PROLOGUE();"
        " ctx.r[4]=9; }\n"
        "PPC_GEN_FUNC(fn_80005000) { PPC_FUNC_PROLOGUE();"
        " ctx.r[5]=base?7:0; }\n"
        "}  // namespace ppc\n")
    (gen / "ovr.cpp").write_text(
        '#include "ppc_context.h"\n'
        'extern "C" void ovr_SyntheticOverride(PPCContext& ctx,'
        " uint8_t*) { ctx.r[4]=0xAA; }\n")
    (gen / "rene8p/ppc_func_mapping.cpp").write_text(
        '#include "ppc_recomp.h"\nnamespace rene8p {\n'
        "using namespace ppc;\n"
        "static const PPCFuncMapping FuncMappings[] = {\n"
        "\t{ 0x80006124, fn_80006124 },\n"
        "\t{ 0x80004000, fn_80004000 },\n"
        "\t{ 0x80005000, fn_80005000 },\n"
        "\t{ 0, nullptr }\n};\n}  // namespace rene8p\n")
    (gen / "rene8p/ppc_symbols.h").write_text(
        "#pragma once\n// Known symbol addresses\n"
        "#define SYM_SyntheticEntry 0x80006124\n"
        "#define SYM_SyntheticOther 0x80005000\n")
    (td / "functions.json").write_text(json.dumps(
        [{"start": 0x80006124, "end": 0x80006140, "name": "SyntheticEntry"},
         {"start": 0x80004000, "end": 0x80004020},
         {"start": 0x80005000, "end": 0x80005020, "name": "SyntheticOther"}]))
    man = {"game_id": "RENE8P", "entry_pc": 0x80006124,
           "function_count": 3, "placeholder": False,
           "dol_sha256": "a" * 64, "generated_sha256": "b" * 64}
    (td / "manifest.json").write_text(json.dumps(man))
    cmd = [sys.executable, str(root / "generate_adapter.py"),
           "--generated-dir", str(gen),
           "--functions-json", str(td / "functions.json"),
           "--manifest", str(td / "manifest.json"),
           "--report", str(td / "report.json")]
    r = subprocess.run(cmd, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    assert "SyntheticEntry" not in r.stdout  # symbol names stay local
    rep = json.loads((td / "report.json").read_text())
    assert rep["functions"] == 3 and rep["ctx_type"] == "PPCContext"
    assert rep["kinds"] == {"ctx_base": 3} and rep["source"] == "mapping"
    assert rep["mapping_entries"] == 3 and rep["symbols"] == 2
    assert rep["symbols_in_mapping"] == 2 and rep["impls"] == 1
    assert rep["overrides"] == 1 and rep["unrecognised"] == 0
    assert rep["functions_json_starts"] == 3
    assert rep["functions_json_in_mapping"] == 3
    assert rep["decl_header"] == "ppc_recomp.h"
    adapter = (gen / "generated_adapter.cpp").read_text()
    assert "::ppc::fn_80006124" in adapter and "28819" not in adapter
    assert "fn_80004000_impl" not in adapter  # original not registered
    r = subprocess.run(cmd, capture_output=True, text=True)  # overwrite
    assert r.returncode != 0
    man["function_count"] = 28819  # count mismatch vs manifest refuses
    (td / "manifest.json").write_text(json.dumps(man))
    r = subprocess.run(cmd + ["--force"], capture_output=True, text=True)
    assert r.returncode != 0 and "28819" in r.stderr
    # Emitted adapter compiles + links + runs against the upstream
    # PPCContext shape (f64 union, cr byte-per-bit, split xer, no pc).
    import shutil
    cxx = shutil.which("g++") or shutil.which("c++")
    if cxx:
        man["function_count"] = 3
        (td / "manifest.json").write_text(json.dumps(man))
        r = subprocess.run(cmd + ["--force"], capture_output=True, text=True)
        assert r.returncode == 0, r.stderr
        main = td / "main.cpp"
        main.write_text(
            '#include "cpu/generated_link.h"\n#include "cpu/ppc_context_bridge.h"\n#include "cpu/upstream_hooks.h"\n#include <cassert>\n'
            "int main(){ const bkr::GeneratedModule& m="
            "bkr::GeneratedModuleInfo(); assert(!m.placeholder);"
            "assert(m.function_count==3 && m.entry_pc==0x80006124);"
            "bkr::DispatchTable t; bkr::BuildDispatch(m,t);"
            "assert(t.size()==3 && t.duplicates()==0);"
            "uint8_t arena[16]={}; bkr::SetGuestBase(arena);"
            "bkr::CpuContext c; c.pc=0x80006124; c.lr=0x80004000;"
            "assert(t.Call(c) && c.gpr[3]==1 && c.fpr[1]==2.5);"
            "assert(c.cr==0x80000000u && c.xer==(1u<<29));"
            "c.pc=0x80004000; assert(t.Call(c) && c.gpr[4]==0xAA);"
            "c.pc=0x80005000; assert(t.Call(c) && c.gpr[5]==7);"
            "assert(bkr::PpcFuncCount()==3);"
            "return 0; }\n")
        exe = td / "adapter_test"
        # upstream_hooks.cpp calls bkr::FiberInit/FiberSwitch. Its
        # weak declarations resolve to null on ELF, but Mach-O
        # (Codemagic macOS arm64) still requires the symbols at link
        # time, so link the real fiber backend here exactly like
        # CMake/project.yml do: fiber.cpp always (ucontext/stub on
        # non-ARM64 hosts), plus the AAPCS64 asm fiber.cpp calls
        # into (bkr_fiber_switch/trampoline) on arm64/aarch64.
        import platform
        runtime = root.parent / "runtime"
        fiber_sources = [str(runtime / "platform/ios/fiber.cpp")]
        if platform.machine().lower() in ("arm64", "aarch64"):
            fiber_sources.append(
                str(runtime / "platform/ios/fiber_arm64.S"))
        r = subprocess.run(
            [cxx, "-std=c++17", "-I", str(runtime),
             "-I", str(gen), str(main),
             str(gen / "generated_adapter.cpp"),
             str(gen / "ppc_recomp.0.cpp"), str(gen / "ovr.cpp"),
             str(runtime / "cpu/upstream_hooks.cpp"),
             *fiber_sources,
             "-o", str(exe)], capture_output=True, text=True)
        assert r.returncode == 0, r.stderr
        r = subprocess.run([str(exe)], capture_output=True, text=True)
        assert r.returncode == 0, r.stderr
    # Missing mapping host declaration refuses (count only).
    (gen / "ppc_recomp.h").write_text(
        '#pragma once\n#include "ppc_context.h"\nnamespace ppc {\n'
        "PPC_GEN_FUNC(fn_80006124);\n}  // namespace ppc\n")
    (gen / "ppc_recomp.0.cpp").write_text(
        '#include "ppc_recomp.h"\nnamespace ppc {\n'
        "PPC_GEN_FUNC(fn_80006124) { ctx.r[3]=1; }\n"
        "}  // namespace ppc\n")
    r = subprocess.run(cmd + ["--force"], capture_output=True, text=True)
    assert r.returncode != 0 and "no PPC_GEN_FUNC" in r.stderr

# Legacy discovery fallback (no mapping file) still works.
with tempfile.TemporaryDirectory() as td:
    td = pathlib.Path(td)
    gen = td / "generated"; gen.mkdir()
    (gen / "ppc_recomp.h").write_text(
        "#pragma once\n#include <cstdint>\n"
        "struct PPCContext { uint32_t r[32]{}; double f[32]{}; "
        "uint32_t pc=0,lr=0,ctr=0,cr=0,xer=0; };\n"
        "void func_80006124(PPCContext& ctx);\n"
        "void NamedEntry(PPCContext& ctx, uint8_t* base);\n")
    (td / "functions.json").write_text(json.dumps(
        [{"pc": 0x80006124, "name": "func_80006124"},
         {"pc": 0x80005000, "name": "NamedEntry"}]))
    r = subprocess.run(
        [sys.executable, str(root / "generate_adapter.py"),
         "--generated-dir", str(gen),
         "--functions-json", str(td / "functions.json"),
         "--report", str(td / "report.json")],
        capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    rep = json.loads((td / "report.json").read_text())
    assert rep["functions"] == 2 and rep["source"] == "discovery"
    assert rep["kinds"] == {"ctx": 1, "ctx_base": 1}
print("test_tools adapter ok")

# --- m31: verify_injection + private-build spec refusals ---
with tempfile.TemporaryDirectory() as td:
    td = pathlib.Path(td)
    # Reuse injection flow to make a valid private IPA, then verify.
    ipa = td / "clean.ipa"
    with zipfile.ZipFile(ipa, "w") as z:
        z.writestr("Payload/Test.app/Test", ARM64_EXE)
        import plistlib as _pl
        z.writestr("Payload/Test.app/Info.plist", _pl.dumps(
            {"CFBundleIdentifier": "com.gabe.blackknightrecomp",
             "CFBundleExecutable": "Test"}))
    priv = td / "priv"; (priv / "GameData").mkdir(parents=True)
    (priv / "Artwork").mkdir()
    dol = b"SYNTHETIC-DOL"; (priv / "GameData/main.dol").write_bytes(dol)
    (priv / "Artwork/background.jpg").write_bytes(JPEG)
    (priv / "Artwork/icon.png").write_bytes(MEDIEVAL_PNG)
    man = {"game_id": "RENE8P", "entry_pc": 0x80006124,
           "function_count": 28819, "placeholder": False,
           "dol_sha256": hashlib.sha256(dol).hexdigest(),
           "generated_sha256": "b" * 64}
    (priv / "manifest.json").write_text(json.dumps(man))
    out = td / "private.ipa"
    r = subprocess.run([sys.executable, str(root / "inject_private.py"),
                        "--ipa", str(ipa), "--private-dir", str(priv),
                        "--out", str(out)], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    cmd = [sys.executable, str(root / "verify_injection.py"),
           "--ipa", str(out), "--manifest", str(priv / "manifest.json"),
           "--expect-functions", "28819", "--json"]
    r = subprocess.run(cmd, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr + r.stdout
    diag = json.loads(r.stdout)
    assert diag["ok"] and diag["function_count"] == 28819
    assert diag["gamedata_files"] == 1 and diag["artwork"] is True
    assert diag["artwork_icon"] is True and diag["icon_files"]
    assert "SYNTHETIC" not in r.stdout
    # Clean (uninjected) IPA and wrong expected count refuse.
    r = subprocess.run(cmd[:3] + [str(ipa)] + cmd[4:],
                       capture_output=True, text=True)
    assert r.returncode != 0
    r = subprocess.run(cmd[:-3] + ["--expect-functions", "3", "--json"],
                       capture_output=True, text=True)
    assert r.returncode != 0 and json.loads(r.stdout)["errors"]
    # prepare_private_build: missing ppc_regions / stray shim shadow.
    gen = td / "generated"; gen.mkdir()
    (gen / "generated_adapter.cpp").write_text(
        'static const GeneratedModule mod{"RENE8P", 0x80006124u, '
        '28819, false, &RegisterAll};\n')
    (gen / "ppc_recomp.0.cpp").write_text("// synthetic\n")
    (gen / "ppc_recomp.h").write_text("#pragma once\n")
    spec = [sys.executable, str(root / "prepare_private_build.py"),
            "--generated-dir", str(gen),
            "--manifest", str(priv / "manifest.json"),
            "--out", str(td / "p.yml")]
    r = subprocess.run(spec, capture_output=True, text=True)
    assert r.returncode != 0 and "ppc_regions" in r.stderr
    (gen / "ppc_regions.cpp").write_text("// synthetic\n")
    (gen / "ppc_context.h").write_text("#pragma once\n")
    r = subprocess.run(spec, capture_output=True, text=True)
    assert r.returncode != 0 and "shadow" in r.stderr
    (gen / "ppc_context.h").unlink()
    r = subprocess.run(spec, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
print("test_tools verify/private ok")

# --- final pass: white/missing icon refusal, canonical artwork ---
with tempfile.TemporaryDirectory() as td:
    td = pathlib.Path(td)
    import plistlib as _pl
    def clean_ipa(path, with_icon=True):
        with zipfile.ZipFile(path, "w") as z:
            z.writestr("Payload/Test.app/Test", ARM64_EXE)
            z.writestr("Payload/Test.app/Info.plist", _pl.dumps(
                {"CFBundleIdentifier": "com.gabe.blackknightrecomp",
                 "CFBundleExecutable": "Test",
                 "CFBundleIcons": {"CFBundlePrimaryIcon": {
                     "CFBundleIconFiles": ["AppIcon60x60"],
                     "CFBundleIconName": "AppIcon"}}}))
            if with_icon:
                z.writestr("Payload/Test.app/AppIcon60x60@2x.png",
                           MEDIEVAL_PNG)
                z.writestr("Payload/Test.app/AppIcon60x60@3x.png",
                           MEDIEVAL_PNG)
    def make_priv(name, icon=None, bg_name="Background.JPG",
                  extra=None):
        priv = td / name; (priv / "GameData").mkdir(parents=True)
        (priv / "Artwork").mkdir()
        dol = b"SYNTHETIC-DOL"
        (priv / "GameData/main.dol").write_bytes(dol)
        if bg_name:
            (priv / "Artwork" / bg_name).write_bytes(JPEG)
        if icon is not None:
            (priv / "Artwork/icon.png").write_bytes(icon)
        if extra:
            (priv / extra).write_bytes(b"x")
        man = {"game_id": "RENE8P", "entry_pc": 0x80006124,
               "function_count": 28819, "placeholder": False,
               "dol_sha256": hashlib.sha256(dol).hexdigest(),
               "generated_sha256": "b" * 64}
        (priv / "manifest.json").write_text(json.dumps(man))
        return priv
    def run(tool, *args):
        return subprocess.run([sys.executable, str(root / tool), *args],
                              capture_output=True, text=True)
    clean = td / "clean.ipa"; clean_ipa(clean)
    # Canonicalisation: Background.JPG -> Artwork/background.jpg,
    # Gabe icon swaps loose AppIcons + plist drops catalog name.
    priv = make_priv("priv1", icon=MEDIEVAL_PNG)
    out = td / "out1.ipa"
    r = run("inject_private.py", "--ipa", str(clean),
            "--private-dir", str(priv), "--out", str(out))
    assert r.returncode == 0, r.stderr
    with zipfile.ZipFile(out) as z:
        names = z.namelist()
        plist = _pl.loads(z.read("Payload/Test.app/Info.plist"))
    assert "Payload/Test.app/Artwork/background.jpg" in names
    assert "Payload/Test.app/Artwork/Background.JPG" not in names
    assert "CFBundleIconName" not in plist["CFBundleIcons"]["CFBundlePrimaryIcon"]
    r = run("verify_injection.py", "--ipa", str(out), "--json")
    assert r.returncode == 0, r.stdout + r.stderr
    assert json.loads(r.stdout)["executable_arm64"] is True
    # White Gabe icon refused at injection, no output left behind.
    priv = make_priv("priv2", icon=WHITE_PNG)
    out2 = td / "out2.ipa"
    r = run("inject_private.py", "--ipa", str(clean),
            "--private-dir", str(priv), "--out", str(out2))
    assert r.returncode != 0 and "white" in r.stderr and not out2.exists()
    # Disc image in GameData refused.
    priv = make_priv("priv3", extra="GameData/game.iso")
    r = run("inject_private.py", "--ipa", str(clean),
            "--private-dir", str(priv), "--out", str(td / "out3.ipa"))
    assert r.returncode != 0 and "disc image" in r.stderr
    # Verify refuses white loose icon and missing icon outright.
    for name, icon in (("white", WHITE_PNG), ("missing", None)):
        bad = td / f"{name}.ipa"
        with zipfile.ZipFile(out) as zin, \
                zipfile.ZipFile(bad, "w") as zout:
            for item in zin.infolist():
                if "AppIcon60x60" in item.filename:
                    if icon is not None:
                        zout.writestr(item.filename, icon)
                    continue
                zout.writestr(item, zin.read(item.filename))
        r = run("verify_injection.py", "--ipa", str(bad), "--json")
        assert r.returncode != 0, name
        assert any("white" in e or "icon" in e.lower()
                   for e in json.loads(r.stdout)["errors"]), name
print("test_tools icon/canonical ok")

# --- m45: icon falls back to background; generated dylib route ---
with tempfile.TemporaryDirectory() as td:
    td = pathlib.Path(td)
    import plistlib as _pl
    clean = td / "clean.ipa"
    with zipfile.ZipFile(clean, "w") as z:
        z.writestr("Payload/Test.app/Test", ARM64_EXE)
        z.writestr("Payload/Test.app/Info.plist", _pl.dumps(
            {"CFBundleIdentifier": "com.gabe.blackknightrecomp",
             "CFBundleExecutable": "Test"}))
        z.writestr("Payload/Test.app/AppIcon60x60@2x.png", MEDIEVAL_PNG)
    def make_priv(name, with_dylib=False):
        priv = td / name; (priv / "GameData").mkdir(parents=True)
        (priv / "Artwork").mkdir()
        dol = b"SYNTHETIC-DOL"
        (priv / "GameData/main.dol").write_bytes(dol)
        # Background only, NO icon.jpg (Gabe's actual layout).
        (priv / "Artwork/background.jpg").write_bytes(JPEG)
        if with_dylib:
            (priv / "Generated").mkdir()
            (priv / "Generated/BlackKnightGenerated.dylib").write_bytes(
                ARM64_DYLIB)  # arm64 MH_DYLIB, iOS platform
        man = {"game_id": "RENE8P", "entry_pc": 0x80006124,
               "function_count": 28819, "placeholder": False,
               "dol_sha256": hashlib.sha256(dol).hexdigest(),
               "generated_sha256": "b" * 64}
        (priv / "manifest.json").write_text(json.dumps(man))
        return priv
    def run(tool, *args):
        return subprocess.run([sys.executable, str(root / tool), *args],
                              capture_output=True, text=True)
    # Background becomes the icon automatically.
    priv = make_priv("priv-bg-icon", with_dylib=True)
    out = td / "out-bg.ipa"
    r = run("inject_private.py", "--ipa", str(clean),
            "--private-dir", str(priv), "--out", str(out))
    assert r.returncode == 0, r.stderr
    assert "icon=yours (from background)" in r.stdout, r.stdout
    with zipfile.ZipFile(out) as z:
        names = z.namelist()
    assert "Payload/Test.app/Artwork/icon.jpg" in names
    assert "Payload/Test.app/AppIcon60x60@2x.png" in names
    assert ("Payload/Test.app/Frameworks/"
            "BlackKnightGenerated.dylib") in names
    r = run("verify_injection.py", "--ipa", str(out), "--json")
    assert r.returncode == 0, r.stdout + r.stderr
    diag = json.loads(r.stdout)
    assert diag["artwork_icon"] is True
    assert diag["generated_dylib"] is True
    # Dry-run cross-compile script: commands, no execution.
    gen = td / "generated"; gen.mkdir()
    (gen / "ppc_recomp.0.cpp").write_text("// synthetic\n")
    (gen / "ppc_regions.cpp").write_text("// synthetic\n")
    adapter = td / "generated_adapter.cpp"
    adapter.write_text(
        "// synthetic\nconst GeneratedModule& "
        "GeneratedModuleInfo();\n")
    r = run("build_generated_dylib.py", "--generated-dir", str(gen),
            "--adapter", str(adapter),
            "--out", str(td / "BlackKnightGenerated.dylib"),
            "--dry-run", "--allow-missing-tools")
    assert r.returncode == 0, r.stderr
    assert "arm64-apple-ios15.0" in r.stdout
    assert "dynamic_lookup" in r.stdout
    assert "bkr_generated_module_info" in r.stdout
    # Missing regions refuses honestly.
    (gen / "ppc_regions.cpp").unlink()
    r = run("build_generated_dylib.py", "--generated-dir", str(gen),
            "--adapter", str(adapter),
            "--out", str(td / "BlackKnightGenerated.dylib"),
            "--dry-run", "--allow-missing-tools")
    assert r.returncode != 0 and "ppc_regions" in r.stderr
print("test_tools m45 icon/dylib ok")


# --- m46: route-(b) hardening: auto-locate, dry-run validation,
# require-dylib gates, Mach-O platform/filetype/export refusal ---
with tempfile.TemporaryDirectory() as td:
    td = pathlib.Path(td)
    import plistlib as _pl
    clean = td / "clean.ipa"
    with zipfile.ZipFile(clean, "w") as z:
        z.writestr("Payload/Test.app/Test", ARM64_EXE)
        z.writestr("Payload/Test.app/Info.plist", _pl.dumps(
            {"CFBundleIdentifier": "com.gabe.blackknightrecomp",
             "CFBundleExecutable": "Test"}))
        z.writestr("Payload/Test.app/AppIcon60x60@2x.png", MEDIEVAL_PNG)
    def run(tool, *args, env=None):
        import os as _os
        e = dict(_os.environ); e.update(env or {})
        return subprocess.run([sys.executable, str(root / tool), *args],
                              capture_output=True, text=True, env=e)
    # Gabe's Downloads layout, no explicit paths at all.
    dl = td / "Downloads"
    # Gabe's real layout: TUs + regions + adapter in generated/,
    # rene8p/ holds only the mapping table (first dry-run failed
    # auto-locating rene8p and finding no ppc_recomp*.cpp).
    gen = dl / "BlackKnightRecomp-upstream/generated"
    (gen / "rene8p").mkdir(parents=True)
    (gen / "ppc_recomp.0.cpp").write_text("// synthetic\n")
    (gen / "ppc_recomp.1.cpp").write_text("// synthetic\n")
    (gen / "ppc_regions.cpp").write_text("// synthetic\n")
    (gen / "rene8p/ppc_func_mapping.cpp").write_text("// mapping\n")
    (gen / "rene8p/ppc_symbols.h").write_text("// symbols\n")
    priv = dl / "BlackKnight-PrivateInject"
    (priv / "GameData").mkdir(parents=True)
    (priv / "Artwork").mkdir()
    dol = b"SYNTHETIC-DOL"
    (priv / "GameData/main.dol").write_bytes(dol)
    (priv / "Artwork/background.jpg").write_bytes(JPEG)
    man = {"game_id": "RENE8P", "entry_pc": 0x80006124,
           "function_count": 28819, "placeholder": False,
           "dol_sha256": hashlib.sha256(dol).hexdigest(),
           "generated_sha256": "b" * 64}
    (priv / "manifest.json").write_text(json.dumps(man))
    (gen / "generated_adapter.cpp").write_text(
        'static const GeneratedModule mod{"RENE8P", 0x80006124u, '
        '28819, false, &RegisterAll};\n'
        'const GeneratedModule& GeneratedModuleInfo() { return mod; }\n')
    env = {"BKR_DOWNLOADS": str(dl)}
    r = run("build_generated_dylib.py", "--dry-run",
            "--allow-missing-tools", env=env)
    assert r.returncode == 0, r.stdout + r.stderr
    assert "generated" in r.stdout and "28819 functions" in r.stdout
    assert "(2 TUs)" in r.stdout, r.stdout
    # Explicitly pointing at rene8p walks up to generated/.
    r = run("build_generated_dylib.py", "--dry-run",
            "--allow-missing-tools",
            "--generated-dir", str(gen / "rene8p"), env=env)
    assert r.returncode == 0, r.stdout + r.stderr
    assert "using parent" in r.stdout
    assert "BlackKnight-PrivateInject" in r.stdout
    assert "arm64-apple-ios15.0" in r.stdout
    assert "-nostdinc++" in r.stdout and "freestanding" in r.stdout
    assert "no libc++ needed" in r.stdout
    # Stale adapter (wrong count) refuses in dry-run, plainly.
    (gen / "generated_adapter.cpp").write_text(
        'static const GeneratedModule mod{"RENE8P", 0x80006124u, '
        '123, false, &RegisterAll};\n'
        'const GeneratedModule& GeneratedModuleInfo() { return mod; }\n')
    r = run("build_generated_dylib.py", "--dry-run",
            "--allow-missing-tools", env=env)
    assert r.returncode != 0 and "stale adapter" in r.stderr
    (gen / "generated_adapter.cpp").write_text(
        'static const GeneratedModule mod{"RENE8P", 0x80006124u, '
        '28819, false, &RegisterAll};\n'
        'const GeneratedModule& GeneratedModuleInfo() { return mod; }\n')
    # Inject without dylib: warns loudly; --require-dylib refuses.
    out = td / "out.ipa"
    r = run("inject_private.py", "--ipa", str(clean),
            "--private-dir", str(priv), "--out", str(out),
            "--require-dylib")
    assert r.returncode != 0 and "build_generated_dylib" in r.stderr
    assert not out.exists()
    r = run("inject_private.py", "--ipa", str(clean),
            "--private-dir", str(priv), "--out", str(out))
    assert r.returncode == 0, r.stderr
    assert "Can't boot yet" in r.stderr
    assert "generated_dylib=NO" in r.stdout
    r = run("verify_injection.py", "--ipa", str(out), "--json",
            "--require-dylib")
    assert r.returncode != 0
    diag = json.loads(r.stdout)
    assert diag["generated_dylib"] is False
    assert diag["generated_dylib_usable"] is False
    # Bad dylibs refused at inject: macOS platform, MH_EXECUTE,
    # missing export. Good dylib passes require gates both sides.
    (priv / "Generated").mkdir(exist_ok=True)
    for name, blob, needle in (
            ("macos", make_dylib(platform=1), "not iOS"),
            ("exec", make_dylib(filetype=2), "MH_DYLIB"),
            ("noexport", make_dylib(export=False), "export missing"),
            ("stringonly", make_dylib(export=False, string_only=True), "export missing")):
        (priv / "Generated/BlackKnightGenerated.dylib").write_bytes(blob)
        bad = td / f"out-{name}.ipa"
        r = run("inject_private.py", "--ipa", str(clean),
                "--private-dir", str(priv), "--out", str(bad),
                "--require-dylib")
        assert r.returncode != 0 and needle in r.stderr, (name, r.stderr)
        assert not bad.exists()
    (priv / "Generated/BlackKnightGenerated.dylib").write_bytes(
        ARM64_DYLIB)
    out2 = td / "out2.ipa"
    r = run("inject_private.py", "--ipa", str(clean),
            "--private-dir", str(priv), "--out", str(out2),
            "--require-dylib")
    assert r.returncode == 0, r.stderr
    assert "generated_dylib=yes" in r.stdout
    r = run("verify_injection.py", "--ipa", str(out2), "--json",
            "--require-dylib", "--expect-functions", "28819")
    assert r.returncode == 0, r.stdout + r.stderr
    diag = json.loads(r.stdout)
    assert diag["generated_dylib_usable"] is True
    assert diag["generated_dylib_bytes"] == len(ARM64_DYLIB)
print("test_tools m46 dylib-route ok")

# --- m46 freestanding shim compile proof (Gabe: 'cmath' not found
# on Windows LLVM). If clang exists, a synthetic generated TU +
# adapter must compile for arm64 iOS with -nostdinc++ and only
# the shim headers -- no libc++ anywhere.
import shutil as _sh
_clang = _sh.which("clang++") or _sh.which("clang")
if _clang:
    with tempfile.TemporaryDirectory() as td:
        td = pathlib.Path(td)
        (td / "ppc_recomp.h").write_text(
            '#pragma once\n#include "ppc_context.h"\n'
            'namespace ppc { PPC_GEN_FUNC(fn_80006124); }\n')
        (td / "ppc_recomp.0.cpp").write_text(
            '#include "ppc_recomp.h"\nnamespace ppc {\n'
            'PPC_GEN_FUNC(fn_80006124) { PPC_FUNC_PROLOGUE();\n'
            '  ctx.r[3] = (uint32_t)std::trunc(1.5);\n'
            '  ctx.f[1].f64 = std::sqrt(4.0) + std::ldexp(2.0, 3);\n'
            '  std::memset(&ctx.r[4], 0, 4);\n'
            '  st32(base, 0x80004000, ctx.r[3]); }\n'
            '}  // namespace ppc\n')
        (td / "generated_adapter.cpp").write_text(
            '#include "cpu/generated_link.h"\n'
            '#include "cpu/ppc_context_bridge.h"\n'
            '#include "ppc_recomp.h"\n'
            'extern "C" bool bkr_register_ppc_func(uint32_t, void*);\n'
            'namespace bkr {\nnamespace {\n'
            'void Thunk(CpuContext& c) { '
            'CallGeneratedCtxBase<PPCContext>'
            '(&::ppc::fn_80006124, c); }\n'
            'void RegisterAll(DispatchTable& t) {\n'
            '  t.Register(0x80006124u, &Thunk);\n'
            '  bkr_register_ppc_func(0x80006124u, (void*)&::ppc::fn_80006124); }\n'
            '}  // namespace\n'
            'const DispatchTable& GeneratedDispatch() {\n'
            '  static const DispatchTable table = [] {\n'
            '    DispatchTable t; RegisterAll(t); return t; }();\n'
            '  return table; }\n'
            'const GeneratedModule& GeneratedModuleInfo() {\n'
            '  static const GeneratedModule mod{"RENE8P", '
            '0x80006124u, 1, false, &RegisterAll};\n'
            '  return mod; }\n}  // namespace bkr\n')
        repo = root.parent
        for src in ("ppc_recomp.0.cpp", "generated_adapter.cpp"):
            r = subprocess.run(
                [_clang, "-x", "c++", "-target",
                 "arm64-apple-ios15.0", "-std=gnu++17", "-O2",
                 "-fno-exceptions", "-fno-rtti", "-nostdinc++",
                 f"-I{repo}/runtime/upstream_shim/freestanding",
                 f"-I{repo}/runtime/upstream_shim",
                 f"-I{repo}/runtime", f"-I{td}",
                 "-c", str(td / src), "-o", str(td / (src + ".o"))],
                capture_output=True, text=True)
            assert r.returncode == 0, (src, r.stderr)
            head = (td / (src + ".o")).read_bytes()[:8]
            assert head[:4] == b"\xcf\xfa\xed\xfe", src  # Mach-O 64
    print("test_tools m46 freestanding compile ok")
else:
    print("test_tools m46 freestanding compile skipped (no clang)")


# --- KartPad-comparison readability fixes: Windows case must not
# break exact iOS bundle lookup; case-colliding names refused;
# empty disc directories preserved for the synthesized FST.
with tempfile.TemporaryDirectory() as td:
    td = pathlib.Path(td)
    clean = td / "clean.ipa"
    with zipfile.ZipFile(clean, "w") as z:
        z.writestr("Payload/Test.app/Test", b"fake-exec")
        import plistlib as _pl1
        z.writestr("Payload/Test.app/Info.plist", _pl1.dumps(
            {"CFBundleIdentifier": "com.gabe.blackknightrecomp",
             "CFBundleExecutable": "Test"}))
    dol = b"SYNTHETIC-DOL"
    man = {"game_id": "RENE8P", "entry_pc": 0x80003000,
           "function_count": 30000, "placeholder": False,
           "dol_sha256": hashlib.sha256(dol).hexdigest(),
           "generated_sha256": "b" * 64}
    def make_priv(name, files):
        priv = td / name
        (priv / "GameData").mkdir(parents=True)
        (priv / "manifest.json").write_text(json.dumps(man))
        for rel, blob in files.items():
            q = priv / rel; q.parent.mkdir(parents=True, exist_ok=True)
            if blob is None:
                q.mkdir(parents=True, exist_ok=True)
            else:
                q.write_bytes(blob)
        return priv
    def run_inject(priv, out):
        return subprocess.run(
            [sys.executable, str(root / "inject_private.py"),
             "--ipa", str(clean), "--private-dir", str(priv),
             "--out", str(out)], capture_output=True, text=True)
    # MAIN.DOL + Files/ canonicalised to exact phone lookup names;
    # empty dir preserved; disc-file case below files/ kept.
    priv = make_priv("privcase", {
        "GameData/MAIN.DOL": dol,
        "GameData/Files/Sound/Test.BIN": b"12345678",
        "GameData/Files/EmptyDir": None})
    out = td / "case.ipa"; r = run_inject(priv, out)
    assert r.returncode == 0, r.stderr
    with zipfile.ZipFile(out) as z:
        names = z.namelist()
    assert "Payload/Test.app/GameData/main.dol" in names, names
    assert "Payload/Test.app/GameData/files/Sound/Test.BIN" in names
    assert "Payload/Test.app/GameData/files/EmptyDir/" in names
    # Case-colliding game files refused (APFS would drop one).
    priv = make_priv("privcollide", {
        "GameData/main.dol": dol,
        "GameData/files/Foo.bin": b"1",
        "GameData/files/foo.bin": b"2"})
    out = td / "collide.ipa"; r = run_inject(priv, out)
    if r.returncode == 0:
        # Case-insensitive host FS merged them into one file;
        # the collision cannot exist there. Verify still gates
        # a hand-built colliding IPA below.
        pass
    else:
        assert not out.exists()
    bad = td / "bad.ipa"
    with zipfile.ZipFile(bad, "w") as z:
        z.writestr("Payload/Test.app/Test", b"x")
        z.writestr("Payload/Test.app/GameData/files/Foo.bin", b"1")
        z.writestr("Payload/Test.app/GameData/files/foo.bin", b"2")
    r = subprocess.run([sys.executable,
                        str(root / "verify_injection.py"),
                        "--ipa", str(bad), "--json"],
                       capture_output=True, text=True)
    assert r.returncode != 0 and "case-colliding" in r.stdout, r.stdout
    print("test_tools kartpad-readability ok")
