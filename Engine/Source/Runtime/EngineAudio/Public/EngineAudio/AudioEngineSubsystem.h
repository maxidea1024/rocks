#pragma once

#include <Audio/AudioCaptureStream.h>
#include <Audio/AudioDecoder.h>
#include <Audio/AudioOutputDevice.h>
#include <Audio/AudioStreamService.h>
#include <AudioAssets/SoundClip.h>
#include <EngineAudio/AudioAttenuation.h>
#include <AudioAssets/Modulation/ControlMixData.h>
#include <EngineAudio/AudioBeatClock.h>
#include <EngineAudio/AudioModulation.h>
#include <EngineAudio/AudioOcclusionQuery.h>
#include <AudioAssets/MixBusData.h>
#include <AudioAssets/MixSnapshotData.h>
#include <AudioAssets/ReverbPreset.h>
#include <EngineAudio/ReverbZone.h>
#include <AudioAssets/SoundCategory.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Containers/BoundedSpscQueue.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/TypeKey.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Engine/Engine.h>
#include <EngineAudio/AudioControlStats.h>
#include <EngineAudio/AudioEngineHostOptions.h>
#include <EngineAudio/AudioInspection.h>
#include <EngineAudio/AudioListenerPlace.h>
#include <EngineAudio/AudioPlayback.h>
#include <EngineAudio/AudioRunTraits.h>
#include <EngineAudio/AudioVisualization.h>
#include <EngineAudio/SignalBusListener.h>
#include <EngineAudio/SoundGraphArgument.h>
#include <AudioAssets/SoundSourceRef.h>
#include <SoundGraph/SoundGraphParameterValue.h>
#include <SoundGraph/SoundGraphProbes.h>
#include <SoundGraph/SoundGraphProgram.h>

// 엔진에 오디오 장치를 붙이는 Subsystem이다(Docs/Design/AudioSystem 3.8·3.35절, UE FAudioDevice·
// FAudioDeviceManager의 엔진 쪽 대응). 장치(실 backend 또는 Null)와 제어 pipe(AudioControl lane)를
// 가지고, 게임 스레드의 재생 요청을 묶음으로 모아 프레임 끝에 제어 쪽에 넘기며, 결과를 다음 프레임
// 시작에 전달한다.
//
// 사용 예(게임 실행 파일):
//   const EngineSubsystemType subsystems[] = {AudioEngineSubsystemType()};
//   config.subsystems = subsystems;
//   ...
//   auto* audio = engine.GetSubsystem<AudioEngineSubsystem>();
//   auto played = audio->Play2D(clickSound);   // 엔진 소유 2D 재생
//
// 스레드: 공개 함수는 모두 게임 스레드에서 부른다.
namespace rocks::engine_audio_detail {

// 박자 시계 제어 명령 종류다(정의는 Private/AudioBeatScheduler.h — 불투명 선언).
enum class BeatControlCommandType : uint8;
// 모듈레이션 제어 명령이다(정의는 Private/AudioModulationTypes.h — 불투명 선언).
struct ModulationCommand;
enum class BeatQuantizedKind : uint8;

} // namespace rocks::engine_audio_detail

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

class AssetLease;
class AssetManager;
class EngineAssetsSubsystem;
class AudioChunkCache;
class AudioDeviceContext;
class Package;
class SubtitleObserver;
class WaveTableBank;
struct AudioCaptureBuffer;
struct ControlBatch;
struct ControlCommand;
struct OcclusionRequest;

// SoundGraph 출력 감시 값이다(Docs/Design/AudioSystem 3.57.44절 f7a1b — GraphOutputWatchValue).
struct GraphOutputReading {
    // 마지막 값이다(형식은 값 출력 형식 — Trigger 출력은 값 없는 Trigger, hasValue가 거짓이면 그
    // 형식 기본값).
    soundgraph::SoundValue value;
    // 그래프가 이 출력을 한 블록이라도 썼다.
    bool hasValue = false;
    // 이번 프레임 OnFrameBegin이 받은 묶음들의 trigger 수다(Trigger 출력).
    uint32 triggers = 0;
    // 재생이 끝나거나 그래프 교체로 출력이 사라지면 거짓이다(마지막 값은 남는다).
    bool active = true;
};

// 진단·시험용 계수다.
struct AudioEngineStats {
    // 빈 묶음이 없어 보내지 못한 프레임 수(제어 쪽 밀림 — 명령은 다음 프레임에 함께 간다).
    uint64 deferredFrames = 0;
    // lane Post가 실패한 수(할당 실패 — 묶음은 다음 프레임에 다시 보낸다).
    uint64 postFailures = 0;
    // 보낸 묶음 수와 돌려받은 묶음 수.
    uint64 submittedBatches = 0;
    uint64 returnedBatches = 0;
    // 같은 묶음 안의 SetParameter를 앞 명령에 합친 수(3.35.5절).
    uint64 mergedParameters = 0;
    // 지금 살아 있는 재생 handle 수.
    uint32 livePlaybacks = 0;
    // 엔진이 연 마이크 입력 중 아직 열린(Closed가 아닌) 수(3.57.45.6절).
    uint32 captureStreams = 0;
};

// 엔진이 지키는 마이크 입력 stream 상한이다(3.57.45.6절).
inline constexpr uint32 MaxCaptureStreams = 8;

class ROCKS_ENGINEAUDIO_API AudioEngineSubsystem final : public EngineSubsystem {
public:
    explicit AudioEngineSubsystem(Allocator& allocator) noexcept;
    AudioEngineSubsystem(const AudioEngineSubsystem&) = delete;
    AudioEngineSubsystem& operator=(const AudioEngineSubsystem&) = delete;
    ~AudioEngineSubsystem() override;

    // 실행 판정 → 장치 열기(실패는 Null) → lane 시작(3.35.9절). 실패: 할당 실패, lane 시작 실패.
    // 실패하면 만든 것을 되돌린다. 엔진에 설정 문맥(Settings)이 있으면 그 문맥에
    // RegisterEngineAudioSettings가 되어 있어야 한다(모듈 RegisterSettings — 없으면 CVar 읽기가
    // Fatal이다). 설정 문맥이 없으면 기본값을 쓴다.
    Result<void> Initialize(Engine& engine) noexcept override;
    // 돌려받은 묶음의 결과를 전달하고 Ignored 재생을 끝낸다.
    void OnFrameBegin(Engine& engine) noexcept override;
    // 마스터 gain을 붙여 이번 프레임 묶음을 제어 쪽에 보낸다.
    void OnFrameEnd(Engine& engine) noexcept override;
    // 앱이 뒤로 가면 출력 장치와 마이크를 멈추고 돌아오면 다시 시작한다(3.62.5절). 재생과 박자
    // 시계는 멈춘 자리에서 이어진다. 그동안 부른 재생 명령은 쌓였다가 돌아온 첫 프레임에 간다.
    void OnAppLifecycleEvent(Engine& engine, platform::AppLifecycleEvent event) noexcept override;
    // 새 재생을 닫는다(ShuttingDown).
    void BeginShutdown(Engine& engine) noexcept override;
    // 제어 pipe drain → stop-all → 꼬리 대기(상한 ShutdownDrainTimeoutMs) → 장치 Close → 참조 해제.
    // 실패하지 않는다(3.35.9절 — 수명 장벽은 backend Stop과 AudioRT join이다).
    Result<void> CompleteInFlightWork(Engine& engine) noexcept override;
    // CompleteInFlightWork를 거치지 않았으면(엔진 초기화 실패 정리) 같은 drain을 먼저 한다.
    void Deinitialize(Engine& engine) noexcept override;

    // 엔진 소유 2D 재생이다(World 교체를 넘는다 — 세션 음악·UI). 오류: 빈 사운드·범위 밖
    // 옵션(InvalidArgument), 재생 테이블 가득(CapacityExceeded), BeginShutdown 뒤(ShuttingDown),
    // 할당 실패. 장치가 없으면 Ignored handle이다.
    Result<PlaybackHandle> Play2D(const SoundSourceRef& sound, PlayOptions options = {}) noexcept;

    // 재생을 멈춘다(fadeFrames 동안 줄인 뒤 Ended(Stopped)). 낡은 handle은 아무 일도 하지 않는다.
    // 효과 체인이 꼬리를 남기는 소리(playTails)는 메아리를 다 낸 뒤 끝난다. 다시 부르면 메아리도
    // 자른다.
    // 오류: 무효 handle(generation 0)은 InvalidArgument.
    Result<void> Stop(PlaybackHandle handle,
                      uint32 fadeFrames = audio::DefaultStopFadeFrames) noexcept;

    // volume([0, MaxVoiceGain])·pitch([MinPitch, MaxPitch]) 배수를 rampFrames 동안 바꾼다. 낡은
    // handle은 아무 일도 하지 않는다. 오류: 무효 handle·범위 밖·비유한 값은 InvalidArgument.
    Result<void> SetParameter(PlaybackHandle handle, PlaybackParameter parameter, float value,
                              uint32 rampFrames = audio::DefaultParamRampFrames) noexcept;

    PlaybackStatus Status(PlaybackHandle handle) const noexcept;

    // 재생별 일시정지다(UE UAudioComponent::SetPaused → FAudioDevice::PauseActiveSound — 3.58절).
    // scene 일시정지(SetScenePaused)와 OR이고, UI 재생도 멈춘다. 멈추면 소리(64 frame fade)와
    // 시계(fade·ramp·재생 위치)가 멈추고, 풀면 멈춘 곳에서 이어진다. 멈춘 채 Stop하면 꼬리 없이
    // 끝난다. 같은 값이면 할 일이 없다. 낡은 handle·Ignored·끝난 재생은 아무 일도 하지 않는다.
    // 예: 대화 창이 열린 동안 배경 loop만 멈춘다 — SetPlaybackPaused(loop, true), 닫을 때 false.
    // 오류: 무효 handle(generation 0)은 InvalidArgument.
    Result<void> SetPlaybackPaused(PlaybackHandle handle, bool paused) noexcept;
    // SetPlaybackPaused·PlayOptions::startPaused로 요청한 값이다(scene 일시정지는 들어가지 않는다
    // — UE bIsPaused). 낡은 handle·끝난 재생은 거짓이다.
    bool IsPlaybackPaused(PlaybackHandle handle) const noexcept;

    // 재생 중인 소리의 감쇠를 바꾼다(UE UAudioComponent::AdjustAttenuation — 3.63.5절). 빈 참조면
    // 사운드의 감쇠로 돌아간다. 2D 재생과 감쇠 없이 시작한 재생은 바꾸지 않고, 돌아갈 감쇠가
    // 사운드에 없으면 지금 값을 그대로 쓴다. 공간화 방법(Panning·Plugin)은 다음에 voice를 얻을 때
    // 바뀐다. 낡은 handle은 아무 일도 하지 않는다. 오류: 무효 handle·범위 밖 값은 InvalidArgument,
    // 할당 실패.
    Result<void> SetPlaybackAttenuation(PlaybackHandle handle,
                                        SoundAttenuationRef attenuation) noexcept;

    // 재생의 크기를 fade.seconds 동안 지금 값에서 fade.level로 바꾼다(UE
    // UAudioComponent::AdjustVolume — 3.63.7절). volume 배수와 따로 곱한다. level이 0이면 다 내린
    // 뒤 Ended(Stopped)로 끝난다. 이미 끝내기로 한 재생은 크기를 올려도 정해진 시각에 끝난다. 낡은
    // handle·정지 중인 재생은 아무 일도 하지 않는다. 효과의 꼬리만 남은 재생은 정지한 뒤에도 그
    // 크기를 바꾼다. 오류: 무효 handle·범위 밖 값은 InvalidArgument, 할당 실패.
    Result<void> AdjustPlaybackVolume(PlaybackHandle handle, const PlayFade& fade) noexcept;
    // fade.level까지 내린 뒤 Ended(Stopped)로 끝낸다(UE FadeOut). level이 지금 목표보다 작지 않으면
    // 아무 일도 하지 않는다. 앞선 페이드가 더 일찍 끝내기로 했으면 그 시각에 끝난다. 나머지는
    // AdjustPlaybackVolume과 같다. 예: FadeOutPlayback(music, PlayFade{1.5f, 0.0f}).
    Result<void> FadeOutPlayback(PlaybackHandle handle, const PlayFade& fade) noexcept;

    // handle이 지금 그 scene 소유의 살아 있는 재생인지다(World 쪽 Stop·SetParameter·Status가 다른
    // World·엔진 소유 재생을 건드리지 않게 확인한다).
    bool IsPlaybackInScene(PlaybackHandle handle, AudioSceneId scene) const noexcept;

    // --- World 연결(AudioWorldSubsystem이 부른다 — 3.35.7절) ---

    // World 하나의 scene을 잡는다. 테이블이 차면 무효 id다(그 World 재생은 모두 Ignored).
    AudioSceneId RegisterScene() noexcept;

    // scene을 놓는다(멱등, 낡은 id는 아무 일도 하지 않는다). 그 scene 재생은 SceneRemoved로 끝나고,
    // 결과 콜백은 이 자리에서 비워져 더 불리지 않으며 Status는 바로 Finished다(파괴된 World를 잡은
    // 콜백이 뒤에 불리지 않게 — 3.35.4절). 그 scene의 emitter도 모두 놓는다.
    void UnregisterScene(AudioSceneId scene) noexcept;

    // scene 리스너다(UE 좌표·cm). 부르지 않으면 원점·항등 회전이다. 낡은 id는 무시한다.
    void SetSceneListener(AudioSceneId scene, const Vec3d& position,
                          const Quatd& rotation) noexcept;
    // 거리를 잴 자리다(cm — 3.64.5절). 비면 리스너 위치에서 잰다. 거리 감쇠, 공기 흡수, 거리로
    // 정하는 send, 우선순위, 가청 판정, 동시 발음 거리가 이 자리를 쓴다. 방향, focus, 벌림, 차폐,
    // 리버브 영역은 늘 리스너다. 낡은 id와 비유한 값은 무시한다.
    void SetSceneListenerAttenuation(AudioSceneId scene, const Optional<Vec3d>& position) noexcept;
    // scene에 지금 넣어 둔 리스너다(다음 프레임 끝에 제어 쪽으로 간다). 낡은 id면 기본값이다.
    AudioListenerPlace SceneListener(AudioSceneId scene) const noexcept;

