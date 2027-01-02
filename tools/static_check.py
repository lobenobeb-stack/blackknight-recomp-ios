#!/usr/bin/env python3
"""CI compile-risk static checks (m21), no Xcode needed: project.yml
sources exist, Swift<->bridge symbols match, Info.plist parses, no
ISO-importer UI, placeholder dispatch stays empty, private paths are
gitignored, CI still runs ctest + xcodebuild, brace balance."""
import pathlib, re, plistlib, re, sys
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
# XcodeGen `info:` regenerates Info.plist and strips CFBundleIcons;
# the checked-in plist must be used verbatim via INFOPLIST_FILE.
chk("INFOPLIST_FILE: BlackKnightRecompIOS/Info.plist" in yml,
    "project.yml must set INFOPLIST_FILE to checked-in Info.plist")
chk('GENERATE_INFOPLIST_FILE: "NO"' in yml,
    "project.yml must disable generated Info.plist (strips CFBundleIcons)")
chk(not re.search(r"^    info:", yml, re.M),
    "project.yml XcodeGen info: block regenerates/strips Info.plist keys")
chk("ASSETCATALOG_COMPILER_APPICON_NAME: AppIcon" in yml,
    "project.yml must compile medieval AppIcon catalog")
_primary = (plist.get("CFBundleIcons", {}).get("CFBundlePrimaryIcon", {}))
chk(_primary.get("CFBundleIconFiles") == ["AppIcon60x60"]
    and _primary.get("CFBundleIconName") == "AppIcon",
    "Info.plist CFBundlePrimaryIcon must point at medieval AppIcon60x60/AppIcon")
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
chk("NS_ASSUME_NONNULL_BEGIN" in bridge_h and
    "NS_ASSUME_NONNULL_END" in bridge_h,
    "BKRBridge.h must declare nonnull returns (Swift String, not String?)")
bridge_mm = (root / "ios/BlackKnightRecompIOS/BKRBridge.mm").read_text()
for sym in ("attachLayer", "tickPlayFrame", "setTouchA",
            "setControllerConnected", "RuntimeSession"):
    chk(sym in bridge_mm, f"BKRBridge.mm missing {sym}")
# CI verify greps the executable for the launcher marker. The SwiftUI
# "BLACK KNIGHT" literal is a short Swift string (immediate-encoded,
# never contiguous bytes), so the marker must be a referenced C string
# in the bridge or verify fails on a correct build.
chk('kBKRMedievalLauncherMarker[] =\n    "BLACK KNIGHT medieval launcher -- Standalone native port"'
    in bridge_mm and bridge_mm.count("kBKRMedievalLauncherMarker") >= 2,
    "BKRBridge.mm launcher marker missing/unreferenced (CI grep)")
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
               "Artwork/icon.png", "Artwork/icon.jpg", "playDisc",
               "Standalone native", "bootBlocked", "blockedMessage",
               "fpsText"):
    chk(needle in launcher, f"LauncherView missing {needle}")
chk("fileImporter" not in launcher and "documentPicker" not in launcher,
    "launcher must never import ISO/files")
inject = (root / "tools/inject_private.py").read_text()
chk("Artwork" in inject and "icon.png" in inject and "CFBundleIconFiles" in inject,
    "inject_private must swap in Gabe icon + patch plist")
# m33: DOL loader + session guest-base wiring, bridge passes real bytes.
chk((root / "runtime/kernel/dol_loader.h").exists(), "dol_loader.h missing")
sess = (root / "runtime/kernel/runtime_session.h").read_text()
for needle in ("LoadDol", "SetGuestBase", "kDolLoadFailed"):
    chk(needle in sess, f"runtime_session missing {needle}")
chk("main.dol" in bridge_mm and "DolErrorName" in bridge_mm,
    "bridge must pass injected main.dol bytes to session")
# m34: first-level gate wiring (Hollywood MMIO, disc/DI, pad, +/dpad).
chk((root / "runtime/hw/hollywood.h").exists(), "hollywood.h missing")
for needle in ("SetPadProvider", "SetMmioBus", "SetRetraceCount",
               "OpenDisc", "InstallBootInfo", "DiReadToGuest",
               "SaveProbe", "fps_ema", "plus_presses"):
    chk(needle in sess, f"runtime_session missing {needle}")
touch = (root / "ios/BlackKnightRecompIOS/TouchControlsView.swift").read_text()
for needle in ("PLUS", "MINUS", "UP", "DOWN", "+ START"):
    chk(needle in touch, f"TouchControlsView missing {needle}")
chk("buttonMenu" in launcher and "dpad" in launcher,
    "controller menu/dpad not fed")
chk("GameData" in bridge_mm and "files" in bridge_mm and
    "fps_ema" in bridge_mm, "bridge disc/FPS detail missing")
# m35: real EFB/XFB present, NO demo triangle/spike anywhere in app.
chk(not (root / "ios/BlackKnightRecompIOS/MetalSpikeView.swift").exists(),
    "MetalSpikeView.swift must be deleted (no triangle demo)")
game_view = (root / "ios/BlackKnightRecompIOS/GameMetalView.swift").read_text()
for needle in ("GameMetalView", "tickPlayFrame", "blank medieval"):
    chk(needle in game_view, f"GameMetalView missing {needle}")
for swift in (root / "ios/BlackKnightRecompIOS").glob("*.swift"):
    text = swift.read_text()
    for banned in ("spike_vertex", "spike_fragment", "MetalSpikeView",
                   "drawPrimitives(type: .triangle"):
        chk(banned not in text, f"{swift.name}: demo geometry {banned}")
