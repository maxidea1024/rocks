#pragma once

#include <AssetRuntime/Package.h>
#include <AudioAssets/SignalBus/SignalBusSend.h>
#include <AudioAssets/Modulation/SoundModulationSettings.h>
#include <AudioAssets/AttenuationSettings.h>
#include <AudioAssets/ConcurrencyGroup.h>
#include <AudioAssets/MixBus.h>
#include <AudioAssets/MixBusSend.h>
#include <AudioAssets/SoundCategory.h>
#include <AudioAssets/SoundEffectChain.h>
#include <AudioAssets/SoundSourceRef.h>
#include <AudioAssets/SubtitleEntry.h>
#include <Core/Containers/Array.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <Object/StructRefArray.h>

// 재생할 수 있는 사운드 에셋의 기반이다(Docs/Design/AudioSystem 3.9·3.35.3절, UE USoundBase 대응).
// volume·pitch·감쇠·분류 참조, 재생 관리(우선순위·가상화·동시 발음 — 3.41절), 버스
// 라우팅(3.45.7절)을 가진다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
namespace rocks {

class ObjectRegistry;

ROCKS_CLASS(Abstract, ScriptType)
class ROCKS_AUDIOASSETS_API SoundSource : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundSource(Allocator& allocator) noexcept
        : concurrency(allocator), busSends(allocator), modulation(allocator),
          preEffectSignalBusSends(allocator), signalBusSends(allocator),
          postAttenuationSignalBusSends(allocator), subtitles(allocator) {
    }

    // [0, MaxVoiceGain]다.
    ROCKS_PROPERTY(Edit, Category = "Sound", Min = 0, Max = 4) float volume = 1.0f;
    // [MinPitch, MaxPitch]다.
    ROCKS_PROPERTY(Edit, Category = "Sound", Min = 0.4, Max = 2) float pitch = 1.0f;
    // 비었으면 2D다. 같은 에셋 Registry 안의 간선이다(값은 ObjectRegistry::SetReference로 바꾼다).
    ROCKS_PROPERTY(Edit, Category = "Sound", DisplayName = "Attenuation Settings")
    ObjectRef<AttenuationSettings> attenuation;
    // 분류다(UE SoundClassObject — 3.43.1절). 비었으면 엔진 기본 분류나 분류 없음이다.
    ROCKS_PROPERTY(Edit, Category = "Sound") ObjectRef<SoundCategory> category;
    // 켜면 2채널 원본의 볼륨이 ×0.5다(UE bApplyNormalizationToStereoSounds — 3.43.1절).
    ROCKS_PROPERTY(Edit, Category = "Sound") bool normalizeStereo = false;
    // 재생 우선순위다([MinSoundPriority, MaxSoundPriority], UE Priority 기본 1). voice 상한을
    // 넘으면 들리는 크기 × 우선순위가 낮은 재생부터 voice를 잃는다(3.41.1절).
    ROCKS_PROPERTY(Edit, Category = "Voice Management", Min = 0, Max = 100)
    float priority = DefaultSoundPriority;
    // 켜면 voice 배정에서 들리는 크기를 곱하지 않고 우선순위만 본다(UE
    // bBypassVolumeScaleForPriority).
    ROCKS_PROPERTY(Edit, Category = "Voice Management") bool bypassVolumeScaleForPriority = false;
    // loop 재생의 가상화 모드다(UE VirtualizationMode 기본 Restart — 3.41.3절).
    ROCKS_PROPERTY(Edit, Category = "Voice Management")
    SoundVirtualizationMode virtualizationMode = SoundVirtualizationMode::Restart;
    // 동시 발음 그룹이다(UE ConcurrencySet — 최대 MaxConcurrencyGroups, 같은 에셋 Registry 안
    // 간선). overrideConcurrency면 이것 대신 concurrencyOverrides 하나를 이 사운드만의 그룹으로
    // 쓴다(UE bOverrideConcurrency·ConcurrencyOverrides). 둘 다 없으면 동시 발음 제한이
    // 없다(3.41.2절).
    ROCKS_PROPERTY(Edit, Category = "Voice Management", DisplayName = "Concurrency Set",
                   EnableIf = "!overrideConcurrency")
    ObjectRefArray<ConcurrencyGroup> concurrency;
    ROCKS_PROPERTY(Edit, Category = "Voice Management", InlineToggle)
    bool overrideConcurrency = false;
    ROCKS_PROPERTY(Edit, Category = "Voice Management", EnableIf = "overrideConcurrency")
    SoundConcurrencySettings concurrencyOverrides;
    // 기본 출력 버스다(UE SoundSubmixObject — 3.45.7절). 비었으면 분류의 defaultBus, 엔진
    // BaseDefaultBus, Master 순이다. enableBaseBus를 끄면 기본 버스 send level이 0이다(UE
    // bEnableBaseSubmix).
    ROCKS_PROPERTY(Edit, Category = "Routing", DisplayName = "Base Bus", EnableIf = "enableBaseBus")
    ObjectRef<MixBus> bus;
    ROCKS_PROPERTY(Edit, Category = "Routing", InlineToggle) bool enableBaseBus = true;
    // 버스 send다(UE SoundSubmixSends·bEnableSubmixSends — 최대 MaxMixBusSends).
    ROCKS_PROPERTY(Edit, Category = "Routing", EnableIf = "enableBusSends")
    StructRefArray<MixBusSend> busSends;
    ROCKS_PROPERTY(Edit, Category = "Routing", InlineToggle) bool enableBusSends = true;
    // 볼륨·pitch·LPF·HPF 모듈레이션 대상과 routing이다(UE USoundWave::ModulationSettings — 3.53절).
    ROCKS_PROPERTY(Edit, Category = "Modulation") SoundModulationSettings modulation;
    // 신호 버스 send 세 지점이다(UE PreEffectBusSends·BusSends(post-effect)·PostAttenuationBusSends
    // — 3.54.2절, 합해서 최대 MaxSoundSignalBusSends 값). enableSignalBusSends를 끄면 level이
    // 0이다(UE bEnableBusSends).
    ROCKS_PROPERTY(Edit, Category = "Routing", DisplayName = "Pre-Effect Signal Bus Sends",
                   EnableIf = "enableSignalBusSends")
    StructRefArray<SignalBusSend> preEffectSignalBusSends;
    ROCKS_PROPERTY(Edit, Category = "Routing", DisplayName = "Post-Effect Signal Bus Sends",
                   EnableIf = "enableSignalBusSends")
    StructRefArray<SignalBusSend> signalBusSends;
    ROCKS_PROPERTY(Edit, Category = "Routing", DisplayName = "Post-Attenuation Signal Bus Sends",
                   EnableIf = "enableSignalBusSends")
    StructRefArray<SignalBusSend> postAttenuationSignalBusSends;
    ROCKS_PROPERTY(Edit, Category = "Routing", InlineToggle) bool enableSignalBusSends = true;
    // 소리에 거는 효과 체인이다(UE SourceEffectChain — 3.72.3절). 컴포넌트나 재생 옵션에 체인이
    // 있으면 그것을 대신 쓴다. 채널이 둘보다 많은 소리에는 걸리지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Effects", DisplayName = "Source Effect Chain")
    ObjectRef<SoundEffectChain> effectChain;
    // 재생에 붙는 자막이다(UE USubtitleAssetUserData — 3.59.2절, 최대 MaxSoundSubtitles).
    ROCKS_PROPERTY(Edit, Category = "Subtitles", MaxElements = 64) Array<SubtitleEntry> subtitles;

