#include "../MiniaudioAudioFocus.h"

// 오디오 포커스가 없는 플랫폼이다. 앱마다 소리를 내고 OS가 섞는다.
namespace rocks::audio::miniaudio_support {

AudioFocusApi PlatformAudioFocus() noexcept {
    return AudioFocusApi{};
}

} // namespace rocks::audio::miniaudio_support
