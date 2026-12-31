// Objective-C bridge from SwiftUI shell to the C++ runtime (milestone 4).
// Proves the runtime actually links into the app and runs on device:
// guest-memory round-trip, MSL TEV emission, empty dispatch table.
#import <Foundation/Foundation.h>

@interface BKRBridge : NSObject
+ (NSString *)statusSummary;
+ (BOOL)runtimeSelfTest;
@end