renderer = (root / "runtime/gx/metal_renderer.mm").read_text()
for needle in ("CopyEfbToXfb", "efb_tex_", "xfb_tex_",
               "DecidePresent", "Letterbox", "kBlankMedieval",
               "EncodePendingToEfb"):
    chk(needle in renderer, f"metal_renderer.mm missing {needle}")
chk("pending_.clear()" not in renderer.split("BeginFrame")[1].split("}")[0],
    "BeginFrame must not drop pending draws (original-30 pacing)")
for needle in ("CopyEfbToXfb", "UploadQueueTextures", "guest_read",
               "present_fps_ema", "efb_copies", "widescreen"):
    chk(needle in sess, f"runtime_session missing {needle}")
chk("widescreen" in launcher and "GameMetalView" in launcher,
    "launcher must pass widescreen + use GameMetalView")
chk("AVAudioSessionCategoryPlayback" in
    (root / "runtime/audio/audio_out_ios.mm").read_text(),
    "audio playback session category missing")
# m36: DolphiniOS patterns (patterns only) -- Game Mode, pacer,
# pause, thermal, audio recovery; still no JIT/importer/demo.
chk((root / "docs/DOLPHINIOS_PATTERNS.md").exists(),
    "DOLPHINIOS_PATTERNS.md missing")
chk((root / "runtime/platform/ios_experience.h").exists(),
    "ios_experience.h missing")
for key in ("GCSupportsGameMode", "LSSupportsGameMode",
            "CADisableMinimumFrameDurationOnPhone",
            "UIRequiresFullScreen"):
    chk(key in plist, f"Info.plist missing {key} (Game Mode/120Hz)")
for needle in ("setPlayPaused", "setThermalState", "FramePacer",
               "PolicyForThermal"):
    chk(needle in bridge_mm, f"bridge missing {needle}")
for needle in ("scenePhase", "showFps", "thermalState"):
    chk(needle in launcher, f"launcher missing {needle}")
audio = (root / "runtime/audio/audio_out_ios.mm").read_text()
for needle in ("AVAudioSessionInterruptionNotification",
               "AVAudioSessionRouteChangeNotification",
               "AVAudioEngineConfigurationChangeNotification"):
    chk(needle in audio, f"audio observer missing {needle}")
game_view = (root / "ios/BlackKnightRecompIOS/GameMetalView.swift").read_text()
chk("preferredFramesPerSecond = 60" in game_view,
    "GameMetalView must pace at guest 60Hz")
for swift in (root / "ios/BlackKnightRecompIOS").glob("*.swift"):
    text = swift.read_text()
    chk("fileImporter" not in text and "documentPicker" not in text,
        f"{swift.name}: importer UI forbidden (standalone port)")
# --- final pass: CI parity, source completeness, medieval icon ---
ci_texts = {ci: (root / ci).read_text()
            for ci in (".github/workflows/ios.yml", "codemagic.yaml")}
for ci, text in ci_texts.items():
    for needle in ("static_check.py", "test_tools.py", "ctest",
                   "fiber_arm64.S", "xcodegen generate", "xcodebuild",
                   "CODE_SIGNING_ALLOWED=NO", "grep -q arm64",
                   "AppIcon60x60@2x.png", "AppIcon60x60@3x.png",
                   "Assets.car", "CFBundleIcons.CFBundlePrimaryIcon",
                   "AppIcon60x60", "BLACK KNIGHT medieval launcher",
                   "Standalone native port",
                   "zip -qry BlackKnightRecompIOS-unsigned.ipa",
                   "BlackKnightRecompIOS-unsigned.ipa"):
        chk(needle in text, f"{ci}: parity step missing {needle}")
    chk("private_build_mac" not in text and "GameData" not in text,
        f"{ci}: private data/build must never run in CI")
chk("events: []" in ci_texts["codemagic.yaml"],
    "codemagic must stay manual-only (events: [])")
chk("artifacts:" in ci_texts["codemagic.yaml"],
    "codemagic IPA artifact missing")
gh = ci_texts[".github/workflows/ios.yml"]
chk("workflow_dispatch" in gh and "upload-artifact" in gh,
    "GH workflow must be manual-only with IPA artifact")
chk(not re.search(r"^\s+(push|pull_request|schedule):", gh, re.M),
    "GH workflow must not auto-trigger (paid minutes)")
# Every runtime/generated-placeholder compile source in app target.
for src in sorted(list((root / "runtime").rglob("*"))
                  + list((root / "generated_placeholder").rglob("*"))):
    if src.suffix in (".cpp", ".mm", ".c", ".S"):
        rel = "../" + src.relative_to(root).as_posix()
        chk(f"- path: {rel}" in yml,
            f"project.yml missing runtime source {rel}")
for fw in ("Metal", "MetalKit", "QuartzCore", "AVFoundation",
           "GameController"):
    chk(f"{fw}.framework" in yml, f"project.yml missing {fw}.framework")
chk("upstream_shim" in yml.split("HEADER_SEARCH_PATHS")[1].split("SWIFT_")[0]
    and yml.index("upstream_shim") < yml.index('"$(SRCROOT)/../runtime"'),
    "HEADER_SEARCH_PATHS must list shim before runtime")
# Settings wiring: every launcher setting reaches Play/touch.
for needle in ('@AppStorage("internalScale")', '@AppStorage("widescreen")',
               '@AppStorage("fpsMode")', '@AppStorage("touchOpacity")',
               '@AppStorage("leftHanded")', '@AppStorage("showFps")',
               '@AppStorage("haptics")', "configurePlay(withScale: internalScale",
               'native60: fpsMode == "native60"', "widescreen: widescreen",
               "GameView(opacity: $touchOpacity", "leftHanded: $leftHanded",
               "showFps: $showFps", "haptics: $haptics",
               "TouchControlsView(opacity: $opacity"):
    chk(needle in launcher, f"launcher settings wiring missing {needle}")
