// Runtime session orchestrator (milestone 23, GX present m26). GPL-2.0-only.
// Wires the adapted seams the way upstream runtime/main + kernel/boot
// do conceptually (public tree audit, docs/UPSTREAM_MAP.md; no code
// copied): validate private+generated manifests, start guest at DOL
// entry, per 60Hz frame poll input -> WPAD pack/callback pump, step
// guest (HLE traps first, then generated dispatch, uncovered PC stops
// counted -- never skipped), render AX->AI DMA->48k audio blocks at
// the 4kHz AI cadence into the platform audio backend, VI-paced
// present through the platform video backend. This is a seam: real
// guest execution needs the private generated module linked (m22)
// and device verification; synthetic tests prove wiring only.
#pragma once
#include <cstdint>
#include "../audio/ax_pipeline.h"
#include "../cpu/generated_link.h"
#include "../input/wpad_hle.h"
#include "../platform/upstream_platform.h"
#include "../gx/vertex_loader.h"
#include "../gx/efb_xfb_metal.h"
#include "../ios/save_container.h"
#include "boot_hle.h"
#include "dol_loader.h"
#include "../cpu/ppc_context_bridge.h"
#include <memory>
#include "vi_pacing.h"
namespace bkr {
struct SessionConfig {
  bool native60 = false;        // present every frame only if sustained
  uint32_t internal_scale = 1;  // 1x-2x iPhone start (upstream PC: 3x)
  size_t step_budget = 100000;  // guest steps per frame, hard bound
};
struct SessionStats {
  uint64_t frames = 0, presents = 0, guest_steps = 0, uncovered_pcs = 0;
  uint64_t audio_frames_48k = 0, fifo_bytes = 0, input_polls = 0;
  uint64_t fifo_draws = 0, fifo_vertices = 0, fifo_dropped = 0;
  uint32_t last_uncovered_pc = 0;
  // m33 real-boot diagnostics (counts only).
  uint32_t dol_text_sections = 0, dol_data_sections = 0;
  uint64_t dol_bytes_loaded = 0, dol_bss_bytes = 0;
  uint32_t entry_pc = 0;
};
class RuntimeSession {
 public:
  RuntimeSession(PlatformServices platform, SessionConfig cfg)
      : platform_(platform), cfg_(cfg) { vi_.native60 = cfg.native60; }
  // Boot gate: platform complete, manifests valid, linked module
  // matches manifest, entry covered by dispatch or an HLE trap.
  BootStage Start(const InjectionManifest& data,
                  const GeneratedManifest& gen,
                  const GeneratedModule& mod, DispatchTable& table,
                  void* metal_layer = nullptr,
                  const uint8_t* dol = nullptr, size_t dol_size = 0) {
    if (ValidatePlatformServices(platform_) != kPlatformOk)
      return BootStage::kManifestInvalid;
    if (EvaluateBootEx(data, gen, table.size()) != BootStage::kReadyToBoot)
      return EvaluateBootEx(data, gen, table.size());
    if (ValidateLinkedModule(mod, gen, table) != GeneratedError::kOk)
      return BootStage::kNoGeneratedCode;
    if (!table.Contains(mod.entry_pc) && !hle_.HasTrap(mod.entry_pc))
      return BootStage::kNoGeneratedCode;
    if (!PlanEfbXfb(640, 480, cfg_.internal_scale).valid)
      return BootStage::kManifestInvalid;
    gx_fifo_state_init(&fifo_state_);
    saves_ = SaveContainer(platform_.documents_path);
    if (!saves_.EnsureDir()) return BootStage::kManifestInvalid;
    RendererConfig rc; rc.internal_scale = cfg_.internal_scale;
    if (!platform_.video->Init(metal_layer, rc)) return BootStage::kManifestInvalid;
    if (!platform_.audio->Init(48000)) return BootStage::kManifestInvalid;
    // m33 real boot: load main.dol into guest arena, verify entry,
    // hand arena base to generated functions, init guest stack.
    memory_.reset(new GuestMemory());
    if (!memory_->ok()) return BootStage::kDolLoadFailed;
    if (dol && dol_size) {
      DolLoadStats ds;
      dol_error_ = LoadDol(*memory_, dol, dol_size, ds);
      if (dol_error_ != DolError::kOk) return BootStage::kDolLoadFailed;
      if (ds.entry_pc != mod.entry_pc) {
        dol_error_ = DolError::kBadEntry;
        return BootStage::kDolLoadFailed;
      }
      stats_.dol_text_sections = ds.text_sections;
      stats_.dol_data_sections = ds.data_sections;
      stats_.dol_bytes_loaded = ds.bytes_loaded;
      stats_.dol_bss_bytes = ds.bss_bytes;
    }
    SetGuestBase(memory_->arena_data());
    table_ = &table; ctx_ = CpuContext{}; ctx_.pc = mod.entry_pc;
    stats_.entry_pc = mod.entry_pc;
    ctx_.gpr[1] = 0x817FFF00u;  // MEM1 top stack (16B aligned-ish)
    ctx_.lr = 0;
    ctx_.running = true; started_ = true;
    wpad_callbacks_.QueueConnect(); wpad_callbacks_.QueueExtension();
    return BootStage::kReadyToBoot;
  }
  void RegisterWpadHle(HleHandler h) { hle_.RegisterWpadTraps(std::move(h)); }
  AxPipeline& ax() { return ax_; }
  SaveContainer& saves() { return saves_; }
  const SessionStats& stats() const { return stats_; }
  const CpuContext& ctx() const { return ctx_; }
  GuestMemory* memory() { return memory_.get(); }
  DolError dol_error() const { return dol_error_; }
  bool dol_loaded() const { return stats_.dol_bytes_loaded > 0; }
  WpadStatus last_wpad() const { return last_wpad_; }
  // m26 GX present path: guest FIFO bytes -> Gabe gx_fifo/gx_metal
  // decode+transform -> vertex_loader DrawQueue -> video backend
  // (Metal encoder on device) -> VI-paced PresentXFB in RunFrame.
  // Skeleton framing bytes still go to SubmitFIFO for counting;
  // only draws carrying real vertices reach SubmitDrawQueue.
  bool SubmitFifo(const uint8_t* data, size_t size) {
    if (!started_ || !data || !size) return false;
    stats_.fifo_bytes += size;
    DrawQueue queue; VertexLoaderStats vst; gx_metal_draw draw{};
    if (!SubmitFifoChunk(&fifo_state_, data, size, queue, scratch_,
                         transformed_, records_, draw, vst)) {
      stats_.fifo_dropped++;
      return false;
    }
    stats_.fifo_draws += queue.size();
    stats_.fifo_vertices += queue.total_vertices();
    stats_.fifo_dropped += vst.dropped_bad_range +
                            vst.dropped_nonfinite_triangles;
    if (queue.size()) platform_.video->SubmitDrawQueue(queue);
    else platform_.video->SubmitFIFO(data, size);
    return true;
  }
  const gx_fifo_state& fifo_state() const { return fifo_state_; }
  // One 60Hz guest frame. Returns false when not started or guest
  // stopped on an uncovered PC (stats say where; never faked past).
  bool RunFrame() {
    if (!started_) return false;
    platform_.video->BeginFrame();
    PadState pad = platform_.input->Poll(); stats_.input_polls++;
    last_wpad_ = PackWpad(pad, 0);
    wpad_callbacks_.Pump();
    bool covered = true;
    for (size_t i = 0; i < cfg_.step_budget; i++) {
      uint32_t before = ctx_.pc;
      if (!StepGuest(ctx_, hle_, *table_)) {
        stats_.uncovered_pcs++; stats_.last_uncovered_pc = ctx_.pc;
        covered = false; break;
      }
      stats_.guest_steps++;
      if (ctx_.pc == before) break;  // guest yielded/waiting this frame
    }
    // AI cadence 4000 blocks/s at 60 frames/s = 66.67 blocks/frame;
    // rational accumulator keeps long-run rate exact, no drift.
    audio_acc_ += 4000;
    size_t blocks = audio_acc_ / 60; audio_acc_ %= 60;
    int16_t out[12 * 2];
    for (size_t b = 0; b < blocks; b++) {
      size_t frames = ax_.StepBlock(out, 12);
      if (frames) {
        platform_.audio->PushStereo(out, frames);
        stats_.audio_frames_48k += frames;
      }
    }
    stats_.frames++;
    if (vi_.Advance()) { platform_.video->PresentXFB(); stats_.presents++; }
    return covered;
  }
  void Shutdown() {
    if (!started_) return;
    platform_.audio->Shutdown(); platform_.video->Shutdown();
    gx_fifo_state_free(&fifo_state_);
    SetGuestBase(nullptr);
    memory_.reset();
    started_ = false; ctx_.running = false;
  }
 private:
  PlatformServices platform_; SessionConfig cfg_;
  HleTrapRegistry hle_; DispatchTable* table_ = nullptr;
  CpuContext ctx_; AxPipeline ax_; ViPacing vi_;
  WpadCallbacks wpad_callbacks_; WpadStatus last_wpad_;
  SessionStats stats_; size_t audio_acc_ = 0; bool started_ = false;
  gx_fifo_state fifo_state_{};
  std::unique_ptr<GuestMemory> memory_;
  DolError dol_error_ = DolError::kOk;
  SaveContainer saves_{""};
  std::vector<gx_vertex> scratch_;
  std::vector<gx_metal_vertex> transformed_;
  std::vector<gx_draw_record> records_;
};
}  // namespace bkr
