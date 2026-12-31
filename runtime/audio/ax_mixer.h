// AX voice mixer (milestone 3). Original, GPL-2.0-only.
// Shape of Dolphin-derived AX HLE adapted in fork: fixed voice pool,
// per-voice pitch (resample), volume/pan, mix to 48kHz stereo s16 for
// AVAudioEngine. Host-testable; no game audio data here.
#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
#include <algorithm>
#include <cmath>
namespace bkr {
struct AxVoice {
  bool active=false, loop=false;
  const int16_t* samples=nullptr; uint32_t length=0; // mono source
  double pos=0, pitch=1.0;                            // src samples per out frame
  float volume=1.0f, pan=0.0f;                        // pan -1..1
};
class AxMixer {
 public:
  static constexpr size_t kVoices=64;
  AxVoice& voice(size_t i){ return voices_[i%kVoices]; }
  size_t active_voices() const { size_t n=0; for(auto&v:voices_) if(v.active) n++; return n; }
  // Mix `frames` stereo frames into out (interleaved s16), advancing voices.
  void Mix(int16_t*out,size_t frames){
    if(!out||frames==0) return;
    std::vector<float> acc(frames*2,0.0f);
    for(auto&v:voices_){ if(!v.active||!v.samples||!v.length) continue;
      if(!std::isfinite(v.pitch)||!std::isfinite(v.pos)) { v.active=false; continue; }
      if(!std::isfinite(v.volume)) v.volume=0;
      if(!std::isfinite(v.pan)) v.pan=0;
      v.pitch=std::clamp(v.pitch,0.01,16.0);
      v.volume=std::clamp(v.volume,0.0f,64.0f);
      v.pan=std::clamp(v.pan,-1.0f,1.0f);
      if(v.pos<0) v.pos=0;
      float gl=v.volume*(v.pan<=0?1.0f:1.0f-v.pan);
      float gr=v.volume*(v.pan>=0?1.0f:1.0f+v.pan);
      for(size_t i=0;i<frames;i++){
        if(v.pos>=v.length){ if(v.loop) v.pos=std::fmod(v.pos,(double)v.length);
                             else { v.active=false; break; } }
        uint32_t idx=(uint32_t)v.pos;
        uint32_t nxt=idx+1<v.length?idx+1:(v.loop?0:idx);
        float frac=(float)(v.pos-idx);
        float s=v.samples[idx]*(1-frac)+v.samples[nxt]*frac;
        acc[i*2]+=s*gl; acc[i*2+1]+=s*gr; v.pos+=v.pitch;
      } }
    for(size_t i=0;i<frames*2;i++)
      out[i]=(int16_t)std::clamp(acc[i],-32768.0f,32767.0f);
  }
 private: AxVoice voices_[kVoices];
};
} // namespace bkr
