import SwiftUI

// Touchscreen overlay (m66 NX native-port style, Gabe: small
// clean translucent controls, one set, medieval tint only --
// blue tint A, crimson B/SWING, steel GUARD/Z, cyan stick knob,
// thin gold rim. No big glossy AI enamel, no emoji).
// Presses feed BKRBridge -> runtime/input/touch_pad.h -> WPAD HLE.
// Multitouch: each button is its own gesture target, stick drags.
struct TouchControlsView: View {
    var opacity: Double
    var leftHanded: Bool
    var haptics: Bool = true
    var sizeScale: Double = 1.0

    @State private var stickOffset: CGSize = .zero
    @State private var pressed: Set<String> = []

    private let gold = Color(red: 0.78, green: 0.60, blue: 0.24)
    private let paleGold = Color(red: 0.96, green: 0.85, blue: 0.55)
    private let travel: CGFloat = 26

    private func buzz() {
        guard haptics else { return }
        UIImpactFeedbackGenerator(style: .light).impactOccurred()
    }
    private func feed() {
        BKRBridge.setTouchA(pressed.contains("A"), b: pressed.contains("B"),
                           x: pressed.contains("X"), y: pressed.contains("Y"),
                           swing: pressed.contains("X"),
                           guard: pressed.contains("GUARD")
                               || pressed.contains("B"),
                           z: pressed.contains("Z"),
                           c: pressed.contains("C"),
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
                    .position(x: leftHanded ? 92 : geo.size.width - 92,
                              y: geo.size.height - 82)
                HStack(spacing: 10) {
                    pill("MINUS")
                    pill("PLUS")
                    roundAction("GUARD").offset(y: -6)
                }
                .position(x: geo.size.width / 2, y: 36)
                dpad.scaleEffect(sizeScale)
                    .position(x: leftHanded ? geo.size.width - 76 : 76,
                              y: geo.size.height - 178)
            }
            .opacity(opacity)
        }
        .onDisappear {
            pressed.removeAll()
            stickOffset = .zero
            feed()
        }
    }

    // MARK: - Enamel disc: subtle radial enamel, thin gold rim

    private func enamel(_ color: Color, pressed isPressed: Bool)
        -> some View {
        Circle()
            .fill(color.opacity(isPressed ? 0.62 : 0.38))
            .background(Circle().fill(Color.black.opacity(0.22)))
            .overlay(Circle().stroke(
                isPressed ? paleGold : gold.opacity(0.65),
                lineWidth: isPressed ? 1.5 : 1))
    }

    private func enamelColor(_ label: String) -> Color {
        switch label {
        case "A": return Color(red: 0.08, green: 0.22, blue: 0.55)
        case "B", "SWING": return Color(red: 0.55, green: 0.07, blue: 0.12)
        case "X", "C": return Color(red: 0.05, green: 0.34, blue: 0.37)
        case "Y": return Color(red: 0.42, green: 0.30, blue: 0.08)
        case "GUARD", "Z": return Color(red: 0.15, green: 0.21, blue: 0.30)
        default: return Color(red: 0.10, green: 0.08, blue: 0.10)
        }
    }

    // MARK: - Stick: dark glass ring, small cyan enamel knob

    private var stick: some View {
        ZStack {
            Circle()
                .fill(Color.black.opacity(0.27))
                .overlay(Circle().stroke(gold.opacity(0.55),
                                         lineWidth: 1.5))
                .overlay(Circle().stroke(Color.white.opacity(0.10),
                                         lineWidth: 1).padding(4))
                .frame(width: 88, height: 88)
            // Tiny gold cardinal ticks, quiet.
            ForEach(0..<4, id: \.self) { i in
                Capsule()
                    .fill(paleGold.opacity(0.55))
                    .frame(width: 2, height: 6)
                    .offset(y: -38)
                    .rotationEffect(.degrees(Double(i) * 90))
            }
            enamel(Color(red: 0.06, green: 0.45, blue: 0.55),
                   pressed: stickOffset != .zero)
                .frame(width: 38, height: 38)
                .overlay(Circle()
                    .fill(Color.white.opacity(0.14))
                    .frame(width: 10, height: 10)
                    .offset(x: -6, y: -7))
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

    // MARK: - D-pad: small dark enamel chevrons, gold rim

    private var dpad: some View {
        ZStack {
            dpadButton("UP", "chevron.up").offset(y: -24)
            dpadButton("LEFT", "chevron.left").offset(x: -24)
            dpadButton("RIGHT", "chevron.right").offset(x: 24)
            dpadButton("DOWN", "chevron.down").offset(y: 24)
        }
        .frame(width: 88, height: 88)
        .scaleEffect(0.72)
    }

    private func dpadButton(_ label: String, _ symbol: String)
        -> some View {
        let isPressed = pressed.contains(label)
        return Image(systemName: symbol)
            .font(.system(size: 14, weight: .semibold, design: .rounded))
            .foregroundColor(isPressed ? paleGold : .white.opacity(0.9))
            .frame(width: 38, height: 38)
            .background(enamel(Color(red: 0.12, green: 0.09, blue: 0.12),
                               pressed: isPressed))
            .scaleEffect(isPressed ? 0.93 : 1.0)
            .animation(.easeOut(duration: 0.08), value: isPressed)
            .gesture(pressGesture(label))
    }

    // MARK: - Face buttons A/B/X/Y + small Z (shield) / C

    private var buttons: some View {
        ZStack {
            faceButton("Y").offset(y: -42)
            swingButton.offset(x: -42)          // X = sword swing
            faceButton("B").offset(x: 42)       // B = guard trigger
            jumpButton.offset(y: 44)            // A = jump, prominent
            smallButton("C").offset(x: 74, y: -20)   // near B
            shieldButton("Z").offset(x: 74, y: 20)   // near B
        }
        .frame(width: 170, height: 130)
    }

    // A: prominent jump button (Wii Remote A jumps in Black Knight).
    private var jumpButton: some View {
        let isPressed = pressed.contains("A")
        return VStack(spacing: 0) {
            Text("A")
                .font(.system(size: 19, weight: .bold, design: .rounded))
            Text("JUMP")
                .font(.system(size: 7, weight: .bold, design: .rounded))
                .opacity(0.85)
        }
        .foregroundColor(.white)
        .frame(width: 52, height: 52)
        .background(enamel(enamelColor("A"), pressed: isPressed))
        .scaleEffect(isPressed ? 0.93 : 1.0)
        .animation(.easeOut(duration: 0.08), value: isPressed)
        .gesture(pressGesture("A"))
    }

    // X: sword swing (Wii Remote shake mapped to X).
    private var swingButton: some View {
        let isPressed = pressed.contains("X")
        return VStack(spacing: 0) {
            MedievalIcon(kind: .sword, color: paleGold)
                .frame(width: 16, height: 16)
            Text("X")
                .font(.system(size: 11, weight: .bold, design: .rounded))
                .foregroundColor(.white)
        }
        .frame(width: 46, height: 46)
        .background(enamel(enamelColor("SWING"), pressed: isPressed))
        .scaleEffect(isPressed ? 0.93 : 1.0)
        .animation(.easeOut(duration: 0.08), value: isPressed)
        .gesture(pressGesture("X"))
    }

    private func faceButton(_ label: String) -> some View {
        let isPressed = pressed.contains(label)
        return Text(label)
            .font(.system(size: 16, weight: .bold, design: .rounded))
            .foregroundColor(label == "Y" ? paleGold : .white)
            .frame(width: 46, height: 46)
            .background(enamel(enamelColor(label), pressed: isPressed))
            .scaleEffect(isPressed ? 0.93 : 1.0)
            .animation(.easeOut(duration: 0.08), value: isPressed)
            .gesture(pressGesture(label))
    }

    private func smallButton(_ label: String) -> some View {
        let isPressed = pressed.contains(label)
        return Text(label)
            .font(.system(size: 13, weight: .bold, design: .rounded))
            .foregroundColor(.white)
            .frame(width: 34, height: 34)
            .background(enamel(enamelColor(label), pressed: isPressed))
            .scaleEffect(isPressed ? 0.93 : 1.0)
            .animation(.easeOut(duration: 0.08), value: isPressed)
            .gesture(pressGesture(label))
    }

    // Z: small steel shield shape, thin gold rim (Gabe reference).
    private func shieldButton(_ label: String) -> some View {
        let isPressed = pressed.contains(label)
        return Text(label)
            .font(.system(size: 14, weight: .bold, design: .rounded))
            .foregroundColor(.white)
            .frame(width: 36, height: 40)
            .background(
                ShieldShape()
                    .fill(RadialGradient(
                        colors: [enamelColor(label)
                                    .opacity(isPressed ? 0.62 : 0.42),
                                 enamelColor(label)
                                    .opacity(isPressed ? 0.50 : 0.34)],
                        center: UnitPoint(x: 0.38, y: 0.30),
                        startRadius: 2, endRadius: 28))
                    .overlay(ShieldShape().stroke(
                        isPressed ? paleGold : gold.opacity(0.85),
                        lineWidth: isPressed ? 1.5 : 1)))
            .scaleEffect(isPressed ? 0.93 : 1.0)
            .animation(.easeOut(duration: 0.08), value: isPressed)
            .gesture(pressGesture(label))
    }

    // MARK: - SWING (sword) / GUARD (shield): small round enamel

    private func roundAction(_ label: String) -> some View {
        let isPressed = pressed.contains(label)
        return VStack(spacing: 1) {
            MedievalIcon(kind: label == "SWING" ? .sword : .shield,
                         color: label == "SWING" ? paleGold : .white)
                .frame(width: 15, height: 15)
            Text(label)
                .font(.system(size: 8, weight: .bold, design: .rounded))
                .foregroundColor(.white)
        }
        .frame(width: 54, height: 54)
        .background(enamel(enamelColor(label), pressed: isPressed))
        .scaleEffect(isPressed ? 0.93 : 1.0)
        .animation(.easeOut(duration: 0.08), value: isPressed)
        .gesture(pressGesture(label))
    }

    // MARK: - +/- START: small silver pills, gold rim

    private func pill(_ label: String) -> some View {
        let isPressed = pressed.contains(label)
        return Text(label == "PLUS" ? "+ START" : "\u{2212}")
            .font(.system(size: 12, weight: .bold, design: .rounded))
            .foregroundColor(isPressed ? paleGold : .white.opacity(0.92))
            .padding(.vertical, 6)
            .padding(.horizontal, 12)
            .background(Capsule().fill(
                Color.black.opacity(isPressed ? 0.55 : 0.34)))
            .overlay(Capsule().stroke(
                isPressed ? paleGold : gold.opacity(0.65),
                lineWidth: isPressed ? 1.5 : 1))
            .scaleEffect(isPressed ? 0.96 : 1.0)
            .animation(.easeOut(duration: 0.08), value: isPressed)
            .gesture(pressGesture(label))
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

struct ShieldShape: Shape {
    func path(in rect: CGRect) -> Path {
        var p = Path()
        let w = rect.width, h = rect.height
        p.move(to: CGPoint(x: rect.minX + w * 0.50, y: rect.minY + h * 0.03))
        p.addLine(to: CGPoint(x: rect.minX + w * 0.92, y: rect.minY + h * 0.14))
        p.addLine(to: CGPoint(x: rect.minX + w * 0.92, y: rect.minY + h * 0.48))
        p.addQuadCurve(to: CGPoint(x: rect.minX + w * 0.50,
                                   y: rect.minY + h * 0.98),
                       control: CGPoint(x: rect.minX + w * 0.90,
                                        y: rect.minY + h * 0.82))
        p.addQuadCurve(to: CGPoint(x: rect.minX + w * 0.08,
                                   y: rect.minY + h * 0.48),
                       control: CGPoint(x: rect.minX + w * 0.10,
                                        y: rect.minY + h * 0.82))
        p.addLine(to: CGPoint(x: rect.minX + w * 0.08, y: rect.minY + h * 0.14))
        p.closeSubpath()
        return p
    }
}

// Two hand-drawn glyphs only (no SF Symbol sword exists):
// sword for SWING, shield for GUARD. Unit square, caller scales.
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
