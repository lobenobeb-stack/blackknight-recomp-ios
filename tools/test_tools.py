#!/usr/bin/env python3
"""Synthetic tests for inject_private.py (no game data)."""
import hashlib, json, pathlib, struct, subprocess, sys, tempfile, zipfile
root = pathlib.Path(__file__).resolve().parent
with tempfile.TemporaryDirectory() as td:
    td = pathlib.Path(td)
    ipa = td / "in.ipa"
    with zipfile.ZipFile(ipa, "w") as z:
        z.writestr("Payload/Test.app/Test", b"fake-exec")
        z.writestr("Payload/Test.app/Info.plist", b"plist")
    priv = td / "priv"; (priv / "GameData").mkdir(parents=True)
    (priv / "Artwork").mkdir()
    dol = b"SYNTHETIC-DOL"; (priv / "GameData/main.dol").write_bytes(dol)
    (priv / "Artwork/background.jpg").write_bytes(b"jpg")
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
    (gen / "generated_adapter.cpp").write_text("// synthetic adapter\n")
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
