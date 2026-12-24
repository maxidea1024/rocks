#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

// iOS 오디오 세션이다(Docs/Design/AudioSystem 3.62.7절). 범주는 앱에 하나라 출력과 capture의
// backend가 함께 쓴다. 구현은 Private/IOS와 Private/NoAudioSession(그 밖의 플랫폼 — 하는 일 없이
// 성공)에 하나씩 있고 Build.cs가 하나만 빌드한다. 함수는 어느 스레드에서든 부른다.
//
// 사용 예(backend의 Open부터 Close까지):
//   if (auto acquired = AcquireAudioSession(AudioSessionUse::Output); !acquired) { ... }
//   const uint32 epoch = AudioSessionEpoch();
//   ... ma_device_init, 멈췄다 다시 시작하기 전마다 ActivateAudioSession() ...
//   if (AudioSessionEpoch() != epoch) { ... 장치를 새로 연다 ... }
//   ReleaseAudioSession(AudioSessionUse::Output);      // ma_device_uninit 뒤
namespace rocks::audio::miniaudio_support {

enum class AudioSessionUse : uint8 {
    Output,
    Capture
};

// 쓰는 수를 하나 더하고, 그에 맞는 범주로 바꾸고, 세션을 활성으로 한다. 오류면 수를 더하지 않는다.
// 오류: 인터럽션 중이거나 다른 앱이 소리를 쥠 Busy, 입력 장치 없음(Capture) NotFound, 범주를 바꾸지
// 못함 Unsupported.
Result<void> AcquireAudioSession(AudioSessionUse use) noexcept;
// 성공한 Acquire마다 한 번 부른다. 마지막 Capture를 놓으면 재생만 하는 범주로 돌아간다.
void ReleaseAudioSession(AudioSessionUse use) noexcept;

// 세션을 다시 활성으로 한다. 뒤로 간 앱의 세션은 OS가 끄므로 장치를 시작하기 전마다 부른다. 오류:
// AcquireAudioSession과 같다.
Result<void> ActivateAudioSession() noexcept;

// 인터럽션이 시작하거나 OS의 오디오 서버가 다시 시작할 때마다 바뀐다. 그 전에 연 장치는 모두 못
// 쓴다. OS가 이미 멈췄으므로 ma_device_stop을 부르지 않는다(멈춤 알림을 끝없이 기다릴 수 있다).
uint32 AudioSessionEpoch() noexcept;

// 소리가 나가는 길이 바뀔 때마다 바뀐다(헤드폰을 꽂음 등). 열린 출력은 새 길에 맞춰 다시 연다.
uint32 AudioSessionRouteChanges() noexcept;

// 입력 장치가 세션에 매인 플랫폼인지다(iOS). 연 capture가 있을 때만 목록에 나온다.
bool AudioSessionOwnsInput() noexcept;

} // namespace rocks::audio::miniaudio_support