    // scene 일시정지다(3.44.1절 — UE SetGamePaused의 오디오 쪽). 실효값은 이 값 OR World 값(World의
    // pause, 디버그 단일 스텝 frame은 아님)이다. 일시정지된 scene의 UI 아닌 재생(PlayOptions
    // isUiSound·분류 UI 마커가 아닌 재생 — 정지 중 포함)은 소리와 시계(fade·ramp·재생 위치)가
    // 멈추고, 풀면 멈춘 곳에서 이어진다. 다음 프레임 끝 묶음에 실린다. 예: 일시정지 메뉴를 열 때
    // SetScenePaused(scene, true), 닫을 때 false. 오류: 죽은·무효 scene과 엔진 scene은
    // InvalidArgument.
    Result<void> SetScenePaused(AudioSceneId scene, bool paused) noexcept;
    // SetScenePaused로 요청한 값이다(World pause는 들어가지 않는다). 낡은 id는 거짓이다.
    bool IsScenePaused(AudioSceneId scene) const noexcept;

    // 부착 재생의 위치·회전 소스를 잡는다(회전은 상자·캡슐·원뿔 감쇠의 축 — 3.42.2절, UE component
    // 회전). 오류: 죽은·무효 scene, 비유한 위치, 0 quaternion은 InvalidArgument, 테이블
    // 가득(MaxAudioEmitters)은 CapacityExceeded.
    Result<AudioEmitterId> RegisterEmitter(AudioSceneId scene, const Vec3d& position,
                                           const Quatd& rotation = Quatd::Identity()) noexcept;

    // emitter 위치·회전을 바꾼다(다음 프레임 끝 묶음에 실린다). 낡은 id·비유한 위치·0 quaternion은
    // 무시한다.
    void UpdateEmitter(AudioEmitterId emitter, const Vec3d& position,
                       const Quatd& rotation = Quatd::Identity()) noexcept;

    // 장치 전체 focus 배수다(UE FAudioDevice::SetGlobalFocusSettings — AudioDevice.cpp:7578–7589,
    // 3.42.5절). 다음 프레임 끝 묶음부터 쓰인다. 칸이 음수·비유한이면 InvalidArgument다.
    Result<void> SetGlobalFocusSettings(const GlobalFocusSettings& settings) noexcept;

    // 버스(Docs/Design/AudioSystem 3.45.9절)다. 다음 프레임 끝 묶음에 실린다.
    // - SetMasterBus: Master의 값(볼륨·wet·dry)을 정한다(UE UAudioSettings::MasterSubmix). 빈 ref면
    //   엔진 내장 Master다. 부모가 있는 버스는 InvalidArgument다. 이 키를 가리키는 버스·send는
    //   Master로 간다.
    // - SetBaseDefaultBus: 버스를 정하지 않은 재생의 기본 버스다(UE BaseDefaultSubmix). 그 뒤에
    //   voice를 받는 재생부터 쓴다. 빈 ref면 Master다.
    // - SetBusOutputVolume·SetBusWetLevel·SetBusDryLevel: 선형 실행 배수(≥ 0, UE
    //   SetSubmixOutputVolume 등)다. 버스가 아직 없어도 키로 남는다. 빈 ref·음수·비유한은
    //   InvalidArgument, 배수 테이블(MaxBusModifiers)이 차면 CapacityExceeded다.
    // - SetBusSend: 재생 단위 send(UE UAudioComponent::SetSubmixSend)다. 같은 버스가 사운드 send에
    //   있으면 level만 바꾸고, 없으면 덧붙인다. 끝난 재생은 아무 일도 하지 않는다(Stop과 같다).
    // 오류: 사슬 검사 실패(ValidateMixBusChain).
    Result<void> SetMasterBus(MixBusRef bus) noexcept;
    Result<void> SetBaseDefaultBus(MixBusRef bus) noexcept;
    Result<void> SetBusOutputVolume(const MixBusRef& bus, float volume) noexcept;
    Result<void> SetBusWetLevel(const MixBusRef& bus, float level) noexcept;
    Result<void> SetBusDryLevel(const MixBusRef& bus, float level) noexcept;
    Result<void> SetBusSend(PlaybackHandle handle, const MixBusRef& bus, float level) noexcept;

    // SoundGraph 재생 파라미터다(3.57.6절 — UE SetFloatParameter·SetIntParameter·SetBoolParameter·
    // SetTimeParameter(초)·ExecuteTriggerParameter). name은 그래프 입력 이름이다. 값은 블록 시작에
    // 적용되고(마지막 값만 의미), 재생이 voice를 받기 전에 낸 값·trigger도 첫 블록 전에 적용된다.
    // 그래프 재생이 아니거나 이름이 없거나 타입이 다르면 무시하고 계수 graphParameterUnknown과
    // 재생마다 한 번 Warning이다(UE도 무시). 끝난 재생은 아무 일도 하지 않는다. 오류: 잘못된
    // handle·비유한 값 InvalidArgument, 할당 실패.
    Result<void> SetFloatParameter(PlaybackHandle handle, StringView name, float value) noexcept;
    Result<void> SetIntParameter(PlaybackHandle handle, StringView name, int32 value) noexcept;
    Result<void> SetBoolParameter(PlaybackHandle handle, StringView name, bool value) noexcept;
    Result<void> SetTimeParameter(PlaybackHandle handle, StringView name, double seconds) noexcept;
    Result<void> TriggerParameter(PlaybackHandle handle, StringView name) noexcept;

    // Clip·String·배열 파라미터다(3.57.31절 — UE SetObjectParameter·SetStringParameter·
    // Set*ArrayParameter). 값은 여기서 복사해 소유자(SoundGraphParameterValue)로 보내고, 제어 쪽이
    // 재생이 끝날 때까지 쥔다(같은 내용은 다시 쓴다 — 재생마다 MaxGraphValueHolds를 넘으면 버리고
    // Warning·graphParameterDropped). 이름·타입 규칙은 값 파라미터와 같다. clip은 null이면 clip
    // 없음이고 PCM이나 압축 데이터가 있어야 한다(준비는 호출자 책임 — 3.57.34절). 오류:
    // 잘못된 handle·원소가 MaxSoundGraphArray 초과·비유한 수 InvalidArgument, 데이터가 없는 clip
    // NotReady, 할당 실패.
    Result<void> SetClipParameter(PlaybackHandle handle, StringView name,
                                  const SoundClip* clip) noexcept;
    Result<void> SetStringParameter(PlaybackHandle handle, StringView name,
                                    StringView text) noexcept;
    Result<void> SetFloatArrayParameter(PlaybackHandle handle, StringView name,
                                        Span<const float> values) noexcept;
    Result<void> SetIntArrayParameter(PlaybackHandle handle, StringView name,
                                      Span<const int32> values) noexcept;
    Result<void> SetBoolArrayParameter(PlaybackHandle handle, StringView name,
                                       Span<const bool> values) noexcept;
    Result<void> SetTimeArrayParameter(PlaybackHandle handle, StringView name,
                                       Span<const double> seconds) noexcept;
    Result<void> SetStringArrayParameter(PlaybackHandle handle, StringView name,
                                         Span<const StringView> texts) noexcept;
    Result<void> SetClipArrayParameter(PlaybackHandle handle, StringView name,
                                       Span<const SoundClip* const> clips) noexcept;

    // WaveTable·bank 파라미터다(3.57.47절 f10d3 — UE WaveTable 리터럴·SetObjectParameter(bank)).
    // WaveTable은 Float 표본(유한, MaxSoundGraphArray개 이하 — finalValue 0)이다. bank는 null이면
    // bank 없음이고 테이블이 올라와 있어야 한다(WaveTableBank::LoadTables·RebuildTables — 호출자
    // 책임). 이름·타입·보유 규칙은 배열 파라미터와 같다. 예:
    //   const float ramp[] = {0.0f, 0.5f, 1.0f};
    //   audio->SetWaveTableParameter(handle, "Table", Span<const float>(ramp));
    //   audio->SetWaveTableBankParameter(handle, "Bank", bank);
    // 오류: 잘못된 handle·표본·원소가 MaxSoundGraphArray 초과·비유한 표본 InvalidArgument, 테이블이
    // 올라오지 않은 bank NotReady, 할당 실패.
    Result<void> SetWaveTableParameter(PlaybackHandle handle, StringView name,
                                       Span<const float> samples) noexcept;
    Result<void> SetWaveTableBankParameter(PlaybackHandle handle, StringView name,
                                           const WaveTableBank* bank) noexcept;
    Result<void> SetWaveTableBankArrayParameter(PlaybackHandle handle, StringView name,
                                                Span<const WaveTableBank* const> banks) noexcept;

    // 만들어 둔 값을 보낸다(3.63.15절 — AudioComponent가 남겨 둔 파라미터). 이름·타입 규칙은 값
    // 파라미터와 같다. 오류: 잘못된 handle은 InvalidArgument, 할당 실패.
    Result<void> SetParameterValue(PlaybackHandle handle, StringView name,
                                   const SoundGraphArgument& argument) noexcept;

    // SoundGraph 재생 교체다(3.57.10절). 도는 재생의 그래프를 sound의 그래프로 바꾸고 fadeSeconds
    // 동안 옛·새 인스턴스를 교차 페이드한다(같은 voice — 옛 꼬리가 끊기지 않는다, 0이면 바로). 값
    // 파라미터는 같은 이름·타입이 새 그래프에 있으면 다시 적용하고 trigger는 다시 내지 않는다.
    // voice가 없는(가상·시작 전) 재생은 다음 인스턴스부터 새 그래프다. 다른 사운드 값(volume·감쇠
    // 등)은 그대로다. 끝난 재생은 아무 일도 하지 않는다. 제어 쪽에서 새 인스턴스를 만들지 못하면
    // 옛 그래프를 두고 Warning·graphReplaceFailures다. 오류: 앞 교체가 끝나지 않음 Busy
    // (IsReplacingGraph), 잘못된
    // handle· 그래프 재생이 아님·sound가 그래프가 아님·출력 채널이 다름·범위 밖 fade(음수·비유한·
    // MaxGraphReplaceFadeSeconds 초과) InvalidArgument, 할당 실패.
    //
    // mode가 KeepState면 바뀌지 않은 노드의 상태(재생 위치·위상·딜레이 꼬리)를 새 그래프로 잇고 On
    // Play를 다시 내지 않는다(3.60b절 — 편집기 미리듣기). 두 그래프 모두 편집용 컴파일이라 노드
    // 키가 있어야 하고, 없으면 InvalidArgument다. 예:
    //   audio->ReplaceGraph(handle, edited, 0.02f, soundgraph::SoundGraphReplaceMode::KeepState);
    Result<void> ReplaceGraph(PlaybackHandle handle, const SoundSourceRef& sound, float fadeSeconds,
                              soundgraph::SoundGraphReplaceMode mode =
                                  soundgraph::SoundGraphReplaceMode::Restart) noexcept;

    // 보낸 ReplaceGraph가 끝나지 않았는지다: 교차 페이드가 끝나거나 실패한 것을 다음 프레임이 알 때
    // 거짓이 된다. 재생이 일시정지면 페이드도 멈춰 참인 채다. 끝난 재생과 모르는 handle은 거짓이다.
    // 예(편집기 — 연속 편집은 마지막 것만 보낸다):
    //   if (!audio->IsReplacingGraph(handle)) { (void)audio->ReplaceGraph(handle, latest, 0.02f); }
    bool IsReplacingGraph(PlaybackHandle handle) const noexcept;

    // 마지막 ReplaceGraph가 제어 쪽에서 실패해 앞 그래프가 계속 도는지다. IsReplacingGraph가 거짓이
    // 된 뒤에 보고, 다음 ReplaceGraph를 보내면 거짓이 된다. 모르는 handle이면 거짓이다.
    bool HasGraphReplaceFailed(PlaybackHandle handle) const noexcept;

    // 재생 중인 그래프의 중간 출력을 본다(3.60b.4절 — 편집기의 핀 툴팁과 연결선 표시). 값은 묶음의
    // Read로 바로 읽는다(제어 묶음을 거치지 않는다). null이면 끈다. 재생마다 마지막 묶음 하나다.
    // ReplaceGraph는 묶음을 놓으므로 보낸 뒤에 새 프로그램의 묶음을 다시 건다. 예:
    //   auto set = soundgraph::SoundGraphProbeSet::TryCreate(allocator, program, probes);
    //   (void)audio->SetGraphProbes(handle, set.Value());
    // 끝난 재생은 아무 일도 하지 않는다. 오류: 잘못된 handle·그래프 재생 아님·묶음의 프로그램이
    // 지금 프로그램이 아님 InvalidArgument, 할당 실패.
    Result<void> SetGraphProbes(PlaybackHandle handle,
                                SharedPtr<soundgraph::SoundGraphProbeSet> probes) noexcept;

    // SoundGraph 출력 감시다(3.57.44절 f7a1b — UE UMetasoundOutputSubsystem::WatchOutput). name은
    // 그래프 값 출력 이름(Sound.ValueOutput.* 노드)이고 형식은 Float·Int·Bool·Time·Trigger다.
    // 그래프가 블록마다 쓴 마지막 값과 trigger 수를 제어 묶음마다 돌려받아 GraphOutputWatchValue가
    // 준다(UE는 값마다 delegate 큐 — Rocks는 프레임마다 최신 값과 trigger 수라 넘침이 없다).
    // 그래프 교체는 같은 이름·형식의 출력으로 다시 잇는다(없으면 active 거짓). 값은 생성 시점이라
    // 들리는 소리보다 생성기 FIFO만큼 이르다.
    //   auto watch = audio->WatchGraphOutput(playback, "Level");
    //   if (auto reading = audio->GraphOutputWatchValue(watch.Value()); reading->hasValue) { ... }
    // 오류: 잘못된 handle InvalidArgument, 끝난(무음) 재생·그래프 재생 아님·없는 이름 NotFound,
    // String·배열·Clip 출력 Unsupported, 감시 MaxGraphOutputWatches 초과 CapacityExceeded, 할당
    // 실패.
    Result<GraphOutputWatch> WatchGraphOutput(PlaybackHandle handle, StringView name) noexcept;
    // 감시를 놓는다(놓인·잘못된 watch는 아무것도 하지 않는다).
    void UnwatchGraphOutput(GraphOutputWatch watch) noexcept;
    // 감시의 지금 값이다. 오류: 놓인·잘못된 watch InvalidArgument.
    Result<GraphOutputReading> GraphOutputWatchValue(GraphOutputWatch watch) const noexcept;

