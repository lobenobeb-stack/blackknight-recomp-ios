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
                .fill(Color.black.opacity(0.35))
                .overlay(Circle().stroke(Color.white.opacity(0.5), lineWidth: 2))
                .frame(width: 130, height: 130)
            Circle()
                .fill(Color.white.opacity(0.55))
                .frame(width: 56, height: 56)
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
            .font(.title3.bold())
            .foregroundColor(color)
            .frame(width: 58, height: 58)
            .background(Color.black.opacity(isPressed ? 0.75 : 0.4))
            .clipShape(Circle())
            .overlay(Circle().stroke(Color.white.opacity(0.6), lineWidth: 2))
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { _ in if !pressed.contains(label) { buzz() }; pressed.insert(label); feed() }
                    .onEnded { _ in pressed.remove(label); feed() }
            )
    }

    private func shoulder(_ label: String) -> some View {
        let isPressed = pressed.contains(label)
        return Text(label == "PLUS" ? "+ START" : label == "MINUS" ? "−" : label)
            .font(.caption.bold())
            .foregroundColor(.white)
            .padding(.vertical, 10)
            .padding(.horizontal, 22)
            .background(Color.black.opacity(isPressed ? 0.75 : 0.4))
            .cornerRadius(14)
            .overlay(RoundedRectangle(cornerRadius: 14)
                .stroke(Color.white.opacity(0.6), lineWidth: 2))
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { _ in if !pressed.contains(label) { buzz() }; pressed.insert(label); feed() }
                    .onEnded { _ in pressed.remove(label); feed() }
            )
    }
}
