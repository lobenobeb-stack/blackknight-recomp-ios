#!/usr/bin/env python3
"""Synthetic tests for inject_private.py (no game data)."""
import hashlib, json, pathlib, subprocess, sys, tempfile, zipfile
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
print("test_tools ok")