    // 신호 버스(Docs/Design/AudioSystem 3.54.4절)다. 대상은 SignalBus·SignalBusSound 에셋의
    // Target()(키·채널)이다. 다음 프레임 끝 묶음에 실린다.
    // - StartSignalBus: 버스를 수동으로 켠다(UE UAudioBusSubsystem::StartAudioBus). send·원본
    // 재생이
    //   없어도 StopSignalBus까지 남는다. 이미 켰으면 아무 일도 하지 않는다.
    // - StopSignalBus: 수동으로 켠 버스를 끈다(UE StopAudioBus). 이 버스를 읽는 SignalBusSound
    // 재생은
    //   짧은 정지 fade로 끝난다(UE는 바로 끊는다). send·follower가 남아 있으면 버스는 자동 버스로
    //   남는다. 켜지 않은 버스는 아무 일도 하지 않는다.
    // - IsSignalBusActive: 수동으로 켰는지다(UE IsAudioBusActive와 같이 자동 버스는 거짓). 장치가
    //   없어도 게임 쪽 테이블로 답한다.
    // - SetSignalBusSend: 재생 단위 신호 send(UE SetAudioBusSendPreEffect·PostEffect·
    //   PostAttenuation)다. 같은 대상·지점 send가 있으면 level만 바꾸고 없으면 덧붙인다(재생마다
    //   MaxSoundSignalBusSends — 넘으면 Warning과 함께 뺀다). level은 [0, 1]로 자른다. 끝난 재생은
    //   아무 일도 하지 않는다(SetBusSend와 같다). send를 지우는 API는 없다(level 0 — UE와 같다).
    // 오류: 잘못된 대상(키 0·채널 1–8 밖)·비유한 level·잘못된 handle은 InvalidArgument, 수동 테이블
    // (MaxSignalBuses)가 차면 CapacityExceeded, 명령 칸 할당 실패는 OutOfMemory다.
    Result<void> StartSignalBus(const SignalBusTarget& bus) noexcept;
    Result<void> StopSignalBus(const SignalBusTarget& bus) noexcept;
    bool IsSignalBusActive(const SignalBusTarget& bus) const noexcept;
    Result<void> SetSignalBusSend(PlaybackHandle handle, audio::AudioSignalStage stage,
                                  const SignalBusTarget& bus, float level) noexcept;
    // 게임 스레드가 버스의 소리를 읽는다(3.60c.6절 — UE AddPatchOutputForAudioBus). 버스는 듣는
    // 동안 살아 있다. 손잡이를 없애면 그만둔다. capacityFrames는 읽지 않고 쌓아 둘 수 있는
    // 길이다. 넘으면 새 블록을 버리고 센다(SignalBusListener::DroppedBlocks). 버스 칸이 없으면
    // HasFailed가 된다. 오류: 잘못된 대상이나 믹서 블록보다 짧은 capacityFrames InvalidArgument,
    // 출력 장치 없음 NotReady, 할당 실패.
    Result<SignalBusListener> ListenSignalBus(const SignalBusTarget& bus,
                                              uint32 capacityFrames) noexcept;
    // 게임 스레드가 장치로 나가는 소리를 읽는다(3.61.5절). limiter와 자르기 뒤의 표본이고 채널은
    // 믹서의 출력 채널이다. 나머지는 ListenSignalBus와 같다. patch 칸이 없으면 HasFailed가 된다.
    // 오류: 믹서 블록보다 짧은 capacityFrames InvalidArgument, 출력 장치 없음 NotReady, 할당 실패.
    Result<SignalBusListener> ListenOutput(uint32 capacityFrames) noexcept;

    // 버스 효과(Docs/Design/AudioSystem 3.47.6절)다. 다음 프레임 끝 묶음에 실린다. 장치가 없거나
    // 제어가 서기 전이면 아무 일도 하지 않는다(Success — 믹스 명령과 같다).
    // - SetBusEffectChainOverride: 버스의 효과 체인을 chain(MakeBusEffectChainValue)으로 바꾼다(UE
    //   USoundSubmix::SetSubmixEffectChainOverride). 새 체인은 fadeSeconds 동안 0 → 1, 기본·이전
    //   재정의 체인은 → 0이다. 버스가 아직 없어도 키로 남는다(그 버스는 처음부터 재정의로 시작).
    //   chain.serial보다 새 UpdateBusEffectPreset 값이 있으면 그 값을 쓴다.
    // - ClearBusEffectChainOverride: 재정의를 풀어 fadeSeconds 동안 기본 체인으로 돌아간다(UE
    //   ClearSubmixEffectChainOverride).
    // - UpdateBusEffectPreset: 그 프리셋(value.presetKey)으로 만든 모든 효과에 새 값을 게시한다(UE
    //   USoundEffectPreset::UpdateSettings — 값은 BusEffectPreset::MakeEffectValue). delay 최대
    //   길이가 바뀐 효과만 새로 만든다. 이 호출보다 먼저 만든 스냅숏으로 나중에 만드는 효과도 이
    //   값을 쓴다. 프리셋 에셋 값도 같이 바꿔야 한다(이 호출보다 새 스냅숏은 에셋 값을 싣는다 —
    //   UE는 프리셋 객체를 고친다).
    // 오류: 빈 ref·사슬 검사 실패, 체인·값 검사 실패(ValidateBusEffectChainValue·
    // ValidateBusEffectValue), fadeSeconds가 음수·비유한이면 InvalidArgument다.
    Result<void> SetBusEffectChainOverride(const MixBusRef& bus, BusEffectChainRef chain,
                                           float fadeSeconds) noexcept;
    Result<void> ClearBusEffectChainOverride(const MixBusRef& bus, float fadeSeconds) noexcept;
    Result<void> UpdateBusEffectPreset(const BusEffectValue& value) noexcept;

    // 소리마다 거는 효과(Docs/Design/AudioSystem 3.72.3절)다. 다음 프레임 끝 묶음에 실리고, 장치가
    // 없으면 아무 일도 하지 않는다(Success).
    // - UpdateSoundEffectPreset: 그 프리셋(value.presetKey)으로 만든 모든 효과에 새 값을 보낸다(UE
    //   USoundEffectPreset::UpdateSettings). 값은 SoundEffectPreset::MakeEffectValue로 만든다.
    //   효과 종류(value.params.kind)는 그 프리셋의 것이어야 한다.
    // - UpdateSoundEffectChain: 체인 에셋을 고쳤을 때 부른다. bypass는 재생 중인 소리에 바로 닿고
    //   (UE SetBypassSourceEffectChainEntry), 칸을 더하거나 뺀 것과 playTails는 다음 재생부터
    //   걸린다.
    // 이 호출보다 먼저 만든 스냅숏(이미 로드한 사운드)으로 나중에 내는 재생도 새 값을 쓴다.
    // 오류: 값·체인 검사 실패(ValidateSoundEffectValue·ValidateSoundEffectChainValue), 빈 ref,
    // chainKey 0은 InvalidArgument, 할당 실패.
    //
    // 예:
    //   radioChain.entries[0].bypass = true;
    //   auto chain = radioChain.MakeRef(allocator, registry, access);
    //   if (chain) { (void)audio->UpdateSoundEffectChain(chain.Value()); }
    Result<void> UpdateSoundEffectPreset(const SoundEffectValue& value) noexcept;
    Result<void> UpdateSoundEffectChain(SoundEffectChainRef chain) noexcept;

    // 장치 리버브(Docs/Design/AudioSystem 3.48.3절)다. 다음 프레임 끝 묶음에 실린다.
    // - ActivateReverb: 태그(0 아님, 호출자가 정한 값)로 리버브를 켠다(UE ActivateReverbEffect).
    //   priority가 가장 높은 것(동률은 먼저 켠 것)이 기본 리버브보다 앞선다. 같은 태그를 다시 켜면
    //   값만 바꾼다. volume [0, 1]은 리버브 wet, fadeSeconds는 전환 시간이다.
    // - DeactivateReverb: 그 태그를 끈다(없으면 아무 일도 하지 않는다).
    // - SetDefaultReverb: 켠 리버브가 없을 때의 리버브다(UE World DefaultReverbSettings — preset이
    //   없거나 apply가 거짓이면 리버브 없음).
    // 오류: 태그 0·범위 밖·비유한·프리셋 검사 실패 InvalidArgument, 테이블(MaxActiveReverbs)이 차면
    // CapacityExceeded.
    Result<void> ActivateReverb(uint64 tag, const ReverbPresetValue& preset, float priority,
                                float volume, float fadeSeconds) noexcept;
    Result<void> DeactivateReverb(uint64 tag) noexcept;
    Result<void> SetDefaultReverb(const ReverbSettingsValue& settings) noexcept;
    static constexpr uint32 MaxActiveReverbs = 32;

    // 리버브 영역(3.48.5절 — ReverbZoneComponent가 AudioWorldSubsystem을 거쳐 부른다). 리스너가
    // 안인 영역(priority 높은 것, 동률은 먼저 등록한 것)의 리버브·효과 교체를 쓴다. 장치가 없어도
    // 테이블에 남고 제어가 서면 첫 묶음에 모두 실린다.
    // - RegisterReverbZone: 영역 id(0 아님)를 돌려준다. 오류: 죽은 scene·잘못된 형상·값 검사 실패
    //   InvalidArgument, 테이블(MaxReverbZones)이 차면 CapacityExceeded.
    // - UpdateReverbZoneShape·UpdateReverbZone: 형상·값을 바꾼다(없는 id는 무시·NotFound).
    // - UnregisterReverbZone: 뺀다(없으면 아무 일도 하지 않는다).
    Result<uint64> RegisterReverbZone(AudioSceneId scene, const VolumeShape& shape,
                                      const ReverbZoneValue& value) noexcept;
    void UpdateReverbZoneShape(uint64 zone, const VolumeShape& shape) noexcept;
    Result<void> UpdateReverbZone(uint64 zone, const ReverbZoneValue& value) noexcept;
    void UnregisterReverbZone(uint64 zone) noexcept;
    // 영역 밖의 안팎 설정이다(3.48.5절 AU7h2b). 자기 값을 받지 않은 scene이 쓴다. 오류: 범위 밖
    // InvalidArgument.
    Result<void> SetDefaultInteriorSettings(const ZoneInteriorSettings& settings) noexcept;
    // 이 scene의 기본 리버브와 영역 밖 안팎 설정이다(UE World DefaultReverbSettings·
    // DefaultAmbientZoneSettings — 3.63.11절 AU11e). 이 scene의 리스너가 영역 밖에 있을 때
    // SetDefaultReverb·SetDefaultInteriorSettings의 값 대신 쓰이고, scene이 끝나면 사라진다.
    // AudioWorldSubsystem이 World 설정으로 부른다. 오류: 죽은 scene·범위 밖 InvalidArgument.
    Result<void> SetSceneDefaultReverb(AudioSceneId scene,
                                       const ReverbSettingsValue& settings) noexcept;
    Result<void> SetSceneDefaultInterior(AudioSceneId scene,
                                         const ZoneInteriorSettings& settings) noexcept;

    // 진단(3.49절 AU8a — 콘솔 명령 audio.stats·playbacks·playback·buses·capture도 이것을 쓴다).
    // 게임 스레드 전용이고 값은 마지막으로 돌아온 묶음 기준이다(한 프레임 늦다).
    // - Describe*: 줄 단위 텍스트를 out에 붙인다. DescribePlayback은 빈 칸이면 NotFound.
    // - SetBusMetering: 버스 meter를 켠다(기본 꺼짐 — 켜면 RT가 처리 칸마다 한 번 더 훑는다).
    // - RequestBusMetering: SetBusMetering이 꺼져 있어도 켠다(에디터의 Audio Inspector가 쓴다). 둘
    //   다 꺼야 멈춘다.
    // - StartOutputCapture: 최종 출력 seconds초를 float WAV로 path(그대로 — 상대 경로는 작업
    //   디렉터리 기준)에 쓴다. 다 차면 게임 스레드가 파일을 쓰고 결과는 로그로 나간다. 오류: 범위
    //   밖 (seconds ∈ (0, MaxCaptureSeconds], byte ≤ MaxCaptureBytes)·빈 경로 InvalidArgument,
    //   장치· 제어 없음 NotReady, 진행 중 캡처 Busy, 할당 실패 OutOfMemory.
    // - StopOutputCapture: 진행 중 캡처를 일찍 끝내고 그때까지의 출력을 파일로 쓴다(RT가 중단을
    //   받은 다음 묶음에 — 렌더가 돌지 않는 장치에서는 오지 않는다). 다시 부르면 아무 일도 하지
    //   않는다. 오류: 진행 중 캡처 없음 NotFound, 장치 종료 뒤 NotReady, 할당 실패.
    // - BusMeters·SignalBusMeters: 마지막 묶음의 믹스 버스 meter(Master 키 0 먼저)와 신호 버스
    //   meter다. meter가 꺼져 있으면 빈 목록이다.
    // - IsOutputCaptureActive: 시작한 캡처의 파일을 아직 쓰지 않았으면 참이다.
    // - LastOutputCaptureResult: 마지막으로 끝난 캡처의 결과다(IsOutputCaptureActive가 거짓이 된 뒤
    //   본다). 파일을 썼으면 성공이다. 오류: 끝난 캡처가 없거나 진행 중 NotReady, 믹서가 거절한
    //   오류, 파일 쓰기 오류, 장치가 멈춰 버림 Cancelled.
    Result<void> DescribeStats(StringBuilderBase& out) const noexcept;
    // 박자 시계 테이블(시계마다 tempo·박자표·상태·transport — audio.beatclocks, 3.52.5절)이다.
    Result<void> DescribeBeatClocks(StringBuilderBase& out) const noexcept;
    Result<void> DescribePlaybacks(StringBuilderBase& out) const noexcept;
    Result<void> DescribePlayback(uint32 slot, StringBuilderBase& out) const noexcept;
    Result<void> DescribeBuses(StringBuilderBase& out) const noexcept;
    // 신호 버스 통계와 수동으로 켠 버스 키다(콘솔 audio.signalbuses — 3.54.4절).
    Result<void> DescribeSignalBuses(StringBuilderBase& out) const noexcept;
    // SoundGraph 통계와 그래프 재생마다 노드·입력 수다(콘솔 audio.graphs — 3.57.13절).
    Result<void> DescribeGraphs(StringBuilderBase& out) const noexcept;
    void SetBusMetering(bool enabled) noexcept {
        busMetering_ = enabled;
    }

    void RequestBusMetering(bool requested) noexcept {
        busMeteringRequested_ = requested;
    }

    bool IsBusMetering() const noexcept {
        return busMetering_ || busMeteringRequested_;
    }

    Result<void> StartOutputCapture(float seconds, StringView path) noexcept;
    Span<const AudioBusMeterSample> BusMeters() const noexcept {
        return busMeters_.View();
    }

    Span<const AudioSignalBusMeterSample> SignalBusMeters() const noexcept {
        return signalBusMeters_.View();
    }

    Result<void> StopOutputCapture() noexcept;
    bool IsOutputCaptureActive() const noexcept;
    Result<void> LastOutputCaptureResult() const noexcept;

