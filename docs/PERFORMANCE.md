# Performance presets (milestone 40)

Low / Balanced / High / Ultra in Display, plus every lever
individually (touching one switches the label to Custom). No fake
toggles: each option drives a real runtime path.

| Lever | Low | Balanced | High | Ultra | Real path |
|---|---|---|---|---|---|
| Resolution | 1x 640p | 2x 1280p | 2x | 3x 1920p | EFB render size, GX FIFO draws -> Metal |
| Frame rate | Original 30 | Original 30 | Native 60 | Native 60 | VI present pacing |
| Anisotropy | 1x | 4x | 8x | 16x | MTLSampler maxAnisotropy override |
| Texture filter | Game | Game | Smooth | Smooth | sampler mag/min/mip override |
| Mipmaps | cap 4 | Full | Full | Full | uploaded mip levels |
| Screen filter | Smooth | Smooth | Smooth | Sharp | XFB present sampler |
| Heat guard | Strict | Balanced | Balanced | Performance | thermal scale/FPS caps at Play |
| Audio latency | Stable 100ms | 50ms | 25ms | 10ms | AVAudioSession preferred IO buffer |
| Touch | bigger, no haptics | normal | normal | smaller | overlay size/opacity/haptics |

Shadows: GX games draw their own shadows as normal geometry/alpha
draws; there is no separate shadow pass in the hardware or in
Dolphin's GX model to switch off, so shadow detail follows
Resolution instead of a fake shadow toggle.

Sources/patterns (GPL credit in NOTICE): Dolphin/DolphiniOS
enhancement settings (internal resolution, anisotropic filtering,
texture filtering, EFB/XFB present), WiiBrew GX BP sampler/LOD
registers and Blitting Processor EFB->XFB copy, WiiBrew/Dolphin
AX + AI DMA audio (32kHz guest, 32-byte DMA blocks, SRC to 48kHz
AVAudioEngine). Patterns only; no emulator code copied, no ISO
importer, standalone recompiled port. Video: GX FIFO -> EFB ->
BP 0x52 copy -> XFB -> Metal present. Audio: AX/AI DMA -> SRC ->
AVAudioEngine.
