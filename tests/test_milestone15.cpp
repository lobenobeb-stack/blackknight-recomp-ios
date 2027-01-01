// Milestone 15: AI DMA block cadence + 32k->48k SRC phase continuity
// (Dolphin-documented Wii audio chain). Synthetic only, no game data.
#include <cassert>
#include <cstdio>
#include "audio/ai_dma.h"
using namespace bkr;
int main() {
  // DMA latch/irq/address/remaining semantics.
  AiDma dma;
  assert(!dma.Start(0x1000, 0));            // zero blocks rejected
  assert(dma.Start(0x1000, 3));
  assert(dma.playing && dma.TakeIrq() && !dma.TakeIrq());
  int16_t src[16], dst[16];
  for (int i = 0; i < 16; i++) src[i] = (int16_t)(i * 100);
  assert(dma.ConsumeBlock(src, dst) == 8);
  assert(dst[0] == 0 && dst[15] == 1500);
  assert(dma.current_address == 0x1020 && dma.remaining_blocks == 2);
  assert(dma.ConsumeBlock(src, dst) == 8);
  assert(dma.ConsumeBlock(src, dst) == 8);
  assert(!dma.playing && dma.blocks_consumed == 3);
  assert(dma.ConsumeBlock(src, dst) == 0);  // underrun counted, silence
  assert(dma.underrun_blocks == 1 && dst[0] == 0 && dst[15] == 0);

  // SRC exact 2:3 mapping on a ramp: out[n] at input pos n*2/3.
  Src32To48 src48;
  int16_t ramp[8 * 2];
  for (int i = 0; i < 8; i++) { ramp[i*2] = (int16_t)(i * 300); ramp[i*2+1] = (int16_t)(-i * 300); }
  src48.Push(ramp, 8);
  int16_t out[12 * 2];
  // 8 input frames prime 11 outputs (pos 0..6.66 needs idx7); 12th
  // would need input frame 8, so it is counted silence, phase held.
  assert(src48.Pull(out, 12) == 11);
  assert(out[0] == 0);          // pos 0
  assert(out[2] == 200);        // pos 2/3: 0 + 300*2/3
  assert(out[4] == 400);        // pos 4/3
  assert(out[6] == 600);        // pos 2 exact
  assert(out[1] == 0 && out[3] == -200);  // right channel mirrors
  assert(out[22] == 0 && src48.underrun_frames() == 1);
  // Phase continuity: push next block, held phase resumes at 22/3,
  // not reset to a block boundary.
  int16_t ramp2[8 * 2];
  for (int i = 0; i < 8; i++) { ramp2[i*2] = (int16_t)((8 + i) * 300); ramp2[i*2+1] = 0; }
  src48.Push(ramp2, 8);
  int16_t out2[12 * 2];
  assert(src48.Pull(out2, 12) == 12);
  assert(out2[0] == 2200);      // pos 22/3 between 2100 and 2400
  assert(out2[2] == 2400);      // pos 8 exact

  // Pipeline: 8 frames @32k -> 12 frames @48k per block once primed;
  // first block yields 11 (needs one frame lookahead), stated honestly.
  AiPipeline pipe;
  assert(pipe.dma.Start(0x2000, 2));
  int16_t pout[16 * 2];
  assert(pipe.StepBlock(ramp, pout, 16) == 11);
  assert(pipe.StepBlock(ramp2, pout, 16) == 12);
  assert(pipe.dma.blocks_consumed == 2 && !pipe.dma.playing);
  assert(pipe.StepBlock(ramp, pout, 16) == 0);  // nothing latched
  std::printf("milestone15 ok\n");
  return 0;
}