chk("onDisappear" in touch, "touch overlay must clear feed on exit")
# Medieval default icon: real dims, decoded non-white (verify helper).
import importlib.util
spec = importlib.util.spec_from_file_location(
    "verify_injection", root / "tools/verify_injection.py")
vi = importlib.util.module_from_spec(spec); spec.loader.exec_module(vi)
for icon, dims in (("AppIcon60x60@2x.png", 120),
                   ("AppIcon60x60@3x.png", 180),
                   ("AppIcon76x76@2x.png", 152),
                   ("AppIcon83.5x83.5@2x.png", 167)):
    info = vi.png_info((root / "ios/BlackKnightRecompIOS" / icon).read_bytes())
    chk(info is not None and info[0] == dims and info[1] == dims
        and info[2] is not None and info[2] < 0.5,
        f"default medieval {icon} wrong dims or white/blank: {info}")
info = vi.png_info((root / "ios/BlackKnightRecompIOS/Assets.xcassets"
                    "/AppIcon.appiconset/AppIcon1024.png").read_bytes())
chk(info is not None and info[:2] == (1024, 1024) and info[2] < 0.5,
    f"catalog medieval AppIcon1024 wrong/white: {info}")
import json as _json
contents = _json.loads((root / "ios/BlackKnightRecompIOS/Assets.xcassets"
                        "/AppIcon.appiconset/Contents.json").read_text())
chk(any(i.get("filename") == "AppIcon1024.png"
        for i in contents.get("images", [])),
    "AppIcon.appiconset Contents.json must reference AppIcon1024.png")
# Injection/verify contract needles.
verify = (root / "tools/verify_injection.py").read_text()
for needle in ("png_info", "white/blank", "executable_arm64",
               "PrivateManifest.json", "Artwork/background."):
    chk(needle in verify, f"verify_injection missing {needle}")
for needle in ("background.jpg", "PrivateManifest.json", "white/blank",
               "os.replace", "disc image"):
    chk(needle in inject, f"inject_private missing {needle}")
# Codemagic macOS arm64 regression: test_tools links
# upstream_hooks.cpp standalone; Mach-O does not null-resolve its
# weak FiberInit/FiberSwitch declarations like ELF, so the test
# compile must link fiber.cpp (+ fiber_arm64.S on arm64).
test_tools = (root / "tools/test_tools.py").read_text()
for needle in ("platform/ios/fiber.cpp", "platform/ios/fiber_arm64.S",
               "platform.machine()", '"arm64"', '"aarch64"',
               "*fiber_sources"):
    chk(needle in test_tools,
        f"test_tools fiber link missing {needle} "
        "(Codemagic arm64 undefined FiberInit/FiberSwitch)")
# Codemagic macOS host regression: APPLE is true on macOS, and
# AVAudioSession is API_UNAVAILABLE(macos), so audio_out_ios.mm must
# be TARGET_OS_IOS-guarded and excluded from the macOS host CMake
# build (stub linked instead); iOS behavior unchanged.
chk("TARGET_OS_IOS" in audio and "TargetConditionals" in audio,
    "audio_out_ios.mm must guard AVAudioSession with TARGET_OS_IOS "
    "(Codemagic macOS host ctest)")
cmake = (root / "CMakeLists.txt").read_text()
chk('CMAKE_SYSTEM_NAME STREQUAL "iOS"' in cmake
    and cmake.index('CMAKE_SYSTEM_NAME STREQUAL "iOS"')
        < cmake.index("runtime/audio/audio_out_ios.mm"),
    "CMake must include audio_out_ios.mm only for iOS system "
    "(macOS host gets platform_stubs.cpp)")
stubs = (root / "runtime/platform/ios/platform_stubs.cpp").read_text()
chk("TARGET_OS_IOS" in stubs and "CreateIosAudioOut" in stubs,
    "platform_stubs.cpp must stub CreateIosAudioOut off iOS")
for host_mm in ("runtime/gx/metal_renderer.mm",
                "runtime/platform/ios/ios_platform.mm"):
    chk("AVAudioSession" not in (root / host_mm).read_text()
        and "UIKit" not in (root / host_mm).read_text(),
        f"{host_mm}: iOS-only API in macOS host build")
# No triangle/JIT/importer anywhere in app shell+spec. The one
# allowed entitlement is increased-memory-limit (NX pattern);
# get-task-allow (JIT/debugger) stays banned.
shell = launcher + touch + game_view + yml + str(plist)
for banned in ("drawPrimitives(type: .triangle", "MetalSpikeView",
               "fileImporter", "documentPicker", "get-task-allow"):
    chk(banned not in shell, f"forbidden in app shell/spec: {banned}")
# No private files anywhere in the repo tree (build dirs excluded).
for p in root.rglob("*"):
    parts = set(p.relative_to(root).parts)
    if parts & {".git", "build", "build-dd", "__pycache__"}:
        continue
    if p.is_dir() and p.name in ("GameData", "Artwork", "PrivateGameData",
                                 "PrivateArtwork", "generated"):
        errs.append(f"private dir in repo: {p.relative_to(root)}")
    if p.is_file() and (p.suffix.lower() in
                        (".iso", ".wbfs", ".rvz", ".wia", ".gcm",
                         ".ciso", ".dol", ".ipa")
                        or p.name in ("manifest.json",
                                      "PrivateManifest.json",
                                      "project.private.yml",
                                      "generated_adapter.cpp")):
        errs.append(f"private file in repo: {p.relative_to(root)}")

