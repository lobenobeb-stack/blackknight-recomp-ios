import SwiftUI
import UIKit
import GameController

// Gabe's medieval crimson/gold launcher, always horizontal (m32 fix:
// cached injected background/icon, geometry-sized background so it can
// never push the UI off-screen, gold-framed panels, Wii-channel style
// disc Play tile). Standalone native port: Play starts the recomp
// RuntimeSession directly -- no emulator, no ISO importer, no file
// picker. Private GameData/Artwork are injected locally into the
// bundle; absent art = medieval gradient + default icon, stated in UI.
struct LauncherView: View {
    enum Tab: String, CaseIterable {
        case home = "Home"
        case display = "Display"
        case graphics = "Graphics"
        case controls = "Controls"
        case settings = "Settings"
    }

    @State private var tab: Tab = .home
    @State private var playing = false
    @State private var backgroundImage: UIImage?
    @State private var iconImage: UIImage?
    @State private var privateDataInjected = false
    @State private var artLoaded = false

    @AppStorage("internalScale") private var internalScale = 1
    @AppStorage("widescreen") private var widescreen = true
    @AppStorage("fpsMode") private var fpsMode = "original30"
    @AppStorage("touchOpacity") private var touchOpacity = 0.85
    @AppStorage("leftHanded") private var leftHanded = false
    @AppStorage("showFps") private var showFps = true
    @AppStorage("haptics") private var haptics = true

    private let crimson = Color(red: 0.45, green: 0.03, blue: 0.08)
    private let deepCrimson = Color(red: 0.23, green: 0.02, blue: 0.05)
    private let gold = Color(red: 0.85, green: 0.65, blue: 0.15)
    private let paleGold = Color(red: 0.96, green: 0.85, blue: 0.55)

    // Load injected art once (m32): Artwork/background.jpg|png and
    // Artwork/icon.png from the bundle root. UIImage(contentsOfFile:)
    // bypasses the asset catalog, so locally injected files win.
    private func loadInjectedArt() {
        guard !artLoaded else { return }
        artLoaded = true
        let bundle = Bundle.main.bundlePath
        for rel in ["/Artwork/background.jpg", "/Artwork/background.png",
                    "/background.jpg", "/background.png"] {
            if let img = UIImage(contentsOfFile: bundle + rel) {
                backgroundImage = img; break
            }
        }
        for rel in ["/Artwork/icon.png", "/icon.png",
                    "/AppIcon60x60@3x.png", "/AppIcon60x60@2x.png"] {
            if let img = UIImage(contentsOfFile: bundle + rel) {
                iconImage = img; break
            }
        }
        privateDataInjected = FileManager.default.fileExists(
            atPath: bundle + "/GameData/main.dol")
    }

    var body: some View {
        GeometryReader { geo in
            ZStack {
                // Geometry-sized background: scaledToFill inside a
                // fixed frame + clipped (the old unbounded fill could
                // overflow the ZStack and shove the launcher away).
                if let bg = backgroundImage, !playing {
                    Image(uiImage: bg).resizable().scaledToFill()
                        .frame(width: geo.size.width,
                               height: geo.size.height)
                        .clipped()
                        .overlay(Color.black.opacity(0.45))
                } else {
                    LinearGradient(colors: [crimson, deepCrimson, .black],
                                   startPoint: .topLeading,
                                   endPoint: .bottomTrailing)
                }
                if playing {
                    GameView(opacity: touchOpacity,
                             leftHanded: leftHanded,
                             showFps: showFps, haptics: haptics) {
                        BKRBridge.stopPlay()
                        playing = false
                    }
                } else {
                    VStack(spacing: 0) {
                        header
                        Divider().background(gold.opacity(0.7))
                        content
                            .frame(maxWidth: .infinity,
                                   maxHeight: .infinity)
                    }
                    .overlay(
                        RoundedRectangle(cornerRadius: 18)
                            .stroke(gold.opacity(0.55), lineWidth: 2)
                            .padding(6)
                            .allowsHitTesting(false))
                }
            }
            .frame(width: geo.size.width, height: geo.size.height)
        }
        .ignoresSafeArea()
        .preferredColorScheme(.dark)
        .onAppear { loadInjectedArt() }
    }

