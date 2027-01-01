import SwiftUI
import MetalKit

// Real game present surface (m35, replaces the old Metal triangle
// spike -- no demo geometry anywhere). Each MTKView draw ticks one
// guest frame; the C++ Metal renderer presents the guest XFB (or
// EFB FIFO draws, or a blank medieval clear when nothing has been
// copied yet) through this view's CAMetalLayer. When the session
// is not running / boot is blocked, we clear deep crimson only and
// the medieval boot-stage panel in LauncherView explains why.
struct GameMetalView: UIViewRepresentable {
    func makeUIView(context: Context) -> MTKView {
        let view = MTKView()
        view.device = MTLCreateSystemDefaultDevice()
        // Deep medieval crimson blank, never a demo shape.
        view.clearColor = MTLClearColor(red: 0.23, green: 0.02,
                                        blue: 0.05, alpha: 1)
        view.colorPixelFormat = .bgra8Unorm
        // Guest is fixed 60Hz VI; bridge pacer also guards 120Hz.
        view.preferredFramesPerSecond = 60
        view.enableSetNeedsDisplay = false
        view.isPaused = false
        view.delegate = context.coordinator
        _ = BKRBridge.attachLayer(view.layer)
        return view
    }
    func updateUIView(_ view: MTKView, context: Context) {}
    func makeCoordinator() -> Coordinator { Coordinator() }
    // Stop ticking guest frames once Play is left; stopPlay (launcher
    // exit) owns session teardown, this just halts the MTKView loop.
    static func dismantleUIView(_ view: MTKView, coordinator: Coordinator) {
        view.isPaused = true
        view.delegate = nil
    }

    final class Coordinator: NSObject, MTKViewDelegate {
        private var queue: MTLCommandQueue?
        func mtkView(_ view: MTKView, drawableSizeWillChange size: CGSize) {}
        func draw(in view: MTKView) {
            // Guest frame presented by the renderer (XFB/EFB/blank).
            if BKRBridge.tickPlayFrame() { return }
            // Boot blocked or guest stopped: blank medieval clear
            // only. The panel shows stage + diagnostics counts.
            guard let device = view.device,
                  let drawable = view.currentDrawable,
                  let pass = view.currentRenderPassDescriptor
            else { return }
            if queue == nil { queue = device.makeCommandQueue() }
            guard let cb = queue?.makeCommandBuffer(),
                  let enc = cb.makeRenderCommandEncoder(descriptor: pass)
            else { return }
            enc.endEncoding()
            cb.present(drawable)
            cb.commit()
        }
    }
}