# Clean launcher/Play (Gabe iPhone photo): no diagnostics clutter --
# detail/stage strings never rendered, FPS counter off by default,
# blocked panel is one plain honest line, supplied JPEG artwork
# works as background + icon via private injection only.
for banned in ("Text(detail)", "Text(stage)", "diagnostics overlay",
               "Game data: inside", "Background: yours",
               "statusSummary()", "runtimeSelfTest()"):
    chk(banned not in launcher,
        f"launcher diagnostics clutter back: {banned}")
chk('@AppStorage("showFps") private var showFps = true' in launcher,
    "m68 FPS counter kept on screen per Gabe")
for needle in ("3x · 1920p", "Game volume", "Button size",
               "volume: $volume", "touchSize: $touchSize"):
    chk(needle in launcher, f"launcher missing wired setting {needle}")
chk("Form {" not in launcher, "grey system Form must be gone")
chk("graphicsTab" not in launcher, "duplicate Graphics tab must be gone")
chk("icon.jpg" in inject and "Pillow" in inject
    and "centre-crop" in inject,
    "inject_private must convert supplied icon.jpg to PNG AppIcon")
chk("Artwork/icon.jpg" in verify,
    "verify_injection must accept supplied Artwork/icon.jpg")
for needle in ("Reset settings", "Controller connected",
               'panel("Display")', 'panel("Controls")',
               'panel("About")', "Touch opacity"):
    chk(needle in launcher, f"public settings missing {needle}")
for needle in ("CFBundleShortVersionString", "yunophilia",
               "unofficial fan project", "not an emulator"):
    chk(needle in launcher, f"public About missing {needle}")
chk('Section("Status")' not in launcher,
    "Settings must not show status/diagnostics")
# m40 performance presets: wired levers, no frame/border clutter,
# no "real frame" wording, shadow honesty.
for needle in ('"Low"', '"Balanced"', '"High"', '"Ultra"',
               "applyPreset", '@AppStorage("perfPreset")',
               '@AppStorage("anisotropy")',
               '@AppStorage("textureFilter")',
               '@AppStorage("thermalGuard")',
               '@AppStorage("audioBufferMs")',
               "anisotropy: anisotropy", "thermalGuard: thermalGuard",
               "audioBufferMs: audioBufferMs",
               "Shadows are drawn by the game itself"):
    chk(needle in launcher, f"m40 preset wiring missing {needle}")
chk("Real frames only" not in launcher,
    "removed wording back in launcher")
chk("stroke(gold.opacity(0.55)" not in launcher,
    "whole-launcher frame/border clutter back")
perf = (root / "runtime/platform/performance_preset.h").read_text()
for needle in ("kLow", "kUltra", "ApplyTextureQuality",
               "SanitizePerformance"):
    chk(needle in perf, f"performance_preset.h missing {needle}")
chk("ApplyTextureQuality" in sess and "cfg.perf" in bridge_mm
    and "PolicyForThermalGuard" in bridge_mm
    and "SetBufferMs" in bridge_mm,
    "preset levers must reach session/thermal/audio")
chk("present_filter" in renderer,
    "present filter must reach Metal sampler")
chk((root / "docs/PERFORMANCE.md").exists(),
    "docs/PERFORMANCE.md missing")
# m41 typography/controls/boot audit, m43 type change (Gabe: keep
# the launcher, font looks AI): one clean SF Pro Rounded scale,
# semibold headings/labels, footnote floor, segmented-picker
# styling, no serif and no letterspacing anywhere, no ad-hoc tiny
# fonts back.
typo = (root / "ios/BlackKnightRecompIOS/MedievalTypography.swift").read_text()
for needle in ("enum MedievalFont", "design: .rounded",
               ".weight(.semibold)", ".weight(.bold)",
               "applyMedievalSegmentedStyle",
               "UISegmentedControl.appearance",
               "selectedSegmentTintColor", "withDesign(.rounded)"):
    chk(needle in typo, f"MedievalTypography missing {needle}")
chk("design: .serif" not in typo and "design: .default" not in typo
    and "design: .monospaced" not in typo,
    "m43: typography must be SF Pro Rounded only, no serif/default")
chk(".tracking(" not in launcher and ".tracking(" not in touch
    and "Tracking" not in typo,
    "m43: no letterspacing/tracking in launcher or touch controls")
chk("applyMedievalSegmentedStyle()" in
    (root / "ios/BlackKnightRecompIOS/App.swift").read_text(),
    "App must apply medieval segmented style at launch")
for banned in (".caption2", ".font(.headline", ".font(.footnote",
               ".font(.caption"):
    chk(banned not in launcher,
        f"ad-hoc tiny font back in launcher: {banned}")
for needle in ("MedievalFont.display", "MedievalFont.title",
               "MedievalFont.heading", "MedievalFont.button",
               "MedievalFont.body", "MedievalFont.caption",
               "MedievalFont.counter"):
    chk(needle in launcher, f"launcher typography missing {needle}")
for needle in ("MedievalIcon", "scaleEffect(isPressed",
               "NX native-port style"):
    chk(needle in touch, f"premium medieval controls missing {needle}")
# Boot audit: private spec lists generated .cpp explicitly (no
# functions.json resources), generated header path after shim,
# adapter/manifest agreement checked before the Mac compile, and
# attachLayer tears down a blocked session before rebuilding.
prep = (root / "tools/prepare_private_build.py").read_text()
for needle in ("adapter entry PC does not match",
               "adapter function_count does not match",
               "ppc_recomp*.cpp", "HEADER_SEARCH_PATHS"):
    chk(needle in prep, f"prepare_private_build boot audit missing {needle}")
chk("p.session->Shutdown()" in bridge_mm.split("attachLayer")[1]
    .split("Private manifest")[0],
    "attachLayer must tear down blocked session before rebuild")
