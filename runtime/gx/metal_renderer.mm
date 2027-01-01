// Metal renderer (milestone 4): real encoder draw path.
// SubmitFIFO decodes + plans; draws carrying vertex data are uploaded to
// shared ring buffers and encoded with cached MTLRenderPipelineStates
// compiled from the MSL emitter (TEV combiner included). Draws without
// vertex data (skeleton FIFO framing) are counted, not faked. Present
// renders to the CAMetalLayer drawable; EFB/XFB copies arrive with the
// adapted GX front-end. Apple-only; excluded from host Linux build.
#if defined(__APPLE__)
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <cstring>
#include <unordered_map>
#include <vector>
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
    vertex_buf_ = [device_ newBufferWithLength:kRingBytes
                                       options:MTLResourceStorageModeShared];
    index_buf_ = [device_ newBufferWithLength:kRingBytes
                                      options:MTLResourceStorageModeShared];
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
    sd.minFilter = MTLSamplerMinMagFilterLinear;
    sd.magFilter = MTLSamplerMinMagFilterLinear;
    sampler_ = [device_ newSamplerStateWithDescriptor:sd];
    return vertex_buf_ && index_buf_ && white_tex_ && sampler_;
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

  void BeginFrame() override {
    pending_.clear();
    vertex_ring_.ResetFrame();
    index_ring_.ResetFrame();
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

  void PresentXFB() override {
    if (!queue_ || !layer_) return;
    id<CAMetalDrawable> drawable = [layer_ nextDrawable];
    if (!drawable) return;
    id<MTLCommandBuffer> cb = [queue_ commandBuffer];
    MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = drawable.texture;
    pass.colorAttachments[0].loadAction = MTLLoadActionClear;
    pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> enc =
        [cb renderCommandEncoderWithDescriptor:pass];
    for (auto& item : pending_) EncodeDraw(enc, item.first, item.second);
    pending_.clear();
    [enc endEncoding];
    [cb presentDrawable:drawable];
    [cb commit];
    stats_.frames_presented++;
  }

  void Shutdown() override {
    pipelines_.clear();
    textures_.clear();
    pending_.clear();
    vertex_buf_ = nil;
    index_buf_ = nil;
    white_tex_ = nil;
    sampler_ = nil;
    queue_ = nil;
    device_ = nil;
    layer_ = nil;
  }
  FrameStats stats() const override { return stats_; }

 private:
  static constexpr size_t kRingBytes = 4 * 1024 * 1024;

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
    std::memcpy((uint8_t*)vertex_buf_.contents + voff, cmd.vertices.data(),
                vbytes);
    std::vector<uint32_t> indices =
        ExpandIndices(cmd.prim, cmd.vertex_count, 0);
    if (indices.empty()) return;
    size_t ibytes = indices.size() * sizeof(uint32_t);
    size_t ioff = index_ring_.Alloc(ibytes);
    if (ioff == SIZE_MAX) return;
    std::memcpy((uint8_t*)index_buf_.contents + ioff, indices.data(), ibytes);

    VSUniforms vu{};
    for (int i = 0; i < 4; i++) vu.mvp[i * 4 + i] = 1.0f;  // identity MVP
    vu.fog_params[0] = 0.0f;
    vu.fog_params[1] = 1.0f;
    PSUniforms pu{};
    for (int i = 0; i < 4; i++) {
      pu.tev_c0[i] = pu.tev_c1[i] = pu.tev_c2[i] = pu.konst[i] = 1.0f;
    }
    [enc setRenderPipelineState:ps];
    [enc setVertexBuffer:vertex_buf_ offset:voff atIndex:0];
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
                   indexBuffer:index_buf_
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
  RingBuffer vertex_ring_{kRingBytes};
  RingBuffer index_ring_{kRingBytes};
  FrameStats stats_{};
  id<MTLDevice> device_ = nil;
  id<MTLCommandQueue> queue_ = nil;
  id<MTLBuffer> vertex_buf_ = nil;
  id<MTLBuffer> index_buf_ = nil;
  id<MTLTexture> white_tex_ = nil;
  id<MTLSamplerState> sampler_ = nil;
  CAMetalLayer* layer_ = nil;
};
}  // namespace
IVideoBackend* CreateMetalRenderer() { return new MetalRenderer(); }
}  // namespace bkr
#endif
