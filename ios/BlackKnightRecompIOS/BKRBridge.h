// Objective-C bridge from SwiftUI shell to the C++ runtime (m4, play
// session m28). Self-test proves the runtime links/runs on device;
// play methods own the RuntimeSession (Metal video, AVAudioEngine
// audio, merged touch/GameController input, save container) and
// report the honest boot stage -- placeholder builds refuse guest
// execution, they never fake gameplay. No ISO importer anywhere.
#import <Foundation/Foundation.h>

@interface BKRBridge : NSObject
+ (NSString *)statusSummary;
+ (BOOL)runtimeSelfTest;
// Play session (m28). configurePlay stores launcher settings;
// attachLayer hands the MTKView CAMetalLayer to the Metal renderer
// and attempts session start; playStatusSummary is the honest stage.
+ (void)configurePlayWithScale:(NSInteger)scale native60:(BOOL)native60;
+ (NSString *)attachLayer:(id)layer;
+ (NSString *)playStatusSummary;
+ (NSString *)playDetailSummary;
+ (BOOL)tickPlayFrame;
+ (void)stopPlay;
+ (void)setTouchA:(BOOL)a b:(BOOL)b x:(BOOL)x y:(BOOL)y
            swing:(BOOL)swing guard:(BOOL)guard
           stickX:(double)stickX stickY:(double)stickY;
+ (void)setControllerConnected:(BOOL)connected a:(BOOL)a b:(BOOL)b
                             x:(BOOL)x y:(BOOL)y
                  leftShoulder:(BOOL)leftShoulder
                 rightShoulder:(BOOL)rightShoulder
                        stickX:(double)stickX stickY:(double)stickY
                        rightX:(double)rightX rightY:(double)rightY;
@end