    // 들여다보기(3.61.3절 AU8b1): 살아 있는 재생마다의 상태와 값, 듣는 자리, 끝난 재생이다. 게임
    // 스레드 전용이다. 켠 동안만 비용이 든다(재생마다 값을 싣고 RT가 voice의 크기를 잰다).
    // - BeginInspection·EndInspection: 부른 수를 센다. 여럿이 함께 켤 수 있고 마지막이 끄면 값을
    //   비운다. 오류: 할당 실패 OutOfMemory(그때는 켜지지 않는다 — EndInspection을 부르지 않는다).
    // - PlaybackSnapshots·ListenerSnapshots: 마지막으로 돌아온 묶음의 값이다(한 프레임 늦다). 다음
    //   프레임까지 유효하다.
    // - HasPlaybackSnapshots: 켠 뒤 첫 묶음이 돌아왔는지다. 거짓인 동안 빈 스냅숏은 재생이 없다는
    //   뜻이 아니다.
    // - PlaybackEnds: 켠 뒤 끝난 재생이다(오래된 것부터, MaxPlaybackEnds까지). 한 프레임 안에서
    //   시작하고 끝난 재생도 있다. 새것은 serial로 가린다.
    // - ControlMixSnapshots: 켠 컨트롤 믹스와 전역 버스 값이다. 수명은 PlaybackSnapshots와 같다.
    // - ModulatorCount·ModulatorAt: 도는 모듈레이터다(버스, 생성기, bypass 아닌 patch). 켜지
    //   않아도 읽는다. 범위 밖이면 key 0이다.
    // 예:
    //   if (audio->BeginInspection()) { ... }
    //   for (const AudioPlaybackSnapshot& playback : audio->PlaybackSnapshots()) { ... }
    //   audio->EndInspection();
    Result<void> BeginInspection() noexcept;
    void EndInspection() noexcept;
    bool IsInspecting() const noexcept {
        return inspections_ != 0;
    }

    Span<const AudioPlaybackSnapshot> PlaybackSnapshots() const noexcept {
        return playbackSnapshots_.View();
    }

    bool HasPlaybackSnapshots() const noexcept {
        return snapshotsReceived_;
    }

    Span<const AudioListenerSnapshot> ListenerSnapshots() const noexcept {
        return listenerSnapshots_.View();
    }

    Span<const AudioControlMixSnapshot> ControlMixSnapshots() const noexcept {
        return controlMixSnapshots_.View();
    }

    uint32 ModulatorCount() const noexcept;
    AudioModulatorSnapshot ModulatorAt(uint32 index) const noexcept;

    Span<const AudioPlaybackEnd> PlaybackEnds() const noexcept {
        return playbackEnds_.View();
    }

    // 소리를 끄거나 그것만 듣는다(UE au.Debug.SoundWaveMute·Solo 대응, 콘솔 audio.mute·solo·
    // clearmutes). 단위는 사운드 에셋이라 다시 재생해도 그대로다. solo가 하나라도 있으면 나머지를
    // 끈다. 나가는 크기만 0으로 한다(voice 배정과 상태는 그대로). PreEffect 신호 버스 send는 크기
    // 앞에서 갈라져 그대로 나간다. 저장하지 않는다.
    // 오류: null 에셋 InvalidArgument, MaxAuditionSounds를 넘으면 CapacityExceeded, 에디터가 아닌
    // Release 빌드 Unsupported.
    Result<void> SetSoundMuted(AssetId sound, bool muted) noexcept;
    Result<void> SetSoundSolo(AssetId sound, bool solo) noexcept;
    void ClearMutesAndSolos() noexcept;
    const SoundAudition& Audition() const noexcept {
        return audition_;
    }

    // 월드 표시(3.61.4절 AU8b2 — AudioWorldSubsystem이 그린다).
    // - ReverbZoneCount·ReverbZoneAt: 등록된 영역이다(모든 scene). 범위 밖이면 id 0이다.
    // - SetVisualizedPlayback: 감쇠 모양을 이 재생만 그리게 한다. 끝났거나 빈 handle이면 모두
    // 그린다.
    // - VisualizationSettings: audio.visualize.* 값이다(설정 문맥이 없거나 디버그 그리기가 빠진
    //   빌드면 꺼짐).
    // - RequestVisualization: audio.visualize가 0이어도 이 엔진에서는 그린다(에디터의 Audio
    //   Inspector). 그동안 SetVisualizedPlayback으로 고른 재생은 감쇠 모양도 그린다.
    uint32 ReverbZoneCount() const noexcept {
        return static_cast<uint32>(reverbZones_.Size());
    }

    AudioReverbZoneSnapshot ReverbZoneAt(uint32 index) const noexcept;
    void SetVisualizedPlayback(PlaybackHandle handle) noexcept;
    PlaybackHandle VisualizedPlayback() const noexcept;
    AudioVisualizationSettings VisualizationSettings() const noexcept;
    void RequestVisualization(bool requested) noexcept {
        visualizationRequested_ = requested;
    }

    // 콘솔이 받은 글자(에셋 id 또는 "/Game/..." 경로)를 에셋으로 바꾼다. 경로는 resolver가 있으면
    // 그것이, 없으면 엔진의 에셋이 찾는다. 오류: 없는 경로 NotFound, 둘 다 없으면 NotReady.
    Result<AssetId> ResolveSoundAsset(StringView text) const noexcept;

    // 에셋 서브시스템 없이 도는 엔진(에디터의 미리듣기)에 경로를 찾는 길을 준다. 게임 스레드에서
    // 부른다. 빈 Delegate면 지운다. resolver가 쓰는 객체는 이 서브시스템보다 오래 살아야 한다.
    using SoundPathResolver = Delegate<Result<AssetId>(StringView)>;
    void SetSoundPathResolver(SoundPathResolver resolver) noexcept;

    // audio.* 콘솔 명령을 이 엔진이 받게 한다. 처음 시작할 때 한 번 한다. 설정 문맥 하나를 엔진
    // 여럿이 나눠 쓰면 마지막에 부른 엔진이 받는다. 그 엔진이 끝나면 명령을 받는 엔진이 없으므로
    // 남은 엔진에서 다시 부른다. 설정 문맥이 없으면 아무 일도 하지 않는다.
    void BindConsoleCommands() noexcept;

    // 마이크 입력(3.57.45.6절 — UE AudioCapture). 게임 스레드 전용이다.
    // - MicrophonePermission: 지금 권한 상태다(backend가 없으면 Denied가 아니라 NotDetermined —
    //   열기가 Unsupported로 알린다).
    // - RequestMicrophonePermission: 권한 창을 요청한다(답은 뒤에 MicrophonePermission으로 본다).
    //   오류: backend 없음 Unsupported, 플랫폼 오류 그대로(Android 액티비티가 resumed가 아님
    //   NotReady).
    // - OpenCapture: 입력을 열어 stream을 돌려준다(재생은 MakeCaptureFactory, 직접 읽기는
    //   AcquireReader). 엔진이 묶음마다 Update하고 Deinitialize에서 Shutdown한다(그 뒤 게임이 쥔
    //   stream은 Closed). 오류: backend 없음(전용 서버·backend 모듈 없음) Unsupported·Warning,
    //   열린 수 MaxCaptureStreams CapacityExceeded, 그 밖 AudioCaptureStream::TryOpen과 같다(권한
    //   미정 NotReady, 거부 PermissionDenied 등).
    // - DescribeCaptures: stream마다 backend·형식·상태·계수와 권한(콘솔 audio.inputs).
    audio::AudioCapturePermission MicrophonePermission() const noexcept;
    Result<void> RequestMicrophonePermission() noexcept;
    Result<SharedPtr<audio::AudioCaptureStream>>
    OpenCapture(const audio::AudioCaptureRequest& request,
                const audio::AudioCaptureOptions& options) noexcept;
    Result<void> DescribeCaptures(StringBuilderBase& out) const noexcept;

    // 장치 교체(3.50.8절 AU9b): device(비면 기본 장치)로 출력 장치를 바꾼다(UE
    // SwapAudioOutputDevice). 믹서·재생은 그대로이고 교체는 장치 작업 스레드가 한다(이 프레임은
    // 막히지 않는다). 오류: 장치 없음·실 backend 없음 NotReady, 교체 중 Busy.
    Result<void> SwapDevice(const audio::AudioDeviceId& device) noexcept;
    // 출력 장치 목록을 out에 쓰고 전체 수를 돌려준다(콘솔 audio.devices — 열거는 ms 단위일 수
    // 있다).
    Result<uint32> EnumerateOutputDevices(Span<audio::AudioDeviceInfo> out) noexcept;
    // 지금 출력 장치 정보다(교체 수·마지막 사유 포함). 장치가 없으면 nullptr이다.
    const audio::AudioOutputDeviceInfo* OutputDeviceInfo() const noexcept;
    static constexpr float MaxCaptureSeconds = 600.0f;
    static constexpr uint64 MaxCaptureBytes = 256ull * 1024 * 1024;

    // 엔진 기본 분류다(UE UAudioSettings::DefaultSoundClass — 3.43.1절). 분류가 없는 사운드의 다음
    // Play부터 쓴다. 빈 ref면 분류 없음이다. 오류: 사슬 검사 실패(ValidateSoundCategoryChain).
    Result<void> SetDefaultCategory(SoundCategoryChainRef chain) noexcept;

    // 믹스 스냅숏(3.43.7절 — UE PushSoundMixModifier·PopSoundMixModifier·ClearSoundMixModifier(s)·
    // SetBaseSoundMix)이다. 다음 프레임 끝 묶음에 실린다. 오류: 빈 ref·검사 실패 InvalidArgument.
    // 활성 테이블이 차면 제어 쪽이 무시하고 mixRejects를 센다.
    Result<void> PushMix(const MixSnapshotRef& mix) noexcept;
    Result<void> PopMix(const MixSnapshotRef& mix) noexcept;
    Result<void> ClearMix(const MixSnapshotRef& mix) noexcept;
    void ClearAllMixes() noexcept;
    Result<void> SetBaseMix(const MixSnapshotRef& mix) noexcept;
    // 엔진 기본 base 믹스다(UE DefaultBaseSoundMix — 3.43.5절): 지금 base로 걸고, World가 base를
    // 바꿨다 끝나면(RestoreDefaultBaseMix) 이것으로 돌아간다. 기본이 없으면 base를 풀기만 한다.
    Result<void> SetDefaultBaseMix(const MixSnapshotRef& mix) noexcept;
    void RestoreDefaultBaseMix() noexcept;

    // 분류 override(UE SetSoundMixClassOverride·ClearSoundMixClassOverride — 3.43.6절)다. volume ≥
    // 0, pitch [0, 8], seconds ≥ 0이 아니면 InvalidArgument다.
    Result<void> SetMixCategoryOverride(const MixSnapshotRef& mix, const SoundCategory& category,
                                        float volume, float pitch, float fadeSeconds,
                                        bool applyToChildren) noexcept;
    Result<void> ClearMixCategoryOverride(const MixSnapshotRef& mix, const SoundCategory& category,
                                          float fadeSeconds) noexcept;
    // 분류 감쇠 거리 배수(UE SetSoundClassDistanceScale — 3.43.6절)다. scale ≥ 0, seconds ≥ 0.
    Result<void> SetCategoryDistanceScale(const SoundCategory& category, float scale,
                                          float seconds) noexcept;

    // scene의 차폐 질의 공급자다(3.42.7절 — nullptr이면 차폐되지 않음). 수명은 호출자 책임이고
    // scene 해제가 놓는다. 낡은 id는 무시한다.
    void SetSceneOcclusionQuery(AudioSceneId scene, AudioOcclusionQuery* query) noexcept;

    // scene의 자막 관찰자다(3.59.3절 — nullptr이면 끊는다). 수명은 호출자 책임이고 scene 해제가
    // 놓는다. 엔진 scene과 낡은 id는 무시한다. SubtitleWorldSubsystem이 건다.
    void SetSubtitleObserver(AudioSceneId scene, SubtitleObserver* observer) noexcept;

    // 자막이 켜져 있는지다(CVar audio.subtitles.enabled — 프레임 시작에 읽는다).
    bool SubtitlesEnabled() const noexcept {
        return subtitlesEnabled_;
    }

    const GlobalFocusSettings& FocusSettings() const noexcept {
        return focusSettings_;
    }

    // emitter를 놓는다(멱등). 붙은 재생은 EmitterRemoved로 끝난다.
    void UnregisterEmitter(AudioEmitterId emitter) noexcept;

    // scene 소유 재생이다. 2D(감쇠 없음)·고정 위치·emitter 부착 셋이다. 오류는 Play2D와 같고,
    // 위치가 비유한이면 InvalidArgument다. scene이 죽었거나 emitter가 낡았으면 Ignored handle이다.
    Result<PlaybackHandle> Play2DInScene(AudioSceneId scene, const SoundSourceRef& sound,
                                         PlayOptions options = {}) noexcept;
    Result<PlaybackHandle> PlayAtInScene(AudioSceneId scene, const SoundSourceRef& sound,
                                         const Vec3d& position, PlayOptions options = {}) noexcept;
    // 회전(UE PlaySoundAtLocation의 Rotation — 상자·캡슐·원뿔 감쇠 축)을 함께 주는 고정 위치
    // 재생이다. 0 quaternion은 InvalidArgument다.
    Result<PlaybackHandle> PlayAtInScene(AudioSceneId scene, const SoundSourceRef& sound,
                                         const Vec3d& position, const Quatd& rotation,
                                         PlayOptions options = {}) noexcept;
    Result<PlaybackHandle> PlayAttachedInScene(AudioSceneId scene, AudioEmitterId emitter,
                                               const SoundSourceRef& sound,
                                               PlayOptions options = {}) noexcept;

    // --- 재생 준비(3.12.4·3.46.11절) ---

    // sound의 startFrame부터 max(preRollFrames, 시작 수위) frame과 그 다음 청크를 청크 캐시에
    // 올리고 쥔다(재생 필요 읽기라 상한을 넘어 할당한다). 상주 재생은 바로 Ready, 장치가 없거나
    // options.scene이 죽었으면 Unavailable인 티켓이다. 예(박자 맞춘 음악 전환):
    //   auto ticket = audio->PreparePlayback(music, bar, 0, {audio->CompletedMixFrame() + lead});
    //   ... 프레임마다 Query(ticket.Value())가 Ready면 notReady = FailIfNotReady로 Play하고
    //   ReleaseReadyTicket(ticket.Value())한다.
    // 오류: sound null·startFrame이 clip frame 수 이상(loop면 loop 끝 이상) InvalidArgument, 테이블
    // 가득· 청크가 MaxReadyTicketChunks보다 많음 CapacityExceeded, BeginShutdown 뒤 ShuttingDown,
    // 청크 테이블 손상 CorruptData, 할당 실패.
    Result<AudioReadyTicket> PreparePlayback(const SoundSourceRef& sound, uint32 startFrame,
                                             uint32 preRollFrames,
                                             const AudioReadyOptions& options = {}) noexcept;

