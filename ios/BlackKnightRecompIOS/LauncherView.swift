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
                                    volume: volume)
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
                Text("Standalone native port")
                    .font(.headline)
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
            Text(title).font(.system(.title3, design: .serif).bold())
                .foregroundColor(gold)
            content()
        }
        .padding(22).frame(maxWidth: 620, alignment: .leading)
        .background(deepCrimson.opacity(0.88))
        .overlay(RoundedRectangle(cornerRadius: 16)
            .stroke(gold.opacity(0.6), lineWidth: 1.5))
        .cornerRadius(16)
    }
    private func seg<T: Hashable>(_ label: String, _ sel: Binding<T>,
            _ opts: [(String, T)]) -> some View {
        HStack {
            Text(label).foregroundColor(.white)
            Spacer()
            Picker(label, selection: sel) {
                ForEach(opts, id: \.1) { Text($0.0).tag($0.1) }
            }.pickerStyle(.segmented).frame(maxWidth: 340)
        }
    }
    private func tog(_ label: String, _ v: Binding<Bool>) -> some View {
        Toggle(label, isOn: v).foregroundColor(.white)
            .tint(crimson)
    }
    private func sliderRow(_ label: String, _ v: Binding<Double>,
            _ range: ClosedRange<Double>) -> some View {
        HStack {
            Text(label).foregroundColor(.white)
            Slider(value: v, in: range).tint(gold)
            Text("\(Int(v.wrappedValue * 100))%")
                .foregroundColor(paleGold).monospacedDigit()
                .frame(width: 52, alignment: .trailing)
        }
    }
    private var displayTab: some View {
        ScrollView { panel("Display") {
            seg("Resolution", $internalScale,
                [("1x · 640p", 1), ("2x · 1280p", 2),
                 ("3x · 1920p", 3)])
            seg("Aspect", $widescreen,
                [("16:9", true), ("4:3", false)])
            seg("Frame rate", $fpsMode,
                [("Original 30", "original30"),
                 ("Native 60", "native60")])
            tog("FPS counter", $showFps)
            Text("Resolution, aspect and frame rate apply when you tap Play. Real frames only — no frame generation.")
                .font(.footnote).foregroundColor(.white.opacity(0.65))
        }.padding(20) }
    }
    private var controlsTab: some View {
        ScrollView { panel("Controls") {
            sliderRow("Touch opacity", $touchOpacity, 0.2...1.0)
            sliderRow("Button size", $touchSize, 0.8...1.3)
            tog("Left-handed layout", $leftHanded)
            tog("Touch haptics", $haptics)
            Text(GCController.current != nil
                 ? "Controller connected — it works in game."
                 : "No controller connected. Touch controls work in game.")
                .font(.footnote).foregroundColor(.white.opacity(0.65))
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
                }.foregroundColor(paleGold)
            }
            panel("About") {
                HStack {
                    Text("Sonic and the Black Knight")
                        .foregroundColor(.white)
                    Spacer()
                    Text("Version \(Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "0.1")")
                        .foregroundColor(.white.opacity(0.65))
                }
                Text("A standalone native iOS port. The original game code is recompiled to run directly on your iPhone with Metal graphics, touchscreen and controller support — not an emulator, and no game files to import.")
                    .font(.footnote).foregroundColor(.white.opacity(0.85))
                Text("Built with the BlackKnightRecomp recompilation project by yunophilia (GPL-2.0). Sonic and the Black Knight is a trademark of SEGA. This is an unofficial fan project; bring your own copy of the game.")
                    .font(.footnote).foregroundColor(.white.opacity(0.6))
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
                        .font(.system(.title, design: .serif).bold())
                        .foregroundColor(.white)
                    Text(blockedMessage)
                        .font(.headline)
                        .foregroundColor(paleGold)
                        .multilineTextAlignment(.center)
                    Button("Back to launcher") { onExit() }
                        .font(.headline.bold())
                        .foregroundColor(.black)
                        .padding(.vertical, 10)
                        .padding(.horizontal, 36)
                        .background(gold)
                        .cornerRadius(12)
                }
                .padding(28)
                .frame(maxWidth: 440)
                .background(deepCrimson.opacity(0.94))
                .overlay(RoundedRectangle(cornerRadius: 18)
                    .stroke(gold, lineWidth: 2))
                .cornerRadius(18)
                .padding(24)
            }
            if !bootBlocked {
                VStack {
                    HStack {
                        Button { onExit() } label: {
                            Image(systemName: "pause.fill")
                                .font(.headline)
                                .foregroundColor(.white)
                                .padding(10)
                                .background(Color.black.opacity(0.4))
                                .clipShape(Circle())
                        }
                        .accessibilityLabel("Back to launcher")
                        Spacer()
                        if showFps, let fpsText {
                            Text(fpsText)
                                .font(.caption.bold().monospacedDigit())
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
