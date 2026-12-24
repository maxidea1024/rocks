#include "../MiniaudioSession.h"

// 앱 오디오 세션이 없는 플랫폼이다. 장치마다 따로 연다.
namespace rocks::audio::miniaudio_support {

Result<void> AcquireAudioSession(AudioSessionUse use) noexcept {
    (void)use;
    return Result<void>::Success();
}

void ReleaseAudioSession(AudioSessionUse use) noexcept {
    (void)use;
}

Result<void> ActivateAudioSession() noexcept {
    return Result<void>::Success();
}

uint32 AudioSessionEpoch() noexcept {
    return 0;
}

uint32 AudioSessionRouteChanges() noexcept {
    return 0;
}

bool AudioSessionOwnsInput() noexcept {
    return false;
}

} // namespace rocks::audio::miniaudio_support