    // 티켓 상태다. 엔진은 프레임 끝(OnFrameEnd)마다, Query는 부를 때 청크를 다시 본다: 읽기 실패면
    // Failed(pin을 놓는다 — MissedDeadline도), 모두 있으면 Ready, 기한을 넘으면 MissedDeadline이다.
    // 그래서 기한 판정의 해상도는 게임 프레임이다(Query를 늦게 불러도 그 프레임 끝의 판정이
    // 남는다). 해제됐거나 낡은 티켓은 Cancelled다.
    AudioReadyState Query(AudioReadyTicket ticket) noexcept;

    // 티켓이 쥔 청크를 놓고 칸을 비운다(멱등 — 낡은 티켓은 아무 일도 하지 않는다). 재생을 시작한
    // 뒤나 포기할 때 부른다.
    void ReleaseReadyTicket(AudioReadyTicket ticket) noexcept;

    // AudioRT가 마지막으로 끝낸 블록의 다음 mix frame이다(준비 기한 계산 — 장치가 없으면
    // audio::UnsetMixFrame).
    uint64 CompletedMixFrame() const noexcept;

    // --- 박자 시계(3.52절 AU10a — UE Quartz 대응) ---
    //
    // 시계는 제어 쪽이 mix frame 위에서 해석적으로 든다. 명령은 다음 프레임 끝 묶음에 실리고 결과·
    // 박자 이벤트는 그다음 게임 프레임에 콜백으로 온다. 공통 오류: 무효 id(generation 0)
    // InvalidArgument, 낡은 id의 명령은 아무 일도 하지 않음(성공 — id를 돌려주는 명령은 무효 id),
    // 조회는 NotFound, 오디오 출력이 없는 실행(mix clock 없음)은 NotReady, BeginShutdown 뒤
    // ShuttingDown, 할당 실패.

    // scene 소유 시계를 만든다(scene이 무효면 엔진 소유 — scene 해제가 시계를 지운다, 엔진 소유는
    // 남는다). 정지 상태로 시작한다. 오류: 같은 scene에 같은 이름 AlreadyExists, 이름 길이·tempo
    // (FramesPerTick < 1·비유한)·박자표 InvalidArgument(pulse 칸 넘침 CapacityExceeded), 시계 수
    // MaxBeatClocks 초과 CapacityExceeded, scene이 유효 id인데 죽었으면 NotFound.
    Result<BeatClockId> CreateBeatClock(AudioSceneId scene,
                                        const BeatClockSettings& settings) noexcept;
    // 시계를 지운다(대기 명령은 Canceled, 구독은 끊긴다).
    Result<void> DestroyBeatClock(BeatClockId clock) noexcept;
    // 일정 기준 frame에 시작·일시정지·재개·정지한다(박자 경계에 맞추지 않는다 — UE와 같다). 정지는
    // transport를 0으로 되돌리고, cancelPending이면 대기 명령을 Canceled로 끝낸다(아니면 기한이
    // 멈춘다).
    Result<void> StartBeatClock(BeatClockId clock) noexcept;
    Result<void> PauseBeatClock(BeatClockId clock) noexcept;
    Result<void> ResumeBeatClock(BeatClockId clock) noexcept;
    Result<void> StopBeatClock(BeatClockId clock, bool cancelPending) noexcept;
    // 박자표를 바꾼다: 지금 bar는 옛 길이로 끝나고 다음 bar부터다(UE
    // bOverrideSettingsIfClockExists).
    Result<void> SetBeatClockTimeSignature(BeatClockId clock,
                                           const audio::BeatTimeSignature& signature) noexcept;
    // 경계에 맞춘 명령이다(callback은 단계 이벤트 — 비어도 된다). 오류에 더해: multiplier 비유한·
    // MaxBeatMultiplier 초과 InvalidArgument, 대기 명령 MaxBeatCommands 초과 CapacityExceeded.
    Result<BeatCommandId> SetBeatClockTempo(BeatClockId clock, const audio::BeatTempo& tempo,
                                            const audio::BeatBoundary& boundary,
                                            BeatCommandCallback callback = {}) noexcept;
    Result<BeatCommandId> ResetBeatClockTransport(BeatClockId clock,
                                                  const audio::BeatBoundary& boundary,
                                                  BeatCommandCallback callback = {}) noexcept;
    // other가 정지해 있으면 경계 frame에 시작한다(돌고 있으면 아무 일도 하지 않는다 — UE와 같다).
    Result<BeatCommandId> StartOtherBeatClock(BeatClockId clock, BeatClockId other,
                                              const audio::BeatBoundary& boundary,
                                              BeatCommandCallback callback = {}) noexcept;
    // 경계에 Started를 받는다(UE Notify).
    Result<BeatCommandId> NotifyAtBeat(BeatClockId clock, const audio::BeatBoundary& boundary,
                                       BeatCommandCallback callback) noexcept;
    // 메트로놈 구독이다(durationMask는 audio::BeatQuantization 비트 — None 제외). anticipation만큼
    // 경계보다 앞선 묶음에 알린다. 이미 알린 경계가 바뀌면 revoked 이벤트 뒤 다시 알린다. 오류:
    // mask 0·None 비트 InvalidArgument, 구독 MaxBeatSubscriptions 초과 CapacityExceeded.
    Result<BeatSubscriptionId> SubscribeBeatClock(BeatClockId clock, uint32 durationMask,
                                                  const BeatOffset& anticipation,
                                                  BeatMetronomeCallback callback) noexcept;
    void UnsubscribeBeatClock(BeatSubscriptionId subscription) noexcept;
    // 이름으로 시계를 찾는다(여러 시스템이 한 음악 시계를 함께 쓴다 — 없으면 NotFound).
    Result<BeatClockId> FindBeatClock(AudioSceneId scene, StringView name) const noexcept;
    // 마지막 돌아온 묶음 기준 시계 상태다(외삽 없음 — 묶음이 아직 없으면 정지 상태 기본값).
    Result<BeatClockInfo> BeatClockInfoOf(BeatClockId clock) const noexcept;
    // 들리는 추정 frame + 게임 시계 외삽으로 본 quantization 위상 [0, 1)이다(UE
    // GetBeatProgressPercent — phaseOffset·msOffset을 더한다). None은 InvalidArgument.
    Result<float> BeatPhase(BeatClockId clock, audio::BeatQuantization quantization,
                            float phaseOffset = 0.0f, double msOffset = 0.0) const noexcept;
    // quantization 하나의 길이(초)다(UE GetDurationOfQuantizationTypeInSeconds).
    Result<double> BeatDurationSeconds(BeatClockId clock,
                                       audio::BeatQuantization quantization) const noexcept;

    // --- 모듈레이션(3.53.6절 — UE UAudioModulationStatics) ---
    // 공통: 오디오 출력이 없으면 NotReady, 종료 중 ShuttingDown, 무효 ref InvalidArgument다. 명령은
    // 다음 묶음에 적용한다.
    //
    // 믹스를 켠다(UE ActivateBusMix — 이미 켜져 있으면 자산 값으로 다시 짓고 남는 단계는 현재 값을
    // 둔다). 켜진 믹스가 MaxControlMixes(128)면 CapacityExceeded.
    Result<void> ActivateControlMix(const ControlMixRef& mix) noexcept;
    // release로 끈다(UE DeactivateBusMix). 켜지 않은 키는 성공(아무 일 없음)이다.
    Result<void> DeactivateControlMix(uint64 mixKey) noexcept;
    // 전역 값 믹스까지 모두 끈다(UE DeactivateAllBusMixes).
    Result<void> DeactivateAllControlMixes() noexcept;
    // 나머지(전역 값 포함)를 끄고 이것을 켠다(UE SoloBusMix).
    Result<void> SoloControlMix(const ControlMixRef& mix) noexcept;
    // 켜진 믹스를 자산 값으로 다시 짓고 모든 단계를 fadeSeconds로 옮긴다(UE UpdateMix(mix, fade) —
    // 해제 중이면 아무 일 없음).
    Result<void> UpdateControlMix(const ControlMixRef& mix, float fadeSeconds) noexcept;
    // 켜진 믹스의 같은 버스 단계만 목표·attack·release를 바꾸고 fadeSeconds로 옮긴다(UE UpdateMix
    // (stages) — 없는 버스는 Warning). duration을 주면 남은 시간을 다시 센다. 단계가
    // MaxControlMixStages보다 많으면 CapacityExceeded.
    Result<void> SetControlMixStages(uint64 mixKey, Span<const ControlMixStageValue> stages,
                                     float fadeSeconds, Optional<float> duration = {}) noexcept;
    // 필터에 맞는 단계의 목표를 value로 바꾼다(UE UpdateMixByFilter). 비유한 값·잘못된 패턴은
    // InvalidArgument.
    Result<void> SetControlMixByFilter(uint64 mixKey, const ControlMixFilter& filter, float value,
                                       float fadeSeconds) noexcept;
    // 버스의 전역 값이다(UE SetGlobalBusMixValue — 버스마다 내부 믹스 하나, 첫 호출의 attack은
    // fadeSeconds ≥ 0이면 그 값 아니면 0.1 s). 전역 값이 MaxGlobalBusValues(64)면 CapacityExceeded.
    Result<void> SetGlobalControlBusValue(const ControlModulatorRef& bus, float value,
                                          float fadeSeconds) noexcept;
    // 전역 값을 fadeSeconds로 release한다(음수면 단계 release — UE는 fade를 무시한다, 07장).
    Result<void> ClearGlobalControlBusValue(uint64 busKey, float fadeSeconds) noexcept;
    Result<void> ClearAllGlobalControlBusValues(float fadeSeconds) noexcept;
    // 켜져 있는지다: Activate에 참, Deactivate에 바로 거짓, duration으로 스스로 꺼지면 제어 쪽
    // 통지로 거짓(UE는 참으로 남는다 — 07장).
    bool IsControlMixActive(uint64 mixKey) const noexcept;
    // 더 진행하지 않아도 모듈레이션 명령과 믹스가 끝난 상태인지다: 실은 명령이 모두 적용됐고, 값을
    // 옮기거나 꺼지는 중이거나 끝날 시간이 정해진 믹스가 없다. 필요할 때만 프레임을 도는
    // host(에디터 미리듣기)가 언제 멈춰도 되는지 정할 때 쓴다. 소리가 안 나도 거짓일 수 있다.
    // LFO처럼 끝없이 바뀌는 생성기는 보지 않는다.
    //
    // 사용 예:
    //   (void)audio.ActivateControlMix(mix);
    //   while (!audio.AreControlMixesSettled()) { (void)engine.RunFrame(); }
    bool AreControlMixesSettled() const noexcept;
    // 믹스의 지금 단계(목표·attack·release)를 사용자 프로필로 저장한다(3.65.3절 — UE
    // SaveMixToProfile). 플레이어의 음량 설정을 남길 때 쓴다. 켜진 믹스는 SetControlMixStages·
    // SetControlMixByFilter로 바꾼 값을 저장한다. 앞서 같은 프레임에 부른 변경도 든다. 꺼졌거나
    // 꺼지는 중이면 mix의 값을 저장한다. 지금 값은 제어 쪽에 있어 저장은 몇 프레임 뒤에 끝나고,
    // 청한 순서대로 끝난다. 끝나면 OnFrameBegin에서 callback을 부른다. 엔진이 먼저 꺼지면 끄는
    // 동안 저장을 마치고 부르므로 callback은 엔진보다 먼저 사라지는 것(World·Actor)을 직접 쥐지
    // 않는다. 실패는 로그에도 남는다. 앱이 뒤로 가면(EnteredBackground) 다음 프레임이 언제 올지
    // 모르므로 기다리던 저장을 그때 마친다. 뒤로 간 동안 부르면 이 함수가 돌아오기 전에 저장하고
    // callback을 부른다. 그 callback에서 이어서 부른 저장은 callback이 끝난 뒤에 한다.
    //
    // 사용 예(설정 화면의 확인 단추):
    //   (void)audio.SetControlMixByFilter(mix->key, filter, volume, 0.1f);
    //   (void)audio.SaveControlMixProfile(mix, 0);
    //
    // 오류: null이거나 에셋이 아닌 믹스·MaxControlMixProfileIndex를 넘는 번호 InvalidArgument,
    // 저장할 사용자 폴더가 없음 Unsupported, 기다리는 저장이 16개이거나 명령 상한
    // CapacityExceeded, 그 밖은 위 공통 오류다. callback의 오류는 StoreControlMixProfile과 같다.
    Result<void> SaveControlMixProfile(const ControlMixRef& mix, uint32 index,
                                       ControlMixProfileCallback callback = {}) noexcept;
    // 저장한 프로필의 단계로 mix의 새 스냅숏을 만든다(UE LoadMixFromProfile). 키는 mix와 같다.
    // activate면 새 값으로 켠다. 아니면 이미 켜져 있을 때만 도는 값을 바꾼다. 버스는 mix의 단계와
    // 이미 로드된 에셋에서 찾고, 찾지 못한 단계는 Warning을 남기고 뺀다. 막 부른
    // SaveControlMixProfile이 끝나기 전이면 앞의 값이다.
    //
    // 사용 예(게임을 시작할 때):
    //   auto loaded = audio.LoadControlMixProfile(mix, 0, true);
    //   if (!loaded && loaded.Error() == ErrorCode::NotFound) {
    //       (void)audio.ActivateControlMix(mix);   // 저장한 적이 없다
    //   }
    //
    // 오류: 프로필이 없음 NotFound, 저장된 값이 잘못됨(음수 시간·같은 버스 둘·단계 수)
    // InvalidArgument·CapacityExceeded, 설정 문맥이 없음 Unsupported, 그 밖은 믹스를 켜거나 바꾸는
    // 오류다.
    Result<ControlMixRef> LoadControlMixProfile(const ControlMixRef& mix, uint32 index,
                                                bool activate) noexcept;
    // 프로필을 지우고 사용자 파일을 저장한다. 오류는 EraseControlMixProfile과 같고, 설정 문맥이
    // 없으면 Unsupported다.
    Result<void> DeleteControlMixProfile(AssetId mix, uint32 index) noexcept;
    // 콘솔에 적은 믹스(에셋 경로나 id)의 스냅숏이다. 로드된 에셋이면 에셋 값이고, 아니면 켤 때
    // 받은 스냅숏이다. 오류: 경로를 찾지 못함(ResolveSoundAsset과 같다), 로드되지도 켜지지도 않음
    // NotReady, 컨트롤 믹스가 아님 TypeMismatch.
    Result<ControlMixRef> FindControlMix(StringView text) const noexcept;
    // 지난 묶음의 값이다(버스(bypass 포함)·생성기·bypass 아닌 patch — 참조되지 않으면 비어 있다).
    Optional<float> ControlValue(uint64 modulatorKey) const noexcept;
    // 대상 없이 참조를 하나 더한다(UE ActivateBus·ActivateGenerator·UAudioModulationDestination —
    // ControlValue로 읽는다). 같은 키는 수를 센다. 키가 MaxRetainedModulators(64)면
    // CapacityExceeded.
    Result<void> RetainControlModulator(const ControlModulatorRef& modulator) noexcept;
    Result<void> ReleaseControlModulator(uint64 modulatorKey) noexcept;
    // 도는 모듈레이터의 설정을 새 스냅숏으로 바꾼다(UE UpdateModulator). 재생, 믹스, 상위
    // 모듈레이터가 쓰는 같은 키에 닿고 버스 값·LFO 위상·envelope은 잇는다. 쓰는 곳이 없거나 더 옛
    // 스냅숏이면 아무 일도 없다. 스냅숏에 든 하위 모듈레이터(버스의 생성기, Patch의 버스)도 더
    // 새것이면 함께 바뀐다(UE는 하위를 따로 갱신한다). 그 뒤의 재생은 에셋으로 새로 만든 스냅숏을
    // 쓴다. 오류: null·잘못된 값 InvalidArgument, 한 묶음의 명령 상한(128) CapacityExceeded.
    Result<void> UpdateControlModulator(const ControlModulatorRef& modulator) noexcept;
    // 이 키를 쓰는 곳이 모두 준 스냅숏을 쓰게 바꿔 둔다(지금 도는 것과 앞으로의 재생 — 재생이
    // 에셋으로 만든 스냅숏을 가린다). 편집기가 저장하지 않은 값을 Tryout에 들려줄 때 쓴다. 바꿔 둔
    // 동안 UpdateControlModulator는 이 키에 닿지 않는다. 하위 모듈레이터의 키도 이 엔진이 쓰는
    // 객체의 키여야 한다(다른 키면 따로 도는 모듈레이터가 된다). 오류: null·잘못된 값
    // InvalidArgument, 이미 MaxModulatorOverrides(64)개를 바꿔 두었는데 새 키이거나 한 묶음의 명령
    // 상한(128)이면 CapacityExceeded.
    Result<void> OverrideControlModulator(const ControlModulatorRef& modulator) noexcept;
    // 바꿔 둔 것을 푼다. 도는 값은 다음 재생이나 UpdateControlModulator가 새 스냅숏을 줄 때 바뀐다.
    // 바꿔 두지 않은 키는 성공(아무 일 없음)이다.
    Result<void> ClearControlModulatorOverride(uint64 modulatorKey) noexcept;
    // 재생 중 모듈레이션 routing이다(UE UAudioComponent::SetModulationRouting·AddModulationRouting·
    // RemoveModulationRouting — 3.53.4절). Set은 그 대상의 모듈레이터와 routing을 바꾸고, Add는
    // 덧붙이고 Union으로, Remove는 빼고 routing은 둔다. 끝난 재생은 성공(아무 일 없음)이다. 오류:
    // null 모듈레이터 InvalidArgument, MaxDestinationModulators보다 많으면 CapacityExceeded.
    Result<void> SetModulationRouting(PlaybackHandle handle, audio::ControlDestination destination,
                                      Span<const ControlModulatorRef> modulators,
                                      ModulationRouting routing) noexcept;
    Result<void> AddModulationRouting(PlaybackHandle handle, audio::ControlDestination destination,
                                      Span<const ControlModulatorRef> modulators) noexcept;
    Result<void> RemoveModulationRouting(PlaybackHandle handle,
                                         audio::ControlDestination destination,
                                         Span<const ControlModulatorRef> modulators) noexcept;
    // 모듈레이션 테이블(버스·생성기·patch 값, 켜진 믹스 — audio.modulation)이다.
    Result<void> DescribeModulation(StringBuilderBase& out) const noexcept;

