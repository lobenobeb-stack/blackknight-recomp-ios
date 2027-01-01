#!/usr/bin/env python3
"""Local private injection (m20, icon swap m32): unsigned IPA + Gabe's private dir ->
private IPA. Runs only on Gabe's PC; uploads nothing. No ISO importer:
the app never picks files, GameData/Artwork are embedded here.
Private dir layout: GameData/main.dol (+files), optional
Artwork/background.jpg|png + icon.png, manifest.json {game_id, entry_pc,
function_count, dol_sha256, generated_sha256, placeholder:false}.
Refuses to overwrite, unsafe paths, wrong region, placeholder builds.
"""
import argparse, hashlib, json, pathlib, plistlib, sys, zipfile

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
        # Gabe's own icon (m32): Artwork/icon.png replaces the default
        # medieval AppIcon files and Info.plist is pointed at the
        # loose PNGs (dropping CFBundleIconName/Assets.car lookup),
        # so the home-screen icon is his, not white/default. Without
        # icon.png the bundled medieval icon stays.
        icon_p = priv / "Artwork" / "icon.png"
        icon_bytes = icon_p.read_bytes() if icon_p.is_file() else None
        if icon_bytes is not None and not icon_bytes.startswith(
                b"\x89PNG"):
            return fail("Artwork/icon.png is not a PNG")
        icon_names = ["AppIcon60x60@2x.png", "AppIcon60x60@3x.png",
                      "AppIcon76x76@2x.png", "AppIcon83.5x83.5@2x.png"]
        skip = set()
        patched_plist = None
        if icon_bytes is not None:
            skip = {prefix + n for n in icon_names}
            skip.add(prefix + "Info.plist")
            try:
                plist = plistlib.loads(zin.read(prefix + "Info.plist"))
                for key, files_ in (
                        ("CFBundleIcons", ["AppIcon60x60"]),
                        ("CFBundleIcons~ipad",
                         ["AppIcon76x76", "AppIcon83.5x83.5"])):
                    plist[key] = {"CFBundlePrimaryIcon": {
                        "CFBundleIconFiles": files_}}
                patched_plist = plistlib.dumps(plist)
            except Exception:
                print("WARN: Info.plist unparseable; icon files "
                      "written but plist not patched",
                      file=sys.stderr)
                skip.discard(prefix + "Info.plist")
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as zout:
            for item in zin.infolist():
                if item.filename in skip:
                    continue
                zout.writestr(item, zin.read(item.filename))
            if icon_bytes is not None:
                for n in icon_names:
                    zout.writestr(prefix + n, icon_bytes)
                if patched_plist is not None:
                    zout.writestr(prefix + "Info.plist", patched_plist)
            for p, rel in files:
                zout.write(p, prefix + rel)
            zout.writestr(prefix + "PrivateManifest.json",
                          json.dumps(man, sort_keys=True))
    with zipfile.ZipFile(out) as z:  # verify what we wrote
        names = z.namelist()
        assert prefix + "GameData/main.dol" in names
        assert prefix + "PrivateManifest.json" in names
    print(f"OK private IPA written: {out} ({len(files)} private files, "
          f"icon={'yours' if icon_bytes else 'default medieval'}, "
          f"contents not printed)")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