    private var header: some View {
        HStack(spacing: 14) {
            if let icon = iconImage {
                Image(uiImage: icon).resizable().scaledToFill()
                    .frame(width: 38, height: 38)
                    .clipShape(RoundedRectangle(cornerRadius: 9))
                    .overlay(RoundedRectangle(cornerRadius: 9)
                        .stroke(gold, lineWidth: 1.5))
            }
            VStack(alignment: .leading, spacing: 0) {
                Text("BLACK KNIGHT")
                    .font(.system(.title3, design: .serif).bold())
                    .foregroundColor(gold)
                Text("Standalone native port")
                    .font(.caption2)
                    .foregroundColor(.white.opacity(0.65))
            }
            ForEach(Tab.allCases, id: \.self) { t in
                Button(t.rawValue) { tab = t }
                    .font(.headline)
                    .foregroundColor(tab == t ? paleGold
                                     : .white.opacity(0.75))
                    .padding(.vertical, 6)
                    .padding(.horizontal, 10)
                    .background(tab == t ? crimson.opacity(0.95)
                                : Color.black.opacity(0.25))
                    .overlay(RoundedRectangle(cornerRadius: 8)
                        .stroke(tab == t ? gold : gold.opacity(0.25),
                                lineWidth: 1))
                    .cornerRadius(8)
            }
            Spacer()
            Text((backgroundImage != nil ? "Background: yours · "
                  : "Background: medieval · ")
                 + (privateDataInjected ? "Game data: inside"
                    : "Game data: not inside"))
                .font(.caption)
                .foregroundColor(.white.opacity(0.75))
        }
        .padding(.horizontal, 20)
        .padding(.vertical, 10)
        .background(Color.black.opacity(0.35))
    }

    @ViewBuilder private var content: some View {
        switch tab {
        case .home: homeTab
        case .display: displayTab
        case .graphics: graphicsTab
        case .controls: controlsTab
        case .settings: settingsTab
        }
    }

    // Wii-channel style disc tile: big round gold-rimmed disc with
    // Gabe's icon/background art in the middle, PLAY under it. Like a
    // Wii game channel, but this is a standalone native port -- Play
    // boots the recompiled game code directly, no emulator.
    private var playDisc: some View {
        Button {
            // m36 thermal policy input (DolphiniOS pattern).
            BKRBridge.setThermalState(
                ProcessInfo.processInfo.thermalState.rawValue,
                lowPower: ProcessInfo.processInfo.isLowPowerModeEnabled)
            BKRBridge.configurePlay(withScale: internalScale,
                                    native60: fpsMode == "native60",
                                    widescreen: widescreen)
            playing = true
        } label: {
            VStack(spacing: 10) {
                ZStack {
                    Circle()
                        .fill(LinearGradient(
                            colors: [paleGold, gold,
                                     Color(red: 0.55, green: 0.4,
                                           blue: 0.08)],
                            startPoint: .topLeading,
                            endPoint: .bottomTrailing))
                        .frame(width: 168, height: 168)
                        .shadow(color: .black.opacity(0.6),
                                radius: 12, y: 6)
                    Circle()
                        .fill(deepCrimson)
                        .frame(width: 146, height: 146)
                    if let art = iconImage ?? backgroundImage {
                        Image(uiImage: art).resizable().scaledToFill()
                            .frame(width: 146, height: 146)
                            .clipShape(Circle())
                    } else {
                        Image(systemName: "shield.fill")
                            .font(.system(size: 64))
                            .foregroundColor(gold)
                    }
                    Circle()
                        .stroke(Color.white.opacity(0.35), lineWidth: 1)
                        .frame(width: 110, height: 110)
                    Circle()
                        .fill(Color.black.opacity(0.85))
                        .frame(width: 34, height: 34)
                        .overlay(Circle().stroke(gold, lineWidth: 2))
                    Image(systemName: "play.fill")
                        .font(.system(size: 15, weight: .bold))
                        .foregroundColor(paleGold)
                }
                Text("▶  PLAY")
                    .font(.system(.title, design: .serif).bold())
                    .foregroundColor(.black)
                    .padding(.vertical, 10)
                    .padding(.horizontal, 64)
                    .background(LinearGradient(
                        colors: [paleGold, gold],
                        startPoint: .top, endPoint: .bottom))
                    .overlay(RoundedRectangle(cornerRadius: 14)
                        .stroke(Color(red: 0.45, green: 0.32,
                                      blue: 0.05), lineWidth: 2))
                    .cornerRadius(14)
                    .shadow(color: .black.opacity(0.55),
                            radius: 8, y: 4)
            }
        }
        .buttonStyle(.plain)
        .accessibilityLabel("Play Sonic and the Black Knight, "
                            + "standalone native port")
    }

