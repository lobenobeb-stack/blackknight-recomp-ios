// Non-Apple stubs (milestone 4 audit fix): the headers promise nullptr
// off Apple; previously the symbols were simply undefined at link.
#if !defined(__APPLE__)
#include "audio/audio_out_ios.h"
#include "gx/metal_renderer.h"
namespace bkr {
IVideoBackend* CreateMetalRenderer() { return nullptr; }
IAudioOut* CreateIosAudioOut() { return nullptr; }
}  // namespace bkr
#endif
