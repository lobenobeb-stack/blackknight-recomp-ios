#!/usr/bin/env python3
"""Local private injection (m20): unsigned IPA + Gabe's private dir ->
private IPA. Runs only on Gabe's PC; uploads nothing. No ISO importer:
the app never picks files, GameData/Artwork are embedded here.
Private dir layout: GameData/main.dol (+files), optional
Artwork/background.jpg|png, manifest.json {game_id, entry_pc,
function_count, dol_sha256, generated_sha256, placeholder:false}.
Refuses to overwrite, unsafe paths, wrong region, placeholder builds.
"""
import argparse, hashlib, json, pathlib, sys, zipfile

def fail(msg): print(f"ERROR: {msg}", file=sys.stderr); return 1

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ipa", required=True)
    ap.add_argument("--private-dir", required=True)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    ipa, priv, out = map(pathlib.Path, (a.ipa, a.private_dir, a.out))
    if out.exists(): return fail("output exists; refusing to overwrite")
    if not ipa.is_file(): return fail("IPA not found")
    dol = priv / "GameData" / "main.dol"
    man_p = priv / "manifest.json"
    if not dol.is_file(): return fail("GameData/main.dol missing")
    if not man_p.is_file(): return fail("manifest.json missing")
    man = json.loads(man_p.read_text())
    if man.get("game_id") != "RENE8P": return fail("game_id must be RENE8P")
    if man.get("placeholder"): return fail("placeholder build cannot boot")
    if not man.get("function_count"): return fail("function_count missing/0")
    digest = hashlib.sha256(dol.read_bytes()).hexdigest()
    if man.get("dol_sha256") != digest:
        return fail("dol_sha256 mismatch: manifest does not match main.dol")
    files = []
    for sub in ("GameData", "Artwork"):
        root = priv / sub
        if root.is_dir():
            for p in sorted(root.rglob("*")):
                if p.is_file():
                    rel = p.relative_to(priv).as_posix()
                    if ".." in rel.split("/"): return fail(f"unsafe path {rel}")
                    files.append((p, rel))
    with zipfile.ZipFile(ipa) as zin:
        names = zin.namelist()
        apps = sorted({n.split("/")[1] for n in names
                       if n.startswith("Payload/") and n.count("/") >= 2
                       and n.split("/")[1].endswith(".app")})
        if len(apps) != 1: return fail(f"expected one .app, found {apps}")
        prefix = f"Payload/{apps[0]}/"
        if any(n.startswith(prefix + "GameData/") for n in names):
            return fail("IPA already contains GameData; start from clean IPA")
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as zout:
            for item in zin.infolist():
                zout.writestr(item, zin.read(item.filename))
            for p, rel in files:
                zout.write(p, prefix + rel)
            zout.writestr(prefix + "PrivateManifest.json",
                          json.dumps(man, sort_keys=True))
    with zipfile.ZipFile(out) as z:  # verify what we wrote
        names = z.namelist()
        assert prefix + "GameData/main.dol" in names
        assert prefix + "PrivateManifest.json" in names
    print(f"OK private IPA written: {out} ({len(files)} private files, "
          f"contents not printed)")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
