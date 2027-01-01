import SwiftUI
import UIKit
import GameController

// Medieval crimson/gold launcher, always horizontal. Settings persist via
// AppStorage; they are read by the runtime shell when the adapted core
// lands (labels say what is live vs stored-only, no fake toggles).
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

    @AppStorage("internalScale") private var internalScale = 1
    @AppStorage("widescreen") private var widescreen = true
    @AppStorage("fpsMode") private var fpsMode = "original30"
    @AppStorage("touchOpacity") private var touchOpacity = 0.85
    @AppStorage("leftHanded") private var leftHanded = false

    private let crimson = Color(red: 0.45, green: 0.03, blue: 0.08)
    private let gold = Color(red: 0.85, green: 0.65, blue: 0.15)

    // Gabe's private background, injected locally into the bundle
    // (Artwork/background.jpg|png or background.jpg|png). Never in
    // git/CI; absent = medieval gradient fallback, stated in UI.
    private var backgroundImage: UIImage? {
        let bundle = Bundle.main.bundlePath
        for rel in ["/Artwork/background.jpg", "/Artwork/background.png",
                    "/background.jpg", "/background.png"] {
            if let img = UIImage(contentsOfFile: bundle + rel) { return img }
        }
        return nil
    }
    private var privateDataInjected: Bool {
        let bundle = Bundle.main.bundlePath
        return FileManager.default.fileExists(
            atPath: bundle + "/GameData/main.dol")
    }

    var body: some View {
        ZStack {
            if let bg = backgroundImage, !playing {
                Image(uiImage: bg).resizable().scaledToFill()
                    .overlay(Color.black.opacity(0.45)).ignoresSafeArea()
            } else {
                LinearGradient(colors: [crimson, .black],
                               startPoint: .top, endPoint: .bottom)
                    .ignoresSafeArea()
            }
            if playing {
                GameView(opacity: touchOpacity, leftHanded: leftHanded) {
                    BKRBridge.stopPlay()
                    playing = false
                }
            } else {
                VStack(spacing: 0) {
                    header
                    Divider().background(gold.opacity(0.6))
                    content
                        .frame(maxWidth: .infinity, maxHeight: .infinity)
                }
            }
        }
        .preferredColorScheme(.dark)
    }

    private var header: some View {
        HStack(spacing: 18) {
            Text("BLACK KNIGHT")
                .font(.title3.bold())
                .foregroundColor(gold)
            ForEach(Tab.allCases, id: \.self) { t in
                Button(t.rawValue) { tab = t }
                    .font(.headline)
                    .foregroundColor(tab == t ? gold : .white.opacity(0.75))
                    .padding(.vertical, 6)
                    .padding(.horizontal, 10)
                    .background(tab == t ? crimson.opacity(0.9) : .clear)
                    .cornerRadius(8)
            }
            Spacer()
            Text((backgroundImage != nil ? "Background: injected · " : "Background: gradient · ") + (privateDataInjected ? "Private data: injected"
                                     : "Private data: not injected"))
                .font(.caption)
                .foregroundColor(.white.opacity(0.7))
        }
        .padding(.horizontal, 20)
        .padding(.vertical, 10)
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

    private var homeTab: some View {
        VStack(spacing: 16) {
            Text("Sonic and the Black Knight")
                .font(.largeTitle.bold())
                .foregroundColor(.white)
            Text("Native iOS recompilation — spike build, not playable yet")
                .foregroundColor(.white.opacity(0.8))
            Button {
                BKRBridge.configurePlay(withScale: internalScale,
                                        native60: fpsMode == "native60")
                playing = true
            } label: {
                Text("▶  PLAY")
                    .font(.title2.bold())
                    .foregroundColor(.black)
                    .padding(.vertical, 14)
                    .padding(.horizontal, 56)
                    .background(gold)
                    .cornerRadius(12)
            }
            Text(privateDataInjected
                 ? "Private GameData found in bundle."
                 : "No private GameData in this build — Play shows the Metal spike + touchscreen test.")
                .font(.footnote)
                .foregroundColor(.white.opacity(0.65))
                .multilineTextAlignment(.center)
                .padding(.horizontal, 40)
        }
        .padding()
    }

    private var displayTab: some View {
        Form {
            Section("Display") {
                Picker("Internal scale", selection: $internalScale) {
                    Text("1x (native Wii)").tag(1)
                    Text("2x").tag(2)
                }
                Toggle("Widescreen 16:9", isOn: $widescreen)
                Text("Stored now, applied by the renderer when the adapted GX core lands.")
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
                Text("Physical controllers work through the same WPAD feed when the core lands.")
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
            }
            Section("About") {
                Text("Standalone native port. No emulator, no ISO importer. Adapted from BlackKnightRecomp by yunophilia under GPL-2.0-only; Dolphin-derived parts GPL-2.0-or-later. Game data stays private and is never distributed.")
                    .font(.footnote)
            }
        }
    }
}

// Play surface: Metal spike view + touchscreen overlay + pause/back.
struct GameView: View {
    var opacity: Double
    var leftHanded: Bool
    var onExit: () -> Void
    private let padTimer = Timer.publish(every: 1.0 / 60.0,
                                         on: .main, in: .common).autoconnect()
    private func pollController() {
        guard let pad = GCController.current?.extendedGamepad else {
            BKRBridge.setControllerConnected(false, a: false, b: false,
                x: false, y: false, leftShoulder: false,
                rightShoulder: false, stickX: 0, stickY: 0,
                rightX: 0, rightY: 0)
            return
        }
        BKRBridge.setControllerConnected(true,
            a: pad.buttonA.isPressed, b: pad.buttonB.isPressed,
            x: pad.buttonX.isPressed, y: pad.buttonY.isPressed,
            leftShoulder: pad.leftShoulder.isPressed,
            rightShoulder: pad.rightShoulder.isPressed,
            stickX: Double(pad.leftThumbstick.xAxis.value),
            stickY: Double(pad.leftThumbstick.yAxis.value),
            rightX: Double(pad.rightThumbstick.xAxis.value),
            rightY: Double(pad.rightThumbstick.yAxis.value))
    }

    var body: some View {
        ZStack {
            MetalSpikeView().ignoresSafeArea()
            TouchControlsView(opacity: opacity, leftHanded: leftHanded)
            VStack {
                HStack {
                    Button("⏸ Launcher") { onExit() }
                        .font(.headline)
                        .foregroundColor(.white)
                        .padding(8)
                        .background(Color.black.opacity(0.45))
                        .cornerRadius(8)
                    Spacer()
                    Text(BKRBridge.playStatusSummary())
                        .font(.caption)
                        .foregroundColor(.white.opacity(0.85))
                        .padding(8)
                        .background(Color.black.opacity(0.45))
                        .cornerRadius(8)
                }
                Spacer()
            }
            .padding()
        }
        .onReceive(padTimer) { _ in pollController() }
    }
}
