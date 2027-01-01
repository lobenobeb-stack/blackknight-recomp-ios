#!/usr/bin/env python3
"""Verify a private injected IPA (milestone 31). GPL-2.0-only.

Runs locally after tools/inject_private.py, before SideStore.
Checks structure only -- prints counts/sizes/hash prefixes, never
file contents. Refuses (exit 1) on: not a zip, !=1 .app, missing
executable/Info.plist, missing GameData/main.dol or
PrivateManifest.json, manifest region/placeholder/entry/function
count invalid, main.dol sha256 != manifest dol_sha256, any ISO/
disc image inside the IPA (no ISO importer, no disc in bundle),
unsafe zip paths. Optional --manifest cross-checks the external
manifest.json against the embedded PrivateManifest.json, and
--expect-functions pins the count (28819 for Gabe's USA build).
--json emits machine-readable diagnostics for the boot checklist.
"""
import argparse, hashlib, json, pathlib, plistlib, sys, zipfile

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ipa", required=True)
    ap.add_argument("--manifest")
    ap.add_argument("--expect-functions", type=int)
    ap.add_argument("--json", action="store_true")
    a = ap.parse_args()
    diag = {"ipa": str(a.ipa), "ok": False, "errors": [], "warnings": []}
    def err(m): diag["errors"].append(m)
    ipa = pathlib.Path(a.ipa)
    if not ipa.is_file():
        err("IPA not found")
    else:
        diag["ipa_bytes"] = ipa.stat().st_size
        try:
            z = zipfile.ZipFile(ipa)
        except zipfile.BadZipFile:
            err("not a zip/IPA")
            z = None
        if z is not None:
            with z:
                names = z.namelist()
                diag["entries"] = len(names)
                for n in names:
                    parts = n.split("/")
                    if n.startswith("/") or ".." in parts:
                        err(f"unsafe zip path: {n}")
                    if n.lower().endswith((".iso", ".wbfs", ".rvz", ".wia",
                                            ".gcm", ".ciso")):
                        err(f"disc image inside IPA (forbidden): {n}")
                apps = sorted({n.split("/")[1] for n in names
                               if n.startswith("Payload/")
                               and n.count("/") >= 2
                               and n.split("/")[1].endswith(".app")})
                if len(apps) != 1:
                    err(f"expected one .app, found {apps}")
                else:
                    prefix = f"Payload/{apps[0]}/"
                    diag["app"] = apps[0]
                    game = [n for n in names
                            if n.startswith(prefix + "GameData/")
                            and not n.endswith("/")]
                    diag["gamedata_files"] = len(game)
                    diag["gamedata_bytes"] = sum(
                        z.getinfo(n).file_size for n in game)
                    diag["artwork"] = any(
                        n.startswith(prefix + "Artwork/background.")
                        for n in names)
                    if not diag["artwork"]:
                        diag["warnings"].append(
                            "no Artwork/background.* (gradient fallback)")
                    diag["artwork_icon"] = (
                        prefix + "Artwork/icon.png" in names)
                    diag["icon_files"] = [
                        n[len(prefix):] for n in names
                        if n.startswith(prefix + "AppIcon")
                        and n.endswith(".png")]
                    if not diag["icon_files"]:
                        err("no AppIcon*.png in bundle "
                            "(white home-screen icon)")
                    man = None
                    if prefix + "PrivateManifest.json" not in names:
                        err("PrivateManifest.json missing "
                            "(not an injected private IPA)")
                    else:
                        try:
                            man = json.loads(
                                z.read(prefix + "PrivateManifest.json"))
                        except Exception:
                            err("PrivateManifest.json is not valid JSON")
                    if man is not None:
                        diag["game_id"] = man.get("game_id")
                        diag["entry_pc"] = man.get("entry_pc")
                        diag["function_count"] = man.get("function_count")
                        diag["placeholder"] = man.get("placeholder")
                        if man.get("game_id") != "RENE8P":
                            err("game_id must be RENE8P")
                        if man.get("placeholder"):
                            err("placeholder build cannot boot")
                        fc = man.get("function_count")
                        if not isinstance(fc, int) or fc <= 0:
                            err("function_count missing/0")
                        elif a.expect_functions and fc != a.expect_functions:
                            err(f"function_count {fc} != expected "
                                f"{a.expect_functions}")
                        ep = man.get("entry_pc")
                        if not isinstance(ep, int) or not (
                                0x80000000 <= ep < 0x81800000) or ep & 3:
                            err(f"entry_pc implausible: {ep!r}")
                        for k in ("dol_sha256", "generated_sha256"):
                            v = man.get(k, "")
                            if len(v) != 64 or any(
                                    c not in "0123456789abcdef" for c in v):
                                err(f"{k} must be 64 lowercase hex")
                            else:
                                diag[k + "_prefix"] = v[:12]
                        if a.manifest:
                            ext = json.loads(
                                pathlib.Path(a.manifest).read_text())
                            for k in ("game_id", "entry_pc",
                                      "function_count", "dol_sha256",
                                      "generated_sha256", "placeholder"):
                                if ext.get(k) != man.get(k):
                                    err(f"embedded manifest {k} != "
                                        f"external manifest")
                    dol_name = prefix + "GameData/main.dol"
                    if dol_name not in names:
                        err("GameData/main.dol missing")
                    elif man is not None:
                        h = hashlib.sha256()
                        with z.open(dol_name) as f:
                            for chunk in iter(lambda: f.read(1 << 20), b""):
                                h.update(chunk)
                        diag["main_dol_bytes"] = z.getinfo(dol_name).file_size
                        if h.hexdigest() != man.get("dol_sha256"):
                            err("main.dol sha256 != manifest dol_sha256")
                    # Executable + Info.plist from the bundle root.
                    exe = None
                    if prefix + "Info.plist" not in names:
                        err("Info.plist missing")
                    else:
                        try:
                            plist = plistlib.loads(
                                z.read(prefix + "Info.plist"))
                            diag["bundle_id"] = plist.get(
                                "CFBundleIdentifier")
                            icons = (plist.get("CFBundleIcons", {})
                                     .get("CFBundlePrimaryIcon", {}))
                            diag["plist_icon_files"] = icons.get(
                                "CFBundleIconFiles", [])
                            diag["plist_icon_name"] = icons.get(
                                "CFBundleIconName")
                            if not diag["plist_icon_files"] and \
                                    not diag["plist_icon_name"]:
                                err("Info.plist has no CFBundleIcons "
                                    "(white home-screen icon)")
                            exe = plist.get("CFBundleExecutable")
                        except Exception:
                            err("Info.plist does not parse")
                    if exe:
                        diag["executable"] = exe
                        if prefix + exe not in names:
                            err(f"executable {exe} missing from bundle")
                        else:
                            diag["executable_bytes"] = z.getinfo(
                                prefix + exe).file_size
                            head = z.read(prefix + exe)[:4]
                            # Mach-O 64 / fat magics.
                            if head not in (b"\xcf\xfa\xed\xfe",
                                            b"\xca\xfe\xba\xbe",
                                            b"\xbe\xba\xfe\xca"):
                                diag["warnings"].append(
                                    "executable is not Mach-O "
                                    "(synthetic IPA?)")
    diag["ok"] = not diag["errors"]
    if a.json:
        print(json.dumps(diag, indent=2, sort_keys=True))
    else:
        for w in diag["warnings"]:
            print(f"WARN: {w}")
        for e in diag["errors"]:
            print(f"ERROR: {e}", file=sys.stderr)
        if diag["ok"]:
            print(f"OK private IPA verified: app={diag.get('app')} "
                  f"functions={diag.get('function_count')} "
                  f"entry=0x{diag.get('entry_pc', 0):08x} "
                  f"gamedata_files={diag.get('gamedata_files')} "
                  f"ipa_bytes={diag.get('ipa_bytes')} "
                  f"(contents not printed)")
    return 0 if diag["ok"] else 1

if __name__ == "__main__":
    raise SystemExit(main())
