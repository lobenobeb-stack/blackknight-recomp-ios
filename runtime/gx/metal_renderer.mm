// Metal renderer (milestone 4, real EFB/XFB present m35).
// Hardware model (WiiBrew GX Blitting Processor; Dolphin present):
// FIFO draws encode into the EFB texture, BP 0x52 CopyEfbToXfb
// copies the EFB rect into the XFB texture (clear-after-copy
// honoured), VI PresentXFB scans the XFB to the CAMetalLayer
// drawable letterboxed (16:9/4:3 per launcher). Queued draws with
// no copy yet present from the EFB (counted fallback); no XFB and
// no draws = blank medieval clear only. NEVER demo geometry.
// Draws without vertex data are counted, not faked. Apple-only.
#if defined(__APPLE__)
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <cstring>
#include <unordered_map>
#include <vector>
#include <dispatch/dispatch.h>
#include "metal_renderer.h"
#include "fifo_decoder.h"
#include "metal_mvp.h"

namespace bkr {
namespace {

struct VSUniforms {
  float mvp[16];
  float fog_params[4];
};
struct PSUniforms {
  float tev_c0[4];
  float tev_c1[4];
  float tev_c2[4];
  float konst[4];
  float fog_color[4];
};

class MetalRenderer final : public IVideoBackend {
 public:
  bool Init(void* layer, const RendererConfig& cfg) override {
    cfg_ = cfg;
    device_ = MTLCreateSystemDefaultDevice();
    if (!device_) return false;
    queue_ = [device_ newCommandQueue];
    layer_ = (__bridge CAMetalLayer*)layer;
    if (!queue_ || !layer_) return false;
    layer_.device = device_;
    layer_.pixelFormat = MTLPixelFormatBGRA8Unorm;
    layer_.framebufferOnly = YES;
    EnsureDrawableSize();  // m65
    // m63 triple-sliced upload buffers (one per in-flight CB).
    for (size_t i = 0; i < SlicedRingBuffer::kSlices; i++) {
      vertex_bufs_[i] = [device_ newBufferWithLength:kRingBytes
                                             options:MTLResourceStorageModeShared];
      index_bufs_[i] = [device_ newBufferWithLength:kRingBytes
                                            options:MTLResourceStorageModeShared];
    }
    // 1x1 white fallback texture so untextured draws sample safely.
    MTLTextureDescriptor* td = [MTLTextureDescriptor
        texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                     width:1
                                    height:1
                                 mipmapped:NO];
    td.usage = MTLTextureUsageShaderRead;
    white_tex_ = [device_ newTextureWithDescriptor:td];
    if (white_tex_) {
      uint8_t px[4] = {255, 255, 255, 255};
      [white_tex_ replaceRegion:MTLRegionMake2D(0, 0, 1, 1)
                      mipmapLevel:0
                        withBytes:px
                      bytesPerRow:4];
    }
    MTLSamplerDescriptor* sd = [[MTLSamplerDescriptor alloc] init];
    // Present sampler (m40): smooth linear or sharp nearest XFB scanout.
    sd.minFilter = cfg_.present_filter == 1
        ? MTLSamplerMinMagFilterNearest : MTLSamplerMinMagFilterLinear;
    sd.magFilter = sd.minFilter;
    sampler_ = [device_ newSamplerStateWithDescriptor:sd];
    // m35 EFB (scaled guest frame) + XFB (guest-size copy target).
    EfbXfbPlan plan = PlanEfbXfb(640, 480, cfg_.internal_scale);
    if (!plan.valid) return false;
    efb_w_ = plan.efb_w; efb_h_ = plan.efb_h;
    xfb_w_ = plan.xfb_w; xfb_h_ = plan.xfb_h;
    auto make_target = [&](uint32_t w, uint32_t h) {
      MTLTextureDescriptor* d = [MTLTextureDescriptor
          texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                       width:w height:h mipmapped:NO];
      d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
      d.storageMode = MTLStorageModePrivate;
      return [device_ newTextureWithDescriptor:d];
    };
    efb_tex_ = make_target(efb_w_, efb_h_);
    // m63 XFB shared storage so CopyEfbToXfb can read pixels back
    // for guest-RAM YUV422 writeback (private = no CPU read).
    {
      MTLTextureDescriptor* d = [MTLTextureDescriptor
          texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                       width:xfb_w_ height:xfb_h_
                                   mipmapped:NO];
      d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
      d.storageMode = MTLStorageModeShared;
      xfb_tex_ = [device_ newTextureWithDescriptor:d];
    }
    // m37 depth target: GX draws previously encoded with no depth
    // attachment at all (painter's order for 3D level geometry).
    {
      MTLTextureDescriptor* d = [MTLTextureDescriptor
          texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float
                                       width:efb_w_ height:efb_h_
                                   mipmapped:NO];
      d.usage = MTLTextureUsageRenderTarget;
      d.storageMode = MTLStorageModePrivate;
      depth_tex_ = [device_ newTextureWithDescriptor:d];
    }
    efb_needs_clear_ = true; xfb_valid_ = false; xfb_dirty_ = true;
    if (!vertex_bufs_[0] || !index_bufs_[0] || !white_tex_ || !sampler_ ||
        !efb_tex_ || !xfb_tex_ || !depth_tex_) return false;
    if (!in_flight_) in_flight_ = dispatch_semaphore_create(3);
    WarmUpPipelines();  // loading-screen shader warm-up (real)
    return true;
  }