sess = (root / "runtime/kernel/runtime_session.h").read_text()
# m45 clean controls (Gabe: m44 looked AI/not good): small
# translucent glass, plain letters/chevrons, sword+shield glyphs
# only on SWING/GUARD. The busy m44 decoration must not come back.
for needle in ("enum Kind { case sword, shield }",
               "frame(width: 88, height: 88)",
               "frame(width: 46, height: 46)",
               "chevron.up", "Capsule()"):
    chk(needle in touch, f"m45 clean controls missing {needle}")
for banned in ("rivet", "Rivet", "crown", "banner", "spear",
               "crossed", "Crossed", "crimsonGlass",
               "frame(width: 96, height: 96)",
               "frame(width: 130, height: 130)",
               "frame(width: 58, height: 58)"):
    chk(banned not in touch, f"m44 busy control decoration back: {banned}")
# m45 boot audit fixes must stay: MEM1-only arena placement,
# binary DI disc-id, present-on-EFB-copy, live pad poll, FIFO
# flush on CP/PE/PI status read, PE latch clear on PI ack.
chk("mem1_max_end" in (root / "runtime/kernel/dol_loader.h").read_text(),
    "m45 MEM1 arena placement missing")
chk("RENE8P01" not in (root / "runtime/ios/ios_hle.h").read_text(),
    "m45 ASCII DI disc-id back")
for needle in ("presented_since_frame_", "LivePad"):
    chk(needle in sess, f"m45 boot fix missing {needle}")
hw = (root / "runtime/hw/hollywood.h").read_text()
for needle in ("FlushFifo();", "pe_token_status_ = false",
               "pe_finish_status_ = false"):
    chk(needle in hw, f"m45 Hollywood boot fix missing {needle}")
# m67: DSPCR RES auto-clear (phone poll 0xCC00500A=0x0805),
# pause throttles guest, pause menu preset/restart/about.
hw = (root / "runtime/hw/hollywood.h").read_text()
for needle in ("dspcr_ = 0x0804u", "RES/PIINT/DMASTAT never latch",
               "0x0805 -> 0x0804", "SetPaused"):
    chk(needle in hw, f"m67 hollywood missing {needle}")
launcher = (root / "ios/BlackKnightRecompIOS/LauncherView.swift").read_text()
for needle in ('"About"', "Restart game", "applyPausePreset",
               "A jump, X sword swing"):
    chk(needle in launcher, f"m67 pause menu missing {needle}")
chk("SetPaused(paused)" in (root / "ios/BlackKnightRecompIOS/BKRBridge.mm").read_text(),
    "m67 bridge pause forwarding missing")
print("static_check ok (m67)")

# m67b: Codemagic SwiftCompile failed -- duplicate applyPausePreset
# in LauncherView called GameView-only onApplySettings. Guard it.
launcher = (root / "ios/BlackKnightRecompIOS/LauncherView.swift").read_text()
chk(launcher.count("func applyPausePreset") == 1,
    "m67b exactly one applyPausePreset")
gv = launcher.index("struct GameView")
chk("onApplySettings()" not in launcher[:gv],
    "m67b onApplySettings only inside GameView")
print("static_check ok (m67b)")

# m68: DSP boot mail on unhalt (phone poll CC005004, last w DSPCR=0);
# boot text off game screen, diagnostics in pause About, FPS kept.
hw = (root / "runtime/hw/hollywood.h").read_text()
chk("prev_dspcr" in hw and "boots on unhalt" in hw,
    "m68 DSP unhalt boot mail missing")
launcher = (root / "ios/BlackKnightRecompIOS/LauncherView.swift").read_text()
chk(launcher.count("Text(bootProgress)") == 1,
    "m68 boot text only in pause About")
chk("showFps = true" in launcher and "Text(fpsText)" in launcher,
    "m68 FPS counter must stay on screen")
print("static_check ok (m68)")

# m69: touch layout editor -- every control draggable/resizable
# (incl GUARD + X swing), persist AppStorage, edit from launcher
# Controls and pause Controls, done/cancel/reset, FPS kept.
touch = (root / "ios/BlackKnightRecompIOS/TouchControlsView.swift").read_text()
for needle in ('"touchLayoutV1"', "TouchElementLayout",
               "dragGesture", "selectedScale", "Reset layout",
               '"Cancel"', '"Done"', "draftOpacity",
               '"STICK", "DPAD", "A", "B", "X", "Y", "Z"',
               '"C", "GUARD", "PLUS", "MINUS"',
               "guard !editing else { return }"):
    chk(needle in touch, f"m69 touch editor missing {needle}")
launcher = (root / "ios/BlackKnightRecompIOS/LauncherView.swift").read_text()
chk(launcher.count("Edit touch layout") == 2,
    "m69 edit layout in launcher Controls and pause Controls")
chk(launcher.count("editing: true") == 2,
    "m69 editor presented from launcher and pause")
chk("Text(fpsText)" in launcher, "m69 FPS counter kept")
print("static_check ok (m69)")

# m70: restart crash (cooperative guest stop + wait before teardown)
# and CP-idle/VI-DPV/ARAM-DMA poll semantics. FPS kept, no boot text.
hooks = (root / "runtime/cpu/upstream_hooks.cpp").read_text()
bridge = (root / "ios/BlackKnightRecompIOS/BKRBridge.mm").read_text()
hw = (root / "runtime/hw/hollywood.h").read_text()
for needle in ("RequestGuestStop", "RunGuestGuarded", "CheckGuestStop"):
    chk(needle in hooks, f"m70 guest stop missing {needle}")
chk("StopGuestAndWait" in bridge and "RunGuestGuarded" in bridge,
    "m70 bridge must stop+wait guest before teardown/restart")
