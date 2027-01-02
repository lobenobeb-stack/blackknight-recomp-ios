# Boot sources — legal GPL adaptation (milestone 43)

Gabe asked to "steal sources" to make boot good. We do it legally:
public GPL sources/documentation are studied, patterns are adapted
in our own code, credit + license stay intact, and no closed code,
game data, or generated code is copied into this tree. This is a
standalone native port — **no emulator, no ISO importer, no JIT**.
Private GameData/artwork/generated code are injected/linked locally
only and never committed or uploaded to public CI.

## Sources studied

- **BlackKnightRecomp by yunophilia** (GPL-2.0-only) —
  https://github.com/yunophilia/BlackKnightRecomp/releases
  Static recompilation model: main.dol -> generated C++ functions +
  runtime; the game's own Revolution OS runs recompiled with guest
  threads as host fibers; hardware/IOS modelled on Dolphin;
  `/dev/di` served from installed disc files, `/dev/fs` NAND saves,
  `/dev/es`, `/dev/stm`. Adapted pattern: our dispatch + adapter +
  private generated link, fiber OS contexts, IOS HLE device set.
  Rejected for iOS: disc-image installer/file dialog (ISO importer),
  D3D11/XAudio2/XInput platform layer, mods/texture packs.
- **Dolphin** (GPL-2.0-or-later) — https://github.com/dolphin-emu/dolphin
  Boot orchestration pattern: validate -> memory map -> load DOL ->
  install boot-info/FST -> IOS HLE -> run; GX FIFO -> EFB -> XFB
  present; AX/AI audio HLE. Adapted as behaviour/patterns only.
  Rejected: emulator core, JIT/Cached Interpreter, software list,
  NAND/disc import, save states.
- **DolphiniOS by OatmealDome** (GPL-2.0-or-later) —
  https://github.com/OatmealDome/dolphin-ios/releases
  iOS shell patterns only (Game Mode, pacing, pause/resume, thermal
  caps, audio interruption restart, Metal present). Rejected: JIT
  enablers (AOT recompilation needs none), ISO/NAND import.
- **WiiBrew memory map** (documentation) —
  http://wiibrew.org/w/index.php?title=Memory_map&direction=prev&oldid=105366
  Low-memory boot handoff: disc header bytes, Wii magic, boot code,
  apploader version, MEM1/MEM2 sizes, arena/FST words, bus/core
  clocks, IOS heap/version/game-id words. IOS53 branch + version
  numbers from WiiBrew IOS history (v4113 minimum, v5663 latest).

## What m43 changed from that research

`RuntimeSession::InstallBootInfo` + DI disc-id now install the real
handoff instead of approximations that could stall OSInit/IOS:

- Disc header `RENE8P` + disc number 0 + revision 0 (binary; was
  ASCII `"01"`, i.e. disc 48 / revision 49).
- Wii disc magic `0x5D1C9EA3`, no GameCube magic, standard boot
  code `0x0D15EA5E`, apploader version 1 at `0x80000024` (MEM2 size
  was written over that word), production board, NTSC video mode.
- Physical/simulated MEM1+MEM2, IOS heap range, Hollywood version,
  current IOS53 v5663 / expected IOS53 v4113, init semaphore clear,
  game-id match word + address, disc (not NAND) launch words.
- FST placed high in MEM1 like the apploader, arena ends where the
  FST starts and begins past the DOL — previously the arena began
  above the FST, leaving only a sliver of heap.

## Honest boot gate (unchanged)

Public Codemagic/Actions IPA links the empty placeholder dispatch,
so injecting GameData alone cannot boot gameplay. Actual boot needs
the private Mac build (`tools/private_build_mac.sh`) linking Gabe's
28,819 generated functions + adapter on a Mac he controls, then
injection + SideStore + title/menu/first-level proof on iPhone.
Generated code must never go to GitHub/Codemagic/cloud Macs.

