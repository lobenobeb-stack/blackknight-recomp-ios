import SwiftUI

// Premium dark-glass touchscreen overlay: stick left, A/B/X/Y diamond
// right, swing/guard shoulders, +START/-/d-pad. Presses feed
// BKRBridge -> runtime/input/touch_pad.h -> WPAD HLE.
// Multitouch: each button is its own gesture target, stick tracks drag.
struct TouchControlsView: View {
    var opacity: Double
    var leftHanded: Bool
    var haptics: Bool = true
    var sizeScale: Double = 1.0

    @State private var stickOffset: CGSize = .zero
    @State private var pressed: Set<String> = []

    // Premium medieval palette (m41): crimson glass, gold rims,
    // pale-gold labels -- same language as the launcher panels.
    private let gold = Color(red: 0.85, green: 0.65, blue: 0.15)
    private let paleGold = Color(red: 0.96, green: 0.85, blue: 0.55)
    private let crimsonGlass = Color(red: 0.35, green: 0.03,
                                     blue: 0.07)

    private func buzz() {
        guard haptics else { return }
        UIImpactFeedbackGenerator(style: .light).impactOccurred()
    }
    private func feed() {
        BKRBridge.setTouchA(pressed.contains("A"), b: pressed.contains("B"),
                           x: pressed.contains("X"), y: pressed.contains("Y"),
                           swing: pressed.contains("SWING"),
                           guard: pressed.contains("GUARD"),
                           plus: pressed.contains("PLUS"),
                           minus: pressed.contains("MINUS"),
                           up: pressed.contains("UP"),
                           down: pressed.contains("DOWN"),
                           left: pressed.contains("LEFT"),
                           right: pressed.contains("RIGHT"),
                           stickX: Double(stickOffset.width / 44),
                           stickY: Double(-stickOffset.height / 44))
    }

    var body: some View {
        GeometryReader { geo in
            ZStack {
                stick.scaleEffect(sizeScale)
                    .position(x: leftHanded ? geo.size.width - 110 : 110,
                              y: geo.size.height - 110)
                buttons.scaleEffect(sizeScale)
                    .position(x: leftHanded ? 110 : geo.size.width - 110,
                              y: geo.size.height - 110)
                HStack(spacing: 16) {
                    shoulder("MINUS")
                    shoulder("SWING")
                    shoulder("PLUS")
                    shoulder("GUARD")
                }
                .position(x: geo.size.width / 2, y: 44)
                dpad.scaleEffect(sizeScale).position(x: leftHanded ? geo.size.width - 110 : 110,
                              y: geo.size.height - 270)
            }
            .opacity(opacity)
        }
        // Leaving Play mid-press must not leave WPAD buttons/stick
        // stuck down in the runtime feed.
        .onDisappear {
            pressed.removeAll()
            stickOffset = .zero
            feed()
        }
    }

    private var stick: some View {
        ZStack {
            Circle()
                .fill(crimsonGlass.opacity(0.45))
                .overlay(Circle().stroke(
                    LinearGradient(colors: [paleGold, gold],
                                   startPoint: .topLeading,
                                   endPoint: .bottomTrailing),
                    lineWidth: 2.5))
                .overlay(Circle().stroke(gold.opacity(0.35),
                                         lineWidth: 1)
                    .padding(10))
                .frame(width: 130, height: 130)
                .shadow(color: .black.opacity(0.5), radius: 8, y: 4)
            Circle()
                .fill(LinearGradient(colors: [paleGold, gold],
                                     startPoint: .topLeading,
                                     endPoint: .bottomTrailing))
                .overlay(Circle().stroke(
                    Color(red: 0.45, green: 0.32, blue: 0.05),
                    lineWidth: 1.5))
                .frame(width: 56, height: 56)
                .shadow(color: .black.opacity(0.55), radius: 6, y: 3)
                .offset(stickOffset)
            Image(systemName: "shield.fill")
                .font(.system(size: 20, weight: .bold))
                .foregroundColor(crimsonGlass)
                .offset(stickOffset)
        }
        .gesture(
            DragGesture(minimumDistance: 0)
                .onChanged { value in
                    let dx = value.translation.width
                    let dy = value.translation.height
                    let mag = max(sqrt(dx * dx + dy * dy), 1)
                    let clamped = min(mag, 44)
                    stickOffset = CGSize(width: dx / mag * clamped,
                                         height: dy / mag * clamped)
                    feed()
                }
                .onEnded { _ in stickOffset = .zero; feed() }
        )
    }