chk("0x0Cu" in hw and "vi_line_" in hw,
    "m70 CP idle / VI DPV line missing")
launcher = (root / "ios/BlackKnightRecompIOS/LauncherView.swift").read_text()
chk("Text(fpsText)" in launcher, "m70 FPS counter kept")
chk(launcher.count("Text(bootProgress)") == 1,
    "m70 boot text only in pause About")
hw=(root/"runtime/hw/hollywood.h").read_text()
chk("ipc_pending_" in hw and "TickIpc" in hw, "m71 delayed IOS reply missing")
chk("InstallBootInfo(true)" in (root/"runtime/kernel/runtime_session.h").read_text(), "m71 WiiNative boot order missing")
print("static_check ok (m71)")

# m71b: Codemagic BKRBridge.mm failed -- stopPlay is +(void) but
# returned p.stage (copied from attachLayer which returns NSString*).
# Guard: no +(void) bridge method may return a value.
import re as _re
bridge = (root / "ios/BlackKnightRecompIOS/BKRBridge.mm").read_text()
for _m in _re.finditer(r"\+ \(void\)(\w+)[^{]*\{(.*?)\n\}", bridge, _re.S):
    chk(not _re.search(r"return\s+[^;\s]", _m.group(2)),
        f"m71b void bridge method {_m.group(1)} returns a value")
print("static_check ok (m71b)")
# m72: CD000000 aliases Hollywood IPC, CD is not a legacy mirror.
hw=(root/"runtime/hw/hollywood.h").read_text()
chk("{0xCD000000u, 0xCD800000u}" in hw, "m72 IPC alias bases missing")
chk("0xCC000000u | b" in hw, "m72 legacy blocks must be CC only")
chk("page == 0xCD000000u || page == 0xCD800000u" in hw,
    "m72 IsIpc must accept both Hollywood bases")
chk("hw_irq_flag_ & hw_irq_mask_" in hw, "m73 HW IRQ must drive pending")
chk("0x80003000" in hooks and "ResolveIrqHandler" in hooks,
    "m74 IRQ handler must resolve via SDK exception table")
chk("SaveExceptionContext" in hooks,
    "m74 IRQ delivery must save OSContext like vector stub")
chk("m75 Black Knight professional theme" in touch,
    "m75 themed touch buttons")
chk("m76" in hw and "ipc_ctrl_ &= ~0x06u" in hw,
    "m76 PI/HW/Y ack must drain IPC sources")
print("static_check ok (m76)")

if errs:
    print("STATIC CHECK FAILED:"); [print(" -", e) for e in errs]; sys.exit(1)
# m42 redesign (Gabe: launcher looks trash and AI): slim rail, art
# behind a scrim, one Play button, grouped rows + chips. The poster
# look must not come back: no disc, no header bar, no segmented
# control, no serif, no letterspacing (m43).
for needle in ("private var rail", "presetCard", "presetSummary",
               "MedievalFont.eyebrow", "pageHeader", "hairline"):
    chk(needle in launcher, f"m42 launcher missing {needle}")
for banned in ("Wii-channel", "▶  PLAY", "pickerStyle(.segmented)",
               "Circle()\n                        .fill(LinearGradient"):
    chk(banned not in launcher, f"m42 poster/disc look back: {banned}")
chk("design: .rounded" in typo and "static let eyebrow" in typo
    and "design: .serif" not in typo,
    "typography must keep rounded title + eyebrow, no serif (m43)")
# m43 boot handoff (docs/BOOT_SOURCES.md): real disc-id bytes,
# Wii magic/boot code/apploader version, IOS53 words, FST high
# with arena below it. The old ASCII disc id / MEM2-over-version
# / arena-above-FST approximations must not come back.
sess = (root / "runtime/kernel/runtime_session.h").read_text()
for needle in ("0x5D1C9EA3", "0x0D15EA5E", "0x0035161F",
               "0x00351011", "0x933E0000", "kDiscId"):
    chk(needle in sess, f"m43 boot handoff missing {needle}")
chk("RENE8P01" not in sess, "ASCII disc id back in boot handoff")
chk((root / "docs/BOOT_SOURCES.md").exists(),
    "docs/BOOT_SOURCES.md missing")

# m45 icon fallback + blocked-screen artwork + generated-dylib route.
inj = (root / "tools/inject_private.py").read_text()
for needle in ("icon_from_background", "BlackKnightGenerated.dylib",
               "Frameworks/BlackKnightGenerated.dylib"):
    chk(needle in inj, f"m45 injector missing {needle}")
chk("backgroundImage: backgroundImage" in launcher
    and "bootBlocked, let bg = backgroundImage" in launcher,
    "m45 blocked screen must show supplied artwork")
chk("dlopen" in bridge_mm and "bkr_generated_module_info" in bridge_mm,
    "m45 bridge generated-dylib dlopen missing")
chk("-export_dynamic" in (root / "ios/project.yml").read_text(),
    "m45 export_dynamic missing from project.yml")
chk("bkr_ovr_anchor" in
    (root / "runtime/cpu/upstream_hooks.cpp").read_text(),
    "m45 ovr anchor missing")
chk((root / "tools/build_generated_dylib.py").exists(),
    "m45 build_generated_dylib.py missing")
chk((root / "docs/BOOT_ROUTES.md").exists(),
    "m45 docs/BOOT_ROUTES.md missing")
