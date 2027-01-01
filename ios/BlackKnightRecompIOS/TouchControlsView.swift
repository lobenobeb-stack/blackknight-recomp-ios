import SwiftUI

// Touchscreen overlay (m45 clean redesign; Gabe: m44 looked AI).
// Restrained, like a real iOS port: small translucent dark-glass
// controls with a hairline rim, plain SF labels, chevron d-pad.
// Medieval accent is used sparingly -- a sword glyph on SWING and
// a shield glyph on GUARD, nothing else. No busy decoration,
// no gold gradients.
// Presses feed BKRBridge -> runtime/input/touch_pad.h -> WPAD HLE.
// Multitouch: each button is its own gesture target, stick drags.
struct TouchControlsView: View {
    var opacity: Double
    var leftHanded: Bool
    var haptics: Bool = true
    var sizeScale: Double = 1.0

    @State private var stickOffset: CGSize = .zero
    @State private var pressed: Set<String> = []

    // Quiet palette: near-black glass, white label, muted gold only
    // for the pressed state.
    // m65 slight polish, same clean dark-glass style: a touch
    // lighter glass so the game shows through, softer rim,
    // pressed crimson with a pale-gold rim ring (below).
    private let glass = Color.black.opacity(0.27)
    private let rim = Color.white.opacity(0.24)
    private let pressedFill = Color(red: 0.62, green: 0.08, blue: 0.14)
        .opacity(0.88)
    private let pressedRim = Color(red: 0.96, green: 0.85, blue: 0.55)
        .opacity(0.75)
    // Stick travel; feed() normalises by the same number.
    private let travel: CGFloat = 26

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
                           stickX: Double(stickOffset.width / travel),
                           stickY: Double(-stickOffset.height / travel))
    }

    var body: some View {
        GeometryReader { geo in
            ZStack {
                stick.scaleEffect(sizeScale)
                    .position(x: leftHanded ? geo.size.width - 76 : 76,
                              y: geo.size.height - 76)
                buttons.scaleEffect(sizeScale)
                    .position(x: leftHanded ? 76 : geo.size.width - 76,
                              y: geo.size.height - 76)
                HStack(spacing: 10) {
                    shoulder("MINUS")
                    shoulder("SWING")
                    shoulder("PLUS")
                    shoulder("GUARD")
                }
                .position(x: geo.size.width / 2, y: 38)
                dpad.scaleEffect(sizeScale)
                    .position(x: leftHanded ? geo.size.width - 76 : 76,
                              y: geo.size.height - 178)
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

    // MARK: - Stick: plain ring, plain knob

    private var stick: some View {
        ZStack {
            Circle()
                .fill(glass)
                .overlay(Circle().stroke(rim, lineWidth: 1))
                .frame(width: 88, height: 88)
            Circle()
                .fill(Color.white.opacity(stickOffset == .zero ? 0.20 : 0.30))
                .overlay(Circle().stroke(rim, lineWidth: 1))
                .frame(width: 38, height: 38)
                .offset(stickOffset)
        }
        .gesture(
            DragGesture(minimumDistance: 0)
                .onChanged { value in
                    let dx = value.translation.width
                    let dy = value.translation.height
                    let mag = max(sqrt(dx * dx + dy * dy), 1)
                    let clamped = min(mag, travel)
                    stickOffset = CGSize(width: dx / mag * clamped,
                                         height: dy / mag * clamped)
                    feed()
                }
                .onEnded { _ in stickOffset = .zero; feed() }
        )
    }

    // MARK: - D-pad: quiet chevrons for menus/story choices

    private var dpad: some View {
        ZStack {
            dpadButton("UP", "chevron.up").offset(y: -26)
            dpadButton("LEFT", "chevron.left").offset(x: -26)
            dpadButton("RIGHT", "chevron.right").offset(x: 26)
            dpadButton("DOWN", "chevron.down").offset(y: 26)
        }
        .frame(width: 92, height: 92)
        .scaleEffect(0.72)
    }

    private func dpadButton(_ label: String, _ symbol: String)
        -> some View {
        let isPressed = pressed.contains(label)
        return Image(systemName: symbol)
            .font(.system(size: 15, weight: .semibold, design: .rounded))
            .foregroundColor(.white.opacity(isPressed ? 1 : 0.85))
            .frame(width: 40, height: 40)
            .background(Circle().fill(isPressed ? pressedFill : glass))
            .overlay(Circle().stroke(isPressed ? pressedRim : rim,
                                     lineWidth: isPressed ? 1.5 : 1))
            .scaleEffect(isPressed ? 0.93 : 1.0)
            .animation(.easeOut(duration: 0.08), value: isPressed)
            .gesture(pressGesture(label))
    }

    // MARK: - Face buttons: plain letters, no icons

    private var buttons: some View {
        ZStack {
            faceButton("Y").offset(y: -38)
            faceButton("X").offset(x: -38)
            faceButton("B").offset(x: 38)
            faceButton("A").offset(y: 38)
        }
        .frame(width: 116, height: 116)
    }

    private func faceButton(_ label: String) -> some View {
        let isPressed = pressed.contains(label)
        return Text(label)
            .font(MedievalFont.touchFace)
            .foregroundColor(.white.opacity(isPressed ? 1 : 0.9))
            .frame(width: 40, height: 40)
            .background(Circle().fill(isPressed ? pressedFill : glass))
            .overlay(Circle().stroke(isPressed ? pressedRim : rim,
                                     lineWidth: isPressed ? 1.5 : 1))
            .scaleEffect(isPressed ? 0.93 : 1.0)
            .animation(.easeOut(duration: 0.08), value: isPressed)
            .gesture(pressGesture(label))
    }

    // MARK: - Shoulders: sword on SWING, shield on GUARD, plain +/−

    private func shoulder(_ label: String) -> some View {
        let isPressed = pressed.contains(label)
        // m65 Gabe: SWING/GUARD are proper round pressable buttons
        // (icon over label, same dark-glass style), not pill labels.
        // + START / \u2212 stay quiet pills.
        if label == "SWING" || label == "GUARD" {
            return AnyView(
                VStack(spacing: 2) {
                    MedievalIcon(kind: label == "SWING" ? .sword : .shield,
                                 color: .white.opacity(isPressed ? 1 : 0.9))
                        .frame(width: 16, height: 16)
                    Text(label)
                        .font(.system(size: 9, weight: .bold,
                                      design: .rounded))
                        .foregroundColor(.white.opacity(isPressed ? 1 : 0.9))
                }
                .frame(width: 56, height: 56)
                .background(Circle().fill(isPressed ? pressedFill : glass))
                .overlay(Circle().stroke(isPressed ? pressedRim : rim,
                                         lineWidth: isPressed ? 1.5 : 1))
                .scaleEffect(isPressed ? 0.93 : 1.0)
                .animation(.easeOut(duration: 0.08), value: isPressed)
                .gesture(pressGesture(label)))
        }
        return AnyView(
            Text(label == "PLUS" ? "+ START" : "\u{2212}")
                .font(MedievalFont.touchShoulder)
                .foregroundColor(.white.opacity(isPressed ? 1 : 0.9))
                .padding(.vertical, 7)
                .padding(.horizontal, 13)
                .background(Capsule().fill(isPressed ? pressedFill : glass))
                .overlay(Capsule().stroke(isPressed ? pressedRim : rim,
                                          lineWidth: isPressed ? 1.5 : 1))
                .scaleEffect(isPressed ? 0.96 : 1.0)
                .animation(.easeOut(duration: 0.08), value: isPressed)
                .gesture(pressGesture(label)))
    }

    private func pressGesture(_ label: String) -> some Gesture {
        DragGesture(minimumDistance: 0)
            .onChanged { _ in
                if !pressed.contains(label) { buzz() }
                pressed.insert(label); feed()
            }
            .onEnded { _ in pressed.remove(label); feed() }
    }
}

// Two hand-drawn glyphs only (no SF Symbol sword exists, and no
// bundled art to license): sword for SWING, shield for GUARD.
// Drawn in a unit square, scaled by the caller's frame.
struct MedievalIcon: View {
    enum Kind { case sword, shield }
    var kind: Kind
    var color: Color

    var body: some View {
        Canvas { ctx, size in
            let w = size.width, h = size.height
            func p(_ x: CGFloat, _ y: CGFloat) -> CGPoint {
                CGPoint(x: x * w, y: y * h)
            }
            func fill(_ pts: [CGPoint]) {
                var path = Path()
                path.move(to: pts[0])
                for pt in pts.dropFirst() { path.addLine(to: pt) }
                path.closeSubpath()
                ctx.fill(path, with: .color(color))
            }
            func line(_ a: CGPoint, _ b: CGPoint, _ width: CGFloat) {
                var path = Path()
                path.move(to: a); path.addLine(to: b)
                ctx.stroke(path, with: .color(color),
                           style: StrokeStyle(lineWidth: width * w,
                                              lineCap: .round))
            }
            switch kind {
            case .sword:
                // Diagonal blade, crossguard, grip, pommel.
                fill([p(0.88, 0.06), p(0.94, 0.12), p(0.42, 0.64),
                      p(0.34, 0.56)])
                line(p(0.26, 0.58), p(0.50, 0.82), 0.09)
                line(p(0.38, 0.62), p(0.16, 0.84), 0.11)
                ctx.fill(Path(ellipseIn: CGRect(
                    x: 0.05 * w, y: 0.83 * h,
                    width: 0.16 * w, height: 0.16 * h)),
                         with: .color(color))
            case .shield:
                var path = Path()
                path.move(to: p(0.50, 0.04))
                path.addLine(to: p(0.88, 0.16))
                path.addLine(to: p(0.88, 0.48))
                path.addQuadCurve(to: p(0.50, 0.97),
                                  control: p(0.86, 0.82))
                path.addQuadCurve(to: p(0.12, 0.48),
                                  control: p(0.14, 0.82))
                path.addLine(to: p(0.12, 0.16))
                path.closeSubpath()
                ctx.fill(path, with: .color(color))
            }
        }
    }
}
