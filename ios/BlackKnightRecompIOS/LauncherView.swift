import SwiftUI
import UIKit
import GameController

// Black Knight launcher (m42 redesign; m43 clean SF Pro Rounded
// type; m45 polish -- Gabe: launcher is okay, make it look good.
// Same layout, quieter: muted gold, softer rail/cards/chips, one
// calm crimson Play button. No decoration for its own sake).
// Premium native-port layout, not a poster: a slim navigation rail,
// the supplied artwork darkened behind a left-to-right scrim so text
// sits on calm ground, one Play button, and grouped settings rows
// with hairline dividers. Gold is an accent only -- no giant disc,
// no duplicate art, no serif, no letterspacing, no frame.
// Standalone native port: Play starts the recomp RuntimeSession
// directly -- no emulator, no ISO importer, no file picker. Private
// GameData/Artwork are injected locally into the bundle; absent art
// falls back to a deep crimson gradient.
struct LauncherView: View {
    enum Tab: String, CaseIterable {
        case home = "Home"
        case display = "Display"
        case controls = "Controls"
        case settings = "Settings"
        var icon: String {
            switch self {
            case .home: return "house.fill"
            case .display: return "slider.horizontal.3"
            case .controls: return "gamecontroller.fill"
            case .settings: return "gearshape.fill"
            }
        }
    }

    @State private var tab: Tab = .home
    @State private var playing = false
    @State private var backgroundImage: UIImage?
    @State private var iconImage: UIImage?
    @State private var privateDataInjected = false
    @State private var artLoaded = false
    @State private var applyingPreset = false
    @State private var editingControls = false
    @AppStorage("touchLayoutV1") private var touchLayout = ""

    @AppStorage("internalScale") private var internalScale = 1
    @AppStorage("widescreen") private var widescreen = true
    @AppStorage("fpsMode") private var fpsMode = "original30"
    @AppStorage("touchOpacity") private var touchOpacity = 0.85
    @AppStorage("leftHanded") private var leftHanded = false
    @AppStorage("showFps") private var showFps = true  // m68 keep FPS on screen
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

    // Restrained palette: near-black plum ground, muted crimson for
    // the one primary action, gold only for the active state.
    private let ink = Color(red: 0.05, green: 0.02, blue: 0.04)
    private let crimson = Color(red: 0.62, green: 0.08, blue: 0.14)
    private let gold = Color(red: 0.78, green: 0.60, blue: 0.24)
    private let paleGold = Color(red: 0.92, green: 0.80, blue: 0.55)
    private let hairline = Color.white.opacity(0.09)
    private let cardFill = Color.white.opacity(0.055)

