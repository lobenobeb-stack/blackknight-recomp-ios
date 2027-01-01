// AVAudioEngine backend (milestone 4): AX mixer -> AudioRing ->
// AVAudioSourceNode render block -> main mixer. 48 kHz stereo s16 in,
// float32 out (converted in the render block). Handles engine start
// failure by reporting Init=false. m36 (DolphiniOS pattern):
// interruption / route-change / engine-config observers restart
// the engine so calls/AirPods switches don't kill game audio.
// iOS-only: AVAudioSession is API_UNAVAILABLE(macos), so a plain
// __APPLE__ guard breaks the Codemagic macOS host ctest build
// (APPLE is true for macOS too). Guard on TARGET_OS_IOS; the macOS
// host gets the nullptr stub in platform_stubs.cpp via CMake.
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if defined(__APPLE__) && TARGET_OS_IOS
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
    // m35: playback category so game audio is not silenced by the
    // ring/silent switch and routes to speaker/headphones.
    AVAudioSession* session = [AVAudioSession sharedInstance];
    NSError* session_err = nil;
    [session setCategory:AVAudioSessionCategoryPlayback
                    mode:AVAudioSessionModeDefault
                 options:0 error:&session_err];
    [session setPreferredIOBufferDuration:buffer_ms_ / 1000.0
                                    error:&session_err];
    [session setActive:YES error:&session_err];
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
    engine_.mainMixerNode.outputVolume = (float)volume_;
    [engine_ attachNode:node_];
    [engine_ connect:node_ to:engine_.mainMixerNode format:fmt];
    InstallObservers();
    NSError* err = nil;
    if (![engine_ startAndReturnError:&err]) return false;
    return true;
  }
  void PushStereo(const int16_t* interleaved, size_t frames) override {
    ring_.Push(interleaved, frames);
  }
  void SetVolume(double v) override {
    IAudioOut::SetVolume(v);
    if (engine_) engine_.mainMixerNode.outputVolume = (float)volume_;
  }
  void Shutdown() override {
    for (id obs : observers_)
      [[NSNotificationCenter defaultCenter] removeObserver:obs];
    observers_.clear();
    if (engine_) [engine_ stop];
    [[AVAudioSession sharedInstance]
        setActive:NO
        withOptions:AVAudioSessionSetActiveOptionNotifyOthersOnDeactivation
              error:nil];
    engine_ = nil;
    node_ = nil;
  }

 private:
  void RestartEngine() {
    if (!engine_) return;
    [[AVAudioSession sharedInstance] setActive:YES error:nil];
    if (!engine_.isRunning) [engine_ startAndReturnError:nil];
  }
  void InstallObservers() {
    NSNotificationCenter* nc = [NSNotificationCenter defaultCenter];
    auto add = [&](NSNotificationName name,
                   void (^block)(NSNotification*)) {
      observers_.push_back(
          [nc addObserverForName:name object:nil
                           queue:[NSOperationQueue mainQueue]
                      usingBlock:block]);
    };
    // Phone call / Siri interruption ended -> resume audio.
    add(AVAudioSessionInterruptionNotification,
        ^(NSNotification* note) {
          NSNumber* type =
              note.userInfo[AVAudioSessionInterruptionTypeKey];
          if (type.unsignedIntegerValue ==
              AVAudioSessionInterruptionTypeEnded)
            RestartEngine();
        });
    // AirPods/headphones plug-unplug -> keep playing on new route.
    add(AVAudioSessionRouteChangeNotification,
        ^(NSNotification*) { RestartEngine(); });
    // Engine graph config change (sample-rate/device switch).
    add(AVAudioEngineConfigurationChangeNotification,
        ^(NSNotification*) { RestartEngine(); });
  }
  AudioRing ring_;
  std::vector<id> observers_;
  AVAudioEngine* engine_ = nil;
  AVAudioSourceNode* node_ = nil;
};
}  // namespace
IAudioOut* CreateIosAudioOut() { return new IosAudioOut(); }
}  // namespace bkr
#endif
