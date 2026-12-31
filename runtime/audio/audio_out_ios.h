// AVAudioEngine output backend factory (milestone 4). GPL-2.0-only.
// Implemented in audio_out_ios.mm on Apple platforms; nullptr elsewhere.
#pragma once
#include "audio_out.h"
namespace bkr {
IAudioOut* CreateIosAudioOut();
}  // namespace bkr
