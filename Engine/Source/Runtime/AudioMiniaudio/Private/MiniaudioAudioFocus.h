#pragma once

#include <Audio/AudioOutput.h>

// 이 플랫폼의 오디오 포커스 기능이다(Docs/Design/AudioSystem 3.62.6절). 구현은 Private/Android,
// Private/IOS(오디오 세션의 범주 — 3.62.7절), Private/NoAudioFocus(그 밖의 플랫폼 — 빈 값)에 하나씩
// 있고 Build.cs가 하나만 빌드한다.
namespace rocks::audio::miniaudio_support {

AudioFocusApi PlatformAudioFocus() noexcept;

} // namespace rocks::audio::miniaudio_support