# m46 route-(b) hardening + IRQ-latch boot fixes. Gabe's first
# dry-run auto-located generated/rene8p (mapping only) and failed
# "no ppc_recomp*.cpp"; TUs live in generated/. Discovery must
# stay recursive with the rene8p walk-up, adapter beside the TUs.
bld = (root / "tools/build_generated_dylib.py").read_text()
for needle in ("collect_sources", "using parent", "find_regions",
               "BlackKnightRecomp-upstream", "generated_adapter.cpp",
               "--allow-missing-tools", "macho_dylib_info",
               "-nostdinc++", "stale adapter"):
    chk(needle in bld, f"m46 dylib builder missing {needle}")
for tool in ("inject_private.py", "verify_injection.py"):
    t = (root / "tools" / tool).read_text()
    chk("--require-dylib" in t and "macho_dylib_info" in t,
        f"m46 {tool} require-dylib/Mach-O gate missing")
chk("couldn't load" in bridge_mm and "dylibProblem" in bridge_mm,
    "m46 bridge plain dlopen diagnostics missing")
hw = (root / "runtime/hw/hollywood.h").read_text()
for needle in ("cp_idle_", "write-1-to-clear"):
    chk(needle in hw, f"m46 hollywood IRQ latch fix missing {needle}")
chk("monotonic" in (root / "runtime/cpu/upstream_hooks.cpp").read_text(),
    "m46 retrace monotonic fix missing")
# m46 freestanding shims: Windows LLVM has no libc++ for iOS;
# Gabe's compile died on 'cmath'. Shims must exist + builder use.
for name in ("cmath", "cstdint", "cstring", "cstdlib", "cstddef",
             "type_traits", "utility", "cpu/cpu_context.h",
             "cpu/generated_link.h", "cpu/ppc_context_bridge.h"):
    chk((root / "runtime/upstream_shim/freestanding" / name).exists(),
        f"m46 freestanding shim missing {name}")
chk("-nostdinc++" in bld and "freestanding" in bld,
    "m46 builder must compile freestanding -nostdinc++")
chk("bkr_dispatch_register" in
    (root / "runtime/cpu/upstream_hooks.cpp").read_text(),
    "m46 dispatch-register C boundary missing")
print("static_check ok (m46)")
# m47: anchor must keep every generated-code hook (phone dlopen
# failed on _bkr_ppc_mem_fault dead-stripped) + injector ignores
# the local dylib-build object cache.
hooks = (root / "runtime/cpu/upstream_hooks.cpp").read_text()
for needle in ("bkr_ppc_mem_fault", "ppc_call_indirect", "mmio_read32",
               "ppc_mtspr", "g_ppcIrqPending",
               'visibility("default"), used'):
    chk(hooks.count(needle) >= 2, f"m47 anchor missing {needle}")
chk("generated/dylib-build/" in inj, "m47 injector cache ignore missing")
# m48: explicit exported-symbols list + CI nm check. Strings in the
# executable proved nothing; dyld needs the export trie.
chk("_bkr_ppc_mem_fault" in (root / "ios/exported_symbols.txt").read_text(),
    "m48 exported_symbols.txt missing _bkr_ppc_mem_fault")
chk("exported_symbols_list" in (root / "ios/project.yml").read_text(),
    "m48 project.yml exported_symbols_list missing")
for ci in ("codemagic.yaml", ".github/workflows/ios.yml"):
    chk("exported symbol" in (root / ci).read_text(),
        f"m48 {ci} nm export check missing")
# NX pattern: increased-memory entitlement + placeholder sign.
ent = (root / "ios/BlackKnightRecompIOS.entitlements").read_text()
chk("com.apple.developer.kernel.increased-memory-limit" in ent
    and "get-task-allow" not in ent,
    "entitlements must ask increased-memory-limit only (no JIT)")
chk("CODE_SIGN_ENTITLEMENTS" in yml,
    "project.yml CODE_SIGN_ENTITLEMENTS missing")
for ci in ("codemagic.yaml", ".github/workflows/ios.yml"):
    chk("codesign --force --sign - --entitlements" in
        (root / ci).read_text(),
        f"{ci} placeholder ad-hoc entitlement sign missing")

# m64: wrapper visibility + real export-trie audit (phone 16:48).
chk('visibility("default"), used' in bld and "macho_exports" in bld
    and '"-u", "_bkr_generated_module_info"' in bld,
    "m64 wrapper visibility/export audit missing")
for tool in ("inject_private.py", "verify_injection.py"):
    chk("macho_exports" in (root / "tools" / tool).read_text(),
        f"m64 {tool} export-trie check missing")

# m65 black-frame boot: unconditional IRQ check + clock tick sites,
# VI-read FIFO flush, boot progress overlay, live-layer re-attach.
shim = (root / "runtime/upstream_shim/ppc_context.h").read_text()
chk("#define PPC_CHECK_IRQ() ppc_check_irq(ctx, base)" in shim,
    "m65 PPC_CHECK_IRQ must be unconditional (guest clock starved)")
hooks = (root / "runtime/cpu/upstream_hooks.cpp").read_text()
chk(hooks.count("TickGuestClock") >= 4,
    "m65 TickGuestClock sites missing (irq/retrace/mmio)")
chk("block == 0x002000" in (root / "runtime/hw/hollywood.h").read_text(),
    "m65 VI-read FIFO flush missing")
bridge = (root / "ios/BlackKnightRecompIOS/BKRBridge.mm").read_text()
chk("bootProgressSummary" in bridge and "refreshDetail" in bridge
    and "SetLayer" in bridge,
    "m65 bridge boot-progress/detail/layer missing")
launcher = (root / "ios/BlackKnightRecompIOS/LauncherView.swift").read_text()
chk("bootProgressSummary" in launcher,
    "m65 boot progress overlay missing")
touch = (root / "ios/BlackKnightRecompIOS/TouchControlsView.swift").read_text()
chk("MedievalIcon" in touch and "SWING" in touch and "GUARD" in touch,
    "m65 sword/shield controls missing")