    private var homeTab: some View {
        HStack(spacing: 36) {
            VStack(alignment: .leading, spacing: 12) {
                Text("Sonic and the\nBlack Knight")
                    .font(.system(.largeTitle, design: .serif).bold())
                    .foregroundColor(.white)
                    .shadow(color: .black.opacity(0.7),
                            radius: 4, y: 2)
                Text("Standalone native iOS port — recompiled game "
                     + "code, Metal graphics, touchscreen + controller. "
                     + "Not an emulator, no ISO importer: your game "
                     + "data is already inside your private build.")
                    .foregroundColor(.white.opacity(0.85))
                    .frame(maxWidth: 420, alignment: .leading)
                Text(privateDataInjected
                     ? "⚔ Game data inside — tap the disc to play."
                     : "⚠ No game data inside this build yet — Play "
                       + "shows the honest boot stage.")
                    .font(.footnote.bold())
                    .foregroundColor(paleGold)
                    .padding(10)
                    .background(Color.black.opacity(0.45))
                    .overlay(RoundedRectangle(cornerRadius: 10)
                        .stroke(gold.opacity(0.6), lineWidth: 1))
                    .cornerRadius(10)
            }
            Spacer()
            playDisc
            Spacer()
        }
        .padding(.horizontal, 44)
        .padding(.vertical, 18)
    }

    private var displayTab: some View {
        Form {
            Section("Display") {
                Picker("Internal scale", selection: $internalScale) {
                    Text("1x (native Wii)").tag(1)
                    Text("2x").tag(2)
                }
                Toggle("Widescreen 16:9", isOn: $widescreen)
                Text("Applied at Play: EFB internal scale + letterbox aspect. Serious heat caps to 1x automatically.")
                    .font(.footnote).foregroundColor(.secondary)
            }
        }
    }

    private var graphicsTab: some View {
        Form {
            Section("Graphics") {
                Picker("Frame rate", selection: $fpsMode) {
                    Text("Original 30 FPS").tag("original30")
                    Text("Native 60 FPS (only if sustained)").tag("native60")
                }
                Toggle("FPS / diagnostics overlay", isOn: $showFps)
                Text("No frame generation, no fake FPS. 60 is offered only when the phone genuinely sustains it.")
                    .font(.footnote).foregroundColor(.secondary)
            }
        }
    }

    private var controlsTab: some View {
        Form {
            Section("Touchscreen") {
                HStack {
                    Text("Opacity")
                    Slider(value: $touchOpacity, in: 0.2...1.0)
                    Text("\(Int(touchOpacity * 100))%")
                        .monospacedDigit()
                }
                Toggle("Left-handed layout", isOn: $leftHanded)
                Toggle("Touch haptics", isOn: $haptics)
                Text("Physical controllers work through the same WPAD feed (menu = +START, options = −, triggers guard/swing).")
                    .font(.footnote).foregroundColor(.secondary)
            }
        }
    }

    private var settingsTab: some View {
        Form {
            Section("Status") {
                Text(BKRBridge.statusSummary())
                    .font(.footnote)
                Text("Runtime self-test: \(BKRBridge.runtimeSelfTest() ? "PASS" : "FAIL")")
                    .font(.footnote)
                Text("Background: \(backgroundImage != nil ? "your injected art" : "medieval gradient (inject Artwork/background.jpg)")")
                    .font(.footnote)
                Text("Icon: \(iconImage != nil ? "in bundle" : "missing")")
                    .font(.footnote)
            }
            Section("About") {
                Text("Standalone native port. No emulator, no ISO importer, no JIT enabler needed (AOT recompiled). Adapted from BlackKnightRecomp by yunophilia under GPL-2.0-only; Dolphin/DolphiniOS patterns GPL-2.0-or-later, patterns only. Game data stays private and is never distributed.")
                    .font(.footnote)
            }
        }
    }
}

// Play surface: Metal view + touchscreen overlay + pause/back. When
// the session cannot boot (placeholder build, missing data), a big
// medieval panel says the exact boot stage and next step instead of
// a fake game screen (m32).
struct GameView: View {
    var opacity: Double
    var leftHanded: Bool
    var showFps: Bool = true
    var haptics: Bool = true
    var onExit: () -> Void
    @Environment(\.scenePhase) private var scenePhase
    @State private var stage = "starting…"
    @State private var detail = ""
    private let padTimer = Timer.publish(every: 1.0 / 60.0,
                                         on: .main, in: .common).autoconnect()
    private let gold = Color(red: 0.85, green: 0.65, blue: 0.15)
    private let paleGold = Color(red: 0.96, green: 0.85, blue: 0.55)
    private let deepCrimson = Color(red: 0.23, green: 0.02, blue: 0.05)

