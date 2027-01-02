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
#include "../platform/performance_preset.h"
#include "../gx/vertex_loader.h"
#include "../gx/efb_xfb_metal.h"
#include "../wiinative/gx_softfb.h"
#include "../ios/save_container.h"
#include "boot_hle.h"
#include "dol_loader.h"
#include "../cpu/ppc_context_bridge.h"
#include "../cpu/upstream_hooks.h"
#include "../hw/hollywood.h"
#include "../ios/ios_fs_di.h"
#include "../ios/ios_hle.h"
#include <cstring>
#include <string>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include "vi_pacing.h"
namespace bkr {
struct SessionConfig {
  bool native60 = false;        // present every frame only if sustained
  bool widescreen = true;       // launcher 16:9 vs 4:3 letterbox (m35)
  uint32_t internal_scale = 1;  // 1x-2x iPhone start (upstream PC: 3x)
  size_t step_budget = 100000;  // guest steps per frame, hard bound
  PerformanceSettings perf;     // m40 texture/present quality levers
};
struct SessionStats {
  uint64_t frames = 0, presents = 0, guest_steps = 0, uncovered_pcs = 0;
  // m65 boot diagnostics: entry call started/returned. The guest
  // main loop normally never returns, so steps stay 0 while it
  // runs -- entry_started distinguishes that from never dispatched.
  uint64_t entry_started = 0, entry_returned = 0;
  uint64_t audio_frames_48k = 0, fifo_bytes = 0, input_polls = 0;
  uint64_t fifo_draws = 0, fifo_vertices = 0, fifo_dropped = 0;
  uint64_t fifo_tail_carried = 0;  // m65 split-command bytes kept
  uint32_t last_uncovered_pc = 0;
  // m33 real-boot diagnostics (counts only).
  uint32_t dol_text_sections = 0, dol_data_sections = 0;
  uint64_t dol_bytes_loaded = 0, dol_bss_bytes = 0;
  uint32_t entry_pc = 0;
  // m34 first-level gate diagnostics (counts only).
  uint64_t di_reads = 0, di_bytes = 0, di_errors = 0;
  uint64_t fs_reads = 0, fs_bytes = 0, save_reads = 0, save_writes = 0,
           save_errors = 0;
  uint64_t a_presses = 0, plus_presses = 0, buttons_held = 0;
  uint64_t mmio_reads = 0, mmio_writes = 0, wgp_bytes = 0;
  uint64_t ai_pcm_frames = 0, disc_files = 0, fst_bytes = 0;
  double fps_ema = 0;  // measured RunFrame wall-interval rate (m35)
  double present_fps_ema = 0;  // measured VI present interval rate
  // m35 real-present + texture diagnostics (counts only).
  uint64_t efb_copies = 0, efb_copy_rejected = 0;
  uint64_t xfb_writebacks = 0, xfb_writeback_errors = 0;  // m63
  uint64_t texture_uploads = 0, texture_upload_errors = 0;
  uint32_t last_xfb_w = 0, last_xfb_h = 0;
  // m37 diagnostics (counts only).
  uint64_t ipc_requests = 0, ipc_errors = 0, ios_opens = 0;
  uint64_t pe_tokens = 0, pe_finishes = 0;
  uint64_t texture_invalidations = 0, texture_reuploads = 0;
  uint64_t sampling_callbacks = 0, wpad_callbacks = 0;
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
                  const uint8_t* dol = nullptr, size_t dol_size = 0,
                  const std::string& files_root = "") {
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
    // m37 restart hygiene: stale hook callbacks/fibers, Hollywood
    // regs, FIFO tex snapshots and uploaded-texture identities from
    // a previous Play session must not leak into this one.
    ResetHookSessionState();
    ResetHookDiagnostics();
    hollywood_.Reset();
    gx_fifo_state_free(&fifo_state_);
    gx_fifo_state_init(&fifo_state_);
    uploaded_textures_.clear();
    texture_hashes_.clear();
    efb_ring_seen_ = 0;
    fifo_tail_.clear();
    ai_remainder_.clear();
    stats_ = SessionStats{};
    di_err_seen_ = 0;
    last_frame_t0_ = last_present_t0_ = 0;
    prev_buttons_ = 0;
    saves_ = SaveContainer(platform_.documents_path);
    if (!saves_.EnsureDir()) return BootStage::kManifestInvalid;
    saves_.CleanupOrphans();  // crashed-write .tmp, never real saves
    RendererConfig rc; rc.internal_scale = cfg_.internal_scale;
    rc.widescreen = cfg_.widescreen;
    rc.present_filter = cfg_.perf.present_filter;
    if (!platform_.video->Init(metal_layer, rc)) return BootStage::kManifestInvalid;
    if (!platform_.audio->Init(48000)) return BootStage::kManifestInvalid;
    // m33 real boot: load main.dol into guest arena, verify entry,
    // hand arena base to generated functions, init guest stack.
    memory_.reset(new GuestMemory());
    if (!memory_->ok()) return BootStage::kDolLoadFailed;
    // m71 WiiNative order: apploader low-MEM1 globals BEFORE DOL
    // load so DOL sections win overlap (game_session.c).
    InstallBootInfo(true);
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
      dol_max_end_ = ds.mem1_max_end;  // MEM1 only (m45, see dol_loader)
    }
    SetGuestBase(memory_->arena_data());
    // m35: FIFO guest-memory callbacks were never set, so indexed
    // geometry, display lists, TLUT and texture decode all failed
    // guest reads. Wire them to the masked arena (physical and
    // cached/uncached aliases canonicalize in GuestMemory).
    fifo_state_.guest_read = &RuntimeSession::GuestReadThunk;
    fifo_state_.guest_write = &RuntimeSession::GuestWriteThunk;
    fifo_state_.guest_user = this;
    // m34: disc/DI/FS over injected GameData/files + synthesized FST
    // installed in guest MEM1 with low-memory boot-info words, so the
    // guest DVD library finds files when loading past title/menu.
    if (!files_root.empty()) OpenDisc(files_root);
    InstallBootInfo();
    // m34: Hollywood MMIO + hook wiring (previously never connected:
    // pad provider, MMIO bus, retrace all null in the real session).
    hollywood_.on_fifo = [this](const uint8_t* d, size_t n) {
      SubmitFifo(d, n);
    };
    hollywood_.on_di_read = [this](uint64_t off, uint32_t dst,
                                   uint32_t len) {
      return DiReadToGuest(off, dst, len);
    };
    hollywood_.on_ai_pcm = [this](uint32_t addr, uint32_t len) {
      AiPcmFromGuest(addr, len);
    };
    hollywood_.on_di_id = [this](uint32_t dst, uint32_t len) {
      if (!memory_ || len < 8) return false;
      // Disc header bytes: game+maker, disc number 0, revision 0
      // (not ASCII "01" -- WiiBrew memory map, docs/BOOT_SOURCES.md).
      // m65: full header incl. Wii magic +0x18 (was zeroed).
      std::vector<uint8_t> hdr(len, 0);
      static const uint8_t kDiscId[8] = {'R','E','N','E','8','P',0,0};
      std::memcpy(hdr.data(), kDiscId, 8);
      if (len >= 0x20) {
        hdr[0x18]=0x5D; hdr[0x19]=0x1C; hdr[0x1A]=0x9E; hdr[0x1B]=0xA3;
      }
      return memory_->write_bytes(dst, hdr.data(), hdr.size());
    };
    // m37 IOS IPC service + PI IRQ + ARAM guest access.
    ios_.mem = memory_.get();
    ios_.disc = disc_open_ ? &disc_ : nullptr;
    ios_.saves = &saves_;
    ios_.di_read = [this](uint64_t off, uint32_t dst, uint32_t len) {
      return DiReadToGuest(off, dst, len);
    };
    ios_.Reset();
    hollywood_.on_ipc = [this](uint32_t req) {
      int32_t r = ios_.Service(req);
      stats_.ipc_requests++;
      if (r < 0) stats_.ipc_errors++;
      stats_.ios_opens = ios_.stats.opens;
      stats_.save_reads = ios_.stats.fs_reads;
      stats_.save_writes = ios_.stats.fs_writes;
      return r;
    };
    hollywood_.on_irq = [](bool pending) { SetIrqPending(pending); };
    SetIrqLevelProvider([this]() { return hollywood_.irq_pending(); });
    hollywood_.on_guest_read = [this](uint32_t a, uint8_t* d, size_t n) {
      return memory_ && memory_->read_bytes(a, d, n);
    };
    hollywood_.on_guest_write = [this](uint32_t a, const uint8_t* d,
                                       size_t n) {
      return memory_ && memory_->write_bytes(a, d, n);
    };
    hollywood_.RegisterInto(mmio_);
    SetMmioBus(&mmio_);
    // m45: poll live input (per-retrace cache), not RunFrame snapshot.
    // While the guest is blocked inside generated code RunFrame
    // does not run, so WPADRead/KPADReadCore saw stale buttons
    // and A/+START could never advance title/menu.
    SetPadProvider([this]() { return LivePad(); });
    SetRetraceCount(0);
    // Guest self-clocking retrace while blocked in a generated call.
    // m65: flush FIFO before bumping retrace, so a frame the
    // guest finished writing (<32KiB WGP buffer) is copied/
    // presented even while the entry call never returns.
    SetGuestClock(true, [this]() {
      hollywood_.FlushFifo();
      hollywood_.BumpRetrace();
    });
    table_ = &table; ctx_ = CpuContext{}; ctx_.pc = mod.entry_pc;
    stats_.entry_pc = mod.entry_pc;
    // m71 WiiNative: initial stack just below FST (= arena hi),
    // not MEM1 top above FST/BI2.
    uint32_t arena_hi = 0;
    if (memory_) memory_->ld32(0x80000034u, arena_hi);
    ctx_.gpr[1] = (arena_hi ? arena_hi : 0x817F0000u) & ~0xFu;
    ctx_.lr = 0;
    ctx_.msr = 0xB032u;  // EE|FP|ME|IR|DR|RI like boot ROM handoff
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
    // m65 FIFO tail-carry: flush points (32KiB WGP, status poll,
    // retrace clock) split commands mid-stream. gx_metal reports
    // fifo_offset = resume point on TRUNCATED/NO_SPACE; retaining
    // bytes[offset:] for the next chunk keeps the stream in sync
    // (dropping the tail desynced every following command).
    std::vector<uint8_t> chunk;
    const uint8_t* bytes = data;
    size_t length = size;
    if (!fifo_tail_.empty()) {
      chunk = fifo_tail_;
      chunk.insert(chunk.end(), data, data + size);
      bytes = chunk.data(); length = chunk.size();
      fifo_tail_.clear();
    }
    DrawQueue queue; VertexLoaderStats vst; gx_metal_draw draw{};
    if (!SubmitFifoChunk(&fifo_state_, bytes, length, queue, scratch_,
                         transformed_, records_, draw, vst)) {
      stats_.fifo_dropped++;
      return false;
    }
    if ((draw.fifo_status == GX_FIFO_TRUNCATED ||
         draw.fifo_status == GX_FIFO_NO_SPACE) &&
        draw.fifo_offset < length) {
      fifo_tail_.assign(bytes + draw.fifo_offset, bytes + length);
      stats_.fifo_tail_carried += fifo_tail_.size();
    }
    stats_.fifo_draws += queue.size();
    stats_.fifo_vertices += queue.total_vertices();
    stats_.fifo_dropped += vst.dropped_bad_range +
                            vst.dropped_nonfinite_triangles;
    // m63 ordered FIFO events: draws and EFB copies interleave in
    // stream order (draw A -> copy -> draw B -> copy). Before, all
    // chunk draws encoded first, so the first copy captured B too
    // and the second re-copied the cleared EFB (wrong title/level
    // frames when a 32KiB WGP flush held >1 frame).
    uint64_t ring_total = fifo_state_.efb_copy_ring_total;
    uint64_t fresh = ring_total - efb_ring_seen_;
    if (fresh > GX_EFB_COPY_RING) {
      stats_.efb_copy_rejected += fresh - GX_EFB_COPY_RING;
      fresh = GX_EFB_COPY_RING;
    }
    std::vector<gx_efb_copy_snapshot> snaps;
    for (uint64_t i = ring_total - fresh; i < ring_total; i++)
      snaps.push_back(fifo_state_.efb_copy_ring[i % GX_EFB_COPY_RING]);
    size_t cursor = 0;
    auto submit_segment = [&](size_t end_idx) {
      if (end_idx <= cursor) return;
      DrawQueue seg = queue.Subrange(cursor, end_idx);
      UploadQueueTextures(seg);
      platform_.video->SubmitDrawQueue(seg);
      cursor = end_idx;
    };
    for (const auto& snap : snaps) {
      size_t split = cursor;
      while (split < queue.size() &&
             queue.cmds()[split].fifo_draw_index < snap.draws_before)
        split++;
      submit_segment(split);
      EfbCopyRequest req = PlanEfbCopy(
          snap.sequence, snap.src_x, snap.src_y, snap.width,
          snap.height, snap.dest_address, snap.dest_stride_bytes,
          snap.clear_enable != 0, snap.clear_ar, snap.clear_gb);
      XfbPixels px;
      if (req.valid && platform_.video->CopyEfbToXfb(req, &px)) {
        stats_.efb_copies++;
        stats_.last_xfb_w = req.width; stats_.last_xfb_h = req.height;
        WriteXfbToGuest(req, px);
        gx_fifo_ack_xfb_presentation(&fifo_state_);
        platform_.video->PresentXFB();
        stats_.presents++;
        presented_since_frame_ = true;
      } else {
        stats_.efb_copy_rejected++;
      }
    }
    if (cursor < queue.size()) submit_segment(queue.size());
    else if (!queue.size() && snaps.empty())
      platform_.video->SubmitFIFO(data, size);
    efb_ring_seen_ = ring_total;
    DrainPeEvents();
    return true;
  }
  const gx_fifo_state& fifo_state() const { return fifo_state_; }
  // One 60Hz guest frame. Returns false when not started or guest
  // stopped on an uncovered PC (stats say where; never faked past).
  bool RunFrame() {
    if (!started_) return false;
    platform_.video->BeginFrame();
    uint64_t t0 = platform_.now_nanos();
    PadState pad = LivePad(true); stats_.input_polls++;
    uint16_t edge = pad.buttons & ~prev_buttons_;
    if (edge & kBtnA) stats_.a_presses++;
    if (edge & kBtnPlus) stats_.plus_presses++;
    prev_buttons_ = pad.buttons; stats_.buttons_held = pad.buttons;
    current_pad_ = pad;
    last_wpad_ = PackWpad(pad, 0);
    wpad_callbacks_.Pump();
    // m37: fire queued WPAD async + sampling callbacks into guest
    // code each frame. Before this they only fired inside
    // KPADReadCore, so connect/sampling-driven input never arrived
    // for games that do not call KPAD every frame.
    {
      PPCContext ppc = ToPpcContext<PPCContext>(ctx_);
      uint8_t* base = memory_ ? memory_->arena_data() : nullptr;
      stats_.wpad_callbacks += PumpWpadCallbacks(ppc, base);
      stats_.sampling_callbacks += FireSamplingCallback(ppc, base);
      FromPpcContext(ppc, ctx_);
    }
    bool covered = true;
    for (size_t i = 0; i < cfg_.step_budget; i++) {
      uint32_t before = ctx_.pc;
      stats_.entry_started++;
      bool stepped = StepGuest(ctx_, hle_, *table_);
      stats_.entry_returned++;
      if (!stepped) {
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
    hollywood_.FlushFifo();
    SyncHollywoodStats();
    stats_.frames++;
    hollywood_.BumpRetrace();
    SetRetraceCount((uint32_t)stats_.frames);
    bool vi_due = vi_.Advance();
    if (vi_due && !presented_since_frame_) {
      platform_.video->PresentXFB(); stats_.presents++;
      if (last_present_t0_ && t0 > last_present_t0_) {
        double pfps = 1e9 / (double)(t0 - last_present_t0_);
        if (pfps < 1000)
          stats_.present_fps_ema = stats_.present_fps_ema == 0
              ? pfps : stats_.present_fps_ema * 0.9 + pfps * 0.1;
      }
      last_present_t0_ = t0;
    }
    // m35 FPS fix: measure wall interval between RunFrame starts,
    // not RunFrame duration (duration gave inflated fake FPS).
    if (last_frame_t0_ && t0 > last_frame_t0_) {
      double fps = 1e9 / (double)(t0 - last_frame_t0_);
      if (fps < 1000)
        stats_.fps_ema = stats_.fps_ema == 0 ? fps
                                             : stats_.fps_ema * 0.9 + fps * 0.1;
    }
    last_frame_t0_ = t0;
    presented_since_frame_ = false;
    return covered;
  }
  void Shutdown() {
    // m37: clean up even after a failed Start (backends/disc may
    // already be initialized); previously Shutdown returned early
    // and leaked them into the next Play attempt.
    SetGuestClock(false, nullptr);
    ios_.Reset();
    if (platform_.audio) platform_.audio->Shutdown();
    if (platform_.video) platform_.video->Shutdown();
    fifo_state_.guest_read = nullptr; fifo_state_.guest_write = nullptr;
    fifo_state_.guest_user = nullptr;
    gx_fifo_state_free(&fifo_state_);
    uploaded_textures_.clear();
    SetPadProvider(nullptr); SetMmioBus(nullptr); SetIrqLevelProvider(nullptr);
    ResetHookSessionState();
    if (disc_open_) { wn_disc_fs_free(&disc_); disc_open_ = false; }
    SetGuestBase(nullptr);
    memory_.reset();
    started_ = false; ctx_.running = false;
  }
  // m34 loading/save services (guest DI/FS + NAND save container).
  bool disc_open() const { return disc_open_; }
  wn_disc_fs* disc() { return disc_open_ ? &disc_ : nullptr; }
  bool DiReadToGuest(uint64_t off, uint32_t dst, uint32_t len) {
    if (!len) return true;
    if (!disc_open_ || !memory_ || len > 64u * 1024 * 1024) {
      stats_.di_errors++; return false;
    }
    std::vector<uint8_t> buf(len);
    if (DiLowRead(&disc_, off, buf.data(), len) != kFsOk ||
        !memory_->write_bytes(dst, buf.data(), len)) {
      stats_.di_errors++; return false;
    }
    stats_.di_reads++; stats_.di_bytes += len;
    InvalidateTextures();
    return true;
  }
  int32_t FsReadFile(const std::string& guest_path, uint32_t dst,
                     uint32_t len) {
    FsFile f;
    if (!disc_open_ || f.Open(&disc_, guest_path) != kFsOk) {
      stats_.di_errors++; return kFsNotFound;
    }
    std::vector<uint8_t> buf(len);
    int32_t got = f.Read(buf.data(), len);
    f.Close();
    if (got < 0 || !memory_->write_bytes(dst, buf.data(), (size_t)got)) {
      stats_.di_errors++; return kFsInvalid;
    }
    stats_.fs_reads++; stats_.fs_bytes += (uint64_t)got;
    InvalidateTextures();
    return got;
  }
  bool SaveWrite(const std::string& name, const uint8_t* d, size_t n) {
    bool ok = saves_.Write(name, d, n);
    if (ok) stats_.save_writes++; else stats_.save_errors++;
    return ok;
  }
  bool SaveRead(const std::string& name, std::vector<uint8_t>& out) {
    bool ok = saves_.Read(name, out);
    if (ok) stats_.save_reads++; else stats_.save_errors++;
    return ok;
  }
  // Missing save dir/slot = NOT_FOUND probe, never fake empty success.
  int32_t SaveProbe(uint32_t max_names, uint8_t* out, size_t cap,
                    uint32_t* written) {
    std::vector<std::string> names;
    for (auto& e : saves_.List()) names.push_back(e.name);
    return FsProbeSaveDir(saves_.EnsureDir(), names, max_names, out,
                          cap, written);
  }
  uint32_t pi_cause() const { return hollywood_.pi_cause(); }
  uint32_t pi_mask() const { return hollywood_.pi_mask(); }
  uint32_t hw_irq_flag() const { return hollywood_.hw_irq_flag(); }
  uint32_t hw_irq_mask() const { return hollywood_.hw_irq_mask(); }
  const HollywoodStats& hollywood_stats() const {
    return hollywood_.stats;
  }
  // m67 pause menu: throttle guest MMIO polls while paused.
  void SetPaused(bool p) { hollywood_.SetPaused(p); }
 private:
  // Live pad cached per VI retrace: WPAD+KPAD reads in the same
  // field see one consistent sample (swing edge not consumed
  // twice, hardware samples per field), but a guest blocked in
  // generated code still sees new touch/controller state on the
  // next field -- the guest clock bumps retrace while blocked.
  PadState LivePad(bool force = false) {
    int64_t field = (int64_t)RetraceCount();
    if (!force && field == last_pad_field_) return current_pad_;
    last_pad_field_ = field;
    current_pad_ = platform_.input->Poll();
    return current_pad_;
  }
  static int GuestReadThunk(void* user, uint32_t addr, uint8_t* out,
                            size_t n) {
    auto* self = (RuntimeSession*)user;
    return self && self->memory_ &&
                   self->memory_->read_bytes(addr, out, n)
               ? 0 : -1;
  }
  static int GuestWriteThunk(void* user, uint32_t addr,
                             const uint8_t* data, size_t n) {
    auto* self = (RuntimeSession*)user;
    return self && self->memory_ &&
                   self->memory_->write_bytes(addr, data, n)
               ? 0 : -1;
  }
  // m35: decode guest texels (Gabe gx_decode_rgba8 / TLUT bound
  // decode) and upload each distinct plan once. Failures counted;
  // the encoder white-fallbacks that map, never a wrong texture.
  void InvalidateTextures() {
    if (!uploaded_textures_.empty()) stats_.texture_invalidations++;
    uploaded_textures_.clear();
    texture_hashes_.clear();
  }
  // FNV-1a over level-0 guest texels: identity alone (addr/format/
  // dims) cannot tell a level-load texture reuse from the old one.
  uint64_t TextureContentHash(const TextureUploadPlan& plan) {
    auto chain = PlanMipChain(plan);
    if (chain.empty() || !memory_) return 0;
    std::vector<uint8_t> src((size_t)chain[0].guest_bytes);
    if (!memory_->read_bytes(plan.guest_address, src.data(), src.size()))
      return 0;
    uint64_t h = Fnv1a(src.data(), src.size());
    return h ? h : 1;
  }
  void UploadQueueTextures(const DrawQueue& queue) {
    std::unordered_set<uint64_t> seen_this_chunk;
    for (const DrawCmd& cmd : queue.cmds()) {
      for (unsigned map = 0; map < 8; map++) {
        if (!(cmd.map_plan_mask & (1u << map))) continue;
        const TextureUploadPlan& plan = cmd.map_texture_plans[map];
        if (!plan.valid || seen_this_chunk.count(plan.texture_id))
          continue;
        seen_this_chunk.insert(plan.texture_id);
        uint64_t hash = TextureContentHash(plan);
        auto it = texture_hashes_.find(plan.texture_id);
        if (uploaded_textures_.count(plan.texture_id) && hash &&
            it != texture_hashes_.end() && it->second == hash)
          continue;  // same identity, same texels: keep upload
        bool reupload = uploaded_textures_.count(plan.texture_id) != 0;
        if (UploadOneTexture(plan, map)) {
          uploaded_textures_.insert(plan.texture_id);
          if (hash) texture_hashes_[plan.texture_id] = hash;
          if (reupload) stats_.texture_reuploads++;
        }
      }
    }
  }
  // m63: encode backend XFB readback as YUV422 into guest RAM at
  // the BP 0x4b destination (stride BP 0x4d, packed if unset),
  // like gx_softfb_efb_copy_to_guest. No readback / bad dest =
  // counted error, guest RAM untouched (never fake pixels).
  void WriteXfbToGuest(const EfbCopyRequest& req, const XfbPixels& px) {
    if (!req.dest_address || !memory_) return;
    std::vector<uint8_t> rgb; uint32_t even_w = 0;
    if (!BgraToRgb(px, rgb, even_w)) {
      stats_.xfb_writeback_errors++; return;
    }
    uint32_t stride = req.dest_stride_bytes ? req.dest_stride_bytes
                                             : even_w * 2;
    if (stride < even_w * 2) { stats_.xfb_writeback_errors++; return; }
    std::vector<uint8_t> yuv(size_t(stride) * req.height, 0);
    if (gx_yuv422_encode(rgb.data(), even_w, req.height, stride,
                         yuv.data(), yuv.size()) != 0) {
      stats_.xfb_writeback_errors++; return;
    }
    for (uint32_t y = 0; y < req.height; y++) {
      uint32_t addr = req.dest_address + y * stride;
      if (!memory_->write_bytes(addr, yuv.data() + size_t(y) * stride,
                                even_w * 2)) {
        stats_.xfb_writeback_errors++; return;
      }
    }
    stats_.xfb_writebacks++;
  }
  // Drain Gabe gx_fifo PE token/finish events into Hollywood PI
  // lines in stream order (m37; ring was never drained, so
  // GXSetDrawDone/token callbacks never fired).
  void DrainPeEvents() {
    while (fifo_state_.pe_event_count) {
      auto ev = fifo_state_.pe_events[fifo_state_.pe_event_head %
                                      GX_PE_EVENT_CAPACITY];
      fifo_state_.pe_event_head =
          (fifo_state_.pe_event_head + 1) % GX_PE_EVENT_CAPACITY;
      fifo_state_.pe_event_count--;
      hollywood_.PeEvent(ev.is_token != 0, ev.token);
      if (ev.is_token) stats_.pe_tokens++;
      else stats_.pe_finishes++;
    }
  }
  bool UploadOneTexture(const TextureUploadPlan& plan, unsigned map) {
    auto chain = PlanMipChain(plan);
    if (chain.empty() || !memory_) {
      stats_.texture_upload_errors++; return false;
    }
    bool paletted = plan.format == GX_C4 || plan.format == GX_C8 ||
                    plan.format == GX_C14X2;
    // Paletted mip chains need per-level TLUT decode (not in Gabe's
    // bound decoder); upload level 0 only rather than faking mips.
    TextureUploadPlan up = plan;
    // m40 preset levers: anisotropy/texture-filter override + mip
    // cap applied to the real sampler/upload plan (paletted stays
    // level-0, see above).
    uint32_t levels = ApplyTextureQuality(up, cfg_.perf);
    if (paletted) levels = 1;
    up.mip_levels = levels;
    std::vector<std::vector<uint8_t>> bufs(levels);
    std::vector<const uint8_t*> ptrs(levels);
    std::vector<size_t> lens(levels);
    for (uint32_t i = 0; i < levels; i++) {
      bufs[i].resize((size_t)chain[i].rgba_bytes);
      bool ok = false;
      if (paletted) {
        size_t got = 0;
        ok = gx_metal_decode_bound_texture(
                 &fifo_state_, map, bufs[i].data(), bufs[i].size(),
                 &got) == GX_TEX_DECODE_OK && got == bufs[i].size();
      } else {
        std::vector<uint8_t> src((size_t)chain[i].guest_bytes);
        ok = memory_->read_bytes(
                 plan.guest_address + (uint32_t)chain[i].guest_offset,
                 src.data(), src.size()) &&
             gx_decode_rgba8((gx_format)plan.format, chain[i].width,
                             chain[i].height, src.data(), src.size(),
                             bufs[i].data(), bufs[i].size()) == 0;
      }
      if (!ok) { stats_.texture_upload_errors++; return false; }
      ptrs[i] = bufs[i].data(); lens[i] = bufs[i].size();
    }
    if (!platform_.video->UploadTexture(up, ptrs.data(), lens.data(),
                                        levels)) {
      stats_.texture_upload_errors++; return false;
    }
    stats_.texture_uploads++;
    return true;
  }
  void OpenDisc(const std::string& root) {
    std::memset(&disc_, 0, sizeof(disc_));
    if (wn_disc_fs_init(&disc_, root.c_str()) != WN_DISC_OK) return;
    if (wn_disc_fs_build_fst(&disc_) != WN_DISC_OK) {
      wn_disc_fs_free(&disc_); return;
    }
    disc_open_ = true;
    long n = wn_disc_fs_count_files(root.c_str());
    stats_.disc_files = n > 0 ? (uint64_t)n : 0;
  }
  void InstallBootInfo(bool lowmem_only = false) {
    if (!memory_) return;
    // Boot handoff words, adapted from the public WiiBrew memory
    // map + Dolphin/BlackKnightRecomp boot patterns (GPL, credited
    // in NOTICE + docs/BOOT_SOURCES.md; no code copied, no
    // emulator, no ISO importer -- private GameData is injected
    // locally and Play starts the recompiled entry directly).
    // m43 fixes vs m34/m37: disc number/revision are binary 0/0
    // (were ASCII "01"), 0x24 is the apploader version (was MEM2
    // size written over it), Wii magic/boot code/IOS words were
    // missing, and the arena started above the FST (tiny heap).
    static const uint8_t kDiscId[8] = {'R','E','N','E','8','P',0,0};
    memory_->write_bytes(0x80000000u, kDiscId, 8);
    memory_->st32(0x80000018u, 0x5D1C9EA3u);  // Wii disc magic
    memory_->st32(0x8000001Cu, 0u);           // no GameCube magic
    memory_->st32(0x80000020u, 0x0D15EA5Eu);  // standard boot code
    memory_->st32(0x80000024u, 1u);           // apploader version
    memory_->st32(0x80000028u, 0x1800000u);   // MEM1 size 24MiB
    memory_->st32(0x8000002Cu, 0x23u);        // production board
    memory_->st32(0x800000CCu, 0u);           // video mode NTSC (USA)
    memory_->st32(0x800000F0u, 0x1800000u);   // simulated MEM1 size
    memory_->st32(0x800000F4u, 0u);           // BI2 pointer (none)
    memory_->st32(0x800000F8u, 243000000u);   // __OSBusClock
    memory_->st32(0x800000FCu, 729000000u);   // __OSCoreClock
    // IOS/global words the SDK reads during OSInit/IOS startup.
    memory_->st32(0x80003100u, 0x1800000u);   // physical MEM1
    memory_->st32(0x80003104u, 0x1800000u);   // simulated MEM1
    memory_->st32(0x80003118u, 0x4000000u);   // physical MEM2 64MiB
    memory_->st32(0x8000311Cu, 0x4000000u);   // simulated MEM2
    memory_->st32(0x80003130u, 0x933E0000u);  // IOS heap start
    memory_->st32(0x80003134u, 0x93400000u);  // IOS heap end
    memory_->st32(0x80003138u, 0x11u);        // Hollywood version
    // IOS53 (this game's IOS branch), latest v5663 = 0x161F;
    // expected/minimum v4113 = 0x1011 (WiiBrew IOS history).
    memory_->st32(0x80003140u, 0x0035161Fu);  // current IOS53
    memory_->st32(0x8000315Cu, 0xDEAD0113u);  // boot_ppc + boot prog
    memory_->st32(0x80003160u, 0u);           // init semaphore clear
    memory_->st32(0x80003164u, 0u);           // not MIOS/GC mode
    memory_->write_bytes(0x80003180u, "RENE", 4);  // game id match
    memory_->st32(0x80003184u, 0x80000000u);  // game id address
    memory_->st32(0x80003188u, 0x00351011u);  // expected IOS53 v4113
    memory_->st32(0x8000318Cu, 0u);           // disc launch, not NAND
    memory_->st32(0x80003190u, 0u);           // return code
    memory_->st32(0x80003194u, 0u);           // data partition type
    if (lowmem_only) return;  // m71 FST/arena after DOL
    uint32_t fst_addr = 0, fst_size = 0;
    if (disc_open_) {
      size_t sz = 0; const uint8_t* fst = wn_disc_fs_fst(&disc_, &sz, nullptr);
      // Apploader pattern: FST sits high in MEM1, arena ends where
      // the FST starts. Keep 64KiB below the guest stack top
      // (0x817FFF00) and never overwrite DOL sections/BSS.
      const uint32_t kFstTop = 0x817F0000u;
      uint32_t aligned = (uint32_t)((sz + 31) & ~size_t(31));
      uint32_t place = (sz && aligned < kFstTop)
          ? kFstTop - aligned : 0x81600000u;
      if (place < dol_max_end_) {
        place = (dol_max_end_ + 31u) & ~31u;
        if (place < 0x81600000u) place = 0x81600000u;
      }
      if (fst && sz && sz < 0x100000 && place + sz <= 0x817F0000u &&
          memory_->write_bytes(place, fst, sz)) {
        fst_addr = place; fst_size = (uint32_t)sz;
        stats_.fst_bytes = sz;
      }
    }
    uint32_t arena_lo = dol_max_end_ > 0x80004000u
        ? (dol_max_end_ + 31u) & ~31u : 0x80004000u;
    uint32_t arena_hi = fst_addr ? fst_addr : 0x817F0000u;
    if (arena_lo > arena_hi) arena_lo = arena_hi;
    memory_->st32(0x80000030u, arena_lo);     // arena lo (past DOL)
    memory_->st32(0x80000034u, arena_hi);     // arena hi (below FST)
    memory_->st32(0x80000038u, fst_addr);     // FST addr
    memory_->st32(0x8000003Cu, fst_size);     // FST max size
    memory_->st32(0x80000040u, fst_size);     // FST size
  }
  void AiPcmFromGuest(uint32_t addr, uint32_t len) {
    if (!memory_ || len > 1024 * 1024) return;
    std::vector<uint8_t> raw(len);
    if (!memory_->read_bytes(addr, raw.data(), len)) return;
    // m37: carry partial 32-byte DMA tails across transfers
    // instead of dropping them (clicks / lost samples), and do
    // not restart the SRC phase per transfer.
    if (!ai_remainder_.empty()) {
      raw.insert(raw.begin(), ai_remainder_.begin(),
                 ai_remainder_.end());
      ai_remainder_.clear();
    }
    size_t usable = raw.size() & ~size_t(31);
    if (usable < raw.size()) {
      ai_remainder_.assign(raw.begin() + (ptrdiff_t)usable, raw.end());
      raw.resize(usable);
      len = (uint32_t)usable;
      if (!len) return;
    }
    // BE s16 stereo 32kHz -> SRC 48k via AiPipeline 8-frame blocks.
    size_t frames32 = len / 4;
    std::vector<int16_t> in(frames32 * 2);
    for (size_t i = 0; i < frames32 * 2; i++)
      in[i] = (int16_t)((raw[i * 2] << 8) | raw[i * 2 + 1]);
    if (!ai_pipe_.dma.playing)
      ai_pipe_.dma.Start(addr, (uint32_t)(frames32 / 8));
    else
      ai_pipe_.dma.remaining_blocks += (uint32_t)(frames32 / 8);
    int16_t out[12 * 2];
    for (size_t f = 0; f + 8 <= frames32; f += 8) {
      size_t got = ai_pipe_.StepBlock(&in[f * 2], out, 12);
      if (got) {
        platform_.audio->PushStereo(out, got);
        stats_.ai_pcm_frames += got;
        stats_.audio_frames_48k += got;
      }
    }
  }
  void SyncHollywoodStats() {
    stats_.mmio_reads = hollywood_.stats.reads;
    stats_.mmio_writes = hollywood_.stats.writes;
    stats_.wgp_bytes = hollywood_.stats.wgp_bytes;
    if (hollywood_.stats.di_errors > di_err_seen_) {
      stats_.di_errors += hollywood_.stats.di_errors - di_err_seen_;
      di_err_seen_ = hollywood_.stats.di_errors;
    }
  }
  PlatformServices platform_; SessionConfig cfg_;
  HleTrapRegistry hle_; DispatchTable* table_ = nullptr;
  CpuContext ctx_; AxPipeline ax_; ViPacing vi_;
  WpadCallbacks wpad_callbacks_; WpadStatus last_wpad_;
  SessionStats stats_; size_t audio_acc_ = 0; bool started_ = false;
  gx_fifo_state fifo_state_{};
  std::unique_ptr<GuestMemory> memory_;
  DolError dol_error_ = DolError::kOk;
  SaveContainer saves_{""};
  MmioBus mmio_; Hollywood hollywood_;
  wn_disc_fs disc_{}; bool disc_open_ = false;
  PadState current_pad_{}; uint16_t prev_buttons_ = 0;
  bool presented_since_frame_ = false;
  int64_t last_pad_field_ = -1;
  AiPipeline ai_pipe_; uint64_t di_err_seen_ = 0;
  uint64_t last_frame_t0_ = 0, last_present_t0_ = 0;
  std::unordered_set<uint64_t> uploaded_textures_;
  std::unordered_map<uint64_t, uint64_t> texture_hashes_;
  uint64_t efb_ring_seen_ = 0;
  uint32_t dol_max_end_ = 0;
  std::vector<uint8_t> ai_remainder_;
  std::vector<uint8_t> fifo_tail_;  // m65
  IosHle ios_;
  std::vector<gx_vertex> scratch_;
  std::vector<gx_metal_vertex> transformed_;
  std::vector<gx_draw_record> records_;
};
}  // namespace bkr
