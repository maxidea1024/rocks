#pragma once

#include <Audio/AudioCapture.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

// miniaudio 저수준 장치 API 위의 마이크 입력 backend와 플랫폼 권한 API다(Docs/Design/AudioSystem
// 3.57.45.7절). 공개 헤더에는 miniaudio 타입을 두지 않는다. 이 모듈의 수명 객체가 호스트의
// AudioCaptureBackendRegistry 서비스에 factory와 권한 API를 넣는다(출력과 같은 규칙).
//
// 사용 예(호스트):
//   AudioCaptureBackendRegistry registry;
//   (void)modules.Services().Register(registry);   // 모듈 시작 전에
//   (void)modules.StartEngineGroup();   // Startup이 factory·권한을 넣는다
//   auto backend = registry.Factory().Create(allocator);
//   auto stream = AudioCaptureStream::TryOpen(request, Move(backend.Value()),
//                                             registry.Permission(), {}, allocator);
namespace rocks::audio {

// CreateMiniaudioCapture 선택이다.
struct MiniaudioCaptureOptions {
    // 장치 대신 miniaudio null backend(wall-clock 타이머 스레드가 무음을 넘긴다)를 연다. 장치 없는
    // 시험용이다. 권한 상태에 반영하지 않는다.
    bool nullBackend = false;
};

// 마이크 입력 backend 하나를 만든다(장치는 Open에서 연다). allocator는 backend 객체와 miniaudio의
// context·device 할당에 쓰고 backend보다 오래 살아야 한다.
//
// backend 동작(3.57.45.7절):
// - Open: capture 목록을 먼저 본다. 비었거나 request.device가 없으면 NotFound다. 그다음
//   Float32·요청 채널·요청 rate(0이면 장치 기본)·주기로 연다. 오류는 OS 접근 거부 PermissionDenied,
//   점유 Busy, 할당 실패 OutOfMemory, 그 밖 Unsupported이고 ma_result를 LastNativeError로 남긴다.
//   voiceProcessing이면 Android 입력 preset이 음성 통화(에코 제거), 아니면 음성 인식(가공
//   최소)이다.
// - iOS: 연 동안 앱의 오디오 세션이 PlayAndRecord로 바뀐다(3.62.7절). 이 범주는 무음 스위치를
//   따르지 않는다. 소리가 나가는 길이 달라지면 출력 장치도 교체된다. 전화 같은 인터럽션이 오면
//   장치를 잃으므로, 끝난 뒤(AudioFocusGained) 다시 연다. 인터럽션 중의 Open은 Busy다. 입력 장치는
//   연 capture가 있을 때만 EnumerateDevices에 나오므로 처음에는 기본 장치로 연다.
// - Stop은 돌아오면 콜백이 없다(gate 장벽). Close는 Stop을 포함한다.
// - Name은 Open 뒤 실제 OS backend 이름(예: "WASAPI")이고, 그 전에는 "miniaudio"다.
ROCKS_AUDIOMINIAUDIO_API Result<UniquePtr<AudioCaptureBackend>>
CreateMiniaudioCapture(Allocator& allocator, const MiniaudioCaptureOptions& options = {}) noexcept;

// 이 플랫폼의 마이크 권한 API다(3.57.45.7절).
// - Windows: 런타임 창이 없다(runtimePrompt 거짓). 처음엔 Granted이고, 장치 열기가 OS 접근 거부를
//   받으면 Denied(Warning — 설정 위치 안내), 다시 열기에 성공하면 Granted다. request는 곧바로
//   성공이다.
// - Android: RECORD_AUDIO 런타임 권한이다(창은 UI 스레드에서 띄우고, 답은 액티비티 pause·resume으로
//   판정한다). manifest 선언이 없으면 Denied다(AndroidPackage.Microphone).
// - macOS·iOS: AVCaptureDevice 권한이다. 번들에 NSMicrophoneUsageDescription이 없으면 요청하지 않고
//   Denied다.
ROCKS_AUDIOMINIAUDIO_API AudioCapturePermissionApi MiniaudioCapturePermission() noexcept;

// registry에 factory가 없으면 장치 capture factory와 MiniaudioCapturePermission을 넣고 true다. 다른
// factory가 이미 있으면 그대로 두고 false다(호스트가 고른 backend를 존중한다).
ROCKS_AUDIOMINIAUDIO_API bool
RegisterMiniaudioCapture(AudioCaptureBackendRegistry& registry) noexcept;

// registry의 factory가 이 모듈 것일 때만 factory와 권한 API를 지운다.
ROCKS_AUDIOMINIAUDIO_API void
UnregisterMiniaudioCapture(AudioCaptureBackendRegistry& registry) noexcept;

} // namespace rocks::audio