    private var bootBlocked: Bool {
        stage != "guest running" && stage != "starting…"
    }

    private func pollController() {
        // 60Hz poll, but only publish @State on change so SwiftUI
        // does not re-render the whole Play surface every frame.
        let newStage = BKRBridge.playStatusSummary()
        if newStage != stage { stage = newStage }
        let newDetail = BKRBridge.playDetailSummary()
        if newDetail != detail { detail = newDetail }
        guard let pad = GCController.current?.extendedGamepad else {
            BKRBridge.setControllerConnected(false, a: false, b: false,
                x: false, y: false, leftShoulder: false,
                rightShoulder: false, plus: false, minus: false,
                up: false, down: false, left: false, right: false,
                stickX: 0, stickY: 0, rightX: 0, rightY: 0)
            return
        }
        BKRBridge.setControllerConnected(true,
            a: pad.buttonA.isPressed, b: pad.buttonB.isPressed,
            x: pad.buttonX.isPressed, y: pad.buttonY.isPressed,
            leftShoulder: pad.leftShoulder.isPressed ||
                pad.leftTrigger.isPressed,
            rightShoulder: pad.rightShoulder.isPressed ||
                pad.rightTrigger.isPressed,
            plus: pad.buttonMenu.isPressed,
            minus: pad.buttonOptions?.isPressed ?? false,
            up: pad.dpad.up.isPressed, down: pad.dpad.down.isPressed,
            left: pad.dpad.left.isPressed,
            right: pad.dpad.right.isPressed,
            stickX: Double(pad.leftThumbstick.xAxis.value),
            stickY: Double(pad.leftThumbstick.yAxis.value),
            rightX: Double(pad.rightThumbstick.xAxis.value),
            rightY: Double(pad.rightThumbstick.yAxis.value))
    }

    var body: some View {
        ZStack {
            GameMetalView().ignoresSafeArea()
            if !bootBlocked {
                TouchControlsView(opacity: opacity,
                                  leftHanded: leftHanded,
                                  haptics: haptics)
            }
            if bootBlocked {
                VStack(spacing: 14) {
                    Image(systemName: "shield.fill")
                        .font(.system(size: 44))
                        .foregroundColor(gold)
                    Text("Can't boot yet")
                        .font(.system(.title, design: .serif).bold())
                        .foregroundColor(.white)
                    Text(stage)
                        .font(.headline)
                        .foregroundColor(paleGold)
                        .multilineTextAlignment(.center)
                    Text(detail)
                        .font(.footnote)
                        .foregroundColor(.white.opacity(0.85))
                        .multilineTextAlignment(.center)
                    Button("⏸ Back to launcher") { onExit() }
                        .font(.headline.bold())
                        .foregroundColor(.black)
                        .padding(.vertical, 10)
                        .padding(.horizontal, 36)
                        .background(gold)
                        .cornerRadius(12)
                }
                .padding(28)
                .frame(maxWidth: 560)
                .background(deepCrimson.opacity(0.94))
                .overlay(RoundedRectangle(cornerRadius: 18)
                    .stroke(gold, lineWidth: 2))
                .cornerRadius(18)
                .padding(24)
            }
            VStack {
                HStack {
                    Button("⏸ Launcher") { onExit() }
                        .font(.headline)
                        .foregroundColor(.white)
                        .padding(8)
                        .background(Color.black.opacity(0.45))
                        .cornerRadius(8)
                    Spacer()
                    if showFps && !detail.isEmpty {
                        Text(detail)
                            .font(.caption2.monospaced())
                            .foregroundColor(.white.opacity(0.9))
                            .padding(8)
                            .background(Color.black.opacity(0.45))
                            .cornerRadius(8)
                            .lineLimit(3)
                    }
                    Text(stage)
                        .font(.caption.bold())
                        .foregroundColor(.white.opacity(0.9))
                        .padding(8)
                        .background(Color.black.opacity(0.45))
                        .cornerRadius(8)
                }
                Spacer()
            }
            .padding()
        }
        .onAppear {
            stage = BKRBridge.playStatusSummary()
            detail = BKRBridge.playDetailSummary()
        }
        .onReceive(padTimer) { _ in pollController() }
        .onChange(of: scenePhase) { phase in
            // m36: background/inactive pauses the guest (last XFB
            // stays on screen); active resumes without a time jump.
            BKRBridge.setPlayPaused(phase != .active)
        }
    }
}
