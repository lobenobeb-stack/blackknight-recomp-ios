# DolphiniOS patterns study (milestone 36)

Source studied 2027-01-01: `OatmealDome/dolphin-ios` (DolphiniOS,
public repo, Dolphin core GPL-2.0-or-later; iOS shell by
OatmealDome/Simonx22 + contributors) and its release notes/site.
**Patterns only -- no DolphiniOS/Dolphin code was copied into this
tree.** Credit: DolphiniOS team for proving native-Metal Wii on
iOS; Dolphin project for the GX/EFB/XFB model this port already
follows. This project stays a standalone AOT-recompiled port:
medieval launcher, tap Play, private data injected locally.
**No emulator, no ISO importer, no JIT enabler, no triangle demo.**

## Why this port can be worth people's time (vs DolphiniOS)
- DolphiniOS needs JIT for full speed; Apple blocks JIT, so it
  needs enablers (StikDebug/AltJIT/TrollStore) or a very slow
  Cached Interpreter. This port AOT-recompiles the one game to
  native ARM64 ahead of time: **no JIT, no enabler, SideStore tap
  Play** -- that is the whole point, and it must stay true.
- One game, tuned: medieval launcher, touchscreen built for this
  game's sword/guard/+START, settings that only expose what this
  game needs, honest diagnostics when boot stalls.
- No software list, no disc/NAND import UI to learn or misuse.

## Patterns adapted
| DolphiniOS pattern | Here |
|---|---|
| Native Metal backend, scaled EFB copy, internal resolution, aspect ratio | m35 EFB/XFB Metal present, 1x/2x scale, 16:9/4:3 letterbox |
| FPS counter / debug menu diagnostics | Bridge detail overlay: fps, present fps, EFB copies, XFB size, texture/DI/MMIO counts |
| Touch overlay transparency, controller support + mapping check | Touch opacity slider, GameController merge, +START/-/d-pad, swing edge |
| Game Mode (iOS 18+) | `GCSupportsGameMode` + `LSSupportsGameMode` Info.plist keys (m36) |
| Pause/background + audio interruption handling | scenePhase pause/resume, AVAudioSession interruption/route observers restart engine (m36) |
| Thermal/performance settings, VI skip under load | Thermal quality cap (1x/original-30 when serious), FramePacer catch-up cap with counted drops (m36) |
| Settings organized Config/Graphics/Controllers/Audio | Launcher Home/Display/Graphics/Controls/Settings tabs |
| Build: Xcode project, bundle/team xcconfig separation, CI | XcodeGen spec + Codemagic/Actions manual builds, bundle id in project.yml |

## Patterns rejected (on purpose)
- JIT enablers / Cached Interpreter modes: AOT port needs neither.
- Software list, ISO/disc/NAND import, disc changing: no importer.
- Save-state slots: guest state is not serializable yet; adding
  fake slots would lie. Revisit only with real serialization.
- Cheat engine / texture dumping: out of scope for a game port.
- External display: possible later via scene manifest; not faked.

## Remaining honest gaps
First-level iPhone proof, depth/blend/scissor Metal state,
paletted mip chains, guest-RAM YUV422 XFB write, exact DSP
timing. See docs/STATUS.md.
