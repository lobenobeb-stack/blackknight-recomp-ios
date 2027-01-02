import SwiftUI

// Touchscreen overlay (m75 Black Knight professional theme:
// flat crimson/gold/dark-steel discs, double gold rim, no gloss.
// m66 NX native-port style, Gabe: small
// clean translucent controls, one set, medieval tint only --
// blue tint A, crimson B/SWING, steel GUARD/Z, cyan stick knob,
// thin gold rim. No big glossy AI enamel, no emoji).
// Presses feed BKRBridge -> runtime/input/touch_pad.h -> WPAD HLE.
// Multitouch: each button is its own gesture target, stick drags.
// m69: layout editor -- every control (stick, dpad, A/B/X/Y/Z/C,
// GUARD, X swing, +/-) draggable + resizable, saved normalized
// in AppStorage touchLayoutV1 (empty = default A jump/X swing/
// B guard layout). Edit from launcher Controls or pause Controls.
struct TouchElementLayout: Codable {
    var x: Double
    var y: Double
    var scale: Double
}

struct TouchControlsView: View {
    @Binding var opacity: Double
    var leftHanded: Bool
    var haptics: Bool = true
    var sizeScale: Double = 1.0
    var editing: Bool = false
    var onClose: () -> Void = {}

    @AppStorage("touchLayoutV1") private var savedLayout = ""
    @State private var stickOffset: CGSize = .zero
    @State private var pressed: Set<String> = []
    @State private var draft: [String: TouchElementLayout] = [:]
    @State private var draftOpacity: Double = 0.85
    @State private var selected = "A"
    @State private var resetPending = false
    @State private var dragID: String? = nil
    @State private var dragStart: TouchElementLayout? = nil

    private let gold = Color(red: 0.78, green: 0.60, blue: 0.24)
    private let paleGold = Color(red: 0.96, green: 0.85, blue: 0.55)
    private let travel: CGFloat = 26
    private let ids = ["STICK", "DPAD", "A", "B", "X", "Y", "Z",
                       "C", "GUARD", "PLUS", "MINUS"]