  // Milestone 12: execute PlanUploadExecution as real MTLTexture
  // allocate + replaceRegion per mip level + sampler creation.
  bool UploadTexture(const TextureUploadPlan& plan,
                     const uint8_t* const* levels, const size_t* lens,
                     uint32_t level_count) override {
    if (!device_) return false;
    UploadExecStats st;
    auto cmds = PlanUploadExecution(plan, levels, lens, level_count, st);
    if (cmds.empty()) return false;
    id<MTLTexture> tex = nil;
    id<MTLSamplerState> smp = nil;
    for (auto& c : cmds) {
      if (c.kind == UploadCmdKind::kAllocate) {
        MTLTextureDescriptor* td = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                         width:c.width
                                        height:c.height
                                     mipmapped:c.mip_levels > 1];
        td.mipmapLevelCount = c.mip_levels;
        td.usage = MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModeShared;
        tex = [device_ newTextureWithDescriptor:td];
        if (!tex) return false;
      } else if (c.kind == UploadCmdKind::kReplaceLevel) {
        [tex replaceRegion:MTLRegionMake2D(0, 0, c.width, c.height)
               mipmapLevel:c.level
                 withBytes:levels[c.level]
               bytesPerRow:c.bytes_per_row];
      } else if (c.kind == UploadCmdKind::kMakeSampler) {
        MTLSamplerDescriptor* sd = [[MTLSamplerDescriptor alloc] init];
        auto wrap = [](SamplerWrap w) {
          return w == SamplerWrap::kRepeat ? MTLSamplerAddressModeRepeat
               : w == SamplerWrap::kMirror
                   ? MTLSamplerAddressModeMirrorRepeat
                   : MTLSamplerAddressModeClampToEdge;
        };
        sd.sAddressMode = wrap(c.wrap_s);
        sd.tAddressMode = wrap(c.wrap_t);
        sd.magFilter = c.mag == SamplerFilter::kLinear
                           ? MTLSamplerMinMagFilterLinear
                           : MTLSamplerMinMagFilterNearest;
        sd.minFilter = c.min == SamplerFilter::kLinear
                           ? MTLSamplerMinMagFilterLinear
                           : MTLSamplerMinMagFilterNearest;
        sd.mipFilter = c.mip == SamplerFilter::kLinear
                           ? MTLSamplerMipFilterLinear
                           : MTLSamplerMipFilterNearest;
        sd.lodMinClamp = c.lod_min;
        sd.lodMaxClamp = c.lod_max;
        sd.maxAnisotropy = c.max_anisotropy ? c.max_anisotropy : 1;
        // lodBias setter is iOS 26+; older systems keep bias 0
        // (plan still carries it, counted in STATUS as a gap).
        if (@available(iOS 26.0, macOS 26.0, *)) sd.lodBias = c.lod_bias;
        smp = [device_ newSamplerStateWithDescriptor:sd];
        if (!smp) return false;
      }
    }
    textures_[plan.texture_id] = {tex, smp};
    stats_.texture_uploads++;
    return true;
  }

