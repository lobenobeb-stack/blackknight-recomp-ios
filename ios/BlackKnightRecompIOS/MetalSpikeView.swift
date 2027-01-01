import SwiftUI
import MetalKit

// CAMetalLayer present loop drawing a gold triangle via a runtime-compiled
// MSL library (milestone 4 launcher Play surface). Proves
// makeLibrary(source:) works unsigned via SideStore.
struct MetalSpikeView: UIViewRepresentable {
    func makeUIView(context: Context) -> MTKView {
        let view = MTKView()
        view.device = MTLCreateSystemDefaultDevice()
        view.clearColor = MTLClearColor(red: 0.25, green: 0.02, blue: 0.05, alpha: 1)
        view.delegate = context.coordinator
        _ = BKRBridge.attachLayer(view.layer)
        if let device = view.device {
            let src = """
            #include <metal_stdlib>
            using namespace metal;
            vertex float4 spike_vertex(uint id [[vertex_id]]) {
                float2 p[3] = {float2(0, 0.6), float2(-0.6, -0.6), float2(0.6, -0.6)};
                return float4(p[id], 0, 1);
            }
            fragment float4 spike_fragment() { return float4(0.85, 0.65, 0.15, 1); }
            """
            context.coordinator.library = try? device.makeLibrary(source: src, options: nil)
        }
        return view
    }
    func updateUIView(_ view: MTKView, context: Context) {}
    func makeCoordinator() -> Coordinator { Coordinator() }

    final class Coordinator: NSObject, MTKViewDelegate {
        var library: MTLLibrary?
        var pipeline: MTLRenderPipelineState?
        private var queue: MTLCommandQueue?
        func commandQueue(_ device: MTLDevice) -> MTLCommandQueue {
            if let queue { return queue }
            let q = device.makeCommandQueue()!
            queue = q
            return q
        }
        func mtkView(_ view: MTKView, drawableSizeWillChange size: CGSize) {}
        func draw(in view: MTKView) {
            // Guest session presents through the Metal renderer when
            // running. When boot is blocked, clear crimson only --
            // the medieval boot-stage panel explains why (m32); no
            // fake triangle pretending to be gameplay.
            if BKRBridge.tickPlayFrame() { return }
            if BKRBridge.playStatusSummary() != "guest running" {
                guard let device = view.device,
                      let drawable = view.currentDrawable,
                      let pass = view.currentRenderPassDescriptor,
                      let cb = commandQueue(device)
                          .makeCommandBuffer(),
                      let enc = cb.makeRenderCommandEncoder(
                          descriptor: pass)
                else { return }
                enc.endEncoding(); cb.present(drawable); cb.commit()
                return
            }
            guard let device = view.device, let drawable = view.currentDrawable,
                  let pass = view.currentRenderPassDescriptor,
                  let cb = commandQueue(device).makeCommandBuffer(),
                  let enc = cb.makeRenderCommandEncoder(descriptor: pass)
            else { return }
            if pipeline == nil, let library {
                let desc = MTLRenderPipelineDescriptor()
                desc.vertexFunction = library.makeFunction(name: "spike_vertex")
                desc.fragmentFunction = library.makeFunction(name: "spike_fragment")
                desc.colorAttachments[0].pixelFormat = view.colorPixelFormat
                pipeline = try? device.makeRenderPipelineState(descriptor: desc)
            }
            if let pipeline {
                enc.setRenderPipelineState(pipeline)
                enc.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
            }
            enc.endEncoding()
            cb.present(drawable)
            cb.commit()
        }
    }
}