    private func buzz() {
        guard haptics else { return }
        UIImpactFeedbackGenerator(style: .light).impactOccurred()
    }
    private func feed() {
        guard !editing else { return }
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

    // Default layout (absolute pts -> normalized), Gabe layout:
    // A jump bottom, X swing left, B guard right, Z/C near B.
    private func defaultLayout(_ size: CGSize)
        -> [String: TouchElementLayout] {
        let w = Double(size.width), h = Double(size.height)
        let sx = leftHanded ? w - 76 : 76.0
        let bx = leftHanded ? 92.0 : w - 92
        let by = h - 82
        func e(_ x: Double, _ y: Double) -> TouchElementLayout {
            TouchElementLayout(x: x / w, y: y / h, scale: 1)
        }
        return [
            "STICK": e(sx, h - 76), "DPAD": e(sx, h - 178),
            "Y": e(bx, by - 42), "X": e(bx - 42, by),
            "B": e(bx + 42, by), "A": e(bx, by + 44),
            "C": e(bx + 74, by - 20), "Z": e(bx + 74, by + 20),
            "MINUS": e(w / 2 - 92, 36), "PLUS": e(w / 2 - 8, 36),
            "GUARD": e(w / 2 + 76, 30),
        ]
    }

    private func storedLayout() -> [String: TouchElementLayout]? {
        guard !savedLayout.isEmpty,
              let data = savedLayout.data(using: .utf8),
              let decoded = try? JSONDecoder().decode(
                  [String: TouchElementLayout].self, from: data),
              ids.allSatisfy({ decoded[$0] != nil })
        else { return nil }
        return decoded
    }

    private func effectiveLayout(_ size: CGSize)
        -> [String: TouchElementLayout] {
        if editing && !draft.isEmpty { return draft }
        return storedLayout() ?? defaultLayout(size)
    }

    private func baseSize(_ id: String) -> CGSize {
        switch id {
        case "STICK", "DPAD": return CGSize(width: 92, height: 92)
        case "A": return CGSize(width: 52, height: 52)
        case "GUARD": return CGSize(width: 54, height: 54)
        case "Z": return CGSize(width: 36, height: 40)
        case "C": return CGSize(width: 34, height: 34)
        case "PLUS": return CGSize(width: 78, height: 32)
        case "MINUS": return CGSize(width: 42, height: 32)
        default: return CGSize(width: 46, height: 46)
        }
    }

    @ViewBuilder private func elementVisual(_ id: String) -> some View {
        switch id {
        case "STICK": stick
        case "DPAD": dpad
        case "A": jumpButton
        case "X": swingButton
        case "B": faceButton("B")
        case "Y": faceButton("Y")
        case "Z": shieldButton("Z")
        case "C": smallButton("C")
        case "GUARD": roundAction("GUARD")
        case "PLUS": pill("PLUS")
        default: pill("MINUS")
        }
    }

    private func displayName(_ id: String) -> String {
        switch id {
        case "A": return "A jump"
        case "X": return "X swing"
        case "B": return "B guard"
        case "GUARD": return "GUARD"
        case "STICK": return "Stick"
        case "DPAD": return "D-pad"
        case "PLUS": return "+ START"
        case "MINUS": return "- select"
        default: return id
        }
    }

    var body: some View {
        GeometryReader { geo in
            ZStack {
                if editing {
                    Color(red: 0.05, green: 0.02, blue: 0.04)
                        .opacity(0.94).ignoresSafeArea()
                }
                let layout = effectiveLayout(geo.size)
                ForEach(ids, id: \.self) { id in
                    let item = layout[id]
                        ?? TouchElementLayout(x: 0.5, y: 0.5, scale: 1)
                    elementVisual(id)
                        .scaleEffect(sizeScale * item.scale)
                        .overlay {
                            if editing {
                                RoundedRectangle(cornerRadius: 14)
                                    .stroke(selected == id
                                            ? paleGold
                                            : Color.white.opacity(0.25),
                                            lineWidth: selected == id
                                                ? 2 : 1)
                                    .frame(width: baseSize(id).width
                                               * sizeScale * item.scale,
                                           height: baseSize(id).height
                                               * sizeScale * item.scale)
                                Color.white.opacity(0.001)
                                    .frame(width: max(baseSize(id).width, 48),
                                           height: max(baseSize(id).height,
                                                       48))
                                    .contentShape(Rectangle())
                                    .gesture(dragGesture(id, geo.size))
                            }
                        }
                        .position(x: item.x * geo.size.width,
                                  y: item.y * geo.size.height)
                }
                .opacity(editing ? draftOpacity : opacity)
                if editing { editorChrome(geo.size) }
            }
            .onAppear {
                if editing {
                    draft = storedLayout() ?? defaultLayout(geo.size)
                    draftOpacity = opacity
                    resetPending = false
                }
            }
        }
        .onDisappear {
            pressed.removeAll()
            stickOffset = .zero
            feed()
        }
    }

    private func dragGesture(_ id: String, _ size: CGSize)
        -> some Gesture {
        DragGesture(minimumDistance: 0)
            .onChanged { value in
                if dragID != id {
                    dragID = id
                    selected = id
                    dragStart = draft[id]
                    buzz()
                }
                guard let start = dragStart else { return }
                let nx = start.x + Double(value.translation.width)
                    / Double(size.width)
                let ny = start.y + Double(value.translation.height)
                    / Double(size.height)
                draft[id] = TouchElementLayout(
                    x: min(max(nx, 0.04), 0.96),
                    y: min(max(ny, 0.06), 0.94),
                    scale: start.scale)
                resetPending = false
            }
            .onEnded { _ in dragID = nil; dragStart = nil }
    }

    private var selectedScale: Binding<Double> {
        Binding(get: { draft[selected]?.scale ?? 1 },
                set: { value in
                    guard var item = draft[selected] else { return }
                    item.scale = value
                    draft[selected] = item
                    resetPending = false
                })
    }

    private func editorChrome(_ size: CGSize) -> some View {
        VStack(spacing: 0) {
            HStack(spacing: 12) {
                Button("Cancel") { onClose() }
                    .foregroundColor(.white.opacity(0.85))
                Spacer()
                Text("Edit controls")
                    .font(.system(size: 16, weight: .bold,
                                  design: .rounded))
                    .foregroundColor(.white)
                Spacer()
                Button("Reset layout") {
                    draft = defaultLayout(size)
                    draftOpacity = 0.85
                    resetPending = true
                }
                .foregroundColor(paleGold)
                Button("Done") {
                    opacity = draftOpacity
                    if resetPending {
                        savedLayout = ""
                    } else if let data = try? JSONEncoder()
                        .encode(draft),
                        let text = String(data: data,
                                          encoding: .utf8) {
                        savedLayout = text
                    }
                    onClose()
                }
                .font(.system(size: 16, weight: .bold,
                              design: .rounded))
                .foregroundColor(paleGold)
            }
            .font(.system(size: 15, weight: .semibold,
                          design: .rounded))
            .padding(.horizontal, 18)
            .padding(.vertical, 10)
            .background(Color.black.opacity(0.55))
            Spacer()
            VStack(spacing: 8) {
                Text("Drag any button, stick or D-pad. Selected: "
                     + displayName(selected))
                    .font(.system(size: 13, weight: .semibold,
                                  design: .rounded))
                    .foregroundColor(.white.opacity(0.85))
                HStack(spacing: 12) {
                    Text("Size").foregroundColor(.white.opacity(0.8))
                        .frame(width: 52, alignment: .leading)
                    Slider(value: selectedScale, in: 0.6...1.6)
                        .tint(paleGold)
                    Text(String(format: "%.0f%%",
                                selectedScale.wrappedValue * 100))
                        .foregroundColor(.white.opacity(0.8))
                        .frame(width: 44)
                }
                HStack(spacing: 12) {
                    Text("Opacity").foregroundColor(.white.opacity(0.8))
                        .frame(width: 52, alignment: .leading)
                    Slider(value: $draftOpacity, in: 0.2...1.0)
                        .tint(paleGold)
                    Text(String(format: "%.0f%%", draftOpacity * 100))
                        .foregroundColor(.white.opacity(0.8))
                        .frame(width: 44)
                }
            }
            .font(.system(size: 13, weight: .semibold,
                          design: .rounded))
            .padding(.horizontal, 22)
            .padding(.vertical, 12)
            .background(Color.black.opacity(0.55))
        }
    }

    // MARK: - Enamel disc: subtle radial enamel, thin gold rim

    private func enamel(_ color: Color, pressed isPressed: Bool)
        -> some View {
        Circle()
            .fill(color.opacity(isPressed ? 0.78 : 0.52))
            .background(Circle().fill(
                Color(red: 0.05, green: 0.04, blue: 0.06)
                    .opacity(0.72)))
            .overlay(Circle().stroke(
                isPressed ? paleGold : gold.opacity(0.85),
                lineWidth: isPressed ? 1.8 : 1.2))
            .overlay(Circle().stroke(
                gold.opacity(isPressed ? 0.55 : 0.28),
                lineWidth: 0.8).padding(3))
    }

    private func enamelColor(_ label: String) -> Color {
        switch label {
        case "A": return Color(red: 0.08, green: 0.22, blue: 0.55)
        case "B", "SWING": return Color(red: 0.55, green: 0.07, blue: 0.12)
        case "X": return Color(red: 0.62, green: 0.08, blue: 0.14)
        case "C": return Color(red: 0.04, green: 0.36, blue: 0.38)
        case "Y": return Color(red: 0.52, green: 0.38, blue: 0.10)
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
