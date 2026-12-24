#pragma once

#include <EngineAudio/AudioPlayState.h>
#include <EngineAudio/AudioPlayback.h>
#include <AudioAssets/AttenuationSettings.h>
#include <AudioAssets/ConcurrencyGroup.h>
#include <AudioAssets/SoundCategory.h>
#include <AudioAssets/SoundSource.h>
#include <AudioAssets/SoundSourceRef.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Object/AssetId.h>
#include <Object/Event.h>
#include <Object/SoftObjectRef.h>
#include <World/SceneComponent.h>

// 위치를 따라가는 사운드 컴포넌트다(Docs/Design/AudioSystem 3.8.3·3.35.8절, UE UAudioComponent
// 대응). 등록되면 오디오 시스템 상태(SystemStateKind::Audio)로 emitter를 잡고, 위치가 바뀔 때마다
// emitter를 옮긴다. 재생은 그 emitter에 붙으므로 컴포넌트를 해제하면(파괴·맵 교체·GC) 재생이
// 끝난다(UE bStopWhenOwnerDestroyed 기본과 같은 결과).
//
// 소리는 레벨에 저장되는 에셋 참조(sound — 3.63.3절)로 정한다. 등록되면 로드하고, 로드가 끝난 뒤
// 게임이 시작된다(OnStart). 코드로 만든 소리는 SetSound로 넣는다. 둘 중 나중에 정한 것 하나만 쓴다.
//
// 사용 예:
//   auto component = world.AddComponent<AudioComponent>(actor);
//   world.With<AudioComponent>(component.Value(), [&](AudioComponent& audio) noexcept {
//       return audio.SetSoundAsset(windAsset);   // SoftObjectRef<SoundSource>
//   });   // autoActivate면 로드 뒤 OnStart에서 재생한다
//
// 스레드: World의 게임 스레드 전용이다.
namespace rocks {

class AudioWorldSubsystem;
struct ComponentAssetReady;

ROCKS_CLASS(DisplayName = "Audio", Category = "Audio")
class ROCKS_ENGINEAUDIO_API AudioComponent final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit AudioComponent(Allocator& allocator) noexcept;

