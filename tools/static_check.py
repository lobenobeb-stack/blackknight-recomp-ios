#!/usr/bin/env python3
"""CI compile-risk static checks (m21), no Xcode needed: project.yml
sources exist, Swift<->bridge symbols match, Info.plist parses, no
ISO-importer UI, placeholder dispatch stays empty, private paths are
gitignored, CI still runs ctest + xcodebuild, brace balance."""
import pathlib, plistlib, re, sys
root = pathlib.Path(__file__).resolve().parent.parent
errs = []
def chk(cond, msg):
    if not cond: errs.append(msg)
yml = (root / "ios/project.yml").read_text()
for src in re.findall(r"- path: (\S+)", yml):
    if src.endswith((".swift", ".mm", ".cpp", ".c", ".S", ".plist")) or "/" in src:
        p = (root / "ios" / src).resolve()
        chk(p.exists(), f"project.yml source missing: {src}")
bridge_h = (root / "ios/BlackKnightRecompIOS/BKRBridge.h").read_text()
declared = set(re.findall(r"\+\s*\([^)]*\)\s*(\w+)", bridge_h))
for swift in (root / "ios/BlackKnightRecompIOS").glob("*.swift"):
    text = swift.read_text()
    for call in re.findall(r"BKRBridge\.(\w+)\(", text):
        chk(call in declared, f"{swift.name}: BKRBridge.{call} not declared")
    chk("documentPicker" not in text and "fileImporter" not in text,
        f"{swift.name}: ISO importer UI present (forbidden)")
    chk(text.count("{") == text.count("}"), f"{swift.name}: brace imbalance")
with open(root / "ios/BlackKnightRecompIOS/Info.plist", "rb") as f:
    plist = plistlib.load(f)
chk(bool(plist.get("CFBundleIdentifier") or plist.get("CFBundleName")),
    "Info.plist missing bundle keys")
gen = (root / "generated_placeholder/generated_dispatch.cpp").read_text()
chk("empty" in gen and "Register" not in gen,
    "placeholder dispatch must stay empty (no generated code in repo)")
ignore = (root / ".gitignore").read_text()
for pat in ("*.ipa", "*.iso", "*.dol", "GameData/", "generated/", "Artwork/", "project.private.yml", "manifest.json"):
    chk(pat in ignore, f".gitignore missing {pat}")
for ci in (".github/workflows/ios.yml", "codemagic.yaml"):
    text = (root / ci).read_text()
    chk("ctest" in text and "xcodebuild" in text, f"{ci}: ctest/xcodebuild missing")
    chk("static_check.py" in text, f"{ci}: static_check step missing")
for mm in list((root / "ios").rglob("*.mm")) + list((root / "runtime").rglob("*.mm")):
    text = mm.read_text()
    chk(text.count("{") == text.count("}"), f"{mm.name}: brace imbalance")
if errs:
    print("STATIC CHECK FAILED:"); [print(" -", e) for e in errs]; sys.exit(1)
print("static_check ok")