    // 호스트가 창 포커스 사건에서 부른다(audio.unfocused.volume — 3.35.9절). 기본은 true다.
    void SetApplicationForeground(bool foreground) noexcept {
        foreground_ = foreground;
    }

    // 이 엔진의 전체 음량에 잠시 곱하는 값이다(UE SetTransientPrimaryVolume). 저장하지 않고
    // audio.master.volume은 그대로다. 게임이 그 값을 바꿔도 이 배수는 남는다. 다음 프레임 끝부터
    // 걸리고, 첫 프레임 전에 정하면 소리가 새지 않는다. 기본은 1이다. 유한하지 않거나 0–1 밖이면
    // InvalidArgument이고 앞 값이 남는다.
    //
    // 사용 예(에디터가 게임 소리를 끈다):
    //   (void)audio->SetTransientMasterVolume(0.0f);
    Result<void> SetTransientMasterVolume(float volume) noexcept;

    float TransientMasterVolume() const noexcept {
        return transientMasterVolume_;
    }

    // 엔진 디코더 테이블이다(Docs/Design/AudioSystem 3.37.1절). Initialize가 내장 PCM16·ADPCM에
    // 호스트 디코더 등록부(AudioDecoderRegistry — codec 모듈이 Startup에서 채운다)의 factory를 더해
    // 만든다. 장치가 없는 실행에서도 만든다. 쿠킹 데이터 디코드(SoundClip::LoadCookedPcm)에 넘긴다.
    const audio::AudioDecoderTable& DecoderTable() const noexcept {
        return decoders_;
    }

    // 쿠킹 clip 로드(SoundClip::LoadCooked)의 엔진 설정 값이다(audio.stream.defaultloading —
    // 3.40.3절). 설정 문맥이 없으면 기본값이다.
    SoundCookedLoadOptions CookedLoadOptions() const noexcept;

    // 쿠킹 clip을 올리는 엔진 로드 도우미다(3.46.3절 — 쿠킹 clip을 쓰는 호스트는 이것 하나를
    // 부른다). 순서: 이미 같은 쿠킹 데이터면 아무것도 하지 않는다(sidecar를 열지 않는다) →
    // streamedPayload가 있으면 assets.OpenStreamedBulk(lease, ...)로 sidecar를 연다(Unsupported —
    // 그 bulk가 패키지 안이거나 범위 IO가 없음 — 이면 상주 경로) → SoundClip::LoadCooked(reader는
    // package.BulkBytes, 디코더 테이블·로드 옵션은 엔진 값). package는 lease가 가리키는 clip의
    // 패키지다. 예:
    //   auto loaded = audio->LoadCookedClip(*clip, *package, assets, lease);
    // 오류: OpenStreamedBulk의 그 밖 오류(StaleHandle 등), LoadCooked 오류. 실패하면 clip의 앞
    // 원본을 둔다. 그 뒤(같은 쿠킹 데이터라 건너뛴 때도) 후크가 할 일이 있으면 lease의 접근 범위
    // 안에서 분류 로딩 동작을 구해 ApplyStreamLoadingBehavior를 부른다(오류: 분류를 찾지 못함,
    // Retain 오류 — 다시 부르면 후크를 다시 건다). 게임 스레드 전용이다.
    Result<void> LoadCookedClip(SoundClip& clip, const Package& package, AssetManager& assets,
                                const AssetLease& lease) noexcept;

    // 로드한 에셋을 재생할 수 있게 준비한다(3.60.4절): lease의 에셋과 그것이 Hard로 닿는 모든
    // 에셋을 찾아 SoundClip은 LoadCookedClip, SoundGraph는 LoadProgram, WaveTableBank는 LoadTables,
    // ImpulseResponse는 LoadSamples를 부른다. 다른 형식은 지나간다 — 사운드가 아닌 에셋(행동 트리
    // 등)을 넘기면 그것이 가리키는 사운드가 준비된다. 부를 때마다 지금의 하드 참조를 따라가고, 이미
    // 올린 데이터는 다시 올리지 않는다. 로드한 뒤 바꾼 참조는 다음 AssetManager::Pump부터 보인다.
    // 로드 뒤 한 번 부르면 첫 재생이 기다리지 않는다. 재생할 때마다 부르지 않는다 — 아래
    // MakeLoaded*가 필요할 때만 준비한다. Pump callback 안에서도 부를 수 있다. 게임 스레드
    // 전용이다.
    //
    // 사용 예:
    //   if (auto ready = audio->PrepareAudioData(assets, lease); !ready) { return ready; }
    //
    // 오류: 무효 lease StaleHandle, AssetManager 오류, 객체 조회 오류, 위 네 함수의 오류다. 모두 그
    // 에셋을 Warning으로 남긴다. 첫 오류에서 멈춘다. 이미 올린 것은 두며, 다시 부르면 이어서 한다.
    // 쿠킹 데이터가 없는 에셋은 오류가 아니다(코드로 채운 에셋 — 데이터가 정말 없으면
    // MakePlayable이 NotReady다).
    Result<void> PrepareAudioData(AssetManager& assets, const AssetLease& lease) noexcept;

    // 필요하면 준비하고 재생 스냅숏을 만든다(SoundSource::MakePlayable). 에셋으로 재생하는 코드는
    // 이것을 쓴다. 스냅숏은 lease를 놓은 뒤에도 산다. allocator는 스레드 안전해야 하고 스냅숏보다
    // 오래 산다. 준비한 뒤에 하드 참조를 바꿨으면 새 대상을 스스로 준비한다 — 바꾼 뒤 첫
    // AssetManager::Pump부터이고, 그 전에는 NotReady다. 게임 스레드 전용이다.
    //
    // 사용 예:
    //   auto sound = audio->MakeLoadedPlayable(assets, lease, allocator);
    //   if (!sound) { return Result<void>::Failure(sound.Error()); }
    //   auto played = worldAudio->Play2D(sound.Value());
    //
    // 오류: SoundSource가 아닌 에셋 TypeMismatch, PrepareAudioData·MakePlayable의 오류.
    Result<SoundSourceRef> MakeLoadedPlayable(AssetManager& assets, const AssetLease& lease,
                                              Allocator& allocator) noexcept;
    // 엔진 오디오의 allocator에 만든다(제어 쪽이 마지막 참조를 놓아도 안전하다).
    Result<SoundSourceRef> MakeLoadedPlayable(AssetManager& assets,
                                              const AssetLease& lease) noexcept;
    // 로드한 감쇠 설정·사운드 분류·효과 체인·동시 발음 그룹 에셋의 재생 값이다(3.63.5절). 닿는 버스
    // 효과의 임펄스 응답도 준비한다. 오류: 다른 형식의 에셋 TypeMismatch, PrepareAudioData와
    // 스냅숏의 오류.
    Result<SoundAttenuationRef> MakeLoadedAttenuation(AssetManager& assets,
                                                      const AssetLease& lease) noexcept;
    Result<SoundCategoryChainRef> MakeLoadedCategory(AssetManager& assets,
                                                     const AssetLease& lease) noexcept;
    Result<SoundEffectChainRef> MakeLoadedEffectChain(AssetManager& assets,
                                                      const AssetLease& lease) noexcept;
    Result<SoundConcurrencyEntry> MakeLoadedConcurrency(AssetManager& assets,
                                                        const AssetLease& lease) noexcept;
    // 로드한 리버브 프리셋·믹서 버스·버스 효과 프리셋·커브 에셋의 값이다(3.63.9절 — 리버브 존이
    // 쓴다). 오류는 위와 같다.
    Result<ReverbPresetValue> MakeLoadedReverbPreset(AssetManager& assets,
                                                     const AssetLease& lease) noexcept;
    Result<MixBusRef> MakeLoadedBus(AssetManager& assets, const AssetLease& lease) noexcept;
    Result<MixSnapshotRef> MakeLoadedMix(AssetManager& assets, const AssetLease& lease) noexcept;
    Result<SharedPtr<const BusEffectValue>> MakeLoadedBusEffect(AssetManager& assets,
                                                                const AssetLease& lease) noexcept;
    // MakeLoadedBusEffect 값들을 차례로 이은 체인이다(빈 칸은 건너뛴다). 오류: 효과가
    // audio::MaxBusEffects보다 많음 CapacityExceeded, 할당 실패.
    Result<BusEffectChainRef>
    MakeBusEffectChain(Span<const SharedPtr<const BusEffectValue>> effects) noexcept;
    Result<SharedPtr<const TangentCurve>> MakeLoadedCurve(AssetManager& assets,
                                                          const AssetLease& lease) noexcept;
    // 로드한 clip·WaveTableBank 에셋의 SoundGraph 값이다(3.63.15절). 오류는 위와 같다.
    Result<soundgraph::SoundGraphClip> MakeLoadedGraphClip(AssetManager& assets,
                                                           const AssetLease& lease) noexcept;
    Result<WaveTableBankRef> MakeLoadedWaveTableBank(AssetManager& assets,
                                                     const AssetLease& lease) noexcept;

    // 로드한 모듈레이터 에셋의 스냅숏이다(3.63.15절). 오류는 위와 같다.
    Result<ControlModulatorRef> MakeLoadedModulator(AssetManager& assets,
                                                    const AssetLease& lease) noexcept;

    // 재생에 넘기는 공유 값의 allocator다. 제어 쪽이 마지막 참조를 놓아도 안전하다.
    Allocator& SharedValueAllocator() noexcept {
        return allocator_;
    }

    // 초를 지금 믹서의 frame 수로 바꾼다(3.35.8절). Stop의 fade처럼 mix frame을 받는 인자에 쓴다.
    // 장치가 없으면 기본 rate로 센다. 0보다 크지 않으면(NaN 포함) 0이고, uint32를 넘으면 그
    // 최댓값이다.
    //
    // 사용 예(0.5초에 걸쳐 끈다):
    //   (void)audio->Stop(playback, audio->MixFramesOf(0.5));
    uint32 MixFramesOf(double seconds) const noexcept;

    // 로딩 동작의 청크 1 후크를 건다(3.46.5·3.46.10절 — LoadCookedClip이 부르고, 쿠킹 데이터를
    // 다른 길로 올린 호스트도 부를 수 있다). categoryLoading은 분류 사슬의 로딩 동작이다(3.12절 —
    // clip이 Inherited일 때 CVar 기본보다 먼저 본다). 실효 로딩 동작이 RetainOnLoad면 청크 1을
    // 캐시에 고정하고 토큰을 clip에 둔다. PrimeOnLoad면 청크 1을 미리 읽는다(고정 없음 — 상한이면
    // 거부). 캐시가 없거나(장치 없음), 상주 형태이거나, 청크가 하나이거나, 이미 토큰이 있으면
    // 아무것도 하지 않는다. 오류: Retain 오류(로드 실패로 본다 — Warning 로그). 게임 스레드
    // 전용이다.
    Result<void> ApplyStreamLoadingBehavior(
        SoundClip& clip,
        SoundLoadingBehavior categoryLoading = SoundLoadingBehavior::Inherited) noexcept;