chk("0xCD800000" in (root / "runtime/hw/hollywood.h").read_text(),
    "m65 IPC mailbox must be at 0xCD800000")

# m65b: Swift unicode escapes need braces \u{...}
for _f in pathlib.Path("ios").rglob("*.swift"):
    _t=_f.read_text(errors="ignore")
    _code="\n".join(l for l in _t.splitlines() if not l.strip().startswith("//"))
    assert not re.search(r"\\u[0-9a-fA-F]{4}", _code), f"Swift unicode escape missing braces in {_f}"

# m66: early-poll completion (EXI/SI/DSP-reset/HW regs), poll
# instrumentation, NX-style one-set controls, pause menu sections.
hw = (root / "runtime/hw/hollywood.h").read_text()
for needle in ("exi_transfers", "si_transfers", "dsp_resets",
               "top_read_addr", "last_read_addr", "hw_regs_",
               "0xCD800064" if False else "AHBPROT"):
    chk(needle in hw, f"m66 hollywood missing {needle}")
bridge = (root / "ios/BlackKnightRecompIOS/BKRBridge.mm").read_text()
chk("top_read_addr" in bridge and "shaderWarmupSummary" in bridge
    and "saveSummary" in bridge,
    "m66 bridge poll/warmup/save missing")
launcher = (root / "ios/BlackKnightRecompIOS/LauncherView.swift").read_text()
for needle in ("pauseMenu", "Building shaders", '"Controls"',
               '"Graphics"', '"Audio"', '"Display"', '"Save"',
               '"Quit"', "openPause"):
    chk(needle in launcher, f"m66 pause menu missing {needle}")
touch = (root / "ios/BlackKnightRecompIOS/TouchControlsView.swift").read_text()
for label in ('case "B": faceButton("B")', 'case "Y": faceButton("Y")',
              'case "Z": shieldButton("Z")',
              'case "C": smallButton("C")',
              'case "GUARD": roundAction("GUARD")',
              'case "A": jumpButton', 'case "X": swingButton',
              'case "PLUS": pill("PLUS")',
              'default: pill("MINUS")'):
    chk(touch.count(label) == 1, f"m66 exactly one {label}")
chk(launcher.count("pause.fill") == 1, "m66 exactly one pause button")
print("static_check ok (m66)")

# m67: DSPCR RES auto-clear (phone poll 0xCC00500A=0x0805),
# pause throttles guest, pause menu preset/restart/about.
hw = (root / "runtime/hw/hollywood.h").read_text()
for needle in ("dspcr_ = 0x0804u", "RES/PIINT/DMASTAT never latch",
               "0x0805 -> 0x0804", "SetPaused"):
    chk(needle in hw, f"m67 hollywood missing {needle}")
launcher = (root / "ios/BlackKnightRecompIOS/LauncherView.swift").read_text()
for needle in ('"About"', "Restart game", "applyPausePreset",
               "A jump, X sword swing"):
    chk(needle in launcher, f"m67 pause menu missing {needle}")
chk("SetPaused(paused)" in (root / "ios/BlackKnightRecompIOS/BKRBridge.mm").read_text(),
    "m67 bridge pause forwarding missing")
print("static_check ok (m67)")

# m67b: Codemagic SwiftCompile failed -- duplicate applyPausePreset
# in LauncherView called GameView-only onApplySettings. Guard it.
launcher = (root / "ios/BlackKnightRecompIOS/LauncherView.swift").read_text()
chk(launcher.count("func applyPausePreset") == 1,
    "m67b exactly one applyPausePreset")
gv = launcher.index("struct GameView")
chk("onApplySettings()" not in launcher[:gv],
    "m67b onApplySettings only inside GameView")
print("static_check ok (m67b)")

# m68: DSP boot mail on unhalt (phone poll CC005004, last w DSPCR=0);
# boot text off game screen, diagnostics in pause About, FPS kept.
hw = (root / "runtime/hw/hollywood.h").read_text()
chk("prev_dspcr" in hw and "boots on unhalt" in hw,
    "m68 DSP unhalt boot mail missing")
launcher = (root / "ios/BlackKnightRecompIOS/LauncherView.swift").read_text()
chk(launcher.count("Text(bootProgress)") == 1,
    "m68 boot text only in pause About")
chk("showFps = true" in launcher and "Text(fpsText)" in launcher,
    "m68 FPS counter must stay on screen")
print("static_check ok (m68)")

# m69: touch layout editor -- every control draggable/resizable
# (incl GUARD + X swing), persist AppStorage, edit from launcher
# Controls and pause Controls, done/cancel/reset, FPS kept.
touch = (root / "ios/BlackKnightRecompIOS/TouchControlsView.swift").read_text()
for needle in ('"touchLayoutV1"', "TouchElementLayout",
               "dragGesture", "selectedScale", "Reset layout",
               '"Cancel"', '"Done"', "draftOpacity",
               '"STICK", "DPAD", "A", "B", "X", "Y", "Z"',
               '"C", "GUARD", "PLUS", "MINUS"',
               "guard !editing else { return }"):
    chk(needle in touch, f"m69 touch editor missing {needle}")
launcher = (root / "ios/BlackKnightRecompIOS/LauncherView.swift").read_text()
chk(launcher.count("Edit touch layout") == 2,
    "m69 edit layout in launcher Controls and pause Controls")
chk(launcher.count("editing: true") == 2,
    "m69 editor presented from launcher and pause")
chk("Text(fpsText)" in launcher, "m69 FPS counter kept")
print("static_check ok (m69)")

if errs:
    print("STATIC CHECK FAILED:"); [print(" -", e) for e in errs]; sys.exit(1)
