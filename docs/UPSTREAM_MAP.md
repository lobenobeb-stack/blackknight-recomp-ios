# Upstream adaptation map (milestone 5, 2026-12-31)

Upstream: `yunophilia/BlackKnightRecomp` @ `497c6526` (2026-11-16),
GPL-2.0-only, re-verified via GitHub read tools 2026-12-31 (tree
audit, no files copied verbatim yet; slices below are original
implementations of the same module shapes/semantics, credited in
NOTICE, per-file GPL headers). Gabe's WiiNative files (read from his
PC, non-private source/docs only) supplied verified USA WPAD trap
addresses, WPADData layout, PI bits, and IOS FS semantics.

| Upstream module | Files | Our interface | State |
|---|---|---|---|
| cpu | cpu/interpreter/ppc_context | cpu/cpu_context.h dispatch | interface; interpreter fallback pending |
| kernel | boot/hle_os/scheduler/threads/memory/crash | kernel/guest_memory, scheduler, interrupt, vi_pacing, boot_hle, runtime_session (m23) | memory+scheduler+PI+boot/session seam done; HLE-OS device wiring pending |
| hw | hollywood/mmio/vi/si/exi/dsp | hw/mmio bus, kernel/interrupt | bus+PI done; device regs pending |
| ios (Wii IOS) | ios/dev_di/dev_fs/dev_es/disc | ios/ios_ipc, save_paths, private_injection | routing/FS semantics done; DI/ES pending |
| gx | gx_fifo/gx_state/shadergen/vertex_loader/texture_decode/renderer/video | gx/fifo_decoder, tev, msl_emitter, texture_decode, metal_renderer | front-end framing+TEV+Metal done; vertex loader/EFB-XFB pending |
| audio | ax/dsp_coef/audio_out | audio/ax_mixer, audio_ring, audio_out_ios | mixer+backend done; AX command lists pending |
| input | wpad_hle/motion/gamepad | input/wpad_hle, wpad_traps, touch_pad, motion_synth | traps+packing done; KPAD pump wiring pending |
| platform | win32/linux fiber/window/input | platform/ios fiber_arm64, ios_platform, platform/upstream_platform (m23 services seam) | iOS platform seam done; CI compile unproven |
| stripped | ui/mods/net/install/tas, D3D11, XAudio/SDL/XInput, EU/JP | — | excluded by design (USA RENE8P only) |
| tools | recomp.py/dol.py/ppc.py/rso.py | generated_placeholder + cpu/generated_link (m22) + BKR_GENERATED_DIR + tools/make_manifest.py + prepare_private_build.py (m24) | Gabe generated 28819 fns/277 files locally 2026-12-31; private, never committed; adapter generator m25 (local discovery, counts only); GX present m26, saves/input m27, play bridge m28 |

Remaining gates unchanged: private-repo push + first CI run,
SideStore phone test, generated-code privacy route, then boot to
title/menu with private injection. NOT playable yet.