    // 사운드 값에 곱하는 배수다(volume [0, MaxVoiceGain], pitch [MinPitch, MaxPitch]).
    ROCKS_PROPERTY(Edit, Category = "Sound", Min = 0, Max = 4,
                   Help = "Volume scale applied to the sound.")
    float volumeMultiplier = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Sound", Min = 0.4, Max = 2,
                   Help = "Pitch scale applied to the sound.")
    float pitchMultiplier = 1.0f;
    // OnStart에서 사운드가 있으면 재생한다(UE bAutoActivate 기본 true). 편집 World에는 OnStart가
    // 없어 자동 재생하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Activation",
                   Help = "Play the sound when the component starts.")
    bool autoActivate = true;
    // 꺼지면(OnDisable) 재생을 멈춘다.
    ROCKS_PROPERTY() bool stopOnDisable = true;
    // 켜면 사운드 우선순위 대신 priority를 쓴다(UE bOverridePriority·Priority — 3.41.1절).
    ROCKS_PROPERTY(Edit, Category = "Sound", InlineToggle) bool overridePriority = false;
    ROCKS_PROPERTY(Edit, Category = "Sound", Min = 0, Max = 100, EnableIf = "overridePriority",
                   DisplayAfter = "highPassFilterFrequency",
                   Help = "Priority used instead of the sound priority.")
    float priority = DefaultSoundPriority;
    // 켜면 one-shot도 voice를 잃을 때 끝나지 않고 남아 다시 경쟁한다(UE
    // bShouldRemainActiveIfDropped).
    ROCKS_PROPERTY() bool remainActiveIfDropped = false;
    // 켜면 재생이 끝날 때(자연 끝·Stop 등 모든 끝) component를 파괴한다(UE bAutoDestroy —
    // Docs/Design/AudioSystem 3.35.8절). 그 사이나 끝 알림 안에서 새 Play가 시작됐으면 남긴다.
    // AudioWorldSubsystem::SpawnSoundAttached가 켠다.
    ROCKS_PROPERTY() bool autoDestroy = false;
    // 분류 값과 OR한다(UE bAlwaysPlay·bIsUISound — 3.43.4절).
    ROCKS_PROPERTY() bool alwaysPlay = false;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Sound", DisplayName = "Is UISound",
                   Help = "Keep playing while the game is paused.")
    bool isUiSound = false;
    // 리버브 send를 켠다(UE bReverb 거짓 — 분류 reverb와 OR, 3.48.3절).
    ROCKS_PROPERTY() bool reverb = false;
    // 재생 LPF·HPF다(UE bEnableLowPassFilter·LowPassFilterFrequency 20000,
    // bEnableHighPassFilter·HighPassFilterFrequency 0 — 3.43.1절, [0, 20000] Hz).
    ROCKS_PROPERTY(Edit, Category = "Sound", InlineToggle) bool enableLowPassFilter = false;
    ROCKS_PROPERTY(Edit, Category = "Sound", Min = 0, Max = 20000, Units = "Hertz",
                   EnableIf = "enableLowPassFilter", DisplayAfter = "pitchMultiplier")
    float lowPassFilterFrequency = MaxAttenuationFilterFrequency;
    ROCKS_PROPERTY(Edit, Category = "Sound", InlineToggle) bool enableHighPassFilter = false;
    ROCKS_PROPERTY(Edit, Category = "Sound", Min = 0, Max = 20000, Units = "Hertz",
                   EnableIf = "enableHighPassFilter", DisplayAfter = "lowPassFilterFrequency")
    float highPassFilterFrequency = 0.0f;
    // 차폐 검사 간격(초 — UE OcclusionCheckInterval 0.1, [−1, 60])이다. 컴포넌트 재생은 늘 이 값을
    // 쓴다.
    ROCKS_PROPERTY(
        Edit, Category = "Occlusion", Min = -1, Max = 60, Units = "Seconds",
        Help =
            "Seconds between occlusion checks. A negative value checks once when playback starts.")
    float occlusionCheckInterval = 0.1f;

    // 거짓이면 컴포넌트의 소리를 2D로 낸다. 감쇠도 쓰지 않는다(UE bAllowSpatialization — 3.63.5절).
    // 다음 Play부터 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Attenuation",
                   Help = "Place the sound in the world. When off, the sound plays in 2D and "
                          "ignores attenuation.")
    bool allowSpatialization = true;

    // 켜면 사운드의 자막을 띄우지 않는다(UE bSuppressSubtitles — 3.59.3절).
    ROCKS_PROPERTY(Edit, Category = "Subtitles", Help = "Do not show the subtitles of the sound.")
    bool suppressSubtitles = false;
    // 켜면 사운드 자막의 우선순위 대신 subtitlePriority를 쓴다(UE bOverrideSubtitlePriority·
    // SubtitlePriority).
    ROCKS_PROPERTY(Edit, Category = "Subtitles", InlineToggle)
    bool overrideSubtitlePriority = false;
    ROCKS_PROPERTY(Edit, Category = "Subtitles", Min = 0, EnableIf = "overrideSubtitlePriority",
                   DisplayAfter = "suppressSubtitles",
                   Help = "Priority used instead of the priorities of the subtitles.")
    float subtitlePriority = DefaultSubtitlePriority;

    // 재생 알림이다(3.63.7절). 게임 스레드에서 오고, 받는 함수가 컴포넌트를 파괴하거나 다시
    // 재생해도 된다. World가 끝나는 중이거나 컴포넌트가 해제될 때는 오지 않는다.
    // 사용 예:
    //   (void)audio.playbackFinished.TryAddLambda([]() noexcept { ... });
    //
    // PlayState()가 바뀔 때마다 한 번 온다(UE OnAudioPlayStateChanged). 멈추고 바로 다시 재생해
    // 값이 같으면 오지 않는다.
    ROCKS_PROPERTY(Category = "Audio", Params = "state") Event<AudioPlayState> playStateChanged;
    // 재생이 끝까지 갔거나, Stop·FadeOut이나 엔진이 끝냈다(UE OnAudioFinished). 시작하지 못한
    // 재생과, 소리를 바꾸거나 Play를 다시 불러 멈춘 재생에는 오지 않는다. Stop은 상태를 바로
    // 바꾸고 이 알림은 소리가 다 멎은 뒤에 온다.
    ROCKS_PROPERTY(Category = "Audio") Event<> playbackFinished;
    // 재생이 가상이 됐거나(true) 돌아왔다(UE OnAudioVirtualizationChanged).
    ROCKS_PROPERTY(Category = "Audio", Params = "virtualized") Event<bool> virtualizationChanged;

    // 레벨에 저장되는 사운드 에셋을 정한다(UE SetSound — 3.63.3절). 등록된 동안이면 바로 로드한다.
    // 재생 중이면(로드를 기다리는 재생 포함) 멈추고 새 소리로 처음부터 다시 재생한다. 그동안
    // autoDestroy는 컴포넌트를 파괴하지 않는다. 빈 참조면 멈추고 소리를 비운다. 같은 참조면 할 일이
    // 없다. 오류: 할당 실패(참조와 재생은 그대로).
    Result<void> SetSoundAsset(const SoftObjectRef<SoundSource>& asset) noexcept;

    // 지금 에셋 참조다(코드 소리를 쓰면 null).
    const SoftObjectRef<SoundSource>& SoundAsset() const noexcept {
        return soundAsset_;
    }

    // 에셋(사운드·감쇠·분류·동시 발음 그룹) 로드를 기다리는 중이다. 모두 끝나거나 실패하면
    // 거짓이다.
    bool IsAssetLoadPending() const noexcept;

    // 코드로 만든 소리를 쓴다(PCM 큐·마이크·SoundGraph 등). 에셋 참조는 비운다. 재생 중이면
    // SetSoundAsset처럼 다시 재생한다. 빈 값이면 멈추고 소리를 비운다. 오류: 다시 재생의
    // 오류(Play와 같다 — 소리는 이미 바뀌었다).
    Result<void> SetSound(SoundSourceRef sound) noexcept;

    // 지금 재생 스냅숏이다(에셋 로드 전·실패면 빈 값).
    const SoundSourceRef& Sound() const noexcept {
        return sound_;
    }

    // 사운드의 감쇠 대신 쓸 감쇠 에셋이다(UE AttenuationSettings — 3.63.5절). 등록된 동안이면 바로
    // 로드하고, 준비되면 재생 중인 소리에도 낸다. 빈 참조면 사운드 것을 쓴다. 오류: 할당
    // 실패(그대로).
    Result<void> SetAttenuationAsset(const SoftObjectRef<AttenuationSettings>& asset) noexcept;
    const SoftObjectRef<AttenuationSettings>& AttenuationAsset() const noexcept {
        return attenuationAsset_;
    }

    // 코드로 만든 감쇠를 쓴다(UE AdjustAttenuation). 에셋 참조는 비우고, 재생 중인 소리에도 바로
    // 낸다. 빈 값이면 사운드 것을 쓴다. 오류: 범위 밖 값 InvalidArgument(그대로).
    // 예: AttenuationSettings::MakeRef(allocator, registry, access)로 만든 값.
    Result<void> SetAttenuation(SoundAttenuationRef attenuation) noexcept;
    // 지금 쓰는 컴포넌트 감쇠다(없거나 로드 전이면 빈 값 — 사운드 것을 쓴다).
    const SoundAttenuationRef& Attenuation() const noexcept {
        return attenuation_;
    }

    // 다음 Play부터 사운드의 동시 발음 그룹 대신 쓸 그룹 에셋이다(UE
    // UAudioComponent::ConcurrencySet — 3.63.5절). 빈 참조와 되풀이는 건너뛴다. 빈 목록이면 사운드
    // 것을 쓴다. 오류: MaxConcurrencyGroups보다 많으면 CapacityExceeded, 할당 실패(그대로).
    Result<void> SetConcurrencyAssets(Span<const SoftObjectRef<ConcurrencyGroup>> assets) noexcept;
    Span<const SoftObjectRef<ConcurrencyGroup>> ConcurrencyAssets() const noexcept {
        return concurrencyAssets_.View();
    }

    // 다음 Play부터 쓸 그룹을 코드로 정한다(3.41.2절). 에셋 참조는 비운다. 빈 목록이면 사운드 것을
    // 쓴다. 항목은 ConcurrencyGroup::MakeEntry로 만든다. 오류: MaxConcurrencyGroups보다 많으면
    // CapacityExceeded, 키 0·범위 밖 설정은 InvalidArgument(그대로).
    Result<void> SetConcurrency(Span<const SoundConcurrencyEntry> entries) noexcept;

    // 다음 Play부터 사운드 분류 대신 쓸 분류 에셋이다(UE SoundClassOverride — 3.63.5절). 빈 참조면
    // 사운드 것을 쓴다. 오류: 할당 실패(그대로).
    Result<void> SetCategoryAsset(const SoftObjectRef<SoundCategory>& asset) noexcept;
    const SoftObjectRef<SoundCategory>& CategoryAsset() const noexcept {
        return categoryAsset_;
    }

    // 다음 Play부터 쓸 분류 사슬을 코드로 정한다(3.43.1절). 에셋 참조는 비운다. 빈 ref면 사운드
    // 것을 쓴다.
    void SetCategory(SoundCategoryChainRef chain) noexcept;

    // 다음 Play부터 쓸 재생 층 모듈레이션 대상·routing이다(UE ModulationRouting — 3.53.4절). 빈
    // Optional이면 모든 대상 Inherit다. 값은 ValidateSoundModulationValue를 거친다(오류
    // InvalidArgument).
    Result<void> SetModulation(Optional<SoundModulationValue> modulation) noexcept;
    // 재생 층 routing을 고치고 재생 중이면 그 재생에도 낸다(UE SetModulationRouting·Add·Remove —
    // 오류는 AudioEngineSubsystem의 같은 함수와 같다).
    Result<void> SetModulationRouting(audio::ControlDestination destination,
                                      Span<const ControlModulatorRef> modulators,
                                      ModulationRouting routing) noexcept;
    Result<void> AddModulationRouting(audio::ControlDestination destination,
                                      Span<const ControlModulatorRef> modulators) noexcept;
    Result<void> RemoveModulationRouting(audio::ControlDestination destination,
                                         Span<const ControlModulatorRef> modulators) noexcept;

    // 버스 send(UE SetSubmixSend — 3.45.9절)다. 재생 중이면 그 재생에만 내고, 아니면 다음 Play
    // 한 번에 쓸 send로 둔다(같은 버스면 level만 바꾼다 — UE PendingSubmixSends). 빈 ref·음수·
    // 비유한은 InvalidArgument, 서로 다른 버스가 MaxVoiceSends를 넘으면 CapacityExceeded다.
    Result<void> SetBusSend(const MixBusRef& bus, float level) noexcept;

    // 신호 버스 send(UE SetAudioBusSendPreEffect·PostEffect·PostAttenuation — 3.54.4절)다. 재생
    // 중이면 그 재생에만 내고, 아니면 다음 Play 한 번에 쓸 send로 둔다(같은 대상·지점이면 level만
    // 바꾼다). 대상은 SignalBus·SignalBusSound의 Target()이다. 잘못된 대상·음수·비유한은
    // InvalidArgument, 서로 다른 대상·지점이 MaxSoundSignalBusSends를 넘으면 CapacityExceeded다.
    Result<void> SetSignalBusSend(audio::AudioSignalStage stage, const SignalBusTarget& bus,
                                  float level) noexcept;

    // emitter에 붙여 재생한다. 재생 중이면 먼저 멈춘다(UE Play와 같다). 에셋을 로드하는 중이면
    // 성공하고, 로드가 끝나면 재생한다(3.63.3절). 오류: 사운드 없음·범위 밖 배수(InvalidArgument),
    // 에셋을 로드하지 못함(NotReady), 그 밖은 AudioWorldSubsystem::PlayAttached와 같다. 등록
    // 전이거나 World에 AudioWorldSubsystem이 없으면 NotReady다.
    Result<void> Play(uint32 startFrame = 0) noexcept;

    // 0에서 level까지 seconds 동안 올리며 재생한다(UE FadeIn — 3.63.7절). 나머지는 Play와 같다.
    // 오류: 음수·비유한 seconds, [0, MaxVoiceGain] 밖 level은 InvalidArgument, 그 밖은 Play와
    // 같다. 예: audio.FadeIn(2.0f).
    Result<void> FadeIn(float seconds, float level = 1.0f, uint32 startFrame = 0,
                        AudioFadeCurve curve = AudioFadeCurve::Linear) noexcept;
    // level까지 내린 뒤 끝낸다(UE FadeOut). 로드를 기다리는 재생은 취소한다. 재생이 없거나 level이
    // 지금 목표보다 작지 않으면 할 일이 없다. 이미 더 일찍 끝나기로 했으면 그 시각에 끝난다.
    // 오류: 범위 밖 값은 InvalidArgument, 할당 실패.
    Result<void> FadeOut(float seconds, float level = 0.0f,
                         AudioFadeCurve curve = AudioFadeCurve::Linear) noexcept;
    // 지금 크기에서 level로 seconds 동안 바꾼다(UE AdjustVolume). volumeMultiplier와 따로 곱한다.
    // level이 0이면 다 내린 뒤 끝난다. 끝내기로 한 재생은 크기를 올려도 정해진 시각에 끝난다.
    // 로드를 기다리는 재생이면 시작할 크기를 바꾸고(0이면 취소), 재생이 없으면 할 일이 없다. 오류는
    // FadeOut과 같다.
    Result<void> AdjustVolume(float seconds, float level,
                              AudioFadeCurve curve = AudioFadeCurve::Linear) noexcept;

    // 지금 재생 상태다(UE GetPlayState).
    AudioPlayState PlayState() const noexcept;
    // 지금 재생이 가상이다: 들리지 않아 voice 없이 시간만 간다(UE IsVirtualized).
    bool IsVirtualized() const noexcept;

    // 재생을 멈춘다(없으면 할 일 없음). 로드를 기다리는 재생은 취소한다.
    void Stop(uint32 fadeFrames = audio::DefaultStopFadeFrames) noexcept;

    // 재생 결과가 아직 끝나지 않았거나(Pending·Playing) 로드를 기다리는 재생이 있다. 일시정지여도
    // 참이다(UE IsPlaying과 같다).
    bool IsPlaying() const noexcept;

    // 재생별 일시정지다(UE UAudioComponent::SetPaused — 3.58.1절). 값은 컴포넌트에 남아 다음 Play도
    // 멈춘 채 시작하고, Stop은 지우지 않는다. 재생 중이면 바로 반영한다(소리·시계가 멈추고, 풀면
    // 멈춘 곳에서 이어진다 — AudioEngineSubsystem::SetPlaybackPaused). 예: 대화 창을 여는 동안
    // 주변 소리 컴포넌트만 SetPaused(true). 오류: 할당 실패(값은 남고 지금 재생에는 실리지 않는다 —
    // 같은 값으로 다시 부르면 실린다).
    Result<void> SetPaused(bool paused) noexcept;
    bool IsPaused() const noexcept {
        return paused_;
    }

    // 배수를 바꾸고 재생 중이면 바로 반영한다. 범위 밖·비유한 값은 InvalidArgument다.
    Result<void> SetVolumeMultiplier(float value) noexcept;
    // 재생 LPF·HPF를 켜고 끄거나 주파수를 바꾼다(UE SetLowPassFilterEnabled·Frequency,
    // SetHighPassFilterEnabled·Frequency — 3.43.1절). 재생 중이면 바로 반영한다. 오류: [0, 20000]
    // 밖은 InvalidArgument.
    Result<void> SetLowPassFilter(bool enabled, float frequency) noexcept;
    Result<void> SetHighPassFilter(bool enabled, float frequency) noexcept;
    Result<void> SetPitchMultiplier(float value) noexcept;

    PlaybackHandle Playback() const noexcept {
        return playback_;
    }

    AudioEmitterId Emitter() const noexcept {
        return emitter_;
    }

    // 에셋을 로드하는 동안 거짓이다(UE의 하드 참조처럼 로드 뒤에 시작한다 — EngineRuntime 33.4절).
    bool IsReadyToStart() const noexcept override;
    void OnStart() noexcept override;
    void OnDisable() noexcept override;

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;
    void OnTransformUpdated() noexcept override;