  uint64_t WarmUpPipelines() override {
    if (!device_ || present_pipeline_) return stats_.warmup_pipelines;
    if (PresentPipeline()) stats_.warmup_pipelines++;
    return stats_.warmup_pipelines;
  }
  void BeginFrame() override {
    // m35 fix: pending draws persist until EFB copy/present.
    // Clearing here dropped every other frame's draws under
    // original-30 VI pacing (present every second RunFrame).
    stats_.pending_draws = pending_.size();
  }

  void SubmitFIFO(const uint8_t* data, size_t size) override {
    if (!data || size == 0) return;
    DrawQueue q;
    DecodeFifo(data, size, q);
    auto plan = PlanFrame(q, cache_);
    stats_.draw_calls += plan.size();
    stats_.pipeline_compiles = cache_.compiles();
    for (size_t i = 0; i < plan.size() && i < q.cmds().size(); i++)
      if (plan[i].has_vertices)
        pending_.push_back({plan[i], q.cmds()[i]});
  }

  // m26: decoded draws from the session vertex loader queue for the
  // next present encode (same pending_ path as SubmitFIFO plans).
  void SubmitDrawQueue(const DrawQueue& q) override {
    auto plan = PlanFrame(q, cache_);
    stats_.draw_calls += plan.size();
    stats_.pipeline_compiles = cache_.compiles();
    for (size_t i = 0; i < plan.size() && i < q.cmds().size(); i++)
      if (plan[i].has_vertices)
        pending_.push_back({plan[i], q.cmds()[i]});
  }

