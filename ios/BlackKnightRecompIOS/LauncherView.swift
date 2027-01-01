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
    @AppStorage("showFps") private var showFps = false
    @AppStorage("haptics") private var haptics = true
    @AppStorage("volume") private var volume = 1.0
    @AppStorage("touchSize") private var touchSize = 1.0
    // m40 performance presets + quality levers (all wired to Play).
    @AppStorage("perfPreset") private var perfPreset = "balanced"
    @AppStorage("anisotropy") private var anisotropy = 4
    @AppStorage("textureFilter") private var textureFilter = 0
    @AppStorage("mipCap") private var mipCap = 0
    @AppStorage("presentFilter") private var presentFilter = 0
    @AppStorage("thermalGuard") private var thermalGuard = 1
    @AppStorage("audioBufferMs") private var audioBufferMs = 50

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
        for rel in ["/Artwork/icon.png", "/Artwork/icon.jpg",
                    "/icon.png", "/icon.jpg",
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
                        .overlay(Color.black.opacity(0.22))
                } else {
                    LinearGradient(colors: [crimson, deepCrimson, .black],
                                   startPoint: .topLeading,
                                   endPoint: .bottomTrailing)
                }
                if playing {
                    GameView(opacity: touchOpacity,
                             leftHanded: leftHanded,
                             showFps: showFps, haptics: haptics,
                             touchSize: touchSize) {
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
                    .font(MedievalFont.title)
                    .tracking(MedievalFont.titleTracking)
                    .foregroundColor(gold)
                    .lineLimit(1).minimumScaleFactor(0.8)
                Text("Standalone native port")
                    .font(MedievalFont.captionStrong)
                    .foregroundColor(paleGold.opacity(0.9))
            }
            ForEach(Tab.allCases, id: \.self) { t in
                Button(t.rawValue) { tab = t }
                    .font(MedievalFont.tab)
                    .tracking(MedievalFont.tabTracking)
                    .foregroundColor(tab == t ? paleGold
                                     : .white.opacity(0.75))
                    .padding(.vertical, 6)
                    .padding(.horizontal, 10)
                    .background(tab == t ? crimson.opacity(0.95)
                                : Color.black.opacity(0.25))
                    .cornerRadius(8)
            }
            Spacer()
        }
        .padding(.horizontal, 20)
        .padding(.vertical, 10)
        .background(Color.black.opacity(0.35))
    }

    @ViewBuilder private var content: some View {
        switch tab {
        case .home: homeTab
        case .display: displayTab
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
                                    widescreen: widescreen,
                                    volume: volume,
                                    anisotropy: anisotropy,
                                    textureFilter: textureFilter,
                                    mipCap: mipCap,
                                    presentFilter: presentFilter,
                                    thermalGuard: thermalGuard,
                                    audioBufferMs: audioBufferMs)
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
                    .font(MedievalFont.button)
                    .tracking(MedievalFont.buttonTracking)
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
                    .font(MedievalFont.display)
                    .tracking(MedievalFont.displayTracking)
                    .lineSpacing(2)
                    .foregroundColor(.white)
                    .shadow(color: .black.opacity(0.7),
                            radius: 4, y: 2)
                Text("Standalone native port")
                    .font(MedievalFont.bodyStrong)
                    .foregroundColor(paleGold)
            }
            Spacer()
            playDisc
            Spacer()
        }
        .padding(.horizontal, 44)
        .padding(.vertical, 18)
    }

    // Medieval settings panels (m39): dark crimson/gold cards like
    // other native-port launchers, no grey system Form, no status.
    private func panel<Content: View>(_ title: String,
            @ViewBuilder _ content: () -> Content) -> some View {
        VStack(alignment: .leading, spacing: 14) {
            Text(title).font(MedievalFont.heading)
                .tracking(MedievalFont.tabTracking)
                .foregroundColor(gold)
            content()
        }
        .padding(22).frame(maxWidth: 620, alignment: .leading)
        .background(deepCrimson.opacity(0.88))
        .cornerRadius(16)
        .shadow(color: .black.opacity(0.45), radius: 10, y: 4)
    }
    private func seg<T: Hashable>(_ label: String, _ sel: Binding<T>,
            _ opts: [(String, T)]) -> some View {
        HStack {
            Text(label).font(MedievalFont.label)
                .foregroundColor(.white)
            Spacer()
            Picker(label, selection: sel) {
                ForEach(opts, id: \.1) { Text($0.0).tag($0.1) }
            }.pickerStyle(.segmented).frame(maxWidth: 340)
        }
    }
    private func tog(_ label: String, _ v: Binding<Bool>) -> some View {
        Toggle(label, isOn: v).font(MedievalFont.label)
            .foregroundColor(.white)
            .tint(crimson)
    }
    private func sliderRow(_ label: String, _ v: Binding<Double>,
            _ range: ClosedRange<Double>) -> some View {
        HStack {
            Text(label).font(MedievalFont.label)
                .foregroundColor(.white)
            Slider(value: v, in: range).tint(gold)
            Text("\(Int(v.wrappedValue * 100))%")
                .font(MedievalFont.counter)
                .foregroundColor(paleGold)
                .frame(width: 52, alignment: .trailing)
        }
    }
    // m40: one tap sets every lever for the device class; touching
    // any lever afterwards switches the preset label to Custom.
    private func applyPreset(_ name: String) {
        applyingPreset = true
        perfPreset = name
        switch name {
        case "low":
            internalScale = 1; fpsMode = "original30"
            anisotropy = 1; textureFilter = 0; mipCap = 4
            presentFilter = 0; thermalGuard = 0; audioBufferMs = 100
            touchOpacity = 0.9; touchSize = 1.1; haptics = false
        case "high":
            internalScale = 2; fpsMode = "native60"
            anisotropy = 8; textureFilter = 1; mipCap = 0
            presentFilter = 0; thermalGuard = 1; audioBufferMs = 25
            touchOpacity = 0.8; touchSize = 1.0; haptics = true
        case "ultra":
            internalScale = 3; fpsMode = "native60"
            anisotropy = 16; textureFilter = 1; mipCap = 0
            presentFilter = 1; thermalGuard = 2; audioBufferMs = 10
            touchOpacity = 0.75; touchSize = 0.95; haptics = true
        default:  // balanced
            internalScale = 2; fpsMode = "original30"
            anisotropy = 4; textureFilter = 0; mipCap = 0
            presentFilter = 0; thermalGuard = 1; audioBufferMs = 50
            touchOpacity = 0.85; touchSize = 1.0; haptics = true
        }
        DispatchQueue.main.async {
            applyingPreset = false; perfPreset = name
        }
    }
    private var displayTab: some View {
        ScrollView { VStack(spacing: 16) {
            panel("Performance") {
                HStack(spacing: 10) {
                    ForEach([("Low", "low"), ("Balanced", "balanced"),
                             ("High", "high"), ("Ultra", "ultra")],
                            id: \.1) { label, name in
                        Button(label) { applyPreset(name) }
                            .font(MedievalFont.tab)
                            .tracking(MedievalFont.tabTracking)
                            .foregroundColor(perfPreset == name
                                             ? .black : paleGold)
                            .padding(.vertical, 10)
                            .frame(maxWidth: .infinity)
                            .background(perfPreset == name ? gold
                                        : Color.black.opacity(0.35))
                            .cornerRadius(12)
                    }
                }
                Text(perfPreset == "custom"
                     ? "Custom — your own mix below."
                     : "Low keeps older iPhones cool and stable. Ultra is for the newest iPhones. Every option below really applies in game.")
                    .font(MedievalFont.caption).lineSpacing(3)
                    .foregroundColor(.white.opacity(0.82))
            }
            panel("Display") {
                seg("Resolution", $internalScale,
                    [("1x · 640p", 1), ("2x · 1280p", 2),
                     ("3x · 1920p", 3)])
                seg("Aspect", $widescreen,
                    [("16:9", true), ("4:3", false)])
                seg("Frame rate", $fpsMode,
                    [("Original 30", "original30"),
                     ("Native 60", "native60")])
                seg("Texture filter", $textureFilter,
                    [("Game", 0), ("Smooth", 1), ("Sharp", 2)])
                seg("Anisotropy", $anisotropy,
                    [("Game", 0), ("1x", 1), ("4x", 4),
                     ("8x", 8), ("16x", 16)])
                seg("Mipmaps", $mipCap,
                    [("Full", 0), ("Half", 4), ("Low", 2)])
                seg("Screen filter", $presentFilter,
                    [("Smooth", 0), ("Sharp", 1)])
                seg("Heat guard", $thermalGuard,
                    [("Strict", 0), ("Balanced", 1), ("Performance", 2)])
                seg("Audio latency", $audioBufferMs,
                    [("Stable", 100), ("Normal", 50),
                     ("Low", 25), ("Ultra low", 10)])
                tog("FPS counter", $showFps)
                Text("Shadows are drawn by the game itself, so their detail follows Resolution. Options apply when you tap Play.")
                    .font(MedievalFont.caption).lineSpacing(3)
                    .foregroundColor(.white.opacity(0.82))
            }
        }.padding(20) }
        .onChange(of: internalScale) { _ in markCustom() }
        .onChange(of: fpsMode) { _ in markCustom() }
        .onChange(of: anisotropy) { _ in markCustom() }
        .onChange(of: textureFilter) { _ in markCustom() }
    }
    private func markCustom() {
        if !applyingPreset { perfPreset = "custom" }
    }
    @State private var applyingPreset = false
    private var controlsTab: some View {
        ScrollView { panel("Controls") {
            sliderRow("Touch opacity", $touchOpacity, 0.2...1.0)
            sliderRow("Button size", $touchSize, 0.8...1.3)
            tog("Left-handed layout", $leftHanded)
            tog("Touch haptics", $haptics)
            Text(GCController.current != nil
                 ? "Controller connected — it works in game."
                 : "No controller connected. Touch controls work in game.")
                .font(MedievalFont.caption).lineSpacing(3)
                    .foregroundColor(.white.opacity(0.82))
        }.padding(20) }
    }
    private var settingsTab: some View {
        ScrollView { VStack(spacing: 16) {
            panel("Settings") {
                sliderRow("Game volume", $volume, 0...1.0)
                Button("Reset settings", role: .destructive) {
                    internalScale = 1; widescreen = true
                    fpsMode = "original30"; touchOpacity = 0.85
                    touchSize = 1.0; volume = 1.0
                    leftHanded = false; showFps = false; haptics = true
                    applyPreset("balanced"); internalScale = 1
                    perfPreset = "custom"
                }.font(MedievalFont.bodyStrong)
                    .foregroundColor(paleGold)
            }
            panel("About") {
                HStack {
                    Text("Sonic and the Black Knight")
                        .font(MedievalFont.bodyStrong)
                        .foregroundColor(.white)
                    Spacer()
                    Text("Version \(Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "0.1")")
                        .font(MedievalFont.caption)
                        .foregroundColor(.white.opacity(0.8))
                }
                Text("A standalone native iOS port. The original game code is recompiled to run directly on your iPhone with Metal graphics, touchscreen and controller support — not an emulator, and no game files to import.")
                    .font(MedievalFont.body).lineSpacing(3)
                    .foregroundColor(.white.opacity(0.92))
                Text("Built with the BlackKnightRecomp recompilation project by yunophilia (GPL-2.0). Sonic and the Black Knight is a trademark of SEGA. This is an unofficial fan project; bring your own copy of the game.")
                    .font(MedievalFont.caption).lineSpacing(3)
                    .foregroundColor(.white.opacity(0.78))
            }
        }.padding(20) }
    }
}

