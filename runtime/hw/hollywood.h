// Hollywood MMIO blocks (milestone 34, device/IRQ/IPC m37).
// GPL-2.0-only. Registers the real Hollywood blocks (WiiBrew memory
// map, CCxxxxxx + CDxxxxxx mirrors) as a register file with the
// side-effecting registers backed by real subsystems:
//  - CP write-gather pipe 0xCC008000: guest GX FIFO bytes accumulate
//    and flush to the session FIFO->Metal path. m37: width-aware --
//    st8/st16 append exactly 1/2 BE bytes (was: RMW emitted 4 bytes
//    per byte write, corrupting the FIFO stream).
//  - DI 0xCC006000: DICMDBUF/DIMAR/DILENGTH/DICR DVDLowRead (0x71)
//    DMA from injected GameData; disc-id/inquiry/seek-class commands
//    answered, unknown counted with DEINT. DISR/DICVR status real.
//  - DSP 0xCC005000: mailbox busy-ack, control interrupt bits, ARAM
//    DMA (guest RAM <-> host ARAM buffer), AI PCM DMA -> audio.
//  - AI 0xCC006C00: AICR/AIVR/AISCNT/AIIT, sample counter advances
//    per retrace, AI interrupt on crossing AIIT.
//  - PI 0xCC003000: cause is recomputed from device levels (DI/VI/
//    PE token+finish/CP/AI/DSP/IPC), mask stored, guest ack clears
//    deasserted lines; on_irq drives g_ppcIrqPending. Before m37 PI
//    was a generic store: cause never asserted, so interrupt-driven
//    guest waits (VI retrace, DI complete, draw-done) never woke.
//  - VI 0xCC002000: DPV line/retrace, DI0-3 interrupt status set on
//    retrace when enabled, cleared by guest write.
//  - PE 0xCC001000 / CP 0xCC000000: token + finish status fed by the
//    session draining Gabe gx_fifo pe_events (previously never
//    drained: GXSetDrawDone/token sync never fired).
//  - IPC/Hollywood 0xCD000000 AND 0xCD800000: PPCMSG/PPCCTRL/
//    ARMMSG/ARMCTRL mailbox (physical 0x0D000000, AHB mirror
//    0x0D800000; WiiBrew Hollywood registers: address bit23 is
//    AHB_TRUSTED_OFFSET, forced zero from the PPC, so both PPC
//    virtual bases alias the same Hollywood block). m72 P0:
//    m65 serviced only CD800000 and treated CD000000 as a CP
//    mirror -- iPhone m71b guest wrote PPCCTRL X1=1 at
//    CD000004, read back CP token 0, IPC stayed 0, guest slept
//    waiting an IPC IRQ that never came (r52/w61, retrace 935,
//    black). Legacy CP/PE/VI/PI/DSP/DI/SI/EXI/AI/WGP are
//    CCxxxxxx only; CDxxxxxx is Hollywood, never a legacy
//    mirror. HW_PPCIRQFLAG/MASK at +0x30/+0x34 (bit30 = IPC).
//    CTRL X1 acks Y2 at the doorbell, IOS HLE reply Y1 is
//    delayed (m71) and raises PI IPC + HW IRQ flag.
// Unknown offsets are stored + counted, never fault-stalled.
#pragma once
#include <cstdint>
#include <cstring>
#include <deque>
#include <atomic>
#include <chrono>
#include <functional>
#include <thread>
#include <unordered_map>
#include <vector>
#include "mmio.h"
#include "../kernel/interrupt.h"
namespace bkr {
struct HollywoodStats {
  uint64_t reads = 0, writes = 0, generic_regs = 0;
  uint64_t wgp_words = 0, wgp_bytes = 0, fifo_flushes = 0;
  uint64_t di_transfers = 0, di_bytes = 0, di_errors = 0;
  uint64_t dsp_dma_blocks = 0, dsp_dma_bytes = 0;
  uint64_t ipc_requests = 0, ipc_errors = 0;
  uint32_t last_ipc_msg = 0; int32_t last_ipc_result = 0;  // m76 err audit
  uint64_t pe_tokens = 0, pe_finishes = 0;
  uint64_t ar_dma_transfers = 0, ar_dma_bytes = 0, ar_dma_errors = 0;
  uint32_t last_di_cmd = 0;
  // m63 AX/DSP mailbox diagnostics.
  uint64_t dsp_mails_in = 0, dsp_mails_out = 0, dsp_mails_unknown = 0;
  uint64_t ax_cmdlists = 0, ax_cmdlists_unprocessed = 0;
  uint32_t last_dsp_mail = 0;
  // m66 poll instrumentation: guest spun 290M MMIO reads / 16
  // writes on iPhone (2027-01-01 18:53) with zero disc/IPC/FIFO.
  // Name the polled register exactly in the boot overlay.
  uint32_t last_read_addr = 0, last_read_value = 0;
  uint32_t last_write_addr = 0, last_write_value = 0;
  uint32_t top_read_addr = 0;
  uint64_t top_read_count = 0;
  uint64_t exi_transfers = 0, si_transfers = 0, dsp_resets = 0;
};
struct Hollywood {
  // Session callbacks (real subsystems; null = counted no-op).
  std::function<void(const uint8_t*, size_t)> on_fifo;
  // DVDLowRead: byte offset/len -> guest DMA addr; true = served.
  std::function<bool(uint64_t, uint32_t, uint32_t)> on_di_read;
  // Disc-id/inquiry DMA: guest addr/len; true = served.
  std::function<bool(uint32_t, uint32_t)> on_di_id;
  // AI PCM: guest addr/len bytes of BE s16 stereo 32kHz.
  std::function<void(uint32_t, uint32_t)> on_ai_pcm;
  // IOS IPC request at guest addr; returns IOS result code.
  std::function<int32_t(uint32_t)> on_ipc;
  // PI cause&mask level -> guest external interrupt pending.
  std::function<void(bool)> on_irq;
  // Guest RAM access for ARAM DMA (masked arena via session).
  std::function<bool(uint32_t, uint8_t*, size_t)> on_guest_read;
  std::function<bool(uint32_t, const uint8_t*, size_t)> on_guest_write;
  HollywoodStats stats;
  std::vector<uint8_t> fifo_buf;