## Milestone 45 boot audit
Entry dispatch, DOL load, boot info, IOS HLE, DI/FS, GX FIFO/Metal
present, AX audio, WPAD/KPAD and fiber/scheduler paths were
re-audited against the sources above. Real blockers fixed with
tests (tests/test_milestone45.cpp): MEM2 DOL sections/BSS poisoning
MEM1 arena placement, ASCII DI ioctl disc-id, no present until
RunFrame (guest blocked in generated code), stale pad snapshot
while guest blocks, FIFO not flushed on CP/PE/PI status poll
(draw-done deadlock), PE status latch never cleared on PI ack.
AX/DSP mailbox exactness, KPAD filtering and interpreter/RSO
fallback remain counted gates, not faked. Honest gate unchanged:
private Mac build linking the 28,819 generated functions.

## Milestone 55 ISFS fixes

WiiBrew `/dev/fs` documentation (https://wiibrew.org/wiki//dev/fs)
and the libogc `isfs.c` attr-struct layout informed milestone 55:
CreateDir/SetAttr/CreateFile take the attr struct (owner u32,
group u16, filename[64] at +6, perms +70..72, attributes +73),
GetAttr returns that struct, GetStats(2) is 7 u32 cluster/inode
counts, Rename(8) is two 64-byte paths, GetFileStats(11) is
file-size + seek-position on the open file fd, and GetUsage(12)
reports used clusters/inodes. Documentation/layout only, no code
copied. Credit to WiiBrew contributors and the libogc team.

## Milestone 62 post-dlopen boot + shader loading

WiiBrew Hardware/DSP and Hardware/Audio Interface register
documentation informed DSPCR/AICR interrupt-bit fixes (no code
copied). Shader loading is honest: the Metal present/copy
pipeline is precompiled during renderer Init (counted in
FrameStats.warmup_pipelines), GX TEV pipeline variants compile
on first use and are counted in pipeline_compiles, and the
loading state reports real file/function counts only. Present
gating skips re-presenting an unchanged XFB (counted), and a
3-deep command-buffer semaphore bounds GPU work in flight.
Remaining: GX FIFO draw/copy ordering inside one chunk, XFB
guest-RAM writeback, AX DSP mailbox handshake, Metal ring
slice rotation. Standalone native port; no emulator, no ISO
importer.

## Project_Camelot / WiiCompiled / aurora verdict (2027-01-01)

Checked against GitHub/search results: Project_Camelot
(hyper-weesle) is a GPL-3.0 static-recomp PC port of Black
Knight forked from WiiCompiled (patchzyy, GPL-3.0); aurora
(encounter) is MIT. Our route is BlackKnightRecomp
GPL-2.0-only. Copying Camelot/WiiCompiled code would force
GPL-3.0 on the combined work and conflict with GPL-2.0-only
parts, so no code is taken from them; patterns only, credited
here. Aurora MIT code could legally be used with notice, but
it is a source-level GX API for decompilations on Dawn/WebGPU
plus nod disc-image reading -- wrong shape for our GX FIFO ->
Metal renderer and Gabe's no-importer model, and Dawn is a
heavy iOS dependency. Its pipeline-cache pattern matches our
m62 warm-up/counting. Camelot 60/120 FPS is GPU frame
interpolation (logic stays 30): rejected, no fake FPS.
Verdict: keep BlackKnightRecomp GPL-2.0 route; aurora/
Camelot patterns only.

## Milestone 63 ordered FIFO / XFB writeback / AX mailbox

WiiBrew Hardware/DSP (mailbox set-bit, IN_H/IN_L, OUT_H/OUT_L)
and Dolphin DSPHLE AX mail patterns (task mails CDD10001/02/03/04,
BABE cmdlist, replies DCD10000 init / DCD10003 yield / DCD10004
resume + DSPINT; GPL, patterns only, no code copied) informed the
AX mailbox queue/handshake. GX FIFO draws and BP 0x52 EFB copies
now interleave in stream order (snapshot draws_before + record
stream_index); backend XFB readback is encoded YUV422 into guest
RAM at the BP 0x4b destination. Audio ring producer no longer
writes the consumer index (SPSC), input rising edges latch across
guest polls, and Metal upload buffers are triple-sliced per
in-flight command buffer. Remaining: AX cmdlist voice/PB
processing (captured+counted, voices silent), VI origin
double-buffer selection, MTLBinaryArchive persistence, Swift/
Metal Codemagic compile + iPhone title/menu proof. Standalone
native port; no emulator, no ISO importer, no fake FPS.

## Milestone 65 black-frame boot (phone 2027-01-01 17:13)

P0: IPC mailbox was serviced at 0xCD000000 (CP mirror); real
HW_IPC_PPCMSG/PPCCTRL/ARMMSG are physical 0x0D800000, Broadway
virtual 0xCD800000 (WiiBrew Hollywood registers), with
HW_PPCIRQFLAG/MASK at +0x30/+0x34 (bit30 = IPC). Every guest
IOS_Open faulted and ack-waited forever: black, no DI/GX init.
Also: PPC_CHECK_IRQ unconditional (guest self-clock starved when
gated on IRQ-pending), clock ticks from VIGetRetraceCount/MMIO
polls, FIFO flush on VI poll + retrace tick, FIFO split-command
tail-carry, DI SDK probe (0x8D fail 0x0052100, 0xA4 ReportKey 2 /
0x0053100, RequestError stateful), ReadDiskID Wii magic, ES
ioctlv GetTitleID/GetDataDir/GetDeviceID real outputs, CMODE0
blend/write-mask + scissor/viewport decode, live Metal layer
re-attach + drawable size, real-count boot overlay until first
presented frame. SWING/GUARD are proper round buttons (same
dark-glass style, sword/shield only). Codemagic rebuild needed
(Swift/bridge/renderer); dylib rebuild needed (shim macro).

## Milestone 66 early-poll completion
Dolphin EXI/SI/DSP device-model behaviour and WiiBrew Hollywood
register documentation (patterns only, no code copied) informed:
EXI CR TSTART completion + CSR TCINT W1C, SI COMCSR TCINT, DSPCR
RES boot mail DCD10000, HW_AHBPROT/GPIO/RESETS store+readback.
Standalone native port; no emulator, no ISO importer.

- m67 DSPCR: WiiBrew Hardware/DSP + Dolphin UDSPControl bit layout; RES auto-clears after reset (phone poll 0x0805), initial INIT|HALT 0x0804, W1C status, PIINT pulse, DMASTAT sync-clear. No code copied.

- m68: DSP boot mail DCD10000 posts on unhalt (phone poll CC005004, last w DSPCR=0); mailbox hi peek/lo pop; boot text removed from game screen, diagnostics in pause About, FPS kept.

## Milestone 71 WiiNative/KartPad/Qilin boot patterns
Gabe: copy WiiNative + KartPad + nsmbw-native/Qilin boot.
WiiNative (Gabe's code, interpreter menu/loading frame 30000):
apploader low-MEM1 before DOL load (DOL wins overlap), FST below
BI2 with arena hi = FST, stack just below FST, IOS ack Y2 at
doorbell + reply Y1 delayed ~0.1ms (6075 TB ticks) so guest
bookkeeping is not raced. Ported: InstallBootInfo split
(lowmem before DOL, FST/arena after), stack = arena hi, delayed
IOS service+reply queue delivered on MMIO poll/retrace.
KartPad (JIT-less Wii recomp on iPhone) + nsmbw-native/Qilin
(GPL-3.0, patterns only, no code copied, credit here): standalone
native port shape, game data inside the personal IPA, tap Play,
no ISO importer, no emulator. Ours already matches; kept.
Launcher/touch/pause/editor/FPS polished, no AI slop.

## Milestone 73 IRQ wake pattern
KartPad + nsmbw-native/Qilin (GPL-3.0, patterns only, no code
copied): standalone native port, data inside personal IPA, tap
Play, no ISO importer/emulator; interrupt delivery is
level-triggered and wakes the sleeping guest thread. Own
implementation: pending = PI cause&mask OR HW_PPCIRQFLAG&MASK,
recomputed after handler return (level re-pend), delivery at
loop backedges, mtmsr/OSEnableInterrupts, rfi, and retrace
polls. iPhone m72 evidence: IPC serviced, HW flag set, IRQ 0.