private:
    AudioWorldSubsystem* Subsystem() const noexcept;
    // 이 World에서 소리가 날 수 있는가(엔진 오디오가 있고 출력하는 실행 — 아니면 로드하지 않는다).
    bool CanHearSound() const noexcept;
    // 지금 재생이 끝나지 않았다(로드 대기는 세지 않는다).
    bool HasActivePlayback() const noexcept;
    // 지금 재생만 멈춘다(로드 대기는 그대로).
    void StopPlayback(uint32 fadeFrames) noexcept;
    // 소리를 바꾸기 전 차례다: 재생·로드 대기·옛 요청을 놓고 소리를 비운다. 재생 중이었으면 참이다.
    bool DropSound() noexcept;
    // Play·FadeIn의 본체다. 상태 알림은 부른 쪽이 한다.
    Result<void> StartPlay(uint32 startFrame, const Optional<PlayFade>& fade) noexcept;

    // 페이드·상태·알림이다(AudioComponentPlayback.cpp — 3.63.7절). 아래에서 알림을 내는 함수는
    // 자신을 파괴할 수 있으므로, 부른 뒤 멤버를 만지지 않는다.
    //
    // 재생 결과 콜백이 부른다. 마지막으로 시작한 재생의 것만 본다.
    void OnPlaybackEvent(const PlaybackEvent& event) noexcept;
    // 재생 중이거나 로드를 기다리는 재생에 페이드를 건다(fadeOut이면 내린 뒤 끝낸다).
    Result<void> SendFade(const PlayFade& fade, bool fadeOut) noexcept;
    // 새 재생의 페이드 상태로 되돌린다.
    void ResetFadeState(const Optional<PlayFade>& fade) noexcept;
    // 상태가 바뀌었으면 알린다.
    void RefreshPlayState() noexcept;
    // 시작하지 못하고 끝난 재생이다(로드 실패·대기 취소).
    void FinishUnstartedPlay() noexcept;
    // 재생이 끝난 뒤 차례다: 끝 알림(finished면) → 상태 알림 → autoDestroy.
    void FinishPlayback(bool finished) noexcept;
    void DestroyFinished() noexcept;

    // 에셋 로드다(AudioComponentAssets.cpp — 3.63.3·3.63.5절).
    static void OnSoundReady(const ComponentAssetReady& ready) noexcept;
    static void OnAttenuationReady(const ComponentAssetReady& ready) noexcept;
    static void OnCategoryReady(const ComponentAssetReady& ready) noexcept;
    static void OnConcurrencyReady(const ComponentAssetReady& ready) noexcept;
    // 준비된 값을 컴포넌트에 넣고(실패면 Warning 뒤 빈 값) 기다리던 재생을 잇는다.
    template <class Value>
    static void DeliverAsset(const ComponentAssetReady& ready, Result<Value> value,
                             void (AudioComponent::*apply)(const ComponentAssetReady&,
                                                           Value) noexcept) noexcept;
    void ApplyLoadedSound(const ComponentAssetReady& ready, SoundSourceRef sound) noexcept;
    void ApplyLoadedAttenuation(const ComponentAssetReady& ready,
                                SoundAttenuationRef attenuation) noexcept;
    void ApplyLoadedCategory(const ComponentAssetReady& ready,
                             SoundCategoryChainRef chain) noexcept;
    void ApplyLoadedConcurrency(const ComponentAssetReady& ready,
                                SoundConcurrencyEntry entry) noexcept;
    void RequestSound() noexcept;
    void RequestAttenuation() noexcept;
    void RequestCategory() noexcept;
    void RequestConcurrency() noexcept;
    void RequestAsset(uint32 slot, const AssetId& asset, StringView path, TypeId type,
                      void (*ready)(const ComponentAssetReady&) noexcept) noexcept;
    void ReleaseAsset(uint32 slot) noexcept;
    bool IsLoading(uint32 slot) const noexcept;
    // 동시 발음 그룹 요청과 에셋에서 온 항목을 놓는다(참조 목록과 코드 항목은 그대로).
    void DropConcurrencyAssets() noexcept;
    // 지금 감쇠를 재생 중인 소리에 낸다.
    void SendAttenuation() noexcept;
    // 기다리던 재생이 있고 로드가 모두 끝났으면 재생한다.
    void PlayAfterLoad() noexcept;
    // 에셋 필드의 Apply다(리플렉션 쓰기·undo — EngineRuntime 33.3절 1).
    void RestartSoundLoad() noexcept;
    void RestartAttenuationLoad() noexcept;
    void RestartCategoryLoad() noexcept;
    void RestartConcurrencyLoad() noexcept;

    // 재생할 사운드 에셋이다(UE Sound). 리플렉션 쓰기는 setter와 Apply를 지나 다시 로드한다.
    ROCKS_PROPERTY(ReadOnly, Apply = "RestartSoundLoad", Name = "sound", Edit, Category = "Sound",
                   Help = "Sound the component plays.")
    SoftObjectRef<SoundSource> soundAsset_;
    ROCKS_SETTER(AssignSoundAsset, soundAsset_)
    // 사운드의 감쇠·동시 발음 그룹·분류 대신 쓸 에셋이다(3.63.5절).
    ROCKS_PROPERTY(ReadOnly, Apply = "RestartAttenuationLoad", Name = "attenuation", Edit,
                   Category = "Attenuation", EnableIf = "allowSpatialization",
                   Help = "Attenuation used instead of the attenuation of the sound.")
    SoftObjectRef<AttenuationSettings> attenuationAsset_;
    ROCKS_SETTER(AssignAttenuationAsset, attenuationAsset_)
    ROCKS_PROPERTY(ReadOnly, Apply = "RestartConcurrencyLoad", Name = "concurrency", Edit,
                   Category = "Concurrency", MaxElements = 8,
                   Help = "Concurrency groups used instead of the groups of the sound.")
    Array<SoftObjectRef<ConcurrencyGroup>> concurrencyAssets_;
    ROCKS_SETTER(AssignConcurrencyAssets, concurrencyAssets_)
    ROCKS_PROPERTY(ReadOnly, Apply = "RestartCategoryLoad", Name = "category", Edit, Advanced,
                   Category = "Sound", DisplayName = "Category Override",
                   Help = "Sound category used instead of the category of the sound.")
    SoftObjectRef<SoundCategory> categoryAsset_;
    ROCKS_SETTER(AssignCategoryAsset, categoryAsset_)

    // 생성 allocator다(재생 결과 콜백을 만든다).
    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    ROCKS_NATIVE() SoundSourceRef sound_;
    // sound_가 에셋에서 왔다(해제하면 비운다 — 다시 등록하면 다시 로드한다).
    ROCKS_NATIVE() bool soundFromAsset_ = false;
    // 컴포넌트 감쇠와, 에셋에서 온 값인지다.
    ROCKS_NATIVE() SoundAttenuationRef attenuation_;
    ROCKS_NATIVE() bool attenuationFromAsset_ = false;
    ROCKS_NATIVE() bool categoryFromAsset_ = false;
    // 에셋에서 온 동시 발음 항목이다(목록 자리마다 하나, 준비된 자리의 bit).
    ROCKS_NATIVE() uint32 loadedConcurrencyMask_ = 0;
    ROCKS_NATIVE() SoundConcurrencyEntry loadedConcurrency_[MaxConcurrencyGroups];
    // 로드를 기다리는 재생과 그 시작 위치·시작 페이드다.
    ROCKS_NATIVE() bool awaitingSound_ = false;
    ROCKS_NATIVE() uint32 awaitingStartFrame_ = 0;
    ROCKS_NATIVE() Optional<PlayFade> awaitingFade_;
    ROCKS_NATIVE() PlaybackHandle playback_;
    // 결과를 듣는 재생이다: 끝나면 알리고 autoDestroy가 파괴한다(소리를 바꾸느라 멈춘 재생은
    // 아니다).
    ROCKS_NATIVE() PlaybackHandle lastPlayback_;
    // lastPlayback_이 시작했는지와, 끝을 알리지 않을지다(컴포넌트를 해제하며 멈춘 재생).
    ROCKS_NATIVE() bool playbackStarted_ = false;
    ROCKS_NATIVE() bool endsQuietly_ = false;
    // 지금 재생의 페이드 상태와 목표 크기, 가상 여부다.
    ROCKS_NATIVE() bool fadingIn_ = false;
    ROCKS_NATIVE() bool fadingOut_ = false;
    ROCKS_NATIVE() float fadeTarget_ = 1.0f;
    ROCKS_NATIVE() bool virtualized_ = false;
    // 마지막으로 알린 상태다.
    ROCKS_NATIVE() AudioPlayState notifiedState_ = AudioPlayState::Stopped;
    ROCKS_NATIVE() AudioEmitterId emitter_;
    ROCKS_NATIVE() uint32 concurrencyCount_ = 0;
    ROCKS_NATIVE() SoundConcurrencyEntry concurrency_[MaxConcurrencyGroups];
    ROCKS_NATIVE() SoundCategoryChainRef category_;
    // 재생별 일시정지 값이다(UE bIsPaused도 UPROPERTY가 아니다 — 3.58.1절).
    ROCKS_NATIVE() bool paused_ = false;
    // 재생 층 모듈레이션(3.53.4절)이다.
    ROCKS_NATIVE() Optional<SoundModulationValue> modulation_;
    // 다음 Play에 쓸 버스 send다(UE PendingSubmixSends).
    ROCKS_NATIVE() uint32 busSendCount_ = 0;
    ROCKS_NATIVE() PlayBusSend busSends_[audio::MaxVoiceSends];
    // 다음 Play에 쓸 신호 버스 send다(3.54.4절).
    ROCKS_NATIVE() uint32 signalBusSendCount_ = 0;
    ROCKS_NATIVE() PlaySignalBusSend signalBusSends_[MaxSoundSignalBusSends];
};

} // namespace rocks