  void Reset() {
    stats = HollywoodStats{};
    fifo_buf.clear();
    regs_.clear();
    pi_ = InterruptController{};
    vi_vtr_ = 0; vi_line_ = 0;
    pe_token_ = 0; pe_token_status_ = false; pe_finish_status_ = false;
    ipc_msg_ = 0; ipc_ctrl_ = 0; ipc_arm_msg_ = 0; ipc_pending_.clear();
    hw_irq_flag_ = 0; hw_irq_mask_ = 0;  // m73 HW reset: masked, guest enables bit30
    dsp_mail_out_ = 0; dsp_mail_in_ = 0;
    dsp_out_queue_.clear();
    dsp_expect_cmdlist_ = dsp_expect_ucode_ = false;
    ax_initialized_ = false;
    ai_sample_count_ = 0; ai_acc_ = 0;
    cp_idle_ = false;
    hw_regs_.clear(); read_counts_.clear();
    run_addr_ = 0; run_count_ = 0; dspcr_ = 0x0804u; paused_.store(false);
    // ARAM contents survive a session restart like hardware RAM
    // would across a guest reboot only if re-uploaded; clear it so
    // a stale DSP image is never silently reused.
    aram_.clear();
    UpdateIrq();
  }
  void FlushFifo() {
    if (fifo_buf.empty()) return;
    if (on_fifo) on_fifo(fifo_buf.data(), fifo_buf.size());
    stats.fifo_flushes++;
    fifo_buf.clear();
    // FIFO drained: CP read-idle line asserts until the guest
    // acks it or writes new FIFO work (m46: it latched forever,
    // so enabling the CP interrupt meant an IRQ storm).
    cp_idle_ = true;
    RefreshLevels();
  }
  void RegisterInto(MmioBus& bus) {
    // Legacy blocks CCxxxxxx only (CP, PE, VI, PI, MI, DSP,
    // DI/SI/EXI/AI page, WGP). m72 audit: CDxxxxxx is NOT a
    // legacy mirror -- physical 0x0D000000 is the Hollywood
    // register block, 0x0D800000 its AHB mirror, and PPC
    // address bit23 is forced zero, so CD000000 and CD800000
    // alias the same IPC/Hollywood registers.
    static const uint32_t kBlocks[] = {0x000000, 0x001000, 0x002000,
                                       0x003000, 0x004000, 0x005000,
                                       0x006000, 0x008000};
    for (uint32_t b : kBlocks) {
      uint32_t base = 0xCC000000u | b;
      bus.Register(base,
          [this, base](uint32_t off, uint32_t& v, int width) {
            return Read(base + off, v, width);
          },
          [this, base](uint32_t off, uint32_t v, int width) {
            return Write(base + off, v, width);
          });
    }
    for (uint32_t base : {0xCD000000u, 0xCD800000u})
      bus.Register(base,
          [this, base](uint32_t off, uint32_t& v, int width) {
            return Read(base + off, v, width);
          },
          [this, base](uint32_t off, uint32_t v, int width) {
            return Write(base + off, v, width);
          });
  }
  void SetPaused(bool p) { paused_.store(p); }
  bool Read(uint32_t ea, uint32_t& v, int width = 4) {
    // m67 pause: guest may spin in entry poll (never returns to
    // RunFrame); throttle MMIO reads while pause menu is open so
    // retrace/clock effectively stop, resume continues same poll.
    if (paused_.load())
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    TickIpc(1);
    bool ok = ReadInner(ea, v, width);
    if (ok) NoteRead(ea, v);
    return ok;
  }
 private:
  void FlushRun() {
    if (!run_count_) return;
    uint64_t& c = read_counts_[run_addr_];
    c += run_count_;
    if (c > stats.top_read_count) {
      stats.top_read_count = c; stats.top_read_addr = run_addr_;
    }
    run_count_ = 0;
  }
  void NoteRead(uint32_t ea, uint32_t v) {
    stats.last_read_addr = ea; stats.last_read_value = v;
    if (ea == run_addr_) {
      if (++run_count_ >= 4096) { FlushRun(); run_addr_ = ea; }
    } else {
      FlushRun(); run_addr_ = ea; run_count_ = 1;
      auto it = read_counts_.find(ea);
      uint64_t c = (it == read_counts_.end() ? 0 : it->second) + 1;
      if (c > stats.top_read_count) {
        stats.top_read_count = c; stats.top_read_addr = ea;
      }
    }
  }
 public:
  bool ReadInner(uint32_t ea, uint32_t& v, int width = 4) {
    stats.reads++;
    uint32_t block = ea & 0xFF000u, off = ea & 0xFFCu;
    // m45 sync point: a guest polling CP/PE/PI status is waiting
    // for FIFO work (draw-done/token) that may still sit in the
    // write-gather buffer (<32KiB flush threshold, RunFrame not
    // running while guest code blocks). Drain it before answering
    // or the wait deadlocks. Real CP processes continuously.
    // m65: VI status polls too -- a frame's FIFO (<32KiB) must
    // reach EFB copy/present before the guest waits on retrace.
    if (block == 0x000000 || block == 0x001000 || block == 0x002000 ||
        block == 0x003000)
      FlushFifo();
    if (IsIpc(ea)) { v = IpcRead(off); return true; }
    if (block == 0x000000) {  // CP
      if (off == 0x00) {
        // CP status (Dolphin CP_SR): bit2 read-idle, bit3 command
        // idle. m70: returned 0 = never idle, so GXInit/GXWaitDrawDone
        // style polls on CP idle spun before any FIFO work. FIFO is
        // drained synchronously here, so idle is the truth.
        v = fifo_buf.empty() ? 0x0Cu : 0u;
        return true;
      }
      if (off == 0x04) {  // clear(hi16) | token(lo16)
        v = pe_token_;
        return true;
      }
    }
    if (block == 0x001000) {  // PE
      if (off == 0x0C) {  // alpha dest / status view
        v = (pe_finish_status_ ? 2u : 0u) | (pe_token_status_ ? 1u : 0u);
        return true;
      }
      if (off == 0x10) { v = pe_token_; return true; }
    }
    if (block == 0x002000) {  // VI
      // m70: DPV (0x24) is the current display line, not the
      // retrace count. Returning a 0-511 field counter made
      // line-target polls (wait for line N / blanking) miss or
      // spin. Line advances per retrace in BumpRetrace.
      if (off == 0x24) { v = vi_line_; return true; }  // DPV line
      if (off >= 0x28 && off <= 0x38) { v = Reg(0x002000 + off); return true; }
    }
    if (block == 0x003000) {  // PI
      if (off == 0x00) { v = pi_.cause(); return true; }
      if (off == 0x04) { v = pi_.mask; return true; }
    }
    if (block == 0x005000) {  // DSP
      if (off == 0x08) { v = dspcr_; return true; }  // DSPCR lo16
      if (off == 0x00) { v = dsp_mail_out_ & ~0x80000000u; return true; }
      if (off == 0x04) {
        // DSP->CPU mailbox: set bit = mail valid (WiiBrew
        // Hardware/DSP). 32-bit read pops (DSPReadMailFromDSP);
        // 16-bit hi read peeks (DSPCheckMailFromDSP), lo pops.
        v = dsp_out_queue_.empty()
            ? 0 : (dsp_out_queue_.front() | 0x80000000u);
        if (!dsp_out_queue_.empty() &&
            (width == 4 || (width == 2 && (ea & 2u)))) {
          dsp_out_queue_.pop_front();
          stats.dsp_mails_out++;
        }
        return true;
      }
    }
    if (block == 0x004000 && off == 0x1C) { v = 0; return true; }  // MI cause: none
    if (block == 0x006000 && off == 0x04) { v = 0; return true; }  // DICVR: cover closed
    if (block == 0x006000 && off >= 0x400 && off < 0x440) {  // SI
      if (off == 0x434) {  // SICOMCSR: TSTART never stays set (m66)
        v = Reg(0x006434) & ~1u; return true;
      }
      if (off == 0x438) { v = 0; return true; }  // SISR: no errors
    }
    if (block == 0x006000 && off >= 0x800 && off < 0x840) {  // EXI
      uint32_t rel = (off - 0x800) % 0x14;
      if (rel == 0x0C) {  // EXI CR: TSTART cleared on completion
        v = Reg(ea & 0xFFFFCu) & ~1u; return true;
      }
      if (rel == 0x10) { v = 0; return true; }  // DATA: no device ID
    }
    if (block == 0x006000 && off == 0xC08) {  // AISCNT
      v = ai_sample_count_;
      return true;
    }
    auto it = regs_.find(ea & 0xFFFFCu);
    v = it == regs_.end() ? 0 : it->second;
    if (it == regs_.end()) stats.generic_regs++;
    return true;
  }
  // v is the lane value shifted into register position (mmio.h).
  bool Write(uint32_t ea, uint32_t v, int width = 4) {
    stats.writes++;
    stats.last_write_addr = ea; stats.last_write_value = v;
    uint32_t block = ea & 0xFF000u, off = ea & 0xFFCu;
    uint32_t mask = MmioLaneMask(ea, width);
    if (IsIpc(ea)) { IpcWrite(off, v, mask); return true; }
    if (block == 0x008000) {  // write-gather pipe: exact FIFO bytes
      if (cp_idle_) {  // new work: CP no longer read-idle (m46)
        cp_idle_ = false;
        pi_.SetLevel(kPiCp, false);
        UpdateIrq();
      }
      uint32_t raw = v >> MmioLaneShift(ea, width);
      for (int i = width - 1; i >= 0; i--)
        fifo_buf.push_back((uint8_t)(raw >> (8 * i)));
      stats.wgp_words++;
      stats.wgp_bytes += (uint32_t)width;
      if (fifo_buf.size() >= 32768) FlushFifo();
      return true;
    }
    uint32_t key = ea & 0xFFFFCu;  // lane writes merge into the aligned reg
    uint32_t old_reg = Reg(key);
    uint32_t merged = (old_reg & ~mask) | (v & mask);
    regs_[key] = merged;
    if (block == 0x003000 && off == 0x00) {
      // PI cause ack: clear acked device lines (level model: a line
      // whose device still asserts re-pends via RefreshLevels).
      // m45: acking PE token/finish also clears the PE status
      // latch; before this it stayed asserted forever, so the PE
      // interrupt re-pended after every handler return (IRQ storm
      // / draw-done wait never completing cleanly).
      if (merged & kPiPeToken) pe_token_status_ = false;
      if (merged & kPiPeFinish) pe_finish_status_ = false;
      if (merged & kPiCp) cp_idle_ = false;  // m46 ack drains idle
      if (merged & kPiIpc) {
        // m76: iPhone m75 IPC6, IRQ delivered 575M, guest poll
        // PI_INTSR CC003000 x575M last r 0x4000. Handler acked
        // PI cause W1C but RefreshLevels re-asserted kPiIpc from
        // PPCCTRL Y1/Y2 + HW flag sources the PI ack never
        // cleared -- IRQ storm, completion flag never observed
        // clear. PI IPC ack drains its sources (Y1/Y2 + HW
        // flag bit30); a later IOS reply re-sets them.
        ipc_ctrl_ &= ~0x06u;
        hw_irq_flag_ &= ~(1u << 30);
      }
      pi_.Ack(merged);
      RefreshLevels();
    } else if (block == 0x003000 && off == 0x04) {
      pi_.mask = merged;
      UpdateIrq();
    } else if (block == 0x002000 && off == 0x24) {
      vi_vtr_ = merged & 0x1FFu;
    } else if (block == 0x002000 && off >= 0x28 && off <= 0x38) {
      // VI DIx: guest clears status (bit31) by writing it back 0
      // (SDK RMW) or 1 (write-to-clear); accept both: a write that
      // touches the register with enable preserved clears status
      // unless the guest is only enabling (status was 0).
      if (old_reg & 0x80000000u) regs_[key] = merged & ~0x80000000u;
      RefreshLevels();  // m46: VI level follows DI status bits
    } else if (block == 0x006000 && off == 0x434) {
      // m66 SICOMCSR (Dolphin SI model): TSTART completes the
      // transfer synchronously (no GC pad attached: in-buffer
      // stays zero = no controller), TCINT bit31 latches, W1C.
      // Before: generic store kept TSTART=1 forever, so PADInit/
      // SI polling spun with zero disc/IPC/FIFO progress.
      uint32_t written = v & mask;
      if (written & 1u) {
        regs_[key] = (merged & ~1u) | 0x80000000u;
        stats.si_transfers++;
      } else if (written & 0x80000000u) {
        regs_[key] = merged & ~0x80000000u;
      }
      RefreshLevels();
    } else if (block == 0x006000 && off >= 0x800 && off < 0x840 &&
               ((off - 0x800) % 0x14) == 0x00) {
      // m66 EXI CSR: EXIINT bit1 / TCINT bit3 write-1-to-clear.
      uint32_t written = v & mask;
      regs_[key] = (merged & ~0xAu) | (old_reg & 0xAu & ~written);
      RefreshLevels();
    } else if (block == 0x006000 && off >= 0x800 && off < 0x840 &&
               ((off - 0x800) % 0x14) == 0x0C && (merged & 1u)) {
      // m66 EXI CR TSTART: immediate/DMA transfer completes now.
      // SDK OSInit reads SRAM/RTC over EXI before DVD/GX; generic
      // store kept TSTART=1 and TCINT never set = early spin.
      // DMA read fills guest RAM with zeros (no SRAM/RTC device
      // data modelled; bad SRAM checksum -> SDK defaults, honest),
      // DMA write is discarded+counted, imm DATA echoes command
      // (device-ID read returns 0 = no device, never fake ID).
      uint32_t ch = (off - 0x800) / 0x14;
      uint32_t csr_key = 0x006800 + ch * 0x14;
      if (merged & 0x2u) {  // DMA
        uint32_t mar = Reg(csr_key + 4), len = Reg(csr_key + 8);
        if (!(merged & 0x4u) && mar && len && len <= 0x100000 &&
            on_guest_write) {
          std::vector<uint8_t> zeros(len, 0);
          on_guest_write(mar, zeros.data(), len);
        }
      }
      regs_[key] = merged & ~1u;
      regs_[csr_key] |= 0x8u;  // TCINT
      stats.exi_transfers++;
      RefreshLevels();
    } else if (block == 0x006000 && off == 0x00) {
      // DISR TCINT/DEINT/CVRINT (bits 1/2/5) are write-1-to-clear
      // on hardware (Dolphin DI model); masks/break store as
      // written. m46: merged-store kept the status bits set
      // forever, so the DI line re-pended after every ack and
      // DVD completion waits spun in the IRQ handler.
      uint32_t written = merged;
      regs_[key] = (written & ~0x54u) |
                   (old_reg & 0x54u & ~written);
      RefreshLevels();
    } else if (block == 0x006000 && off == 0x1C && (merged & 1u)) {
      DiTransfer();
    } else if (block == 0x005000 && off == 0x00) {
      // m63 CPU->DSP mailbox (WiiBrew Hardware/DSP: set bit in
      // IN_H must be set for DSP to accept). 32-bit write sends
      // at once; 16-bit hi/lo pair sends on the lo write.
      dsp_mail_out_ = merged;
      if (width == 4) {
        if (merged & 0x80000000u) DspMailIn(merged);  // set bit is part of mail values (CDD1/BABE)
      } else if (width == 2 && !(ea & 2u)) {
        dsp_mail_hi_ = (uint16_t)(merged >> 16);
        dsp_mail_hi_set_ = (merged & 0x80000000u) != 0;
      } else if (width == 2 && (ea & 2u) && dsp_mail_hi_set_) {
        dsp_mail_hi_set_ = false;
        DspMailIn((uint32_t(dsp_mail_hi_) << 16) | (merged & 0xFFFFu));
      }
    } else if (block == 0x005000 && off == 0x08) {
      // m67 DSPCR (0xCC00500A, WiiBrew Hardware/DSP + Dolphin
      // UDSPControl): bit0 RES, bit1 PIINT, bit2 HALT, bit3
      // AIDINT, bit4 AIDINTMSK, bit5 ARINT, bit6 ARINTMSK, bit7
      // DSPINT, bit8 DSPINTMSK, bit9 ARDMASTAT, bit10 DMASTAT,
      // bit11 INIT/BOOTMODE. iPhone m66: guest wrote 0x0805
      // (INIT|HALT|RES) then polled RES -- hardware auto-clears
      // RES when reset completes (__OSStopAudioSystem/DSP_Reset:
      // while (DSPCR & RES);). m66 stored RES=1 forever waiting
      // for a release write that never comes: 1.36B reads.
      // Status bits 3/5/7 write-1-to-clear; masks/HALT/INIT
      // store; DMASTAT bits read 0 (sync DMA complete); PIINT
      // is a pulse asserting DSPINT, reads back 0; RES performs
      // reset now and reads back 0 (0x0805 -> 0x0804).
      uint32_t written = (v & mask) & 0xFFFFu;
      if (!(mask & 0xFFFFu)) { RefreshLevels(); return true; }
      uint32_t prev_dspcr = dspcr_;
      uint32_t next = dspcr_;
      next = (next & ~0x0154u) | (written & 0x0154u);  // masks+HALT
      next = (next & ~0x0800u) | (written & 0x0800u);  // INIT
      next &= ~(written & 0x00A8u);                    // W1C status
      if (written & 0x0002u) next |= 0x0080u;          // PIINT pulse
      dspcr_ = next & ~0x0603u;  // RES/PIINT/DMASTAT never latch
      if (written & 0x0001u) {   // RES: reset completes now
        dsp_out_queue_.clear();
        dsp_expect_cmdlist_ = dsp_expect_ucode_ = false;
        ax_initialized_ = false;
        dsp_mail_hi_set_ = false;
        stats.dsp_resets++;
        DspPushMail(0xDCD10000u);  // ROM boot mail + DSPINT
      } else if (((prev_dspcr & 0x0004u) && !(dspcr_ & 0x0004u)) ||
                 ((prev_dspcr & 0x0800u) && !(dspcr_ & 0x0800u) &&
                  !(dspcr_ & 0x0004u))) {
        // m68: iPhone m67b poll 0xCC005004 (mail-from-DSP hi)
        // x423M, last write DSPCR=0. Guest consumed/reset earlier,
        // then cleared HALT/INIT to start the DSP and polled mail
        // hi for bit31 -- no RES in this phase, so no boot mail
        // was ever queued. Hardware DSP boots on unhalt and posts
        // DCD10000; do the same when no mail is pending and AX
        // ucode is not running yet. Queue persists across
        // HALT/INIT writes (never cleared here).
        if (dsp_out_queue_.empty() && !ax_initialized_)
          DspPushMail(0xDCD10000u);
      }
      RefreshLevels();
    } else if (block == 0x005000 && off == 0x28 &&
               (mask & 0xFFFFu) && (merged & 0x7FFFFFFFu)) {
      // m70: bit31 is direction (1=ARAM->guest), not a start bit;
      // the transfer fires on the write that completes the length.
      // Hi16-only writes defer (hi-then-lo sequence previously
      // fired with stale/zero len, then never again: AX ucode DMA
      // silently lost). Full32 and lo16 writes fire.
      ArDma(merged);
    } else if (block == 0x005000 && off == 0x34 && (merged & 0x8000u)) {
      DspDma(merged);
    } else if (block == 0x006000 && off == 0xC00) {
      // AICR (WiiBrew Hardware/Audio Interface): PSTAT bit0,
      // AIINTMSK bit2, AIINT bit3 W1C, AIINTVLD bit4, SCRESET
      // bit5 resets AISCNT, RATE bit6 (1=32k, 0=48k).
      if (merged & 0x20u) { ai_sample_count_ = 0; ai_acc_ = 0; }
      regs_[key] = (merged & ~0x28u) |
                   (old_reg & 0x08u & ~merged);
      RefreshLevels();
    }
    return true;
  }
  void BumpRetrace() {
    TickIpc(4096);  // m71 IOS reply lands during retrace sleep
    vi_vtr_ = (vi_vtr_ + 1) & 0x1FFu;
    vi_line_ = (vi_line_ + 262) % 525;  // ~262.5 lines/field NTSC
    for (uint32_t off = 0x28; off <= 0x38; off += 4) {
      uint32_t r = Reg(0x002000 + off);
      if (r & (1u << 28)) regs_[0x002000 + off] = r | 0x80000000u;
    }
    // AI sample counter only runs while PSTAT (WiiBrew: PSTAT
    // controls the AIS clock); rate follows RATE bit. Rational
    // accumulator: 32000/60 truncated drifted 20 samples/s.
    uint32_t aicr = Reg(0x006C00);
    if (aicr & 0x1u) {
      uint32_t prev = ai_sample_count_;
      ai_acc_ += (aicr & 0x40u) ? 32000u : 48000u;
      ai_sample_count_ += ai_acc_ / 60;
      ai_acc_ %= 60;
      uint32_t aiit = Reg(0x006C0C);
      bool crossed = aiit && prev < aiit &&
                     ai_sample_count_ >= aiit;
      if (crossed && !(aicr & 0x10u))  // AIINTVLD holds status
        regs_[0x006C00] = aicr | 0x8u;
    }
    // m46: VI line asserts only when an enabled DIx actually
    // latched status; asserting it every field latched it
    // forever (RefreshLevels never cleared VI), IRQ-storming
    // any guest that unmasked VI before enabling a DI.
    RefreshLevels();
  }
  // Session drains Gabe gx_fifo pe_events into here (BP 0x47/0x48
  // token, BP 0x45 draw-done finish) in stream order.
  void PeEvent(bool is_token, uint16_t token) {
    if (is_token) {
      pe_token_ = token;
      pe_token_status_ = true;
      stats.pe_tokens++;
      pi_.SetLevel(kPiPeToken, true);
    } else {
      pe_finish_status_ = true;
      stats.pe_finishes++;
      pi_.SetLevel(kPiPeFinish, true);
    }
    UpdateIrq();
  }
  uint32_t pi_cause() const { return pi_.cause(); }
  uint32_t pi_mask() const { return pi_.mask; }
  // m73: HW_PPCIRQFLAG&MASK is a real PPC external-interrupt
  // source (bit30 IPC), not a passive register pair. iPhone m72:
  // IPC serviced 1, PPCCTRL last r 0x38/w 0x31 (IY1|IY2 doorbell),
  // retrace 3708, IRQ delivered 0 -- Y1 reply set HW flag bit30
  // but UpdateIrq only consulted PI cause&mask, so if the guest
  // had enabled the Hollywood mask before unmasking PI IPC the
  // sleeping thread never woke. Level model (KartPad/Qilin
  // pattern, GPL-3 patterns only, own code): pending is the OR
  // of PI cause&mask and HW flag&mask, recomputed on every ack.
  bool irq_pending() const {
    return pi_.pending() || (hw_irq_flag_ & hw_irq_mask_) != 0;
  }
  uint32_t hw_irq_flag() const { return hw_irq_flag_; }
  uint32_t hw_irq_mask() const { return hw_irq_mask_; }