  bool CopyEfbToXfb(const EfbCopyRequest& req,
                    XfbPixels* out = nullptr) override {
    if (!req.valid || !queue_ || !efb_tex_ || !xfb_tex_) {
      stats_.efb_copy_rejected++;
      return false;
    }
    if (in_flight_) dispatch_semaphore_wait(in_flight_, DISPATCH_TIME_FOREVER);
    id<MTLCommandBuffer> cb = [queue_ commandBuffer];
    if (in_flight_) {
      dispatch_semaphore_t sem = in_flight_;
      [cb addCompletedHandler:^(id<MTLCommandBuffer>) {
        dispatch_semaphore_signal(sem);
      }];
    }
    EncodePendingToEfb(cb);
    // Copy EFB rect -> XFB texture (scaled EFB sampled down to
    // guest-size XFB; partial rects preserve the rest of XFB).
    MTLRenderPassDescriptor* pass =
        [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = xfb_tex_;
    pass.colorAttachments[0].loadAction =
        xfb_valid_ ? MTLLoadActionLoad : MTLLoadActionClear;
    pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> enc =
        [cb renderCommandEncoderWithDescriptor:pass];
    float scale = cfg_.internal_scale ? (float)cfg_.internal_scale : 1;
    PresentUniforms u{};
    u.uv_rect[0] = req.src_x * scale / (float)efb_w_;
    u.uv_rect[1] = req.src_y * scale / (float)efb_h_;
    u.uv_rect[2] = req.width * scale / (float)efb_w_;
    u.uv_rect[3] = req.height * scale / (float)efb_h_;
    EncodePresentQuad(enc, efb_tex_, u,
                      MTLViewport{(double)req.src_x, (double)req.src_y,
                                  (double)req.width, (double)req.height,
                                  0, 1});
    [enc endEncoding];
    [cb commit];
    if (out && req.dest_address) {
      // Guest-RAM writeback needs the copied rect now; waiting
      // for this CB is the honest sync (hardware copy is ordered
      // before later guest reads). Rect may be partial: read the
      // rect region of the shared XFB texture.
      [cb waitUntilCompleted];
      out->width = req.width; out->height = req.height;
      out->stride_bytes = req.width * 4;
      out->bgra.assign(size_t(out->stride_bytes) * req.height, 0);
      [xfb_tex_ getBytes:out->bgra.data()
             bytesPerRow:out->stride_bytes
              fromRegion:MTLRegionMake2D(req.src_x, req.src_y,
                                         req.width, req.height)
             mipmapLevel:0];
      out->valid = true;
    }
    xfb_valid_ = true; xfb_dirty_ = true;
    stats_.efb_copies++;
    stats_.last_xfb_w = req.width; stats_.last_xfb_h = req.height;
    if (req.clear_enable) {
      efb_needs_clear_ = true;
      efb_clear_ = MTLClearColorMake(req.clear_r / 255.0,
                                     req.clear_g / 255.0,
                                     req.clear_b / 255.0,
                                     req.clear_a / 255.0);
    }
    stats_.pending_draws = pending_.size();
    return true;
  }

  void PresentXFB() override {
    if (!queue_ || !layer_) return;
    PresentKind kind = DecidePresent(xfb_valid_, pending_.size());
    // m62 present gating: re-presenting an unchanged XFB only
    // stalls on nextDrawable; VI scanout of the same frame is
    // already on screen. New copy/pending draws re-dirty it.
    if (kind == PresentKind::kXfb && !xfb_dirty_) {
      stats_.present_gated++;
      return;
    }
    EnsureDrawableSize();  // m65: zero size = nil drawable = black
    if (in_flight_) dispatch_semaphore_wait(in_flight_, DISPATCH_TIME_FOREVER);
    id<CAMetalDrawable> drawable = [layer_ nextDrawable];
    if (!drawable) {
      if (in_flight_) dispatch_semaphore_signal(in_flight_);
      return;
    }
    id<MTLCommandBuffer> cb = [queue_ commandBuffer];
    if (in_flight_) {
      dispatch_semaphore_t sem = in_flight_;
      [cb addCompletedHandler:^(id<MTLCommandBuffer>) {
        dispatch_semaphore_signal(sem);
      }];
    }
    if (kind == PresentKind::kFifoFallback) {
      // FIFO draws queued, no BP copy seen: encode to EFB and
      // present it (counted) instead of black-screening boot.
      EncodePendingToEfb(cb);
      stats_.fallback_presents++;
    }
    MTLRenderPassDescriptor* pass =
        [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = drawable.texture;
    pass.colorAttachments[0].loadAction = MTLLoadActionClear;
    // Blank = deep medieval crimson, matching the launcher panel.
    pass.colorAttachments[0].clearColor =
        kind == PresentKind::kBlankMedieval
            ? MTLClearColorMake(0.23, 0.02, 0.05, 1)
            : MTLClearColorMake(0, 0, 0, 1);
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> enc =
        [cb renderCommandEncoderWithDescriptor:pass];
    if (kind != PresentKind::kBlankMedieval) {
      double dw = drawable.texture.width, dh = drawable.texture.height;
      PresentRect r = Letterbox(dw, dh, cfg_.widescreen);
      PresentUniforms u{};
      u.uv_rect[0] = 0; u.uv_rect[1] = 0;
      u.uv_rect[2] = 1; u.uv_rect[3] = 1;
      EncodePresentQuad(
          enc, kind == PresentKind::kXfb ? xfb_tex_ : efb_tex_, u,
          MTLViewport{r.x, r.y, r.w, r.h, 0, 1});
      if (kind == PresentKind::kXfb) stats_.xfb_presents++;
    } else {
      stats_.blank_presents++;
    }
    [enc endEncoding];
    [cb presentDrawable:drawable];
    [cb commit];
    xfb_dirty_ = false;
    stats_.frames_presented++;
    stats_.pending_draws = pending_.size();
  }

  void SetLayer(void* layer) override {
    // m65 live-layer re-attach (see IVideoBackend::SetLayer).
    CAMetalLayer* next = (__bridge CAMetalLayer*)layer;
    if (!next || next == layer_) { EnsureDrawableSize(); return; }
    layer_ = next;
    layer_.device = device_;
    layer_.pixelFormat = MTLPixelFormatBGRA8Unorm;
    layer_.framebufferOnly = YES;
    EnsureDrawableSize();
    xfb_dirty_ = true;  // re-present current XFB on the new layer
  }
  void Shutdown() override {
    pipelines_.clear();
    textures_.clear();
    pending_.clear();
    for (size_t i = 0; i < SlicedRingBuffer::kSlices; i++) {
      vertex_bufs_[i] = nil; index_bufs_[i] = nil;
    }
    white_tex_ = nil;
    sampler_ = nil;
    efb_tex_ = nil; xfb_tex_ = nil; depth_tex_ = nil;
    present_pipeline_ = nil;
    xfb_valid_ = false; efb_needs_clear_ = true;
    queue_ = nil;
    device_ = nil;
    layer_ = nil;
  }
  FrameStats stats() const override { return stats_; }

 private:
  // MTKView normally sizes its layer, but present happens from
  // the guest thread outside MTKView draw; a recreated/unsized
  // layer yields nil drawables and a black screen. Size from
  // bounds*scale when unset (never shrink a sized layer).
  void EnsureDrawableSize() {
    if (!layer_) return;
    CGSize cur = layer_.drawableSize;
    if (cur.width > 0 && cur.height > 0) return;
    CGSize b = layer_.bounds.size;
    CGFloat scale = layer_.contentsScale > 0 ? layer_.contentsScale : 1;
    if (b.width > 0 && b.height > 0)
      layer_.drawableSize = CGSizeMake(b.width * scale, b.height * scale);
  }
  static constexpr size_t kRingBytes = 4 * 1024 * 1024;
  struct PresentUniforms { float uv_rect[4]; };

  // Encode every queued FIFO draw into the EFB texture. Load
  // action clears only when hardware would (first frame or after
  // a clear-after-copy); otherwise draws accumulate like GX.
  void EncodePendingToEfb(id<MTLCommandBuffer> cb) {
    if (pending_.empty() && !efb_needs_clear_) return;
    MTLRenderPassDescriptor* pass =
        [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = efb_tex_;
    pass.colorAttachments[0].loadAction =
        efb_needs_clear_ ? MTLLoadActionClear : MTLLoadActionLoad;
    pass.colorAttachments[0].clearColor = efb_clear_;
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    pass.depthAttachment.texture = depth_tex_;
    pass.depthAttachment.loadAction =
        efb_needs_clear_ ? MTLLoadActionClear : MTLLoadActionLoad;
    pass.depthAttachment.clearDepth = 1.0;
    pass.depthAttachment.storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> enc =
        [cb renderCommandEncoderWithDescriptor:pass];
    [enc setViewport:MTLViewport{0, 0, (double)efb_w_, (double)efb_h_,
                                 0, 1}];
    // m63 rotate slices; semaphore wait in Copy/Present bounds
    // in-flight CBs to kSlices, so the reused slice is finished.
    vertex_ring_.Advance();
    index_ring_.Advance();
    for (auto& item : pending_) EncodeDraw(enc, item.first, item.second);
    pending_.clear();
    [enc endEncoding];
    efb_needs_clear_ = false;
  }

  id<MTLRenderPipelineState> PresentPipeline() {
    if (present_pipeline_) return present_pipeline_;
    // Fullscreen present quad sampling EFB/XFB (copy + VI scanout).
    // This is the framebuffer blit, not demo geometry: it only
    // ever shows guest EFB/XFB pixels.
    static const char* src = R"MSL(
#include <metal_stdlib>
using namespace metal;
struct PresentUniforms { float4 uv_rect; };
struct PresentOut { float4 pos [[position]]; float2 uv; };
vertex PresentOut bkr_present_vertex(
    uint id [[vertex_id]],
    constant PresentUniforms& u [[buffer(0)]]) {
  float2 p = float2((id << 1) & 2, id & 2);
  PresentOut o;
  o.pos = float4(p * 2.0 - 1.0, 0, 1);
  float2 q = min(p, 1.0);
  o.uv = u.uv_rect.xy + float2(q.x, 1.0 - q.y) * u.uv_rect.zw;
  return o;
}
fragment float4 bkr_present_fragment(
    PresentOut in [[stage_in]],
    texture2d<float> tex [[texture(0)]],
    sampler smp [[sampler(0)]]) {
  return tex.sample(smp, in.uv);
}
)MSL";
    NSError* err = nil;
    id<MTLLibrary> lib = [device_
        newLibraryWithSource:[NSString stringWithUTF8String:src]
                     options:nil error:&err];
    if (!lib) return nil;
    MTLRenderPipelineDescriptor* desc =
        [[MTLRenderPipelineDescriptor alloc] init];
    desc.vertexFunction =
        [lib newFunctionWithName:@"bkr_present_vertex"];
    desc.fragmentFunction =
        [lib newFunctionWithName:@"bkr_present_fragment"];
    desc.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    present_pipeline_ =
        [device_ newRenderPipelineStateWithDescriptor:desc error:&err];
    return present_pipeline_;
  }

  void EncodePresentQuad(id<MTLRenderCommandEncoder> enc,
                         id<MTLTexture> tex, const PresentUniforms& u,
                         MTLViewport viewport) {
    id<MTLRenderPipelineState> ps = PresentPipeline();
    if (!ps || !tex) return;
    [enc setRenderPipelineState:ps];
    [enc setViewport:viewport];
    [enc setVertexBytes:&u length:sizeof(u) atIndex:0];
    [enc setFragmentTexture:tex atIndex:0];
    [enc setFragmentSamplerState:sampler_ atIndex:0];
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip
            vertexStart:0 vertexCount:4];
  }

  id<MTLRenderPipelineState> PipelineFor(const PipelineKey& key,
                                         const DrawCmd& cmd) {
    auto it = pipelines_.find(key);
    if (it != pipelines_.end()) return it->second;
    NSString* vs_src =
        [NSString stringWithUTF8String:EmitVertexMSL(key.vs).c_str()];
    NSString* fs_src = [NSString
        stringWithUTF8String:EmitFragmentMSL(key.vs, key.ps, cmd.tev).c_str()];
    NSError* err = nil;
    id<MTLLibrary> vs_lib = [device_ newLibraryWithSource:vs_src
                                                   options:nil
                                                     error:&err];
    id<MTLLibrary> fs_lib = [device_ newLibraryWithSource:fs_src
                                                   options:nil
                                                     error:&err];
    if (!vs_lib || !fs_lib) return nil;
    MTLRenderPipelineDescriptor* desc =
        [[MTLRenderPipelineDescriptor alloc] init];
    desc.vertexFunction = [vs_lib newFunctionWithName:@"bkr_vertex"];
    desc.fragmentFunction = [fs_lib newFunctionWithName:@"bkr_fragment"];
    desc.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    desc.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
    // m37 GX blend state (BP 0x41) + color/alpha update masks.
    {
      auto factor = [](uint32_t f) {
        switch (f) {
          case 0: return MTLBlendFactorZero;
          case 1: return MTLBlendFactorOne;
          case 2: return MTLBlendFactorDestinationColor;
          case 3: return MTLBlendFactorOneMinusDestinationColor;
          case 4: return MTLBlendFactorSourceAlpha;
          case 5: return MTLBlendFactorOneMinusSourceAlpha;
          case 6: return MTLBlendFactorDestinationAlpha;
          default: return MTLBlendFactorOneMinusDestinationAlpha;
        }
      };
      auto* att = desc.colorAttachments[0];
      att.blendingEnabled = key.blend_enable;
      att.rgbBlendOperation = key.blend_subtract
          ? MTLBlendOperationReverseSubtract : MTLBlendOperationAdd;
      att.alphaBlendOperation = att.rgbBlendOperation;
      att.sourceRGBBlendFactor = factor(key.blend_src);
      att.destinationRGBBlendFactor = factor(key.blend_dst);
      att.sourceAlphaBlendFactor = factor(key.blend_src);
      att.destinationAlphaBlendFactor = factor(key.blend_dst);
      MTLColorWriteMask mask = MTLColorWriteMaskNone;
      if (key.color_update)
        mask |= MTLColorWriteMaskRed | MTLColorWriteMaskGreen |
                MTLColorWriteMaskBlue;
      if (key.alpha_update) mask |= MTLColorWriteMaskAlpha;
      att.writeMask = mask;
    }
    // Vertex layout (m17): pos4 @0, color4 @16, uv mirror @32,
    // uvs[8] @40 (8B each), normal4 @104, stride 120.
    MTLVertexDescriptor* vd = [[MTLVertexDescriptor alloc] init];
    vd.attributes[0].format = MTLVertexFormatFloat4;
    vd.attributes[0].offset = 0;
    vd.attributes[0].bufferIndex = 0;
    vd.attributes[1].format = MTLVertexFormatFloat4;
    vd.attributes[1].offset = 16;
    vd.attributes[1].bufferIndex = 0;
    for (uint32_t i = 0; i < key.vs.texcoord_count && i < 8; i++) {
      vd.attributes[2 + i].format = MTLVertexFormatFloat2;
      vd.attributes[2 + i].offset = 40 + i * 8;  // uvs[i]
      vd.attributes[2 + i].bufferIndex = 0;
    }
    vd.layouts[0].stride = sizeof(GxVertex);
    desc.vertexDescriptor = vd;
    id<MTLRenderPipelineState> ps =
        [device_ newRenderPipelineStateWithDescriptor:desc error:&err];
    if (ps) pipelines_[key] = ps;
    return ps;
  }

  void EncodeDraw(id<MTLRenderCommandEncoder> enc, const PlannedDraw& plan,
                  const DrawCmd& cmd) {
    id<MTLRenderPipelineState> ps = PipelineFor(plan.key, cmd);
    if (!ps) return;
    size_t vbytes = cmd.vertices.size() * sizeof(GxVertex);
    size_t voff = vertex_ring_.Alloc(vbytes);
    if (voff == SIZE_MAX) return;
    std::memcpy((uint8_t*)vertex_bufs_[vertex_ring_.slice()].contents + voff,
                cmd.vertices.data(),
                vbytes);
    std::vector<uint32_t> indices =
        ExpandIndices(cmd.prim, cmd.vertex_count, 0);
    if (indices.empty()) return;
    size_t ibytes = indices.size() * sizeof(uint32_t);
    size_t ioff = index_ring_.Alloc(ibytes);
    if (ioff == SIZE_MAX) return;
    std::memcpy((uint8_t*)index_bufs_[index_ring_.slice()].contents + ioff,
                indices.data(), ibytes);

    VSUniforms vu{};
    for (int i = 0; i < 4; i++) vu.mvp[i * 4 + i] = 1.0f;  // identity MVP
    vu.fog_params[0] = 0.0f;
    vu.fog_params[1] = 1.0f;
    PSUniforms pu{};
    // m37 real TEV register/konst/fog colors from the BP snapshot
    // (were hardcoded 1.0: every konst/reg-colored surface white).
    for (int i = 0; i < 4; i++) {
      pu.tev_c0[i] = cmd.tev_c0[i];
      pu.tev_c1[i] = cmd.tev_c1[i];
      pu.tev_c2[i] = cmd.tev_c2[i];
      pu.konst[i] = cmd.konst[i];
      pu.fog_color[i] = cmd.fog_color[i];
    }
    [enc setRenderPipelineState:ps];
    // m37 per-draw depth/scissor/viewport/cull.
    {
      MTLDepthStencilDescriptor* dd =
          [[MTLDepthStencilDescriptor alloc] init];
      auto cmp = [](uint32_t f) {
        switch (f) {
          case 0: return MTLCompareFunctionNever;
          case 1: return MTLCompareFunctionLess;
          case 2: return MTLCompareFunctionEqual;
          case 3: return MTLCompareFunctionLessEqual;
          case 4: return MTLCompareFunctionGreater;
          case 5: return MTLCompareFunctionNotEqual;
          case 6: return MTLCompareFunctionGreaterEqual;
          default: return MTLCompareFunctionAlways;
        }
      };
      dd.depthCompareFunction =
          cmd.depth_test ? cmp(cmd.depth_func)
                         : MTLCompareFunctionAlways;
      dd.depthWriteEnabled = cmd.depth_update;
      [enc setDepthStencilState:
               [device_ newDepthStencilStateWithDescriptor:dd]];
      float scale = cfg_.internal_scale ? (float)cfg_.internal_scale : 1;
      double sx = cmd.scissor[0] * scale, sy = cmd.scissor[1] * scale;
      double sw = cmd.scissor[2] * scale, sh = cmd.scissor[3] * scale;
      if (sx < 0) { sw += sx; sx = 0; }
      if (sy < 0) { sh += sy; sy = 0; }
      if (sx + sw > efb_w_) sw = efb_w_ - sx;
      if (sy + sh > efb_h_) sh = efb_h_ - sy;
      if (sw > 0 && sh > 0)
        [enc setScissorRect:MTLScissorRect{(NSUInteger)sx, (NSUInteger)sy,
                                           (NSUInteger)sw,
                                           (NSUInteger)sh}];
      [enc setViewport:MTLViewport{cmd.viewport[0] * scale,
                                   cmd.viewport[1] * scale,
                                   cmd.viewport[2] * scale,
                                   cmd.viewport[3] * scale, 0, 1}];
      [enc setCullMode:cmd.cull_mode == 1 ? MTLCullModeFront
                       : cmd.cull_mode == 2 ? MTLCullModeBack
                                            : MTLCullModeNone];
    }
    [enc setVertexBuffer:vertex_bufs_[vertex_ring_.slice()]
                  offset:voff atIndex:0];
    [enc setVertexBytes:&vu length:sizeof(vu) atIndex:1];
    [enc setFragmentBytes:&pu length:sizeof(pu) atIndex:0];
    uint32_t textures = plan.key.ps.texture_count;
    for (uint32_t i = 0; i < textures && i < 8; i++) {
      // Multi-map binding (m13): fragment slot i binds the GX map
      // TEV stage i references, via the draw's per-map identities;
      // legacy texture_id covers slot 0. Cache miss / unbound map
      // is counted white fallback, never a wrong texture.
      uint32_t map = i < cmd.tev.size() ? cmd.tev[i].texture : 0;
      uint64_t tex_id = map < 8 ? cmd.map_texture_ids[map] : 0;
      if (!tex_id && i == 0) tex_id = cmd.texture_id;
      auto it = tex_id ? textures_.find(tex_id) : textures_.end();
      if (it != textures_.end()) {
        [enc setFragmentTexture:it->second.first atIndex:i];
        [enc setFragmentSamplerState:it->second.second atIndex:i];
        stats_.texture_binds++;
      } else {
        [enc setFragmentTexture:white_tex_ atIndex:i];
        [enc setFragmentSamplerState:sampler_ atIndex:i];
        stats_.white_fallbacks++;
      }
    }
    MTLPrimitiveType type = cmd.prim == Primitive::kLines
                                ? MTLPrimitiveTypeLine
                                : MTLPrimitiveTypeTriangle;
    [enc drawIndexedPrimitives:type
                    indexCount:indices.size()
                     indexType:MTLIndexTypeUInt32
                   indexBuffer:index_bufs_[index_ring_.slice()]
             indexBufferOffset:ioff];
    stats_.encoded_draws++;
  }

  RendererConfig cfg_{};
  PipelineCache cache_;
  std::unordered_map<PipelineKey, id<MTLRenderPipelineState>, PipelineKeyHash>
      pipelines_;
  std::unordered_map<uint64_t,
                     std::pair<id<MTLTexture>, id<MTLSamplerState>>>
      textures_;
  std::vector<std::pair<PlannedDraw, DrawCmd>> pending_;
  SlicedRingBuffer vertex_ring_{kRingBytes};
  SlicedRingBuffer index_ring_{kRingBytes};
  FrameStats stats_{};
  id<MTLDevice> device_ = nil;
  id<MTLCommandQueue> queue_ = nil;
  id<MTLBuffer> vertex_bufs_[SlicedRingBuffer::kSlices] = {};
  id<MTLBuffer> index_bufs_[SlicedRingBuffer::kSlices] = {};
  id<MTLTexture> white_tex_ = nil;
  id<MTLSamplerState> sampler_ = nil;
  id<MTLTexture> efb_tex_ = nil, xfb_tex_ = nil, depth_tex_ = nil;
  id<MTLRenderPipelineState> present_pipeline_ = nil;
  uint32_t efb_w_ = 640, efb_h_ = 480, xfb_w_ = 640, xfb_h_ = 480;
  bool efb_needs_clear_ = true, xfb_valid_ = false;
  bool xfb_dirty_ = true;
  dispatch_semaphore_t in_flight_ = nil;  // max 3 CBs in flight
  MTLClearColor efb_clear_ = MTLClearColorMake(0, 0, 0, 1);
  CAMetalLayer* layer_ = nil;
};
}  // namespace
IVideoBackend* CreateMetalRenderer() { return new MetalRenderer(); }
}  // namespace bkr
#endif