    // 재생 스냅숏을 만든다(3.35.3절): 파생 클래스의 PCM·loop와 이 클래스의 volume·pitch, 감쇠
    // 참조·동시 발음 그룹이 가리키는 값을 복사한다. registry·access는 이 객체와 감쇠·그룹 객체를
    // 가진 Registry와 그 소유 문맥이다. 오류: PCM 없음(NotReady), 범위 밖 값·감쇠·그룹 객체를 찾지
    // 못함 (InvalidArgument), 그룹이 MaxConcurrencyGroups보다 많음(CapacityExceeded), 할당 실패.
    Result<SoundSourceRef> MakePlayable(Allocator& allocator, ObjectRegistry& registry,
                                        const ObjectAccessContext& access) const noexcept;

    // 분류 계층이 정하는 clip 로딩 동작이다(3.12절 Inherited — 분류부터 부모 쪽으로 처음 만난
    // Inherited 아닌 값, 없으면 Inherited). SoundCookedLoadOptions::categoryLoading에 넣는다. 오류:
    // 분류 참조를 찾지 못함 InvalidArgument, 깊이 초과(순환 포함) CapacityExceeded.
    Result<SoundLoadingBehavior>
    CategoryLoadingBehavior(ObjectRegistry& registry,
                            const ObjectAccessContext& access) const noexcept;

protected:
    // 파생 클래스가 PCM·loop를 채운다. 없으면 NotReady다.
    virtual Result<void> FillPlayable(SoundPlayable& playable) const noexcept = 0;
    // 파생 클래스가 다른 객체를 가리키는 원본 값(신호 버스 — 3.54.2절)을 채운다. 기본은 없다.
    virtual Result<void> FillPlayableReferences(SoundPlayable& playable, Allocator& allocator,
                                                ObjectRegistry& registry,
                                                const ObjectAccessContext& access) const noexcept {
        (void)playable;
        (void)allocator;
        (void)registry;
        (void)access;
        return Result<void>::Success();
    }
};

} // namespace rocks
