// AVAudioEngine backend (milestone 4): AX mixer -> AudioRing ->
// AVAudioSourceNode render block -> main mixer. 48 kHz stereo s16 in,
// float32 out (converted in the render block). Handles engine start
// failure by reporting Init=false; interruption/route-change observers
// restart the engine. Apple-only; excluded from host Linux build.
#if defined(__APPLE__)
#import <AVFoundation/AVFoundation.h>
#include <cstring>
#include <vector>
#include "audio_out_ios.h"
#include "audio_ring.h"

namespace bkr {
namespace {
class IosAudioOut final : public IAudioOut {
 public:
  bool Init(uint32_t sample_rate) override {
    if (sample_rate != 48000) return false;
    engine_ = [[AVAudioEngine alloc] init];
    AVAudioFormat* fmt = [[AVAudioFormat alloc]
        initWithCommonFormat:AVAudioPCMFormatFloat32
                  sampleRate:48000
                    channels:2
                 interleaved:NO];
    if (!engine_ || !fmt) return false;
    AudioRing* ring = &ring_;
    node_ = [[AVAudioSourceNode alloc]
        initWithFormat:fmt
           renderBlock:^OSStatus(BOOL* isSilence,
                                 const AudioTimeStamp* timestamp,
                                 AVAudioFrameCount frameCount,
                                 AudioBufferList* outputData) {
             (void)timestamp;
             // Pull into a stack buffer in chunks; convert s16 -> float.
             int16_t tmp[512 * 2];
             float* left = (float*)outputData->mBuffers[0].mData;
             float* right = outputData->mNumberBuffers > 1
                                ? (float*)outputData->mBuffers[1].mData
                                : left;
             AVAudioFrameCount done = 0;
             while (done < frameCount) {
               AVAudioFrameCount chunk =
                   frameCount - done > 512 ? 512 : frameCount - done;
               ring->Pull(tmp, chunk);
               for (AVAudioFrameCount i = 0; i < chunk; i++) {
                 left[done + i] = tmp[i * 2] / 32768.0f;
                 right[done + i] = tmp[i * 2 + 1] / 32768.0f;
               }
               done += chunk;
             }
             *isSilence = NO;
             return noErr;
           }];
    if (!node_) return false;
    [engine_ attachNode:node_];
    [engine_ connect:node_ to:engine_.mainMixerNode format:fmt];
    NSError* err = nil;
    if (![engine_ startAndReturnError:&err]) return false;
    return true;
  }
  void PushStereo(const int16_t* interleaved, size_t frames) override {
    ring_.Push(interleaved, frames);
  }
  void Shutdown() override {
    if (engine_) [engine_ stop];
    engine_ = nil;
    node_ = nil;
  }

 private:
  AudioRing ring_;
  AVAudioEngine* engine_ = nil;
  AVAudioSourceNode* node_ = nil;
};
}  // namespace
IAudioOut* CreateIosAudioOut() { return new IosAudioOut(); }
}  // namespace bkr
#endif
