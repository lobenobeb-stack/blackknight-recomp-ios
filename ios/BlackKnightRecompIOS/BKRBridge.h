// Objective-C bridge from SwiftUI shell to the C++ runtime (m4, play
// session m28). Self-test proves the runtime links/runs on device;
// play methods own the RuntimeSession (Metal video, AVAudioEngine
// audio, merged touch/GameController input, save container) and
// report the honest boot stage -- placeholder builds refuse guest
// execution, they never fake gameplay. No ISO importer anywhere.
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface BKRBridge : NSObject
+ (NSString *)statusSummary;
+ (BOOL)runtimeSelfTest;
// Play session (m28). configurePlay stores launcher settings;
// attachLayer hands the MTKView CAMetalLayer to the Metal renderer
// and attempts session start; playStatusSummary is the honest stage.
+ (void)configurePlayWithScale:(NSInteger)scale native60:(BOOL)native60
                   widescreen:(BOOL)widescreen volume:(double)volume
                    anisotropy:(NSInteger)anisotropy
                 textureFilter:(NSInteger)textureFilter
                        mipCap:(NSInteger)mipCap
                 presentFilter:(NSInteger)presentFilter
                  thermalGuard:(NSInteger)thermalGuard
                 audioBufferMs:(NSInteger)audioBufferMs;
+ (NSString *)attachLayer:(id)layer;
+ (NSString *)playStatusSummary;
+ (NSString *)playDetailSummary;
// m65 real-count boot progress; empty once first frame presents.
+ (NSString *)bootProgressSummary;
// m66 real shader warm-up state for Play loading screen.
+ (NSString *)shaderWarmupSummary;
// m66 pause-menu save section: real Documents save listing.
+ (NSString *)saveSummary;
+ (BOOL)tickPlayFrame;
// m36 DolphiniOS-pattern shell: pause on background/interruption,
// thermal quality cap for next Play (patterns only, no JIT/importer).
+ (void)setPlayPaused:(BOOL)paused;
+ (void)setThermalState:(NSInteger)state lowPower:(BOOL)lowPower;
+ (void)stopPlay;
+ (void)setTouchA:(BOOL)a b:(BOOL)b x:(BOOL)x y:(BOOL)y
            swing:(BOOL)swing guard:(BOOL)guard
                z:(BOOL)z c:(BOOL)c
             plus:(BOOL)plus minus:(BOOL)minus
               up:(BOOL)up down:(BOOL)down
             left:(BOOL)left right:(BOOL)right
           stickX:(double)stickX stickY:(double)stickY;
+ (void)setControllerConnected:(BOOL)connected a:(BOOL)a b:(BOOL)b
                             x:(BOOL)x y:(BOOL)y
                  leftShoulder:(BOOL)leftShoulder
                 rightShoulder:(BOOL)rightShoulder
                          plus:(BOOL)plus minus:(BOOL)minus
                            up:(BOOL)up down:(BOOL)down
                          left:(BOOL)left right:(BOOL)right
                        stickX:(double)stickX stickY:(double)stickY
                        rightX:(double)rightX rightY:(double)rightY;
@end

NS_ASSUME_NONNULL_END
