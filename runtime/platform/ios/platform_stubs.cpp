// Host stubs (milestone 4 audit fix): the headers promise nullptr
// off iOS; previously the symbols were simply undefined at link.
// - Non-Apple (Linux/Windows host tests): stub video + audio.
// - macOS host (Codemagic ctest): Metal renderer is real (Metal and
//   CAMetalLayer exist on macOS), but AVAudioSession is
//   API_UNAVAILABLE(macos), so stub only CreateIosAudioOut; CMake
//   excludes audio_out_ios.mm from the macOS host build.
// - iOS app target: empty TU (real metal_renderer.mm +
//   audio_out_ios.mm are linked; stubbing here would duplicate).
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if !defined(__APPLE__) || !TARGET_OS_IOS
#include "audio/audio_out_ios.h"
#if !defined(__APPLE__)
#include "gx/metal_renderer.h"
#endif
namespace bkr {
#if !defined(__APPLE__)
IVideoBackend* CreateMetalRenderer() { return nullptr; }
#endif
IAudioOut* CreateIosAudioOut() { return nullptr; }
}  // namespace bkr
#endif