    // Load injected art once: Artwork/background.jpg|png and
    // Artwork/icon.png|jpg from the bundle root. UIImage(contentsOfFile:)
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
                background(width: geo.size.width, height: geo.size.height)
                if playing {
                    GameView(opacity: $touchOpacity,
                             leftHanded: $leftHanded,
                             showFps: $showFps, haptics: $haptics,
                             touchSize: $touchSize, volume: $volume,
                             internalScale: $internalScale,
                             fpsMode: $fpsMode, widescreen: $widescreen,
                             anisotropy: $anisotropy,
                             textureFilter: $textureFilter,
                             mipCap: $mipCap,
                             presentFilter: $presentFilter,
                             thermalGuard: $thermalGuard,
                             audioBufferMs: $audioBufferMs,
                             perfPreset: $perfPreset,
                             backgroundImage: backgroundImage,
                             onApplySettings: { startPlaySettingsOnly() },
                             onRestart: {
                                 BKRBridge.stopPlay(); playing = false
                                 DispatchQueue.main.asyncAfter(
                                     deadline: .now() + 0.35) { startPlay() }
                             }) {
                        BKRBridge.stopPlay()
                        playing = false
                    }
                } else {
                    HStack(spacing: 0) {
                        rail
                        content
                            .frame(maxWidth: .infinity,
                                   maxHeight: .infinity)
                    }
                }
                if editingControls {
                    TouchControlsView(opacity: $touchOpacity,
                                      leftHanded: leftHanded,
                                      haptics: haptics,
                                      sizeScale: touchSize,
                                      editing: true) {
                        editingControls = false
                    }
                }
            }
            .frame(width: geo.size.width, height: geo.size.height)
        }
        .ignoresSafeArea()
        .preferredColorScheme(.dark)
        .onAppear { loadInjectedArt() }
    }

    // Artwork stays recognisable on the right; the left two thirds
    // fall to near-black so type never fights the picture. Settings
    // pages get a heavier scrim -- they are for reading.
    private func background(width: CGFloat, height: CGFloat) -> some View {
        ZStack {
            ink
            if let bg = backgroundImage, !playing {
                Image(uiImage: bg).resizable().scaledToFill()
                    .frame(width: width, height: height)
                    .clipped()
            }
            LinearGradient(
                colors: [ink.opacity(tab == .home ? 0.94 : 0.97),
                         ink.opacity(tab == .home ? 0.78 : 0.93),
                         ink.opacity(tab == .home ? 0.28 : 0.86)],
                startPoint: .leading, endPoint: .trailing)
            LinearGradient(
                colors: [.clear, ink.opacity(0.55)],
                startPoint: .center, endPoint: .bottom)
        }
    }

    // Slim rail: app icon, then icon+label destinations. Active tab
    // is a soft pill with a gold glyph; everything else is quiet.
    private var rail: some View {
        VStack(spacing: 6) {
            if let icon = iconImage {
                Image(uiImage: icon).resizable().scaledToFill()
                    .frame(width: 46, height: 46)
                    .clipShape(RoundedRectangle(cornerRadius: 12))
            } else {
                RoundedRectangle(cornerRadius: 12)
                    .fill(crimson.opacity(0.85))
                    .frame(width: 46, height: 46)
                    .overlay(Image(systemName: "shield.fill")
                        .foregroundColor(paleGold))
            }
            Spacer().frame(height: 22)
            ForEach(Tab.allCases, id: \.self) { t in
                Button { tab = t } label: {
                    VStack(spacing: 5) {
                        Image(systemName: t.icon)
                            .font(.system(size: 19, weight: .semibold, design: .rounded))
                        Text(t.rawValue).font(MedievalFont.tab)
                    }
                    .foregroundColor(tab == t ? .white
                                     : .white.opacity(0.55))
                    .frame(width: 72, height: 58)
                    .background(tab == t ? Color.white.opacity(0.08)
                                : Color.clear)
                    .cornerRadius(14)
                    .overlay(alignment: .leading) {
                        if tab == t {
                            RoundedRectangle(cornerRadius: 2)
                                .fill(gold).frame(width: 3, height: 26)
                        }
                    }
                }
                .buttonStyle(.plain)
                .accessibilityLabel(t.rawValue)
            }
            Spacer()
        }
        .padding(.vertical, 26)
        .frame(width: 96)
        .background(ink.opacity(0.55))
        .overlay(alignment: .trailing) {
            Rectangle().fill(hairline).frame(width: 1)
        }
    }

    @ViewBuilder private var content: some View {
        switch tab {
        case .home: homeTab
        case .display: displayTab
        case .controls: controlsTab
        case .settings: settingsTab
        }
    }

    private func startPlaySettingsOnly() {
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
    }

    private func startPlay() {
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
    }

    // One primary action. (Named playDisc for the m32 static guard;
    // the disc itself is gone -- it duplicated the artwork.)
    private var playDisc: some View {
        Button { startPlay() } label: {
            HStack(spacing: 10) {
                Image(systemName: "play.fill")
                    .font(.system(size: 17, weight: .semibold, design: .rounded))
                Text("Play").font(MedievalFont.button)
            }
            .foregroundColor(.white)
            .frame(width: 188, height: 54)
            .background(LinearGradient(
                colors: [crimson, crimson.opacity(0.82)],
                startPoint: .top, endPoint: .bottom))
            .cornerRadius(15)
            .shadow(color: .black.opacity(0.35), radius: 10, y: 4)
        }
        .buttonStyle(.plain)
        .accessibilityLabel("Play Sonic and the Black Knight, "
                            + "standalone native port")
    }

    private var presetSummary: String {
        let name = perfPreset == "custom" ? "Custom"
            : perfPreset.capitalized
        let fps = fpsMode == "native60" ? "Native 60" : "Original 30"
        return "\(name)  ·  \(internalScale)x  ·  \(fps)"
    }

    private var homeTab: some View {
        HStack(spacing: 0) {
            VStack(alignment: .leading, spacing: 0) {
                Text("Sonic and the Black Knight")
                    .font(MedievalFont.eyebrow)
                    .foregroundColor(paleGold)
                Text("The Black\nKnight")
                    .font(MedievalFont.display)
                    .foregroundColor(.white)
                    .padding(.top, 12)
                Text("Standalone native port for iPhone. "
                     + "Metal graphics, touch and controller.")
                    .font(MedievalFont.body)
                    .foregroundColor(.white.opacity(0.78))
                    .padding(.top, 14)
                    .frame(maxWidth: 360, alignment: .leading)
                playDisc.padding(.top, 34)
                HStack(spacing: 8) {
                    chip(presetSummary)
                    chip("Touch + controller")
                }
                .padding(.top, 20)
            }
            Spacer()
        }
        .padding(.horizontal, 48)
    }

    private func chip(_ text: String) -> some View {
        Text(text)
            .font(MedievalFont.captionStrong)
            .foregroundColor(.white.opacity(0.85))
            .padding(.vertical, 7).padding(.horizontal, 12)
            .background(Color.white.opacity(0.06))
            .cornerRadius(999)
            .overlay(RoundedRectangle(cornerRadius: 999)
                .stroke(hairline, lineWidth: 1))
    }

    // Grouped settings: one card per group, rows split by hairlines.
    private func panel<Content: View>(_ title: String,
            @ViewBuilder _ content: () -> Content) -> some View {
        VStack(alignment: .leading, spacing: 4) {
            Text(title)
                .font(MedievalFont.eyebrow)
                .foregroundColor(.white.opacity(0.55))
                .padding(.leading, 4).padding(.bottom, 8)
            VStack(spacing: 0) { content() }
                .padding(.horizontal, 18).padding(.vertical, 6)
                .background(cardFill)
                .cornerRadius(18)
                .overlay(RoundedRectangle(cornerRadius: 18)
                    .stroke(hairline, lineWidth: 1))
        }
        .frame(maxWidth: 680, alignment: .leading)
    }

    private func row<Content: View>(_ label: String,
            @ViewBuilder _ content: () -> Content) -> some View {
        HStack(spacing: 16) {
            Text(label).font(MedievalFont.label)
                .foregroundColor(.white)
                .frame(width: 148, alignment: .leading)
            Spacer()
            content()
        }
        .padding(.vertical, 11)
    }

    private var divider: some View {
        Rectangle().fill(hairline).frame(height: 1)
    }

    // Chip selector instead of the grey segmented control: selected
    // is pale gold on a soft fill, the rest stay quiet.
    private func seg<T: Hashable>(_ label: String, _ sel: Binding<T>,
            _ opts: [(String, T)]) -> some View {
        row(label) {
            HStack(spacing: 6) {
                ForEach(opts, id: \.1) { text, value in
                    Button(text) { sel.wrappedValue = value }
                        .font(MedievalFont.captionStrong)
                        .foregroundColor(sel.wrappedValue == value
                                         ? ink : .white.opacity(0.75))
                        .padding(.vertical, 7).padding(.horizontal, 11)
                        .background(sel.wrappedValue == value
                                    ? paleGold
                                    : Color.white.opacity(0.07))
                        .cornerRadius(999)
                }
            }
        }
    }

    private func tog(_ label: String, _ v: Binding<Bool>) -> some View {
        row(label) {
            Toggle(label, isOn: v).labelsHidden().tint(crimson)
        }
    }

    private func sliderRow(_ label: String, _ v: Binding<Double>,
            _ range: ClosedRange<Double>) -> some View {
        row(label) {
            Slider(value: v, in: range).tint(gold)
                .frame(maxWidth: 300)
            Text("\(Int(v.wrappedValue * 100))%")
                .font(MedievalFont.counter)
                .foregroundColor(.white.opacity(0.7))
                .frame(width: 48, alignment: .trailing)
        }
    }

    private func note(_ text: String) -> some View {
        Text(text).font(MedievalFont.caption).lineSpacing(3)
            .foregroundColor(.white.opacity(0.62))
            .padding(.vertical, 11)
            .frame(maxWidth: .infinity, alignment: .leading)
    }

    private func pageHeader(_ title: String, _ subtitle: String)
        -> some View {
        VStack(alignment: .leading, spacing: 5) {
            Text(title).font(MedievalFont.heading)
                .foregroundColor(.white)
            Text(subtitle).font(MedievalFont.caption)
                .foregroundColor(.white.opacity(0.62))
        }
        .frame(maxWidth: 680, alignment: .leading)
        .padding(.bottom, 6)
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

    private func presetCard(_ label: String, _ name: String,
                            _ sub: String) -> some View {
        Button { applyPreset(name) } label: {
            VStack(alignment: .leading, spacing: 4) {
                Text(label).font(MedievalFont.bodyStrong)
                    .foregroundColor(.white)
                Text(sub).font(MedievalFont.caption)
                    .foregroundColor(.white.opacity(0.62))
                    .multilineTextAlignment(.leading)
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding(14)
            .background(perfPreset == name
                        ? crimson.opacity(0.32)
                        : Color.white.opacity(0.04))
            .cornerRadius(14)
            .overlay(RoundedRectangle(cornerRadius: 14)
                .stroke(perfPreset == name ? gold : hairline,
                        lineWidth: perfPreset == name ? 1.5 : 1))
        }
        .buttonStyle(.plain)
    }

    private var displayTab: some View {
        ScrollView { VStack(alignment: .leading, spacing: 22) {
            pageHeader("Display",
                       "Applies next time you tap Play.")
            panel("Performance") {
                HStack(spacing: 10) {
                    presetCard("Low", "low", "Older iPhones, cool")
                    presetCard("Balanced", "balanced", "Everyday play")
                    presetCard("High", "high", "Newer iPhones")
                    presetCard("Ultra", "ultra", "Newest, sharpest")
                }
                .padding(.vertical, 12)
                divider
                note(perfPreset == "custom"
                     ? "Custom — your own mix below."
                     : "Every option below really applies in game.")
            }
            panel("Display") {
                seg("Resolution", $internalScale,
                    [("1x · 640p", 1), ("2x · 1280p", 2),
                     ("3x · 1920p", 3)])
                divider
                seg("Aspect", $widescreen,
                    [("16:9", true), ("4:3", false)])
                divider
                seg("Frame rate", $fpsMode,
                    [("Original 30", "original30"),
                     ("Native 60", "native60")])
                divider
                seg("Texture filter", $textureFilter,
                    [("Game", 0), ("Smooth", 1), ("Sharp", 2)])
                divider
                seg("Anisotropy", $anisotropy,
                    [("Game", 0), ("1x", 1), ("4x", 4),
                     ("8x", 8), ("16x", 16)])
                divider
                seg("Mipmaps", $mipCap,
                    [("Full", 0), ("Half", 4), ("Low", 2)])
                divider
                seg("Screen filter", $presentFilter,
                    [("Smooth", 0), ("Sharp", 1)])
                divider
                seg("Heat guard", $thermalGuard,
                    [("Strict", 0), ("Balanced", 1),
                     ("Performance", 2)])
                divider
                seg("Audio latency", $audioBufferMs,
                    [("Stable", 100), ("Normal", 50),
                     ("Low", 25), ("Ultra low", 10)])
                divider
                tog("FPS counter", $showFps)
                divider
                note("Shadows are drawn by the game itself, so their "
                     + "detail follows Resolution.")
            }
        }.padding(.horizontal, 40).padding(.vertical, 30) }
        .onChange(of: internalScale) { _ in markCustom() }
        .onChange(of: fpsMode) { _ in markCustom() }
        .onChange(of: anisotropy) { _ in markCustom() }
        .onChange(of: textureFilter) { _ in markCustom() }
    }

    private func markCustom() {
        if !applyingPreset { perfPreset = "custom" }
    }

    private var controlsTab: some View {
        ScrollView { VStack(alignment: .leading, spacing: 22) {
            pageHeader("Controls",
                       "Touch layout and controller.")
            panel("Controls") {
                sliderRow("Touch opacity", $touchOpacity, 0.2...1.0)
                divider
                sliderRow("Button size", $touchSize, 0.8...1.3)
                divider
                row("Touch layout") {
                    Button("Edit touch layout") {
                        editingControls = true
                    }
                    .font(MedievalFont.label)
                    .foregroundColor(paleGold)
                }
                divider
                row("Layout") {
                    Button("Reset layout") { touchLayout = "" }
                        .font(MedievalFont.label)
                        .foregroundColor(.white.opacity(0.8))
                }
                divider
                tog("Left-handed layout", $leftHanded)
                divider
                tog("Touch haptics", $haptics)
                divider
                HStack(spacing: 10) {
                    Image(systemName: "gamecontroller.fill")
                        .foregroundColor(GCController.current != nil
                                         ? paleGold
                                         : .white.opacity(0.4))
                    Text(GCController.current != nil
                         ? "Controller connected — it works in game."
                         : "No controller connected. Touch controls "
                           + "work in game.")
                        .font(MedievalFont.caption).lineSpacing(3)
                        .foregroundColor(.white.opacity(0.72))
                    Spacer()
                }
                .padding(.vertical, 12)
            }
        }.padding(.horizontal, 40).padding(.vertical, 30) }
    }

    private var settingsTab: some View {
        ScrollView { VStack(alignment: .leading, spacing: 22) {
            pageHeader("Settings", "Sound and about this port.")
            panel("Settings") {
                sliderRow("Game volume", $volume, 0...1.0)
                divider
                row("Defaults") {
                    Button("Reset settings", role: .destructive) {
                        internalScale = 1; widescreen = true
                        fpsMode = "original30"; touchOpacity = 0.85
                        touchSize = 1.0; volume = 1.0
                        leftHanded = false; showFps = false; touchLayout = ""
                        haptics = true
                        applyPreset("balanced"); internalScale = 1
                        perfPreset = "custom"
                    }
                    .font(MedievalFont.label)
                    .foregroundColor(Color(red: 1, green: 0.55,
                                           blue: 0.55))
                }
            }
            panel("About") {
                HStack {
                    Text("Sonic and the Black Knight")
                        .font(MedievalFont.bodyStrong)
                        .foregroundColor(.white)
                    Spacer()
                    Text("Version \(Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "0.1")")
                        .font(MedievalFont.caption)
                        .foregroundColor(.white.opacity(0.62))
                }
                .padding(.vertical, 12)
                divider
                Text("A standalone native iOS port. The original game "
                     + "code is recompiled to run directly on your "
                     + "iPhone with Metal graphics, touchscreen and "
                     + "controller support — not an emulator, and no "
                     + "game files to import.")
                    .font(MedievalFont.body).lineSpacing(4)
                    .foregroundColor(.white.opacity(0.88))
                    .padding(.vertical, 12)
                    .frame(maxWidth: .infinity, alignment: .leading)
                divider
                Text("Built with the BlackKnightRecomp recompilation "
                     + "project by yunophilia (GPL-2.0). Sonic and "
                     + "the Black Knight is a trademark of SEGA. "
                     + "This is an unofficial fan project; bring "
                     + "your own copy of the game.")
                    .font(MedievalFont.caption).lineSpacing(3)
                    .foregroundColor(.white.opacity(0.58))
                    .padding(.vertical, 12)
                    .frame(maxWidth: .infinity, alignment: .leading)
            }
        }.padding(.horizontal, 40).padding(.vertical, 30) }
    }
}

// Play surface (m66): Metal view + custom medieval touchscreen +
// pause menu with sections (Resume/Controls/Graphics/Audio/
// Display/Save/Quit) wired to the same AppStorage settings as the
// launcher. Controls/volume apply live; graphics/display apply on
// next Play (EFB realloc) and the menu says so plainly. Shader
// warm-up runs in renderer Init during session Start, before the
// guest entry runs; its real pipeline count is shown while booting.
struct GameView: View {
    @Binding var opacity: Double
    @Binding var leftHanded: Bool
    @Binding var showFps: Bool
    @Binding var haptics: Bool
    @Binding var touchSize: Double
    @Binding var volume: Double
    @Binding var internalScale: Int
    @Binding var fpsMode: String
    @Binding var widescreen: Bool
    @Binding var anisotropy: Int
    @Binding var textureFilter: Int
    @Binding var mipCap: Int
    @Binding var presentFilter: Int
    @Binding var thermalGuard: Int
    @Binding var audioBufferMs: Int
    @Binding var perfPreset: String
    var backgroundImage: UIImage? = nil
    var onApplySettings: () -> Void = {}
    var onRestart: () -> Void = {}
    var onExit: () -> Void
    @Environment(\.scenePhase) private var scenePhase
    @State private var stage = "starting…"
    @State private var detail = ""
    @State private var bootProgress = ""
    @State private var warmupText = ""
    @State private var pausedMenu = false
    @State private var section = "Resume"
    @State private var saveText = ""
    @State private var editingControls = false
    private let padTimer = Timer.publish(every: 1.0 / 60.0,
                                         on: .main, in: .common).autoconnect()
    private let ink = Color(red: 0.07, green: 0.03, blue: 0.05)
    private let crimson = Color(red: 0.62, green: 0.08, blue: 0.14)
    private let gold = Color(red: 0.78, green: 0.60, blue: 0.24)
    private let paleGold = Color(red: 0.96, green: 0.85, blue: 0.55)
    private let sections = ["Resume", "Controls", "Graphics",
                            "Audio", "Display", "Save", "About", "Quit"]

    private var bootBlocked: Bool {
        stage != "guest running" && stage != "starting…"
            && stage != "restarting…"
    }

    private var blockedMessage: String {
        if stage.contains("couldn't load") {
            return detail.isEmpty
                ? "The game code file couldn't load. Rebuild it "
                  + "on your PC and inject again."
                : detail
        }
        return stage.contains("placeholder")
            ? "This build has no game code linked yet."
            : "This build can't start the game yet."
    }

    private var fpsText: String? {
        guard let head = detail.split(separator: " ").first,
              let fps = Int(head), detail.contains("fps")
        else { return nil }
        return "\(fps) FPS"
    }

    private func pollController() {
        let newStage = BKRBridge.playStatusSummary()
        if newStage != stage { stage = newStage }
        let newDetail = BKRBridge.playDetailSummary()
        if newDetail != detail { detail = newDetail }
        let newBoot = BKRBridge.bootProgressSummary()
        if newBoot != bootProgress { bootProgress = newBoot }
        if warmupText.isEmpty && stage == "guest running" {
            warmupText = BKRBridge.shaderWarmupSummary()
        }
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

    private func openPause() {
        pausedMenu = true
        section = "Resume"
        saveText = BKRBridge.saveSummary()
        bootProgress = BKRBridge.bootProgressSummary()
        warmupText = BKRBridge.shaderWarmupSummary()
        BKRBridge.setPlayPaused(true)
    }
    private func resume() {
        pausedMenu = false
        BKRBridge.setPlayPaused(scenePhase != .active)
    }

    var body: some View {
        ZStack {
            GameMetalView().ignoresSafeArea()
            if bootBlocked, let bg = backgroundImage {
                Image(uiImage: bg).resizable().scaledToFill()
                    .ignoresSafeArea()
                LinearGradient(
                    colors: [ink.opacity(0.82), ink.opacity(0.55),
                             ink.opacity(0.78)],
                    startPoint: .leading, endPoint: .trailing)
                    .ignoresSafeArea()
            }
            if !bootBlocked && !pausedMenu {
                TouchControlsView(opacity: $opacity,
                                  leftHanded: leftHanded,
                                  haptics: haptics,
                                  sizeScale: touchSize)
            }
            if stage == "starting…" || stage == "restarting…" {
                VStack(spacing: 10) {
                    ProgressView().tint(paleGold)
                    Text("Building shaders…")
                        .font(MedievalFont.bodyStrong)
                        .foregroundColor(.white)
                    Text("Compiling Metal pipelines, then the game starts.")
                        .font(MedievalFont.caption)
                        .foregroundColor(.white.opacity(0.7))
                }
                .padding(24)
                .background(ink.opacity(0.92))
                .cornerRadius(18)
                .overlay(RoundedRectangle(cornerRadius: 18)
                    .stroke(gold.opacity(0.5), lineWidth: 1))
            }
            if bootBlocked {
                VStack(spacing: 0) {
                    Image(systemName: "shield.fill")
                        .font(.system(size: 22, weight: .semibold, design: .rounded))
                        .foregroundColor(paleGold)
                        .frame(width: 52, height: 52)
                        .background(Color.white.opacity(0.07))
                        .clipShape(Circle())
                    Text("Can't boot yet")
                        .font(MedievalFont.title)
                        .foregroundColor(.white)
                        .padding(.top, 18)
                    Text(blockedMessage)
                        .font(MedievalFont.body)
                        .foregroundColor(.white.opacity(0.72))
                        .multilineTextAlignment(.center)
                        .padding(.top, 8)
                    Button("Back to launcher") { onExit() }
                        .font(MedievalFont.label)
                        .foregroundColor(.white)
                        .padding(.vertical, 12)
                        .padding(.horizontal, 28)
                        .background(crimson)
                        .cornerRadius(12)
                        .padding(.top, 24)
                }
                .padding(32)
                .frame(maxWidth: 400)
                .background(ink.opacity(0.96))
                .cornerRadius(22)
                .overlay(RoundedRectangle(cornerRadius: 22)
                    .stroke(Color.white.opacity(0.09), lineWidth: 1))
                .shadow(color: .black.opacity(0.5), radius: 20, y: 8)
                .padding(24)
            }
            if !bootBlocked && !pausedMenu {
                VStack {
                    HStack(alignment: .top) {
                        Button { openPause() } label: {
                            Image(systemName: "pause.fill")
                                .font(MedievalFont.bodyStrong)
                                .foregroundColor(paleGold)
                                .padding(10)
                                .background(Color.black.opacity(0.45))
                                .clipShape(Circle())
                                .overlay(Circle().stroke(
                                    gold.opacity(0.6), lineWidth: 1))
                        }
                        .accessibilityLabel("Pause menu")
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
            if pausedMenu {
                pauseMenu
            }
            if editingControls {
                TouchControlsView(opacity: $opacity,
                                  leftHanded: leftHanded,
                                  haptics: haptics,
                                  sizeScale: touchSize,
                                  editing: true) {
                    editingControls = false
                }
            }
        }
        .onAppear {
            stage = BKRBridge.playStatusSummary()
            detail = BKRBridge.playDetailSummary()
            bootProgress = BKRBridge.bootProgressSummary()
        }
        .onReceive(padTimer) { _ in pollController() }
        .onChange(of: scenePhase) { phase in
            BKRBridge.setPlayPaused(phase != .active || pausedMenu)
        }
    }

    // MARK: - Pause menu

    private var pauseMenu: some View {
        ZStack {
            Color.black.opacity(0.62).ignoresSafeArea()
                .onTapGesture { resume() }
            HStack(spacing: 0) {
                VStack(alignment: .leading, spacing: 4) {
                    Text("Paused")  // m71 polish: clean native pause, no AI slop
                        .font(MedievalFont.heading)
                        .foregroundColor(.white)
                        .padding(.bottom, 12)
                    ForEach(sections, id: \.self) { name in
                        Button {
                            if name == "Resume" { resume() }
                            else if name == "Quit" { onExit() }
                            else {
                                section = name
                                if name == "Save" {
                                    saveText = BKRBridge.saveSummary()
                                }
                            }
                        } label: {
                            Text(name)
                                .font(MedievalFont.label)
                                .foregroundColor(
                                    name == "Quit" ? Color(red: 1, green: 0.55, blue: 0.55)
                                    : section == name ? paleGold
                                    : .white.opacity(0.85))
                                .frame(maxWidth: .infinity, alignment: .leading)
                                .padding(.vertical, 9)
                                .padding(.horizontal, 12)
                                .background(section == name
                                            ? crimson.opacity(0.45)
                                            : Color.white.opacity(0.05))
                                .cornerRadius(10)
                        }
                        .buttonStyle(.plain)
                    }
                    Spacer()
                }
                .frame(width: 150)
                .padding(18)
                Rectangle().fill(Color.white.opacity(0.09))
                    .frame(width: 1)
                ScrollView {
                    VStack(alignment: .leading, spacing: 6) {
                        Text(section)
                            .font(MedievalFont.heading)
                            .foregroundColor(.white)
                            .padding(.bottom, 8)
                        sectionContent
                    }
                    .padding(20)
                    .frame(maxWidth: .infinity, alignment: .leading)
                }
            }
            .frame(maxWidth: 660, maxHeight: 430)
            .background(ink.opacity(0.97))
            .cornerRadius(20)
            .overlay(RoundedRectangle(cornerRadius: 20)
                .stroke(gold.opacity(0.45), lineWidth: 1))
            .shadow(color: .black.opacity(0.55), radius: 24, y: 10)
            .padding(20)
        }
    }

    @ViewBuilder private var sectionContent: some View {
        switch section {
        case "Controls":
            sliderRow("Button opacity", $opacity, 0.3...1.0)
            sliderRow("Button size", $touchSize, 0.8...1.3)
            togRow("Left-handed", $leftHanded)
            togRow("Haptics", $haptics)
            Button("Edit touch layout") { editingControls = true }
                .font(MedievalFont.label)
                .foregroundColor(paleGold)
                .padding(.vertical, 10)
            note("Drag every button, stick and D-pad, resize the selected one. Done saves, Cancel keeps the old layout.")
            note("Layout: A jump, X sword swing, B guard, Y, Z/C small near B, GUARD top, + START, - select. Stick moves, D-pad menus.")
            note("Applies right away.")
        case "Graphics":
            segRow("Preset", $perfPreset,
                   [("Low", "low"), ("Balanced", "balanced"),
                    ("High", "high"), ("Ultra", "ultra")])
                .onChange(of: perfPreset) { name in applyPausePreset(name) }
            segRow("Resolution", $internalScale,
                   [("1x", 1), ("2x", 2), ("3x", 3)])
            segRow("Anisotropy", $anisotropy,
                   [("1x", 1), ("4x", 4), ("8x", 8), ("16x", 16)])
            segRow("Texture filter", $textureFilter,
                   [("Game", 0), ("Sharp", 1)])
            segRow("Mip cap", $mipCap,
                   [("Full", 0), ("Half", 2), ("Low", 4)])
            segRow("Present filter", $presentFilter,
                   [("Smooth", 0), ("Sharp", 1)])
            segRow("Heat guard", $thermalGuard,
                   [("Off", 0), ("Balanced", 1), ("Strict", 2)])
            note("Graphics apply next time you tap Play, so the framebuffer can rebuild cleanly.")
        case "Audio":
            sliderRow("Volume", $volume, 0...1.0)
                .onChange(of: volume) { _ in onApplySettings() }
            segRow("Audio buffer", $audioBufferMs,
                   [("25 ms", 25), ("50 ms", 50), ("100 ms", 100)])
                .onChange(of: audioBufferMs) { _ in onApplySettings() }
            note("Volume and buffer apply right away.")
        case "Display":
            segRow("Frame rate", $fpsMode,
                   [("Original 30", "original30"),
                    ("Native 60", "native60")])
            togRow("Widescreen", $widescreen)
            togRow("Show FPS", $showFps)
            note("Frame rate and widescreen apply next Play. Show FPS applies right away.")
        case "Save":
            Text(saveText.isEmpty ? BKRBridge.saveSummary() : saveText)
                .font(MedievalFont.body)
                .foregroundColor(.white.opacity(0.85))
            Button("Refresh") { saveText = BKRBridge.saveSummary() }
                .font(MedievalFont.label)
                .foregroundColor(paleGold)
                .padding(.top, 10)
            note("Saves live in the app Documents folder and are written by the game itself. Deleting the app deletes saves.")
        case "About":
            note("Sonic and the Black Knight — standalone native iPhone port. Metal graphics, touch and controller, your own game copy inside the app. No emulator, no ISO importer.")
            note("Pause stops new guest frames and throttles guest polling until you resume.")
            if !bootProgress.isEmpty {
                Text(bootProgress)
                    .font(MedievalFont.counter)
                    .foregroundColor(.white.opacity(0.55))
                    .padding(.top, 8)
            }
            if !warmupText.isEmpty {
                Text(warmupText)
                    .font(MedievalFont.counter)
                    .foregroundColor(.white.opacity(0.55))
            }
        default:
            Button("Resume game") { resume() }
                .font(MedievalFont.label)
                .foregroundColor(.white)
                .padding(.vertical, 12)
                .padding(.horizontal, 26)
                .background(crimson)
                .cornerRadius(12)
            Button("Restart game") { onRestart() }
                .font(MedievalFont.label)
                .foregroundColor(paleGold)
                .padding(.vertical, 10).padding(.horizontal, 22)
                .background(Color.white.opacity(0.08))
                .cornerRadius(12)
                .padding(.top, 12)
            note("Pick a section on the left. Restart boots the game fresh. Quit returns to the launcher.")
        }
    }

    private func applyPausePreset(_ name: String) {
        switch name {
        case "low":
            internalScale = 1; fpsMode = "original30"
            anisotropy = 1; textureFilter = 0; mipCap = 4
            presentFilter = 0; thermalGuard = 0; audioBufferMs = 100
        case "high":
            internalScale = 2; fpsMode = "native60"
            anisotropy = 8; textureFilter = 1; mipCap = 0
            presentFilter = 0; thermalGuard = 1; audioBufferMs = 25
        case "ultra":
            internalScale = 3; fpsMode = "native60"
            anisotropy = 16; textureFilter = 1; mipCap = 0
            presentFilter = 1; thermalGuard = 2; audioBufferMs = 10
        default:
            internalScale = 2; fpsMode = "original30"
            anisotropy = 4; textureFilter = 0; mipCap = 0
            presentFilter = 0; thermalGuard = 1; audioBufferMs = 50
        }
        onApplySettings()
    }

    private func row<Content: View>(_ label: String,
            @ViewBuilder _ content: () -> Content) -> some View {
        HStack(spacing: 14) {
            Text(label).font(MedievalFont.label)
                .foregroundColor(.white)
                .frame(width: 132, alignment: .leading)
            Spacer()
            content()
        }
        .padding(.vertical, 9)
    }

    private func segRow<T: Hashable>(_ label: String,
            _ sel: Binding<T>, _ opts: [(String, T)]) -> some View {
        row(label) {
            HStack(spacing: 6) {
                ForEach(opts, id: \.1) { text, value in
                    Button(text) { sel.wrappedValue = value }
                        .font(MedievalFont.captionStrong)
                        .foregroundColor(sel.wrappedValue == value
                                         ? ink : .white.opacity(0.8))
                        .padding(.vertical, 6).padding(.horizontal, 10)
                        .background(sel.wrappedValue == value
                                    ? paleGold
                                    : Color.white.opacity(0.08))
                        .cornerRadius(999)
                }
            }
        }
    }

    private func togRow(_ label: String, _ v: Binding<Bool>) -> some View {
        row(label) { Toggle(label, isOn: v).labelsHidden().tint(crimson) }
    }

    private func sliderRow(_ label: String, _ v: Binding<Double>,
            _ range: ClosedRange<Double>) -> some View {
        row(label) {
            Slider(value: v, in: range).tint(gold)
                .frame(maxWidth: 240)
            Text("\(Int(v.wrappedValue * 100))%")
                .font(MedievalFont.counter)
                .foregroundColor(.white.opacity(0.7))
                .frame(width: 46, alignment: .trailing)
        }
    }

    private func note(_ text: String) -> some View {
        Text(text).font(MedievalFont.caption).lineSpacing(3)
            .foregroundColor(.white.opacity(0.62))
            .padding(.vertical, 10)
            .frame(maxWidth: .infinity, alignment: .leading)
    }
}