 private:
  static bool IsIpc(uint32_t ea) {
    // m72: CD000000 and CD800000 alias (bit23 forced zero).
    uint32_t page = ea & ~0xFFFu;
    return page == 0xCD000000u || page == 0xCD800000u;
  }
  struct IpcPending { uint32_t msg; int ticks; };
  void TickIpc(int n) {
    if (ipc_pending_.empty()) return;
    for (auto& q : ipc_pending_) q.ticks -= n;
    while (!ipc_pending_.empty() && ipc_pending_.front().ticks <= 0) {
      uint32_t msg = ipc_pending_.front().msg;
      ipc_pending_.pop_front();
      int32_t result = on_ipc ? on_ipc(msg) : -106;
      stats.last_ipc_msg = msg; stats.last_ipc_result = result;
      if (result < 0) stats.ipc_errors++;
      ipc_arm_msg_ = msg;
      ipc_ctrl_ |= 0x04u;  // Y1 reply
      hw_irq_flag_ |= 1u << 30;
    }
    RefreshLevels();
  }
  uint32_t IpcRead(uint32_t off) const {
    switch (off) {
      case 0x00: return ipc_msg_;
      case 0x04: return ipc_ctrl_;
      case 0x08: return ipc_arm_msg_;
      case 0x0C: {  // ARMCTRL: same X/Y flags, Starlet layout
        uint32_t a = 0;
        if (ipc_ctrl_ & 0x04u) a |= 0x01u;  // Y1
        if (ipc_ctrl_ & 0x02u) a |= 0x02u;  // Y2 (ack view)
        if (ipc_ctrl_ & 0x01u) a |= 0x04u;  // X1
        if (ipc_ctrl_ & 0x08u) a |= 0x08u;  // X2
        return a;
      }
      case 0x30: return hw_irq_flag_;  // HW_PPCIRQFLAG bit30=IPC
      case 0x34: return hw_irq_mask_;  // HW_PPCIRQ MASK
      // m66 HW_AHBPROT: IOS handoff grants full AHB access; a
      // zero read can stall SDK MEM2/AHB checks before IOS_Open.
      case 0x64: return 0xFFFFFFFFu;
      default: {
        // m66: other Hollywood HW regs (GPIO, clocks, resets)
        // store+read back. Before, writes were dropped and reads
        // returned 0 forever -- any write-then-poll HW sequence
        // spun. HW_RESETS (+0x194) reset bits self-clear when
        // the reset completes, modelled on read.
        auto it = hw_regs_.find(off);
        uint32_t v = it == hw_regs_.end() ? 0 : it->second;
        if (off == 0x194) v &= ~0x7FFu;
        return v;
      }
    }
  }
  void IpcWrite(uint32_t off, uint32_t v, uint32_t mask) {
    if (off == 0x30) {
      // m76: HW flag ack also drains PPCCTRL Y1/Y2 so PI IPC
      // level drops (handler may ack HW flag only).
      if ((v & mask) & (1u << 30)) ipc_ctrl_ &= ~0x06u;
      hw_irq_flag_ &= ~(v & mask); RefreshLevels(); return;
    }
    if (off == 0x34) {
      hw_irq_mask_ = (hw_irq_mask_ & ~mask) | (v & mask);
      RefreshLevels(); return;
    }
    if (off == 0x00) {
      ipc_msg_ = (ipc_msg_ & ~mask) | (v & mask);
      return;
    }
    if (off == 0x08) {  // ARMMSG: plain register, both aliases
      ipc_arm_msg_ = (ipc_arm_msg_ & ~mask) | (v & mask);
      return;
    }
    if (off == 0x0C) {  // ARMCTRL (Starlet side; guest rarely)
      uint32_t want = v & mask;
      if (want & 0x01u) ipc_ctrl_ |= 0x04u;   // set Y1
      if (want & 0x02u) ipc_ctrl_ |= 0x02u;   // set Y2
      if (want & 0x04u) ipc_ctrl_ &= ~0x01u;  // W1C X1
      if (want & 0x08u) ipc_ctrl_ &= ~0x08u;  // W1C X2
      RefreshLevels();
      return;
    }
    if (off != 0x04) {
      // m66 generic HW register store (GPIO/clocks/resets/...).
      hw_regs_[off] = (hw_regs_[off] & ~mask) | (v & mask);
      return;
    }
    uint32_t want = (ipc_ctrl_ & ~mask) | (v & mask);
    // WiiBrew PPCCTRL: X1=bit0 send, Y2=bit1 ack, Y1=bit2 reply,
    // X2=bit3 relaunch, IY1=bit4, IY2=bit5. Y1/Y2 write-1-to-clear.
    uint32_t next = ipc_ctrl_;
    next = (next & ~0x39u) | (want & 0x39u);  // X1/X2/IY1/IY2
    if (want & 0x02u) next &= ~0x02u;         // ack Y2
    if (want & 0x04u) next &= ~0x04u;         // ack Y1
    ipc_ctrl_ = next;
    // m76: acking both Y1/Y2 drains HW flag bit30 too (handler
    // may ack PPCCTRL only; HW source alone re-pended forever).
    if ((want & 0x06u) && !(ipc_ctrl_ & 0x06u))
      hw_irq_flag_ &= ~(1u << 30);
    if (ipc_ctrl_ & 0x1u) {  // X1: request to IOS
      ipc_ctrl_ &= ~0x1u;
      stats.ipc_requests++;
      // m71 WiiNative boot lesson (game_session.c, Gabe's code,
      // frame-30000 interpreter): ack Y2 at the doorbell, reply
      // Y1 ~0.1ms later (6075 TB ticks). Synchronous Y1+Y2 raced
      // guest bookkeeping after the doorbell (callback register,
      // clearing completion flag) -- completion dropped, guest
      // polls flag forever, black screen. Queue service+reply;
      // TickIpc delivers during MMIO polls / retrace sleep.
      // KartPad/Qilin pattern: standalone data inside IPA, IOS
      // HLE served locally, no ISO importer/emulator.
      ipc_ctrl_ |= 0x02u;  // Y2 ack only
      if (ipc_ctrl_ & 0x20u) hw_irq_flag_ |= 1u << 30;  // IY2
      ipc_pending_.push_back({ipc_msg_, 512});
    }
    RefreshLevels();
  }
  uint32_t Reg(uint32_t block_off) const {
    auto it = regs_.find(block_off);
    return it == regs_.end() ? 0 : it->second;
  }
  // Recompute level lines from device status registers after acks.
  void RefreshLevels() {
    uint32_t disr = Reg(0x006000);
    pi_.SetLevel(kPiDi, ((disr & 0x10u) && (disr & 0x08u)) ||
                        ((disr & 0x04u) && (disr & 0x02u)) ||
                        ((disr & 0x40u) && (disr & 0x20u)));
    pi_.SetLevel(kPiIpc, ((ipc_ctrl_ & 0x04u) && (ipc_ctrl_ & 0x10u)) ||
                         ((ipc_ctrl_ & 0x02u) && (ipc_ctrl_ & 0x20u)) ||
                         (hw_irq_flag_ & hw_irq_mask_ & (1u << 30)));
    uint32_t aicr = Reg(0x006C00);
    pi_.SetLevel(kPiAi, (aicr & 0x8u) && (aicr & 0x4u));
    uint32_t dspcr = dspcr_;
    pi_.SetLevel(kPiDsp,
        ((dspcr & 0x0008u) && (dspcr & 0x0010u)) ||  // AIDINT
        ((dspcr & 0x0020u) && (dspcr & 0x0040u)) ||  // ARINT
        ((dspcr & 0x0080u) && (dspcr & 0x0100u)));   // DSPINT
    if (!pe_token_status_) pi_.SetLevel(kPiPeToken, false);
    if (!pe_finish_status_) pi_.SetLevel(kPiPeFinish, false);
    bool vi = false;
    for (uint32_t o = 0x28; o <= 0x38; o += 4)
      vi |= (Reg(0x002000 + o) & 0x80000000u) != 0;
    pi_.SetLevel(kPiVi, vi);
    pi_.SetLevel(kPiCp, cp_idle_);
    uint32_t comcsr = Reg(0x006434);
    pi_.SetLevel(kPiSi, (comcsr & 0x80000000u) &&
                        (comcsr & 0x40000000u));  // TCINT+mask
    bool exi = false;
    for (uint32_t ch = 0; ch < 3; ch++) {
      uint32_t csr = Reg(0x006800 + ch * 0x14);
      exi |= ((csr & 0x8u) && (csr & 0x4u)) ||   // TCINT+mask
             ((csr & 0x2u) && (csr & 0x1u));     // EXIINT+mask
    }
    pi_.SetLevel(kPiExi, exi);
    UpdateIrq();
  }
  void UpdateIrq() { if (on_irq) on_irq(irq_pending()); }
  // m63 AX/DSP mail protocol (Dolphin DSPHLE AX patterns, GPL,
  // credited in docs/BOOT_SOURCES.md; no code copied): task mails
  // CDD10001 new ucode / CDD10002 reset / CDD10003 continue /
  // CDD10004 resume, BABE<size> then cmdlist address; DSP replies
  // DCD10000 init / DCD10003 yield / DCD10004 resume + DSPINT.
  // Cmdlists are captured+counted but voice PB processing is NOT
  // implemented yet (ax_cmdlists_unprocessed): yield unblocks the
  // guest audio thread honestly as a stated gap, AX voices stay
  // silent rather than faking samples. AI DMA PCM path is real.
  void DspPushMail(uint32_t mail) {
    dsp_out_queue_.push_back(mail);
    dspcr_ |= 0x0080u;  // DSPINT
    RefreshLevels();
  }
  void DspMailIn(uint32_t mail) {
    stats.dsp_mails_in++;
    stats.last_dsp_mail = mail;
    if (dsp_expect_cmdlist_) {
      dsp_expect_cmdlist_ = false;
      stats.ax_cmdlists++;
      stats.ax_cmdlists_unprocessed++;
      DspPushMail(0xDCD10003u);  // DSP_YIELD: work end
    } else if (dsp_expect_ucode_) {
      dsp_expect_ucode_ = false;
      ax_initialized_ = true;
      DspPushMail(0xDCD10000u);  // DSP_INIT after ucode upload
    } else if (mail == 0xCDD10001u) {
      dsp_expect_ucode_ = true;
    } else if (mail == 0xCDD10002u) {
      dsp_out_queue_.clear();
      ax_initialized_ = false;
      DspPushMail(0xDCD10000u);  // ROM boot mail after reset
    } else if (mail == 0xCDD10003u) {
      // continue: CPU does not wait for an ack
    } else if (mail == 0xCDD10004u) {
      DspPushMail(0xDCD10004u);  // resume ack
    } else if ((mail & 0xFFFF0000u) == 0xBABE0000u) {
      dsp_expect_cmdlist_ = true;
    } else {
      stats.dsp_mails_unknown++;
    }
  }
  void DiTransfer() {
    uint32_t cmd = Reg(0x006008);       // DICMDBUF0
    uint32_t word_off = Reg(0x00600C);  // DICMDBUF1 (offset >> 2)
    uint32_t mar = Reg(0x006014);       // DIMAR
    uint32_t len = Reg(0x006018);       // DILENGTH
    stats.last_di_cmd = cmd >> 24;
    bool ok = false;
    switch (cmd >> 24) {
      case 0x71:  // DVDLowRead
      case 0x8D:  // DVDLowUnencryptedRead (same virtual extents)
        ok = on_di_read && on_di_read((uint64_t)word_off << 2, mar, len);
        break;
      case 0xA8:  // read disc ID
      case 0x12:  // inquiry
        ok = on_di_id && on_di_id(mar, len ? len : 32);
        break;
      case 0xAB:  // seek
      case 0xE0:  // stop motor / eject-class no-ops on virtual disc
      case 0xE1:
      case 0xE2:
      case 0xE3:
        ok = true;
        break;
      default:
        ok = false;  // counted DEINT, never fake success
        break;
    }
    if (ok) { stats.di_transfers++; stats.di_bytes += len; }
    else stats.di_errors++;
    regs_[0x00601C] &= ~1u;
    regs_[0x006000] |= ok ? 0x10u : 0x04u;  // TCINT / DEINT
    RefreshLevels();
  }
  void DspDma(uint32_t ctrl) {
    uint32_t addr = Reg(0x005030);
    uint32_t len = (ctrl & 0x7FFFu) * 32u;  // 32-byte blocks
    if (addr && len && on_ai_pcm) {
      on_ai_pcm(addr, len);
      stats.dsp_dma_blocks++; stats.dsp_dma_bytes += len;
    }
    regs_[0x005034] = ctrl & ~0x8000u;
    dspcr_ |= 0x0008u;  // AIDINT: AI DMA block done
    RefreshLevels();
  }
  // ARAM DMA: MMADDR 0x5020, ARADDR 0x5024, LEN 0x5028 (bit31:
  // 1 = ARAM->guest, 0 = guest->ARAM; low bits byte length).
  void ArDma(uint32_t len_reg) {
    uint32_t mm = Reg(0x005020), ar = Reg(0x005024);
    uint32_t len = len_reg & 0x7FFFFFFFu;
    bool to_guest = (len_reg & 0x80000000u) != 0;
    bool ok = len && len <= 16u * 1024 * 1024 && on_guest_read &&
              on_guest_write;
    if (ok) {
      if (aram_.size() < 16u * 1024 * 1024)
        aram_.assign(16u * 1024 * 1024, 0);
      uint32_t ar_off = ar & 0xFFFFFFu;
      if (ar_off + len > aram_.size()) ok = false;
      else if (to_guest)
        ok = on_guest_write(mm, aram_.data() + ar_off, len);
      else
        ok = on_guest_read(mm, aram_.data() + ar_off, len);
    }
    if (ok) {
      stats.ar_dma_transfers++;
      stats.ar_dma_bytes += len;
      dspcr_ |= 0x0020u;  // ARINT
      RefreshLevels();
    } else {
      stats.ar_dma_errors++;
    }
    regs_[0x005028] &= ~0x80000000u;  // m66 DMA busy bit clears
    RefreshLevels();
  }
  std::unordered_map<uint32_t, uint32_t> regs_;
  InterruptController pi_;
  uint32_t vi_vtr_ = 0, vi_line_ = 0;
  uint16_t pe_token_ = 0;
  bool pe_token_status_ = false, pe_finish_status_ = false;
  uint32_t ipc_msg_ = 0, ipc_ctrl_ = 0, ipc_arm_msg_ = 0;
  std::deque<IpcPending> ipc_pending_;  // m71 delayed IOS reply
  uint32_t hw_irq_flag_ = 0, hw_irq_mask_ = 0;  // m73 reset masked
  uint32_t dsp_mail_out_ = 0, dsp_mail_in_ = 0;
  std::deque<uint32_t> dsp_out_queue_;
  uint16_t dsp_mail_hi_ = 0;
  bool dsp_mail_hi_set_ = false;
  bool dsp_expect_cmdlist_ = false, dsp_expect_ucode_ = false;
  bool ax_initialized_ = false;
  uint32_t ai_sample_count_ = 0;
  uint32_t ai_acc_ = 0;
  bool cp_idle_ = false;
  uint32_t dspcr_ = 0x0804u;  // m67 INIT|HALT (IPL state)
  std::atomic<bool> paused_{false};
  std::unordered_map<uint32_t, uint32_t> hw_regs_;  // m66 CD8000xx
  std::unordered_map<uint32_t, uint64_t> read_counts_;  // m66 poll
  uint32_t run_addr_ = 0;
  uint64_t run_count_ = 0;
  std::vector<uint8_t> aram_;
};
}  // namespace bkr