// Play surface: Metal view + touchscreen overlay + pause/back. When
// the session cannot boot (placeholder build, missing data), a big
// medieval panel says the exact boot stage and next step instead of
// a fake game screen (m32).
struct GameView: View {
    var opacity: Double
    var leftHanded: Bool
    var showFps: Bool = false
    var haptics: Bool = true
    var touchSize: Double = 1.0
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

    // One plain line when boot is blocked. The full diagnostics
    // detail string stays internal (FPS token only) -- Gabe asked
    // for the weird top text / panel clutter gone.
    private var blockedMessage: String {
        stage.contains("placeholder")
            ? "This build has no game code linked yet."
            : "This build can't start the game yet."
    }

    private var fpsText: String? {
        // detail starts "NN fps (present NN), ..." when running.
        guard let head = detail.split(separator: " ").first,
              let fps = Int(head), detail.contains("fps")
        else { return nil }
        return "\(fps) FPS"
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
                                  haptics: haptics,
                                  sizeScale: touchSize)
            }
            if bootBlocked {
                VStack(spacing: 14) {
                    Image(systemName: "shield.fill")
                        .font(.system(size: 44))
                        .foregroundColor(gold)
                    Text("Can't boot yet")
                        .font(MedievalFont.title)
                        .tracking(MedievalFont.titleTracking)
                        .foregroundColor(.white)
                    Text(blockedMessage)
                        .font(MedievalFont.bodyStrong)
                        .foregroundColor(paleGold)
                        .multilineTextAlignment(.center)
                    Button("Back to launcher") { onExit() }
                        .font(MedievalFont.button)
                        .foregroundColor(.black)
                        .padding(.vertical, 10)
                        .padding(.horizontal, 36)
                        .background(gold)
                        .cornerRadius(12)
                }
                .padding(28)
                .frame(maxWidth: 440)
                .background(deepCrimson.opacity(0.94))
                .cornerRadius(18)
                .shadow(color: .black.opacity(0.5), radius: 14, y: 6)
                .padding(24)
            }
            if !bootBlocked {
                VStack {
                    HStack {
                        Button { onExit() } label: {
                            Image(systemName: "pause.fill")
                                .font(MedievalFont.bodyStrong)
                                .foregroundColor(.white)
                                .padding(10)
                                .background(Color.black.opacity(0.4))
                                .clipShape(Circle())
                        }
                        .accessibilityLabel("Back to launcher")
                        Spacer()
                        if showFps, let fpsText {
                            Text(fpsText)
                                .font(MedievalFont.counter)
                                .foregroundColor(.white.opacity(0.9))
                                .padding(8)
                                .background(Color.black.opacity(0.4))
                                .cornerRadius(8)
                        }
                    }
                    Spacer()
                }
                .padding()
            }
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
