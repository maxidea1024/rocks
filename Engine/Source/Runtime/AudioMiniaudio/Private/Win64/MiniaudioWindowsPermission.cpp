#include "../MiniaudioCapturePermission.h"

#include <Platform/Atomics.h>

// Windows 마이크 권한이다(Docs/Design/AudioSystem 3.57.45.7절). 데스크톱 앱에는 런타임 권한 창이
// 없다. OS 개인정보 설정(설정 > 개인 정보 및 보안 > 마이크)이 막으면 WASAPI 열기가 접근 거부를
// 받는다. 그래서 상태는 낙관값(처음 Granted)이고 열기 결과로 고친다. 열기는 늘 다시 시도한다.
namespace rocks::audio::miniaudio_support {

namespace {

platform::Atomic<uint32> windowsMicrophoneState{
    static_cast<uint32>(AudioCapturePermission::Granted)};

AudioCapturePermission QueryWindowsMicrophone(void*) noexcept {
    return static_cast<AudioCapturePermission>(
        windowsMicrophoneState.Load<platform::MemoryOrder::Acquire>());
}

// 창이 없으므로 상태를 바꾸지 않고 곧바로 성공이다(설정 화면을 여는 것은 게임 몫이다).
Result<void> RequestWindowsMicrophone(void*) noexcept {
    return Result<void>::Success();
}

} // namespace

AudioCapturePermissionApi PlatformCapturePermission() noexcept {
    AudioCapturePermissionApi api;
    api.query = &QueryWindowsMicrophone;
    api.request = &RequestWindowsMicrophone;
    api.runtimePrompt = false;
    return api;
}

void NoteCaptureOpenResult(ErrorCode result) noexcept {
    if (result == ErrorCode::PermissionDenied) {
        const uint32 previous =
            windowsMicrophoneState.Exchange<platform::MemoryOrder::AcquireRelease>(
                static_cast<uint32>(AudioCapturePermission::Denied));
        if (previous != static_cast<uint32>(AudioCapturePermission::Denied)) {
            Log::Warning(LogMiniaudioCapture,
                         "Windows denied microphone access; allow it in Settings > Privacy & "
                         "security > Microphone (\"Let desktop apps access your microphone\")");
        }
    } else if (result == ErrorCode::None) {
        windowsMicrophoneState.Store<platform::MemoryOrder::Release>(
            static_cast<uint32>(AudioCapturePermission::Granted));
    }
}

} // namespace rocks::audio::miniaudio_support
