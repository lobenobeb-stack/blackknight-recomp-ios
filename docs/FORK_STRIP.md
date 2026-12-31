# Fork/strip status (milestone 1)

Upstream: yunophilia/BlackKnightRecomp @ 497c6526, GPL-2.0-only.
NOTE: upstream clone failed execution-risk check in this session, so no
upstream files were copied/built here; milestone 1 adds original iOS-port
interfaces matching the plan's fork shape. Copying/adapting upstream runtime
files (cpu/kernel/hw/ios/gx front-end/ax/wpad) with per-file GPL notices is
the next step once Gabe approves processing that clone.

Stripped from iOS target by design: ImGui launcher/overlay, mods/GameBanana,
net/http, installer UI, EU/JP regions (USA RENE8P only), D3D11 renderer,
XAudio2/SDL audio, XInput/SDL input, process-restart settings.
Kept as interfaces: dispatch table, guest memory, fibers, GX draw queue,
MSL emitter, WPAD pad feed, audio out, private injection.

Update 2026-12-31: Gabe approved the big update/research. Upstream HEAD
re-verified still 497c6526 (2026-11-16), GPL-2.0-only, dormant. No
upstream files copied yet in this tree; adaptation is the next code step
after the CI/SideStore gate, with per-file GPL notices.
