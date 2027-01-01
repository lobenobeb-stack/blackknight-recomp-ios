// AX voice/mailbox -> AI DMA pipeline (milestone 16). GPL-2.0-only.
// Concepts (no code copied): Dolphin AX HLE / DSP mailbox shape --
// guest posts voice commands, DSP mixes 32 kHz, AI DMA consumes
// 32-byte blocks, SRC to 48 kHz (m15). This HLE seam replaces the
// DSP mailbox with a bounded command queue; exact DSP mailbox
// register timing is NOT claimed. No ISO importer/game audio data.
#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>
#include "ai_dma.h"
#include "ax_mixer.h"
namespace bkr {
enum class AxCmd : uint8_t { kInit,kVoiceStart,kVoiceStop,kVoiceVolume,kVoicePan,kVoicePitch,kMasterVolume };
struct AxMessage { AxCmd cmd=AxCmd::kInit; uint32_t voice=0; float value=0;
  const int16_t* samples=nullptr; uint32_t length=0; bool loop=false; };
struct AxPipeline {
  AxMixer mixer; AiPipeline ai;
  float master_volume=1.0f; bool initialized=false;
  uint64_t messages_applied=0, messages_rejected=0, blocks_rendered=0;
  static constexpr size_t kQueueCap=256;
  bool Post(const AxMessage& m){ if(queue_.size()>=kQueueCap){messages_rejected++;return false;} queue_.push_back(m); return true; }
  size_t queued() const { return queue_.size(); }
  // Apply all queued mailbox messages in order. Voice commands
  // before kInit, out-of-range voices and non-finite values are
  // rejected counted, never faked.
  size_t DrainMailbox(){
    size_t applied=0;
    while(!queue_.empty()){ AxMessage m=queue_.front(); queue_.pop_front();
      bool ok=true;
      if(m.cmd==AxCmd::kInit){ initialized=true; }
      else if(!initialized) ok=false;
      else if(m.cmd==AxCmd::kMasterVolume){ if(!(m.value>=0&&m.value<=4)) ok=false; else master_volume=m.value; }
      else if(m.voice>=AxMixer::kVoices) ok=false;
      else { AxVoice& v=mixer.voice(m.voice);
        switch(m.cmd){
          case AxCmd::kVoiceStart:
            if(!m.samples||!m.length) ok=false;
            else { v.samples=m.samples; v.length=m.length; v.loop=m.loop; v.pos=0; v.active=true; } break;
          case AxCmd::kVoiceStop: v.active=false; break;
          case AxCmd::kVoiceVolume: if(!(m.value>=0&&m.value<=64)) ok=false; else v.volume=m.value; break;
          case AxCmd::kVoicePan: if(!(m.value>=-1&&m.value<=1)) ok=false; else v.pan=m.value; break;
          case AxCmd::kVoicePitch: if(!(m.value>0.01f&&m.value<=16)) ok=false; else v.pitch=m.value; break;
          default: ok=false;
        } }
      if(ok){applied++;messages_applied++;} else messages_rejected++;
    }
    return applied;
  }
  // Render one AI block: drain mailbox, mix 8 frames @32k, latch
  // DMA if needed, SRC to <=12 frames @48k. Returns 48k frames.
  size_t StepBlock(int16_t* out48, size_t cap){
    DrainMailbox();
    if(!initialized||!out48||cap==0) return 0;
    int16_t block[AiDma::kFramesPerBlock*2];
    mixer.Mix(block, AiDma::kFramesPerBlock);
    if(master_volume!=1.0f) for(auto& s:block){ float x=s*master_volume; s=(int16_t)(x<-32768?-32768:x>32767?32767:x); }
    if(!ai.dma.playing) ai.dma.Start(0,1);
    blocks_rendered++;
    return ai.StepBlock(block,out48,cap);
  }
 private: std::deque<AxMessage> queue_;
};
}  // namespace bkr
