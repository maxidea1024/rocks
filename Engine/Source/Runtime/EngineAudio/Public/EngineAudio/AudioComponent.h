#pragma once

#include <Base/Compiler.h>
#include <EngineAudio/AudioPlayState.h>
#include <EngineAudio/AudioPlayback.h>
#include <EngineAudio/ComponentGraphParameters.h>
#include <EngineAudio/ComponentModulationSettings.h>
#include <EngineAudio/SoundGraphParameter.h>
#include <AudioAssets/AttenuationSettings.h>
#include <AudioAssets/ConcurrencyGroup.h>
#include <AudioAssets/SoundCategory.h>
#include <AudioAssets/SoundEffectChain.h>
#include <AudioAssets/SoundSource.h>
#include <AudioAssets/SoundSourceRef.h>
#include <Base/TypeTraits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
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

class AudioEngineSubsystem;
class AudioWorldSubsystem;
struct ComponentAssetReady;

// 재생을 시작할 자리다. 초는 소리의 표본률을 알아야 frame이 되므로 재생할 때 바꾼다.
struct ComponentPlayStart {
    uint32 frame = 0;
    // 0이면 frame을 쓴다.
    float seconds = 0.0f;
};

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
    // Play마다 음량과 피치에 곱할 값을 뽑는 범위다(UE VolumeModulationMin·Max,
    // PitchModulationMin·Max — 3.63.15절). 뽑은 값은 그 재생이 끝날 때까지 남는다. 둘이 같으면 늘
    // 그 값이다.
    ROCKS_PROPERTY(Edit, Category = "Randomization", DisplayName = "Volume (Min)", Min = 0, Max = 4,
                   Help = "Lowest random volume scale. A new scale is picked for every playback.")
    float volumeRandomMin = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Randomization", DisplayName = "Volume (Max)", Min = 0, Max = 4,
                   Help = "Highest random volume scale. A new scale is picked for every playback.")
    float volumeRandomMax = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Randomization", DisplayName = "Pitch (Min)", Min = 0.4,
                   Max = 2,
                   Help = "Lowest random pitch scale. A new scale is picked for every playback.")
    float pitchRandomMin = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Randomization", DisplayName = "Pitch (Max)", Min = 0.4,
                   Max = 2,
                   Help = "Highest random pitch scale. A new scale is picked for every playback.")
    float pitchRandomMax = 1.0f;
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

    // 켜면 SoundGraph 파라미터를 바꿔도 재생 중인 소리에는 내지 않고 다음 Play부터 쓴다(UE
    // bDisableParameterUpdatesWhilePlaying — 3.63.15절).
    ROCKS_PROPERTY(Edit, Advanced, Category = "Parameters",
                   Help = "Use changed graph parameters from the next playback only.")
    bool disableParameterUpdatesWhilePlaying = false;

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
    ROCKS_PROPERTY(Category = "Audio", Params = "state", ScriptAssignable)
    Event<AudioPlayState> playStateChanged;
    // 재생이 끝까지 갔거나, Stop·FadeOut이나 엔진이 끝냈다(UE OnAudioFinished). 시작하지 못한
    // 재생과, 소리를 바꾸거나 Play를 다시 불러 멈춘 재생에는 오지 않는다. Stop은 상태를 바로
    // 바꾸고 이 알림은 소리가 다 멎은 뒤에 온다.
    ROCKS_PROPERTY(Category = "Audio", ScriptAssignable) Event<> playbackFinished;
    // 재생이 가상이 됐거나(true) 돌아왔다(UE OnAudioVirtualizationChanged).
    ROCKS_PROPERTY(Category = "Audio", Params = "virtualized", ScriptAssignable)
    Event<bool> virtualizationChanged;

    // 레벨에 저장되는 사운드 에셋을 정한다(UE SetSound — 3.63.3절). 등록된 동안이면 바로 로드한다.
    // 재생 중이면(로드를 기다리는 재생 포함) 멈추고 새 소리로 처음부터 다시 재생한다. 그동안
    // autoDestroy는 컴포넌트를 파괴하지 않는다. 빈 참조면 멈추고 소리를 비운다. 같은 참조면 할 일이
    // 없다. 오류: 할당 실패(참조와 재생은 그대로).
    ROCKS_FUNCTION(ScriptCallable)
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
    ROCKS_FUNCTION(ScriptCallable)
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
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetCategoryAsset(const SoftObjectRef<SoundCategory>& asset) noexcept;
    const SoftObjectRef<SoundCategory>& CategoryAsset() const noexcept {
        return categoryAsset_;
    }

    // 다음 Play부터 쓸 분류 사슬을 코드로 정한다(3.43.1절). 에셋 참조는 비운다. 빈 ref면 사운드
    // 것을 쓴다.
    void SetCategory(SoundCategoryChainRef chain) noexcept;

    // 다음 Play부터 사운드의 효과 체인 대신 걸 체인 에셋이다(UE SetSourceEffectChain — 3.72.3절).
    // 빈 참조면 사운드 것을 건다. 사운드의 효과를 끄려면 칸이 없는 체인을 넣는다. 오류: 할당
    // 실패(그대로).
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetEffectChainAsset(const SoftObjectRef<SoundEffectChain>& asset) noexcept;
    const SoftObjectRef<SoundEffectChain>& EffectChainAsset() const noexcept {
        return effectChainAsset_;
    }

    // 다음 Play부터 걸 체인을 코드로 정한다. 에셋 참조는 비운다. 빈 ref면 사운드 것을 건다.
    void SetEffectChain(SoundEffectChainRef chain) noexcept;

    // 레벨에 저장되는 재생 층 모듈레이션이다(UE ModulationRouting — 3.63.15절). 등록된 동안이면
    // 모듈레이터를 바로 로드하고, 준비되면 재생 중인 소리에도 라우팅을 낸다(기본값은 다음
    // Play부터). 코드로 정한 값(SetModulation 등)이 있으면 그것을 쓴다. 오류: 대상 하나의
    // 모듈레이터가 MaxDestinationModulators보다 많으면 CapacityExceeded, 할당 실패(그대로).
    Result<void> SetModulationSettings(const ComponentModulationSettings& settings) noexcept;
    const ComponentModulationSettings& ModulationSettings() const noexcept {
        return modulationSettings_;
    }

    // 다음 Play부터 쓸 재생 층 모듈레이션 대상·routing이다(UE ModulationRouting — 3.53.4절). 빈
    // Optional이면 저장된 설정을 쓴다. 재생 중인 소리는 바꾸지 않는다. 값은
    // ValidateSoundModulationValue를 거친다(오류 InvalidArgument).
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

    // 레벨에 저장되는 SoundGraph 파라미터다(UE DefaultParameters — 3.63.15절). Play마다 그래프의 첫
    // 블록 전에 보낸다. 이름이 비면 쓰지 않고, 같은 이름이 둘이면 뒤의 것을 쓴다. 에셋 값은 로드가
    // 끝나야 재생을 시작한다. 그래프가 아닌 소리에는 보내지 않는다. 오류: 할당 실패(그대로).
    Result<void> SetParameters(Span<const SoundGraphParameter> parameters) noexcept;
    Span<const SoundGraphParameter> Parameters() const noexcept {
        return parameters_.View();
    }

    // 코드로 정하는 SoundGraph 파라미터다(UE SetFloatParameter 등). 값은 컴포넌트에 남아 다음
    // Play에도 쓰이고, 재생 중이면 바로 낸다. 같은 이름의 저장된 값보다 먼저다. 저장하지는 않는다.
    // clip과 bank는 데이터가 올라와 있어야 한다. 엔진 오디오가 없으면 할 일이 없다.
    // 예: engine.SetFloatParameter("Rpm", 3200.0f).
    // 오류: 빈 이름·비유한 수·MaxSoundGraphArray를 넘는 배열은 InvalidArgument, 데이터가 없는
    // clip·bank와 AudioWorldSubsystem이 없는 World는 NotReady, 할당 실패.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetFloatParameter(StringView name, float value) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetIntParameter(StringView name, int32 value) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetBoolParameter(StringView name, bool value) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetTimeParameter(StringView name, double seconds) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetStringParameter(StringView name, StringView text) noexcept;
    Result<void> SetClipParameter(StringView name, const SoundClip* clip) noexcept;
    Result<void> SetWaveTableParameter(StringView name, Span<const float> samples) noexcept;
    Result<void> SetWaveTableBankParameter(StringView name, const WaveTableBank* bank) noexcept;
    Result<void> SetFloatArrayParameter(StringView name, Span<const float> values) noexcept;
    Result<void> SetIntArrayParameter(StringView name, Span<const int32> values) noexcept;
    Result<void> SetBoolArrayParameter(StringView name, Span<const bool> values) noexcept;
    Result<void> SetTimeArrayParameter(StringView name, Span<const double> seconds) noexcept;
    Result<void> SetStringArrayParameter(StringView name, Span<const StringView> texts) noexcept;
    Result<void> SetClipArrayParameter(StringView name,
                                       Span<const SoundClip* const> clips) noexcept;
    Result<void> SetWaveTableBankArrayParameter(StringView name,
                                                Span<const WaveTableBank* const> banks) noexcept;
    // 재생 중인 그래프의 trigger 입력을 낸다(UE SetTriggerParameter). 남기지 않는다. 재생 중이
    // 아니거나 disableParameterUpdatesWhilePlaying이면 할 일이 없다. 오류: 빈 이름은
    // InvalidArgument.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> TriggerParameter(StringView name) noexcept;
    // 코드로 정한 파라미터를 모두 지운다(UE ResetParameters). 다음 Play부터 저장된 값으로 돌아가고,
    // 재생 중인 소리는 그대로다.
    ROCKS_FUNCTION(ScriptCallable)
    void ResetParameters() noexcept;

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
    ROCKS_FUNCTION(Pure, ScriptCallable)
    AudioPlayState PlayState() const noexcept;
    // 지금 재생이 가상이다: 들리지 않아 voice 없이 시간만 간다(UE IsVirtualized).
    ROCKS_FUNCTION(Pure, ScriptCallable)
    bool IsVirtualized() const noexcept;

    // 재생을 멈춘다(없으면 할 일 없음). 로드를 기다리는 재생은 취소한다. 효과
    // 체인이 꼬리를 남기면 메아리는 마저 난다.
    void Stop(uint32 fadeFrames = audio::DefaultStopFadeFrames) noexcept;

    // 재생 결과가 아직 끝나지 않았거나(Pending·Playing) 로드를 기다리는 재생이 있다. 일시정지여도
    // 참이다(UE IsPlaying과 같다).
    ROCKS_FUNCTION(Pure, ScriptCallable)
    bool IsPlaying() const noexcept;

    // 재생별 일시정지다(UE UAudioComponent::SetPaused — 3.58.1절). 값은 컴포넌트에 남아 다음 Play도
    // 멈춘 채 시작하고, Stop은 지우지 않는다. 재생 중이면 바로 반영한다(소리·시계가 멈추고, 풀면
    // 멈춘 곳에서 이어진다 — AudioEngineSubsystem::SetPlaybackPaused). 예: 대화 창을 여는 동안
    // 주변 소리 컴포넌트만 SetPaused(true). 오류: 할당 실패(값은 남고 지금 재생에는 실리지 않는다 —
    // 같은 값으로 다시 부르면 실린다).
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetPaused(bool paused) noexcept;
    ROCKS_FUNCTION(Pure, ScriptCallable)
    bool IsPaused() const noexcept {
        return paused_;
    }

    // 배수를 바꾸고 재생 중이면 바로 반영한다. 범위 밖·비유한 값은 InvalidArgument다.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetVolumeMultiplier(float value) noexcept;
    // 재생 LPF·HPF를 켜고 끄거나 주파수를 바꾼다(UE SetLowPassFilterEnabled·Frequency,
    // SetHighPassFilterEnabled·Frequency — 3.43.1절). 재생 중이면 바로 반영한다. 오류: [0, 20000]
    // 밖은 InvalidArgument.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetLowPassFilter(bool enabled, float frequency) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetHighPassFilter(bool enabled, float frequency) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetPitchMultiplier(float value) noexcept;

    // --- Sparks 함수 ---

    // 위의 기본 인자가 있는 함수를 Sparks에서 부르는 것이다(리플렉션 함수는 기본 인자를 가질 수
    // 없다 — 3.63.15절). 규칙과 오류는 같은 이름의 C++ 함수와 같다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "Play") Result<void> ScriptPlay() noexcept;
    // startSeconds초 자리부터 재생한다(UE Play의 StartTime). 오류: 음수·비유한 값과 소리의 끝을
    // 넘은 자리는 InvalidArgument, 그 밖은 Play와 같다. 로드를 기다리는 재생의 끝을 넘은 자리는
    // 로드 뒤에 Warning을 남기고 재생하지 않는다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "PlayFrom")
    Result<void> ScriptPlayFrom(float startSeconds) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "Stop") void ScriptStop() noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "FadeIn")
    Result<void> ScriptFadeIn(float seconds, float level, AudioFadeCurve curve) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "FadeOut")
    Result<void> ScriptFadeOut(float seconds, float level, AudioFadeCurve curve) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "AdjustVolume")
    Result<void> ScriptAdjustVolume(float seconds, float level, AudioFadeCurve curve) noexcept;

    // 이 컴포넌트의 설정(감쇠·분류·동시 발음·필터·모듈레이션 등)으로 만든 재생 선택이다. 볼륨과
    // 피치, 일시정지, 이번 Play에만 쓰는 send는 들어 있지 않다.
    PlayOptions MakePlayOptions() const noexcept;
    // 이 컴포넌트의 자리에서 다른 소리를 하나 낸다. 컴포넌트의 재생과 따로여서 Stop이나 알림에 들지
    // 않고, 컴포넌트가 해제되면 끝난다. 오류: 등록 전이거나 World 오디오가 없으면 NotReady, 그 밖은
    // AudioWorldSubsystem::PlayAttached와 같다.
    // 예: audio.PlayHere(voice, audio.MakePlayOptions()).
    Result<PlaybackHandle> PlayHere(const SoundSourceRef& sound, PlayOptions options) noexcept;

    PlaybackHandle Playback() const noexcept {
        return playback_;
    }

    AudioEmitterId Emitter() const noexcept {
        return emitter_;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 에디터 뷰포트의 표시다(Docs/Design/AudioSystem 3.63.13절). 자동으로 재생하지 않는 소리의
    // 아이콘은 회색이다. 고르면 감쇠 모양을 그린다. 소리를 다 읽기 전이나 2D 소리에는 없다.
    AssetId EditorSprite() const noexcept override;
    Color EditorSpriteTint() const noexcept override;
    void AppendEditorSelectionLines(ShapeLineList& lines) const noexcept override;
#endif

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
    // 지금 재생이 끝나지 않았다(로드 대기는 세지 않는다).
    bool HasActivePlayback() const noexcept;
    // 지금 재생만 멈춘다(로드 대기는 그대로).
    void StopPlayback(uint32 fadeFrames) noexcept;
    // 소리를 바꾸기 전 차례다: 재생·로드 대기·옛 요청을 놓고 소리를 비운다. 재생 중이었으면 참이다.
    bool DropSound() noexcept;
    // Play·FadeIn의 본체다. 상태 알림은 부른 쪽이 한다.
    Result<void> StartPlay(ComponentPlayStart start, const Optional<PlayFade>& fade) noexcept;

    // 페이드·상태·알림이다(AudioComponentPlayback.cpp — 3.63.7절). 아래에서 알림을 내는 함수는
    // 자신을 파괴할 수 있으므로, 부른 뒤 멤버를 만지지 않는다.
    //
    // 재생 결과 콜백이 부른다. 마지막으로 시작한 재생의 것만 본다.
    void OnPlaybackEvent(const PlaybackEvent& event) noexcept;
    // 재생에 보낼 배수다(필드 값 × 뽑은 값, 재생이 받는 범위로 자른다).
    float PlaybackVolume() const noexcept;
    float PlaybackPitch() const noexcept;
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

    // SoundGraph 파라미터다(AudioComponentParameters.cpp — 3.63.15절).
    using GraphParameterRef = SharedPtr<const soundgraph::SoundGraphParameterValue>;
    // 코드 값을 남길 엔진 오디오다(소리를 내지 않는 실행이면 null). 오류: 빈 이름은
    // InvalidArgument, AudioWorldSubsystem이 없는 World는 NotReady.
    Result<AudioEngineSubsystem*> ParameterEngine(StringView name) const noexcept;
    // 값을 남기고, 재생 중이면 낸다. 값의 오류는 그대로 돌려준다.
    Result<void> StoreArgument(StringView name, Result<SoundGraphArgument> argument) noexcept;
    // make로 내용을 쥐는 값을 만들어 StoreArgument한다.
    template <class Argument>
    Result<void> StoreOwned(StringView name,
                            Result<GraphParameterRef> (*make)(Allocator&, Argument) noexcept,
                            TypeIdentityT<Argument> argument) noexcept;
    Result<void> SendParameter(StringView name, const SoundGraphArgument& argument) noexcept;
    // 저장된 값과 코드 값을 지금 재생에 모두 낸다.
    void SendParameters() noexcept;
    // 저장된 값이 바뀌었고 로드가 끝났으면 재생 중인 소리에 낸다.
    void SendChangedParameters() noexcept;
    // 저장된 값 하나를 만든다. asset은 다음 에셋 자리다(쓴 만큼 커진다).
    Result<SoundGraphArgument> MakeSavedParameter(Allocator& allocator,
                                                  const SoundGraphParameter& parameter,
                                                  uint32& asset) const noexcept;
    bool PlaysGraph() const noexcept;
    bool UpdatesPlayingParameters() const noexcept;
    bool AreParametersLoading() const noexcept;
    // 저장된 파라미터가 쓰는 에셋이 이미 요청한 것과 같은가다.
    bool KeepsParameterAssets() const noexcept;
    void RequestParameters() noexcept;
    void DropParameterAssets() noexcept;
    void RestartParameterLoad() noexcept;
    static void OnParameterClipReady(const ComponentAssetReady& ready) noexcept;
    static void OnParameterBankReady(const ComponentAssetReady& ready) noexcept;
    void ApplyLoadedParameterClip(const ComponentAssetReady& ready,
                                  soundgraph::SoundGraphClip clip) noexcept;
    void ApplyLoadedParameterBank(const ComponentAssetReady& ready, WaveTableBankRef bank) noexcept;

    // 저장된 모듈레이션이다(AudioComponentModulation.cpp — 3.63.15절).
    bool AreModulatorsLoading() const noexcept;
    // 이미 요청한 에셋이 지금 설정의 참조와 같은지다(값과 라우팅만 바뀌면 다시 로드하지 않는다).
    bool KeepsModulators() const noexcept;
    void RequestModulators() noexcept;
    void DropModulators() noexcept;
    void RestartModulationLoad() noexcept;
    static void OnModulatorReady(const ComponentAssetReady& ready) noexcept;
    void ApplyLoadedModulator(const ComponentAssetReady& ready,
                              ControlModulatorRef modulator) noexcept;
    // 로드가 모두 끝났으면 저장된 설정으로 재생 값을 짜고 재생 중인 소리에 낸다.
    void BuildSavedModulation() noexcept;
    void SendSavedModulation() noexcept;

    // 에셋 로드다(AudioComponentAssets.cpp — 3.63.3·3.63.5절).
    static void OnSoundReady(const ComponentAssetReady& ready) noexcept;
    static void OnAttenuationReady(const ComponentAssetReady& ready) noexcept;
    static void OnCategoryReady(const ComponentAssetReady& ready) noexcept;
    static void OnEffectChainReady(const ComponentAssetReady& ready) noexcept;
    static void OnConcurrencyReady(const ComponentAssetReady& ready) noexcept;
    // 준비된 값을 컴포넌트에 넣고(실패면 Warning 뒤 빈 값) 기다리던 재생을 잇는다.
    template <class Value>
    static void DeliverAsset(const ComponentAssetReady& ready, Result<Value> value,
                             void (AudioComponent::*apply)(const ComponentAssetReady&,
                                                           Value) noexcept) noexcept;
    void ApplyLoadedSound(const ComponentAssetReady& ready, SoundSourceRef sound) noexcept;
    void ApplyLoadedAttenuation(const ComponentAssetReady& ready,
                                SoundAttenuationRef attenuation) noexcept;
#if ROCKS_WITH_EDITOR_DATA
    void ApplyShownAttenuation(const ComponentAssetReady& ready,
                               SoundAttenuationRef attenuation) noexcept;
#endif
    void ApplyLoadedCategory(const ComponentAssetReady& ready,
                             SoundCategoryChainRef chain) noexcept;
    void ApplyLoadedEffectChain(const ComponentAssetReady& ready,
                                SoundEffectChainRef chain) noexcept;
    void ApplyLoadedConcurrency(const ComponentAssetReady& ready,
                                SoundConcurrencyEntry entry) noexcept;
    void RequestSound() noexcept;
    void RequestAttenuation() noexcept;
    void RequestCategory() noexcept;
    void RequestEffectChain() noexcept;
    void RequestConcurrency() noexcept;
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
    void RestartEffectChainLoad() noexcept;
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
    // 사운드의 효과 체인 대신 걸 체인이다(3.72.3절).
    ROCKS_PROPERTY(ReadOnly, Apply = "RestartEffectChainLoad", Name = "effectChain", Edit,
                   Category = "Effects", DisplayName = "Source Effect Chain",
                   Help = "Effect chain used instead of the effect chain of the sound.")
    SoftObjectRef<SoundEffectChain> effectChainAsset_;
    ROCKS_SETTER(AssignEffectChainAsset, effectChainAsset_)
    // 저장된 SoundGraph 파라미터다(3.63.15절).
    ROCKS_PROPERTY(ReadOnly, Apply = "RestartParameterLoad", Name = "parameters", Edit,
                   Category = "Parameters",
                   Help = "Values sent to the inputs of a sound graph when playback starts.")
    Array<SoundGraphParameter> parameters_;
    ROCKS_SETTER(AssignParameters, parameters_)
    // 저장된 모듈레이션 대상이다(3.63.15절).
    ROCKS_PROPERTY(ReadOnly, Apply = "RestartModulationLoad", Name = "modulation", Edit, Advanced,
                   Category = "Modulation",
                   Help = "Modulators applied to the sound this component plays.")
    ComponentModulationSettings modulationSettings_;
    ROCKS_SETTER(AssignModulationSettings, modulationSettings_)

    // 생성 allocator다(재생 결과 콜백을 만든다).
    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    ROCKS_NATIVE() SoundSourceRef sound_;
    // sound_가 에셋에서 왔다(해제하면 비운다 — 다시 등록하면 다시 로드한다).
    ROCKS_NATIVE() bool soundFromAsset_ = false;
    // 컴포넌트 감쇠와, 에셋에서 온 값인지다.
    ROCKS_NATIVE() SoundAttenuationRef attenuation_;
    ROCKS_NATIVE() bool attenuationFromAsset_ = false;
    // 소리를 내지 않는 편집 World에서 모양을 그리는 사운드 에셋의 감쇠다(3.63.13절). 다른
    // World에서는 비어 있다.
    ROCKS_NATIVE() SoundAttenuationRef shownAttenuation_;
    ROCKS_NATIVE() bool categoryFromAsset_ = false;
    // 에셋에서 온 동시 발음 항목이다(목록 자리마다 하나, 준비된 자리의 bit).
    ROCKS_NATIVE() uint32 loadedConcurrencyMask_ = 0;
    ROCKS_NATIVE() SoundConcurrencyEntry loadedConcurrency_[MaxConcurrencyGroups];
    // 코드로 정한 파라미터, 저장된 파라미터의 에셋(slot 차례), 저장된 값을 다시 낼지다.
    ROCKS_NATIVE() Array<ComponentGraphParameter> codeParameters_;
    ROCKS_NATIVE() Array<ComponentGraphAsset> parameterAssets_;
    ROCKS_NATIVE() bool parametersChanged_ = false;
    // 로드를 기다리는 재생과 그 시작 위치·시작 페이드다.
    ROCKS_NATIVE() bool awaitingSound_ = false;
    ROCKS_NATIVE() ComponentPlayStart awaitingStart_;
    ROCKS_NATIVE() Optional<PlayFade> awaitingFade_;
    ROCKS_NATIVE() PlaybackHandle playback_;
    // 지금 재생이 뽑은 배수다(3.63.15절).
    ROCKS_NATIVE() float playedVolumeRandom_ = 1.0f;
    ROCKS_NATIVE() float playedPitchRandom_ = 1.0f;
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
    // playStateChanged를 알리는 중인지다.
    ROCKS_NATIVE() bool notifyingState_ = false;
    ROCKS_NATIVE() AudioEmitterId emitter_;
    ROCKS_NATIVE() uint32 concurrencyCount_ = 0;
    ROCKS_NATIVE() SoundConcurrencyEntry concurrency_[MaxConcurrencyGroups];
    ROCKS_NATIVE() SoundCategoryChainRef category_;
    ROCKS_NATIVE() SoundEffectChainRef effectChain_;
    ROCKS_NATIVE() bool effectChainFromAsset_ = false;
    // 재생별 일시정지 값이다(UE bIsPaused도 UPROPERTY가 아니다 — 3.58.1절).
    ROCKS_NATIVE() bool paused_ = false;
    // 재생 층 모듈레이션(3.53.4절)이다.
    ROCKS_NATIVE() Optional<SoundModulationValue> modulation_;
    // 저장된 설정으로 짠 값(모두 Inherit면 없음)과 로드한 모듈레이터(slot 차례)다.
    ROCKS_NATIVE() Optional<SoundModulationValue> savedModulation_;
    ROCKS_NATIVE() Array<ComponentModulatorAsset> loadedModulators_;
    // 다음 Play에 쓸 버스 send다(UE PendingSubmixSends).
    ROCKS_NATIVE() uint32 busSendCount_ = 0;
    ROCKS_NATIVE() PlayBusSend busSends_[audio::MaxVoiceSends];
    // 다음 Play에 쓸 신호 버스 send다(3.54.4절).
    ROCKS_NATIVE() uint32 signalBusSendCount_ = 0;
    ROCKS_NATIVE() PlaySignalBusSend signalBusSends_[MaxSoundSignalBusSends];
};

} // namespace rocks