    // D-pad for menus/story choices (m34 first-level gate).
    private var dpad: some View {
        ZStack {
            faceButton("UP", color: .white).offset(y: -40)
            faceButton("LEFT", color: .white).offset(x: -40)
            faceButton("RIGHT", color: .white).offset(x: 40)
            faceButton("DOWN", color: .white).offset(y: 40)
        }
        .frame(width: 140, height: 140)
        .scaleEffect(0.72)
    }

    private var buttons: some View {
        ZStack {
            faceButton("Y", color: .yellow).offset(y: -52)
            faceButton("X", color: .blue).offset(x: -52)
            faceButton("B", color: .red).offset(x: 52)
            faceButton("A", color: .green).offset(y: 52)
        }
        .frame(width: 170, height: 170)
    }

    private func faceButton(_ label: String, color: Color) -> some View {
        let isPressed = pressed.contains(label)
        return Text(["UP":"▲","DOWN":"▼","LEFT":"◀","RIGHT":"▶"][label] ?? label)
            .font(MedievalFont.touchFace)
            .foregroundColor(isPressed ? .black : color)
            .frame(width: 58, height: 58)
            .background(
                Circle().fill(isPressed
                    ? LinearGradient(colors: [paleGold, gold],
                                     startPoint: .top,
                                     endPoint: .bottom)
                    : LinearGradient(
                        colors: [crimsonGlass.opacity(0.72),
                                 Color.black.opacity(0.55)],
                        startPoint: .top, endPoint: .bottom)))
            .overlay(Circle().stroke(
                LinearGradient(colors: [paleGold, gold],
                               startPoint: .topLeading,
                               endPoint: .bottomTrailing),
                lineWidth: 2))
            .shadow(color: isPressed ? gold.opacity(0.8)
                                     : .black.opacity(0.5),
                    radius: isPressed ? 12 : 6, y: 3)
            .scaleEffect(isPressed ? 0.92 : 1.0)
            .animation(.easeOut(duration: 0.08), value: isPressed)
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { _ in if !pressed.contains(label) { buzz() }; pressed.insert(label); feed() }
                    .onEnded { _ in pressed.remove(label); feed() }
            )
    }

    private func shoulder(_ label: String) -> some View {
        let isPressed = pressed.contains(label)
        return Text(label == "PLUS" ? "+ START" : label == "MINUS" ? "−" : label)
            .font(MedievalFont.touchShoulder)
            .tracking(0.6)
            .foregroundColor(isPressed ? .black : paleGold)
            .padding(.vertical, 10)
            .padding(.horizontal, 22)
            .background(
                RoundedRectangle(cornerRadius: 14).fill(isPressed
                    ? LinearGradient(colors: [paleGold, gold],
                                     startPoint: .top,
                                     endPoint: .bottom)
                    : LinearGradient(
                        colors: [crimsonGlass.opacity(0.72),
                                 Color.black.opacity(0.55)],
                        startPoint: .top, endPoint: .bottom)))
            .overlay(RoundedRectangle(cornerRadius: 14)
                .stroke(LinearGradient(colors: [paleGold, gold],
                                       startPoint: .topLeading,
                                       endPoint: .bottomTrailing),
                        lineWidth: 1.8))
            .shadow(color: isPressed ? gold.opacity(0.8)
                                     : .black.opacity(0.5),
                    radius: isPressed ? 12 : 6, y: 3)
            .scaleEffect(isPressed ? 0.94 : 1.0)
            .animation(.easeOut(duration: 0.08), value: isPressed)
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { _ in if !pressed.contains(label) { buzz() }; pressed.insert(label); feed() }
                    .onEnded { _ in pressed.remove(label); feed() }
            )
    }
}