    // sidecar 청크 캐시 계수다(3.46.9절 — 장치가 없으면 0). 아무 스레드.
    AudioChunkCacheStats ChunkCacheStats() const noexcept;

    // 스트림 디코드 서비스다(장치가 없으면 null — 진단·시험).
    audio::AudioStreamService* StreamService() noexcept {
        return streams_.Get();
    }

    // 초기화 때 정한 실행 판정이다.
    const AudioRunTraits& RunTraits() const noexcept {
        return traits_;
    }

    // 장치다(audioOutput이 false면 nullptr). 제어 쪽 면은 부르지 않는다 — Info·계수·렌더 시간·믹서
    // Config·Null Pump·RenderAvailable(Manual 방식 시험)만 쓴다.
    audio::AudioOutputDevice* Device() noexcept {
        return device_.Get();
    }

    AudioEngineStats Stats() const noexcept;

    // 장치가 연 공간화 plugin 이름이다(3.55.2절 — 없으면 빈 값).
    StringView SpatializerName() const noexcept {
        return spatializer_ ? StringView(spatializerName_) : StringView();
    }

    // 진단·시험: 지금까지 보낸 묶음의 제어 쪽 처리가 끝날 때까지 기다린다(Thread 제어 방식 시험이
    // 시간 대기 없이 순서를 만든다 — DedicatedLane::Flush). Inline 방식·장치 없음은 할 일이 없다.
    void FlushControl() noexcept;

    // 제어 쪽 계수다(진단·시험). Inline 제어 방식·종료 drain 뒤에는 지금 값이고, Thread 방식에서는
    // 마지막으로 돌려받은 묶음의 사본이다(원자값 없이 읽어도 경합이 없다).
    AudioControlStats ControlStats() const noexcept;

private:
    struct GamePlayback {
        uint32 generation = 1;
        bool live = false;
        PlaybackStatus status = PlaybackStatus::Finished;
        PlaybackEventCallback onEvent;
        // 현재 묶음 안의 SetParameter 명령 색인 + 1(0 = 없음)과 그 묶음 번호다(합치기 — 3.35.5절).
        uint64 parameterBatch = 0;
        uint32 parameterCommand[PlaybackParameterCount] = {};
        uint32 scene = 0;
        uint32 sceneEpoch = 0;
        // 진단(3.49절): 원본 에셋·revision과 마지막 결과 이벤트다.
        AssetId asset;
        uint64 revision = 0;
        // 이 엔진에서 몇 번째로 재생했는지다(들여다보기 — 3.61.3절).
        uint64 order = 0;
        // 재생을 낸 컴포넌트다(없으면 null).
        ObjectHandle component;
        bool hasEvent = false;
        PlaybackEventKind lastKind = PlaybackEventKind::Started;
        PlaybackEndReason lastReason = PlaybackEndReason::None;
        uint64 lastMixFrame = 0;
        // 박자 재생의 내부 준비 티켓(sidecar 청크를 미리 쥔다 — Started·Ended에
        // 놓는다, 3.52.4절)이다.
        AudioReadyTicket beatTicket;
        // SoundGraph 재생의 프로그램(이름 → 입력 번호 조회 — 3.57.6절)과 모르는 파라미터 Warning을
        // 냈는지다.
        SharedPtr<const soundgraph::SoundGraphProgram> graph;
        bool graphWarned = false;
        // 보낸 그래프 교체가 끝나지 않았다(3.60b.3절).
        bool graphReplacing = false;
        // 마지막 교체가 실패했다.
        bool graphReplaceFailed = false;
        // 재생별 일시정지 요청 값이다(3.58.1절 — 같은 값이면 명령을 싣지 않는다).
        bool paused = false;
        // 관찰자에 알릴 자막(3.59.3절 — 없거나 억제했으면 null)과 시작 위치(초)·우선순위 덮어쓰기,
        // 시작을 알렸는지다.
        SoundSubtitlesRef subtitles;
        double subtitleStartSeconds = 0.0;
        Optional<float> subtitlePriority;
        bool subtitlesStarted = false;
    };

    struct GameReadyTicket {
        uint32 generation = 1;
        bool live = false;
        AudioReadyState state = AudioReadyState::Pending;
        // scene 소유면 그 scene 해제가 티켓을 해제한다.
        bool sceneOwned = false;
        uint32 scene = 0;
        uint32 sceneEpoch = 0;
        uint64 deadline = audio::UnsetMixFrame;
        SharedPtr<const SoundStreamData> data;
        // 사용 pin을 쥔 청크(앞 pinnedCount개)다.
        uint32 pinnedCount = 0;
        uint32 chunks[MaxReadyTicketChunks] = {};
    };

    struct GameScene {
        // 0이면 빈 칸이다.
        uint32 epoch = 0;
        AudioListenerPlace listener;
        bool listenerDirty = false;
        // 리스너를 한 번이라도 받았는지다(리버브 영역 질의 참여 — 3.48.5절).
        bool listenerSet = false;
        AudioOcclusionQuery* occlusionQuery = nullptr;
        SubtitleObserver* subtitleObserver = nullptr;
        // 이 scene의 기본 리버브와 영역 밖 설정이다(3.63.11절 — 없으면 엔진 기본값).
        Optional<ReverbSettingsValue> defaultReverb;
        Optional<ZoneInteriorSettings> defaultInterior;
        // 일시정지(3.44.1절): World 값·코드 값과 제어 쪽에 보낸 실효값이다.
        bool worldPaused = false;
        bool codePaused = false;
        bool sentPaused = false;

        bool Paused() const noexcept {
            return worldPaused || codePaused;
        }
    };

    struct GameEmitter {
        uint32 generation = 1;
        bool live = false;
        uint32 scene = 0;
        uint32 sceneEpoch = 0;
        Vec3d position;
        Quatd rotation = Quatd::Identity();
        // 현재 묶음 안의 위치 갱신 색인 + 1(0 = 없음)과 그 묶음 번호다(합치기).
        uint64 updateBatch = 0;
        uint32 updateIndex = 0;
    };

    // Play 요청의 위치 소스다.
    struct Placement {
        PlayPlacement kind = PlayPlacement::NonSpatial;
        Vec3d position;
        Quatd rotation = Quatd::Identity();
        AudioEmitterId emitter;
    };

    Result<void> OpenDevice(Engine& engine) noexcept;
    // 출력 backend를 만든다(호스트 옵션 factory → 등록부 → 없으면 null = Null 출력).
    UniquePtr<audio::AudioOutputBackend> CreateBackend(Engine& engine) noexcept;
    // audio.spatialization.plugin의 plugin을 만들어 spatializer_에 둔다(3.55.2절). 이름이 비었으면
    // NotFound, 등록부·factory가 없거나 만들기 실패는 Warning 뒤 그 오류다.
    Result<void> CreateSpatializer(Engine& engine) noexcept;
    // 청크 캐시를 만든다(audio.stream.cachekb — 3.46.4절 Boot 검사).
    Result<void> CreateChunkCache(Engine& engine, uint32 maxStreams) noexcept;
    // 쿠킹 데이터를 올린다(LoadCookedClip의 sidecar 열기 + SoundClip::LoadCooked).
    Result<void> LoadCookedData(SoundClip& clip, const Package& package, AssetManager& assets,
                                const AssetLease& lease) noexcept;
    // 이 매니저의 이 객체를 준비한 기록이 있는지다(preparedAssets_).
    bool HasPreparedRecord(const AssetManager& assets, const AssetLease& lease) const noexcept;
    // 에셋 하나의 오디오 데이터를 올린다(PrepareAudioData — 형식이 다르면 할 일 없음).
    Result<void> PrepareLoadedAsset(AssetManager& assets, const AssetLease& lease) noexcept;
    // lease의 대표 에셋이 Asset이면 준비한 뒤 make(asset, registry, access)의 값을 준다
    // (AudioDataPreparation.cpp 안에서만 쓴다). 준비한 기록이 있으면 먼저 만들어 보고, NotReady일
    // 때만 다시 준비한다(준비한 뒤에 바뀐 참조 — 3.67.5절).
    template <class Asset, class Value, class Make>
    Result<Value> MakeLoadedValue(AssetManager& assets, const AssetLease& lease,
                                  Make make) noexcept;
    Result<void> StartControl() noexcept;
    Result<PlaybackHandle> Accept(const SoundSourceRef& sound, PlayOptions& options,
                                  AudioSceneId scene, const Placement& placement) noexcept;
    bool IsLiveScene(AudioSceneId scene) const noexcept;
    // World 값(AudioWorldSubsystem이 프레임마다 넣는다 — 3.44.1절).
    friend class AudioWorldSubsystem;
    void SetSceneWorldPaused(AudioSceneId scene, bool paused) noexcept;
    // Play 수락 때의 첫 차폐 검사다(3.42.7절 — 공급자·위치가 있을 때만 checked).
    void FirstOcclusionCheck(const SoundSourceRef& sound, AudioSceneId scene,
                             const Placement& placement, uint64 owner,
                             ControlCommand& command) const noexcept;
    void PushEmitterUpdate(uint32 slot) noexcept;
    // 제어 쪽 차폐 요청에 답한다(다음 묶음의 SetOcclusion 명령).
    void AnswerOcclusion(const OcclusionRequest& request) noexcept;
    bool OcclusionDisabled(Engine& engine) const noexcept;
    void FlushDeferredOcclusionAnswers() noexcept;
    // 믹스·분류 명령을 이번 묶음에 넣는다(제어가 없으면 할 일 없음).
    Result<void> PushMixCommand(ControlCommand& command) noexcept;
    void SnapshotScenes() noexcept;
    Result<void> ValidateOptions(const SoundSourceRef& sound,
                                 const PlayOptions& options) const noexcept;
    // 신호 버스 원본(SignalBusSound)을 mix rate의 길이로 바꾼 사본을 만든다(3.54.4절).
    Result<SoundSourceRef> MakeSignalPlayable(const SoundSourceRef& sound) const noexcept;
    // 믹서의 rate다. 장치가 없으면 기본 rate다.
    uint32 MixSampleRate() const noexcept;
    // FailIfNotReady 검사다(시작 수위를 덮는 청크가 모두 캐시에 있는지 — 아니면 NotReady).
    Result<void> CheckStartReady(const SoundSourceRef& sound, uint32 startFrame) const noexcept;
    GameReadyTicket* FindReadyTicket(AudioReadyTicket ticket) noexcept;
    void ReleaseTicketPins(GameReadyTicket& ticket) noexcept;
    // Pending·MissedDeadline 티켓의 청크를 다시 본다(실패 → Failed, 모두 있음 → Ready, 기한 →
    // MissedDeadline).
    void RefreshReadyTicket(GameReadyTicket& ticket) noexcept;
    // 살아 있는 티켓을 모두 다시 본다(OnFrameEnd — 3.46.11절).
    void RefreshReadyTickets() noexcept;
    void FreeReadyTicket(uint32 slot) noexcept;
    // 모든 티켓(scene이 있으면 그 scene 티켓만)을 해제한다.
    void ReleaseReadyTickets(const AudioSceneId* scene) noexcept;
    GamePlayback* FindLive(PlaybackHandle handle) noexcept;
    // SoundGraph 파라미터 명령을 넣는다(이름 조회·타입 검사는 여기서 — 3.57.6절).
    Result<void>
    SendGraphParameter(PlaybackHandle handle, StringView name, soundgraph::SoundPinType type,
                       const soundgraph::SoundValue& value,
                       SharedPtr<const soundgraph::SoundGraphParameterValue> holder = {}) noexcept;
    // 소유자 값 파라미터다(만들기 실패는 그 오류).
    Result<void>
    SendGraphHolder(PlaybackHandle handle, StringView name,
                    Result<SharedPtr<const soundgraph::SoundGraphParameterValue>> made) noexcept;
    const GamePlayback* FindLive(PlaybackHandle handle) const noexcept;
    void Deliver(const PlaybackEvent& event) noexcept;
    // 끝이 아닌 결과를 콜백에 전하고 콜백을 다시 둔다.
    void CallPlaybackCallback(const PlaybackEvent& event) noexcept;
    Result<void> SendFade(PlaybackHandle handle, const PlayFade& fade, bool fadeOut) noexcept;
    // 자막(3.59.3절 — AudioSubtitles.cpp): CVar 읽기, 이 재생의 자막을 보일 곳이 있는지, 관찰자
    // 알림이다.
    void RefreshSubtitlesEnabled() noexcept;
    bool DeliversSubtitles(const SoundPlayable& playable, const PlayOptions& options,
                           uint32 scene) noexcept;
    void NotifySubtitlesStarted(PlaybackHandle handle) noexcept;
    void NotifySubtitlesEnded(PlaybackHandle handle) noexcept;
    void FreeSlot(uint32 slot) noexcept;
    float MasterGainTarget(Engine& engine) const noexcept;
    // 비활성 창 때문에 음량이 바뀌기 시작하거나 끝난 때를 로그에 남긴다(3.68.2절).
    void LogUnfocusedVolume(Engine& engine) noexcept;
    // audio.otherapps.interrupt에 맞춰 오디오 포커스를 요청하거나 놓는다(프레임마다).
    void UpdateAudioFocus(Engine& engine) noexcept;
    void ReleaseAudioFocus() noexcept;
    void SubmitCurrent() noexcept;
    void ProcessBatch(ControlBatch* batch) noexcept;
    void Drain() noexcept;

    Allocator& allocator_;
    AudioRunTraits traits_;
    AudioEngineHostOptions options_;
    audio::AudioDecoderTable decoders_;
    // 준비를 마친 대표 에셋이다(MakeLoaded*는 매니저와 객체가 같으면 의존을 다시 찾지 않고 먼저
    // 만들어 본다. 다시 로드한 에셋은 객체가 달라 새로 준비하고 칸을 덮는다).
    struct PreparedAudioData {
        const AssetManager* manager = nullptr;
        ObjectHandle object;
    };

