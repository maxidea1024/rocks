#pragma once

#include <Audio/AudioCapture.h>
#include <Audio/AudioOutputDevice.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <EngineAudio/AudioRunTraits.h>

// 호스트가 고르는 오디오 엔진 실행 방식이다(Docs/Design/AudioSystem 3.35.9절). HostServices에
// 선택으로 등록한다. 없으면 실장치·스레드 기본값이다. 시험은 Inline 제어 + Manual render + Null
// Manual로 결정적으로 돈다.
//
// 사용 예(시험):
//   AudioEngineHostOptions options;
//   options.controlMode = AudioControlMode::Inline;
//   options.renderMode = audio::AudioRenderMode::Manual;
//   options.nullMode = audio::NullAudioOutputMode::Manual;
//   options.useBackend = false;
//   (void)modules.Services().Register(options);   // 엔진 Initialize 전, 엔진 종료 뒤 Unregister
namespace rocks {

// 제어 pipe를 어디서 돌릴지다.
enum class AudioControlMode : uint8 {
    // 전용 스레드(AudioControl).
    Thread,
    // 프레임 끝을 부른 스레드에서 바로(시험).
    Inline
};

struct AudioEngineHostOptions {
    AudioControlMode controlMode = AudioControlMode::Thread;
    audio::AudioRenderMode renderMode = audio::AudioRenderMode::Thread;
    audio::NullAudioOutputMode nullMode = audio::NullAudioOutputMode::Timer;
    // false면 backend registry를 보지 않고 Null로 연다.
    bool useBackend = true;
    // 있으면 실행 판정(CurrentAudioRunTraits) 대신 쓴다.
    Optional<AudioRunTraits> traits;
    // 시험: AudioRT 명령 링 칸 수다(2의 거듭제곱 — 0이면 기본). 링 포화(Deferred)를 재현할 때만
    // 줄인다.
    uint32 commandCapacity = 0;
    // 시험: 스트림 디코드 슬롯 수다(0이면 audio.stream.maxstreams·기본). 슬롯 부족(VoiceLimit)을
    // 재현할 때만 줄인다.
    uint32 streamSlots = 0;
    // 시험: Null 출력이 장치 기본 채널 요청에 돌려줄 장치 칸 수·위치다(장치 마스크 흉내 — 3.50.3절,
    // 0이면 믹서 기본 레이아웃).
    uint32 nullDeviceChannels = 0;
    // 시험: 있으면 HostServices 등록부 대신 이것으로 backend를 만든다(useBackend가 참일 때 — 장치
    // 교체 시험의 가짜 backend, 3.50.8절).
    audio::AudioOutputBackendFactory backendFactory = nullptr;
    audio::AudioChannel nullDevicePositions[audio::MaxDeviceChannels] = {};
    // 시험: 있으면 HostServices 등록부 대신 이 오디오 포커스 기능을 쓴다(3.62.6절).
    audio::AudioFocusApi focus;
    // 시험: 제어 쪽이 묶음을 처리하기 직전에 부른다(제어 스레드). 이벤트 gate로 제어 쪽을 멈춰 묶음
    // 부족(deferredFrames)을 재현한다. 보통은 nullptr이다.
    void (*beforeControlBatch)(void* context) noexcept = nullptr;
    void* beforeControlBatchContext = nullptr;
    // 시험: 있으면 HostServices 등록부 대신 이것으로 마이크 입력 backend·권한을 쓴다(3.57.45.6절 —
    // Null capture). 엔진보다 오래 살아야 한다.
    const audio::AudioCaptureBackendRegistry* captureRegistry = nullptr;
    // SoundGraph Wave Writer 파일 폴더다(3.57.44절 f7f — 비면 Saved/AudioCaptures, 엔진이 장치를
    // 만들 때 복사한다).
    StringView graphCaptureDirectory{};
};

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::AudioEngineHostOptions, ROCKS_ENGINEAUDIO_API)
