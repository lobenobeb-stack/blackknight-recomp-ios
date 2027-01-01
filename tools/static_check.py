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
        chk(call in declared or any(d.startswith(call) for d in declared),
        f"{swift.name}: BKRBridge.{call} not declared")  # Swift-ified WithX:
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
# m28: adapter generator + play wiring present, no private adapter in repo
for tool in ("generate_adapter.py", "make_manifest.py",
             "prepare_private_build.py", "inject_private.py",
             "verify_injection.py", "private_build_mac.sh"):
    chk((root / "tools" / tool).exists(), f"tools/{tool} missing")
chk(not list(root.rglob("generated_adapter.cpp")),
    "generated_adapter.cpp must never be in repo (private)")
chk("GameController.framework" in yml, "project.yml GameController missing")
bridge_mm = (root / "ios/BlackKnightRecompIOS/BKRBridge.mm").read_text()
for sym in ("attachLayer", "tickPlayFrame", "setTouchA",
            "setControllerConnected", "RuntimeSession"):
    chk(sym in bridge_mm, f"BKRBridge.mm missing {sym}")
for hdr in ("runtime/cpu/ppc_context_bridge.h",
            "runtime/input/controller_pad.h",
            "runtime/ios/save_container.h",
            "runtime/upstream_shim/ppc_context.h",
            "runtime/cpu/upstream_hooks.h",
            "runtime/cpu/upstream_hooks.cpp",
            "docs/SIDESTORE_BOOT.md"):
    chk((root / hdr).exists(), f"{hdr} missing")
# m30/m31: shim-first header path + hooks in app target, no public
# CI private build, boot checklist present.
chk("upstream_shim" in yml and "upstream_hooks.cpp" in yml,
    "project.yml shim/hooks wiring missing")
for ci in (".github/workflows/ios.yml", "codemagic.yaml"):
    chk("private_build_mac" not in (root / ci).read_text(),
        f"{ci}: private build must never run in public CI")


# m32: icon/launcher/boot-panel regression guards (Gabe iPhone report:
# white icon, medieval launcher/background missing, silent Play fail).
chk((root / "ios/BlackKnightRecompIOS/Assets.xcassets/AppIcon.appiconset/AppIcon1024.png").exists(),
    "default medieval AppIcon1024 missing")
for icon in ("AppIcon60x60@2x.png", "AppIcon60x60@3x.png"):
    chk((root / "ios/BlackKnightRecompIOS" / icon).exists(),
        f"loose {icon} missing")
chk("ASSETCATALOG_COMPILER_APPICON_NAME" in yml,
    "project.yml app icon catalog not wired")
chk(bool(plist.get("CFBundleIcons")), "Info.plist CFBundleIcons missing (white icon)")
chk(plist.get("UILaunchScreen", {}).get("UIColorName") == "LaunchColor",
    "Info.plist launch screen must be crimson LaunchColor, not white")
launcher = (root / "ios/BlackKnightRecompIOS/LauncherView.swift").read_text()
for needle in ("loadInjectedArt", "Artwork/background.jpg",
               "Artwork/icon.png", "playDisc", "Standalone native",
               "bootBlocked", "playDetailSummary"):
    chk(needle in launcher, f"LauncherView missing {needle}")
chk("fileImporter" not in launcher and "documentPicker" not in launcher,
    "launcher must never import ISO/files")
inject = (root / "tools/inject_private.py").read_text()
chk("Artwork" in inject and "icon.png" in inject and "CFBundleIconFiles" in inject,
    "inject_private must swap in Gabe icon + patch plist")
if errs:
    print("STATIC CHECK FAILED:"); [print(" -", e) for e in errs]; sys.exit(1)
# m33: DOL loader + session guest-base wiring, bridge passes real bytes.
chk((root / "runtime/kernel/dol_loader.h").exists(), "dol_loader.h missing")
sess = (root / "runtime/kernel/runtime_session.h").read_text()
for needle in ("LoadDol", "SetGuestBase", "kDolLoadFailed"):
    chk(needle in sess, f"runtime_session missing {needle}")
chk("main.dol" in bridge_mm and "DolErrorName" in bridge_mm,
    "bridge must pass injected main.dol bytes to session")
print("static_check ok (m33)")