    HashMap<AssetId, PreparedAudioData, SeededHash<AssetId>> preparedAssets_;
    // 장치보다 먼저 선언한다(믹서가 서비스의 깨우기 신호를 쥐므로 장치가 먼저 파괴된다).
    UniquePtr<audio::AudioStreamService> streams_;
    // sidecar 청크 캐시(3.46.4절)다. 서비스의 깨우기 신호를 쥐므로 서비스 뒤에 선언한다(먼저
    // 파괴된다). 종료는 Drain 5단계다.
    SharedPtr<AudioChunkCache> chunkCache_;
    // 공간화 plugin 인스턴스(3.55.2절)다. 믹서가 빌리므로 장치보다 먼저 선언한다(장치가 먼저
    // 파괴된다). 이름은 audio.spatialization.plugin 값이다(없으면 빈 값).
    UniquePtr<audio::AudioSpatializer> spatializer_;
    static constexpr uint32 MaxSpatializerNameBytes = 63;
    char spatializerName_[MaxSpatializerNameBytes + 1] = {};
    UniquePtr<audio::AudioOutputDevice> device_;
    UniquePtr<AudioDeviceContext> context_;
    // DedicatedLane은 Task 모듈(Private 의존)이라 불투명하게 둔다.
    struct Control;
    UniquePtr<Control> control_;
    // 모듈레이션 게임 쪽 테이블(private 타입 — AudioModulationApi.cpp)이다.
    struct ModulationState;
    UniquePtr<ModulationState> modulation_;
    Result<void> StartModulationState() noexcept;
    Result<void>
    PushModulationCommand(const engine_audio_detail::ModulationCommand& command) noexcept;
    void CollectModulation(ControlBatch& batch) noexcept;
    // 제어 쪽이 읽은 믹스 값을 기다리는 저장에 넣는다.
    void CollectMixCaptures(const ControlBatch& batch) noexcept;
    // 답을 받은 프로필 저장을 청한 순서대로 끝낸다. stopping이면 답이 없는 것도 Cancelled로 끝낸다.
    void FinishControlMixProfileSaves(bool stopping) noexcept;
    // 앱이 뒤로 간 동안 기다리는 저장을 다음 프레임 없이 끝낸다(3.65.3절). callback이 이어서 청한
    // 저장도 정해진 횟수까지 끝낸다. 제어 쪽이 쉬게 하지 못하면 AnswerMixCapturesInBackground가
    // 거짓이다.
    void FinishControlMixProfileSavesInBackground() noexcept;
    bool AnswerMixCapturesInBackground() noexcept;
    Result<void> PushModulationRouting(PlaybackHandle handle, audio::ControlDestination destination,
                                       Span<const ControlModulatorRef> modulators,
                                       ModulationRouting routing, uint8 edit) noexcept;
    // 박자 시계 게임 쪽 테이블(private 타입 — AudioBeatClockApi.cpp)이다.
    struct BeatState;
    UniquePtr<BeatState> beat_;
    Result<void> StartBeatState() noexcept;
    void CollectBeatEvents(ControlBatch& batch) noexcept;
    void DeliverBeatEvents() noexcept;
    void RemoveBeatClocksOf(AudioSceneId scene) noexcept;
    Result<BeatCommandId> QueueBeatCommand(BeatClockId clock,
                                           engine_audio_detail::BeatQuantizedKind kind,
                                           const audio::BeatBoundary& boundary,
                                           const audio::BeatTempo* tempo, BeatClockId other,
                                           BeatCommandCallback callback) noexcept;
    Result<void> ValidateBeatPlay(const BeatPlay& beat) const noexcept;
    Result<BeatCommandId> ReserveBeatCommand(BeatClockId clock,
                                             BeatCommandCallback callback) noexcept;
    void ReleaseBeatCommand(BeatCommandId command) noexcept;
    Result<void> SendBeatClockCommand(BeatClockId clock,
                                      engine_audio_detail::BeatControlCommandType type,
                                      bool cancelPending) noexcept;
    // SoundGraph 출력 감시 테이블(3.57.44절 f7a1b — AudioGraphWatchApi.cpp)이다. 놓으면
    // generation을 올린다.
    struct GameGraphWatch {
        uint32 generation = 1;
        bool live = false;
        soundgraph::SoundPinType type = soundgraph::SoundPinType::Float;
        GraphOutputReading reading;
    };

    GameGraphWatch* FindGraphWatch(GraphOutputWatch watch) noexcept;
    const GameGraphWatch* FindGraphWatch(GraphOutputWatch watch) const noexcept;
    void CollectGraphWatches(const ControlBatch& batch) noexcept;
    void ResetGraphWatchTriggers() noexcept;
    Array<GameGraphWatch> graphWatches_;
    Array<GamePlayback> playbacks_;
    // 내부 준비 티켓을 쥔 박자 재생 수다(0이면 프레임 끝 실패 검사를 건너뛴다 — 3.52.4절).
    uint32 beatTickets_ = 0;
    Array<uint32> freeSlots_;
    Array<PlaybackHandle> ignored_;
    Array<PlaybackEvent> delivering_;
    Array<GameScene> scenes_;
    Array<uint32> sceneEpochs_;
    Array<GameEmitter> emitters_;
    Array<GameReadyTicket> readyTickets_;
    Array<uint32> freeReadyTickets_;
    GlobalFocusSettings focusSettings_;
    SoundCategoryChainRef defaultCategory_;
    MixSnapshotRef defaultBaseMix_;
    // 버스 설정과 실행 배수 테이블이다(3.45.8절 — 묶음에는 바뀐 것만 싣는다).
    struct GameBusModifier {
        uint64 key = 0;
        float volume = 1.0f;
        float wet = 1.0f;
        float dry = 1.0f;
    };

    enum class BusModifierKind : uint8 {
        Volume,
        Wet,
        Dry
    };

    Result<void> SetBusModifier(const MixBusRef& bus, BusModifierKind kind, float value) noexcept;
    MixBusRef masterBus_;
    MixBusRef baseDefaultBus_;
    bool busSettingsDirty_ = false;
    Array<GameBusModifier> busModifiers_;
    // 수동으로 켠 신호 버스 키(3.54.4절 — IsSignalBusActive가 본다)다.
    Array<uint64> manualSignalBuses_;
    // 장치 리버브(3.48.3절): 켠 리버브 테이블(켠 순서 order), 기본 리버브, 다음 묶음에 목표를
    // 실을지다.
    struct GameActiveReverb {
        uint64 tag = 0;
        uint64 order = 0;
        ReverbPresetValue preset;
        float priority = 0.0f;
        float volume = 0.0f;
        float fadeSeconds = 0.0f;
    };

    const GameActiveReverb* TopActiveReverb() const noexcept;
    // 리버브 영역 원본 테이블(3.48.5절)과 묶음 채우기다.
    struct GameReverbZone {
        uint64 id = 0;
        AudioSceneId scene;
        VolumeShape shape;
        ReverbZoneRef value;
    };

    void FillReverbBatch(ControlBatch& batch) noexcept;
    void RemoveReverbZonesOf(AudioSceneId scene) noexcept;
    Array<GameReverbZone> reverbZones_;
    uint64 nextReverbZoneId_ = 1;
    bool zonesFullSync_ = true;
    bool zoneFullWarned_ = false;
    bool zoneShapeWarned_ = false;
    ZoneInteriorSettings defaultInterior_;
    // 진단(3.49절): 마지막 버스 meter, meter 켜기, 진행 중 캡처(버퍼·경로·형식), 묶인 설정
    // 문맥이다.
    void CollectDiagnostics(const ControlBatch& batch) noexcept;
    // 장치 교체 계기를 보고 교체를 시작하거나 끝난 교체를 거둔다(OnFrameBegin — 3.50.8절).
    void UpdateDeviceSwap(Engine& engine) noexcept;
    // 마이크 입력: 묶음마다 stream Update(장치 사라짐), 종료 때 Shutdown(3.57.45.6절).
    void UpdateCaptures() noexcept;
    // 앱이 뒤로 간 동안의 멈춤이다(AudioSuspension.cpp).
    void SetSuspended(bool suspended) noexcept;
    // since(ns) 뒤로 소리가 흐른 시간이다: 마지막 멈춤 동안은 뺀다. since가 앞날이면 0이다.
    uint64 SoundNanosecondsSince(uint64 since) const noexcept;
    void ShutdownCaptures() noexcept;
    // 장치가 멈춰 끝나지 않을 캡처를 버리고 Warning을 남긴다(Drain).
    void DiscardOutputCapture() noexcept;
    // 완료한 캡처에서 파일로 쓸 표본이다(쓴 수를 버퍼·frame 경계로 자른다).
    Span<const float> CapturedSamples(usize count) const noexcept;
    // 듣기 둘이 함께 쓴다: 링을 만들고 명령을 싣는다.
    Result<SignalBusListener> Listen(const SignalBusTarget* bus, uint32 channels,
                                     uint32 capacityFrames) noexcept;
    Array<AudioBusMeterSample> busMeters_;
    Array<AudioSignalBusMeterSample> signalBusMeters_;
    bool busMetering_ = false;
    bool busMeteringRequested_ = false;
    // 들여다보기(3.61.3절 — AudioInspection.cpp): 켠 수, 마지막 값, 끝난 재생, 끄기·solo와 그것을
    // 아직 제어에 보내지 않았는지다.
    void PrepareInspection(ControlBatch& batch) noexcept;
    void CollectInspection(ControlBatch& batch) noexcept;
    void RecordPlaybackEnd(const GamePlayback& playback, const PlaybackEvent& event) noexcept;
    uint32 inspections_ = 0;
    bool snapshotsReceived_ = false;
    Array<AudioPlaybackSnapshot> playbackSnapshots_;
    Array<AudioListenerSnapshot> listenerSnapshots_;
    Array<AudioControlMixSnapshot> controlMixSnapshots_;
    Array<AudioPlaybackEnd> playbackEnds_;
    uint64 nextPlaybackEndSerial_ = 1;
    uint64 nextPlaybackOrder_ = 1;
    SoundAudition audition_;
    bool auditionDirty_ = false;
    PlaybackHandle visualizedPlayback_;
    bool visualizationRequested_ = false;
    // 콘솔의 경로 조회에 쓴다(에셋이 없는 실행이면 null). 오디오보다 뒤에 정리된다.
    EngineAssetsSubsystem* assets_ = nullptr;
    SoundPathResolver soundPathResolver_;
    // 연 때의 audio.voices.max다(실효 상한의 위 끝 — 3.50.9절).
    uint32 maxVoices_ = 0;
    SharedPtr<AudioCaptureBuffer> capture_;
    bool captureStopRequested_ = false;
    // 마지막 캡처의 결과다(None이면 파일을 썼다).
    ErrorCode captureError_ = ErrorCode::NotReady;
    // 장치 교체(3.50.8절): Null 복귀 재시도 시각이다.
    uint64 deviceRetryNanoseconds_ = 0;
    // 재시도 간격(ms)이다. Null 재시도가 실패할 때마다 두 배(상한 MaxDeviceRetryMs)다.
    uint32 deviceRetryMs_ = 0;
    // 다음 프레임에 간격을 기다리지 않고 다시 연다(AudioFocusGained — 3.62.7절).
    bool retryDeviceNow_ = false;
    String capturePath_;
    uint32 captureChannels_ = 0;
    uint32 captureRate_ = 0;
    config::ConfigContext* boundSettings_ = nullptr;
    Array<GameActiveReverb> activeReverbs_;
    uint64 nextReverbOrder_ = 0;
    ReverbSettingsValue defaultReverb_;
    bool reverbDirty_ = true;
    // audio.reverb.quad(시작 때 읽음 — 3.47.6절)다.
    audio::ReverbQuadBehavior reverbQuad_ = audio::ReverbQuadBehavior::QuadMatched;
    // 이번 프레임 끝에 정한 차폐 허용(mute·audio.occlusion.disable이 아님)이다. 다음 프레임의 Play
    // 첫 검사와 요청 응답이 쓴다.
    bool occlusionEnabled_ = true;
    // 묶음에 넣지 못한 차폐 응답이다(다음 프레임 끝에 다시 넣는다 — 제어 쪽 대기가 남지 않게).
    struct DeferredOcclusionAnswer {
        PlaybackHandle handle;
        uint32 sequence = 0;
        bool occluded = false;
    };

    Array<DeferredOcclusionAnswer> deferredOcclusionAnswers_;
    Array<uint32> freeEmitters_;
    // 아직 제어 쪽에 보내지 못한 scene 해제다(명령 할당 실패 — 다음 프레임 끝에 다시 보낸다).
    Array<AudioSceneId> pendingSceneRemovals_;
    bool emitterFullWarned_ = false;
    Array<ControlBatch*> freeBatches_;
    ControlBatch* current_ = nullptr;
    BoundedSpscQueue<ControlBatch*> returned_;
    uint64 batchSerial_ = 1;
    AudioControlStats lastControlStats_;
    // 마이크 입력 registry(호스트 옵션 또는 HostServices — 없으면 null)와 엔진이 연 stream이다.
    const audio::AudioCaptureBackendRegistry* captureRegistry_ = nullptr;
    Array<WeakPtr<audio::AudioCaptureStream>> captures_;
    // 앞 프레임의 렌더 시간 스냅숏이다(trace 구간 최대 — 3.50.10절).
    audio::AudioTimingHistogram lastRenderTiming_;
    bool foreground_ = true;
    // 비활성 창의 음량을 쓰는 중이라고 알렸는지다.
    bool unfocusedVolumeLogged_ = false;
    // 앱이 뒤로 가 출력과 마이크를 멈췄다. 두 시각은 마지막 멈춤의 시작과 끝이다(ns).
    bool suspended_ = false;
    // 뒤로 간 동안의 저장을 끝내는 중이다. callback이 청한 저장은 바깥 호출이 이어서 끝낸다.
    bool finishingBackgroundSaves_ = false;
    uint64 suspendedAtNanoseconds_ = 0;
    uint64 resumedAtNanoseconds_ = 0;
    // 오디오 포커스(3.62.6절): 플랫폼 기능, 요청해 두었는지, 다른 앱이 가져가지 않았는지다.
    // 요청하지 않으면 늘 가진 것으로 본다.
    audio::AudioFocusApi focus_;
    bool focusRequested_ = false;
    bool focusHeld_ = true;
    float transientMasterVolume_ = 1.0f;
    bool accepting_ = false;
    // 엔진에 설정 문맥이 있었는지다(CVar를 읽을 수 있다).
    bool hasSettings_ = false;
    // audio.subtitles.enabled 값과, World 없는 재생의 자막 Warning을 냈는지다(3.59.3절).
    bool subtitlesEnabled_ = true;
    bool engineSubtitlesWarned_ = false;
    bool drained_ = true;
    AudioEngineStats stats_;
};

// 종료 꼬리 판정이다(3.35.9절 4단계): 출력 링이 렌더된 frame을 renderedFrames까지 다 냈는지.
// 소비량에서 underrun 무음을 뺀 값과 비교한다(underrun 무음은 렌더한 소리가 아니다).
ROCKS_ENGINEAUDIO_API bool IsOutputTailPlayed(const audio::AudioOutputRingCounters& counters,
                                              uint64 renderedFrames) noexcept;

// Engine 설정 목록에 넣을 생성 정보다(이름 "Audio").
ROCKS_ENGINEAUDIO_API EngineSubsystemType AudioEngineSubsystemType() noexcept;

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::AudioEngineSubsystem, ROCKS_ENGINEAUDIO_API)
