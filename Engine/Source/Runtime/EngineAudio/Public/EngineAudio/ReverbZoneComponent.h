#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <EngineAudio/ReverbZone.h>
#include <EngineAudio/ZoneBusOverride.h>
#include <EngineAudio/ZoneBusSend.h>
#include <Object/SoftObjectRef.h>
#include <World/SceneComponent.h>

// 리버브 존 컴포넌트다(Docs/Design/AudioSystem 3.48.5절 AU7h2a, UE AAudioVolume·AudioGameplayVolume
// UReverbVolumeComponent). 영역은 부착 부모 ShapeComponent의 형상이다(PostProcessComponent와 같은
// 규칙 — 부모가 Shape가 아니면 등록하지 않는다). 리스너가 안이면 그 리버브·효과 교체를 쓰고, 겹치면
// priority가 높은 영역이다.
//
// 프리셋·효과 교체·버스 send는 레벨에 저장되는 에셋 참조다(3.63.9절). 모두 로드된 뒤에 영역을
// 등록하고, 등록한 영역의 참조를 바꾸면 로드가 끝날 때까지 옛 값을 쓴다. 코드로 만든 값은 스냅숏
// setter로 준다(그 참조는 비운다).
//
// 속성 setter와 편집은 바로 다시 등록한다. 필드를 직접 바꾸거나 스냅숏을 준 뒤에는 RefreshZone을
// 부른다(부모 Shape의 크기·다시 부착도 RefreshZone — 변환은 자동). 값이 같으면 형상만 다시
// 보낸다(효과 교체를 다시 걸지 않는다). 상태를 만들 때 World 오디오나 부모 형상이 없으면 다음
// RefreshZone까지 등록하지 않는다(부모 Warning은 컴포넌트마다 한 번).
//
// 사용 예:
//   (void)zone.SetPriority(1.0f);
//   (void)zone.SetPresetAsset(cavePreset);
//
// 스레드: World의 게임 스레드 전용이다.
namespace rocks {

class AudioWorldSubsystem;
struct ComponentAssetReady;

ROCKS_CLASS(DisplayName = "Reverb Zone", Category = "Audio")
class ROCKS_ENGINEAUDIO_API ReverbZoneComponent final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit ReverbZoneComponent(Allocator& allocator) noexcept;

    // 꺼지면 등록하지 않는다(UE bEnabled).
    ROCKS_PROPERTY(Edit, Apply = "RefreshAfterEdit", Category = "Audio Volume",
                   DisplayName = "Enabled")
    bool zoneEnabled = true;
    ROCKS_SETTER(SetZoneEnabled, zoneEnabled)
    ROCKS_PROPERTY(Edit, Apply = "RefreshAfterEdit", Category = "Audio Volume",
                   Help = "Higher priority zones win where zones overlap.")
    float priority = 0.0f;
    ROCKS_SETTER(SetPriority, priority)
    // 리버브(UE FReverbSettings — 거짓이면 World 기본 리버브, volume [0, 1], fade s)다.
    ROCKS_PROPERTY(Edit, Apply = "RefreshAfterEdit", Category = "Reverb",
                   Help = "Use the reverb of this zone. Off uses the world reverb.")
    bool applyReverb = true;
    ROCKS_SETTER(SetApplyReverb, applyReverb)
    ROCKS_PROPERTY(Edit, Apply = "RefreshAfterEdit", Category = "Reverb", Min = 0, Max = 1,
                   DisplayName = "Volume")
    float reverbVolume = 0.5f;
    ROCKS_SETTER(SetReverbVolume, reverbVolume)
    ROCKS_PROPERTY(Edit, Apply = "RefreshAfterEdit", Category = "Reverb", Min = 0,
                   Units = "Seconds", DisplayName = "Fade Time")
    float reverbFadeTime = 2.0f;
    ROCKS_SETTER(SetReverbFadeTime, reverbFadeTime)
    // 안팎 설정(AU7h2b)이다.
    ROCKS_PROPERTY(Edit, Apply = "RefreshAfterEdit", Category = "Ambient Zone",
                   DisplayName = "Ambient Zone Settings")
    ZoneInteriorSettings interior;
    ROCKS_SETTER(SetInterior, interior)

    // 에셋 참조를 바꾸고 로드한다(3.63.9절). 코드로 준 같은 종류의 값은 버린다. 오류: 할당 실패,
    // 목록이 상한(MaxZoneBusOverrides·MaxZoneBusSends·효과 audio::MaxBusEffects)을 넘으면
    // CapacityExceeded(그대로 둔다).
    Result<void> SetPresetAsset(const SoftObjectRef<ReverbPreset>& preset) noexcept;
    Result<void> SetBusOverrideAssets(Span<const ZoneBusOverride> overrides) noexcept;
    Result<void> SetBusSendAssets(Span<const ZoneBusSend> sends) noexcept;
    const SoftObjectRef<ReverbPreset>& PresetAsset() const noexcept {
        return presetAsset_;
    }

    Span<const ZoneBusOverride> BusOverrideAssets() const noexcept {
        return busOverrideAssets_.View();
    }

    Span<const ZoneBusSend> BusSendAssets() const noexcept {
        return busSendAssets_.View();
    }

    // 로드 중인 에셋이 있는가다.
    bool IsAssetLoadPending() const noexcept;

    // 코드로 만든 값이다. 같은 종류의 에셋 참조는 비운다. RefreshZone부터 쓴다.
    // 리버브 프리셋 스냅숏(ReverbPreset::MakeValue — 없으면 리버브 없음)이다.
    void SetReverbPreset(Optional<ReverbPresetValue> preset) noexcept;
    // 영역 안 효과 교체다(앞 MaxZoneBusOverrides개). 오류: 수 초과 CapacityExceeded.
    Result<void> SetBusOverrides(Span<const ZoneBusOverrideValue> overrides) noexcept;
    // 영역 안 재생(분류 applyAmbientVolumes)의 버스 send다(앞 MaxZoneBusSends개 — AU7h2b). 오류: 수
    // 초과 CapacityExceeded.
    Result<void> SetBusSends(Span<const ZoneBusSendValue> sends) noexcept;
    // 지금 속성·스냅숏·부모 형상으로 다시 등록한다. 오류: 값 검사 실패(그 전 등록은 둔다), 영역
    // 표가 차면 CapacityExceeded. 등록 전·꺼짐·부모가 Shape가 아님·첫 로드 중은 Success(등록하지
    // 않음 — 로드가 끝나면 스스로 등록한다).
    Result<void> RefreshZone() noexcept;
    // 등록된 영역 id다(0 = 등록되지 않음).
    uint64 ZoneId() const noexcept {
        return zone_;
    }

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;
    void OnTransformUpdated() noexcept override;
    void OnParentShapeChanged() noexcept override;

private:
    AudioWorldSubsystem* Subsystem() const noexcept;
    Result<ReverbZoneValue> MakeValue() const noexcept;
    bool TryParentShape(VolumeShape& shape) noexcept;
    // 등록된 영역의 모양을 부모의 지금 모양으로 바꾼다.
    void UpdateZoneShape() noexcept;
    void Unregister() noexcept;

    // 에셋 로드다(ReverbZoneAssets.cpp — 3.63.9절). 자리마다 값 하나를 만들어 두고, 한 종류가 모두
    // 끝나면 영역 값을 짠다.
    static void OnPresetReady(const ComponentAssetReady& ready) noexcept;
    static void OnOverrideBusReady(const ComponentAssetReady& ready) noexcept;
    static void OnOverrideEffectReady(const ComponentAssetReady& ready) noexcept;
    static void OnSendBusReady(const ComponentAssetReady& ready) noexcept;
    static void OnSendCurveReady(const ComponentAssetReady& ready) noexcept;
    void RequestPreset() noexcept;
    void RequestBusOverrides() noexcept;
    void RequestBusSends() noexcept;
    // 요청과 자리마다 만들어 둔 값을 놓는다(참조 목록과 지금 영역 값은 그대로).
    void DropBusOverrideAssets() noexcept;
    void DropBusSendAssets() noexcept;
    // 등록한 뒤 첫 로드를 기다리는 중인가다. 끝난 뒤에 바꾼 참조는 기다리지 않고 옛 값을 쓴다.
    bool AwaitsFirstLoad() noexcept;
    bool AreBusOverridesLoading() const noexcept;
    bool AreBusSendsLoading() const noexcept;
    // 로드가 끝났으면 자리의 값으로 영역 값을 짠다.
    void BuildBusOverrides() noexcept;
    void BuildBusSends() noexcept;
    // 에셋 필드의 Apply다(리플렉션 쓰기·undo).
    void RestartPresetLoad() noexcept;
    void RestartBusOverrideLoad() noexcept;
    void RestartBusSendLoad() noexcept;
    // 값 필드의 Apply다. RefreshZone의 실패는 Warning으로 남긴다.
    void RefreshAfterEdit() noexcept;

    ROCKS_PROPERTY(ReadOnly, Apply = "RestartPresetLoad", Name = "preset", Edit,
                   Category = "Reverb", DisplayAfter = "applyReverb", DisplayName = "Reverb Preset",
                   Help = "Reverb used while the listener is inside the zone.")
    SoftObjectRef<ReverbPreset> presetAsset_;
    ROCKS_SETTER(AssignPresetAsset, presetAsset_)
    ROCKS_PROPERTY(ReadOnly, Apply = "RestartBusOverrideLoad", Name = "busOverrides", Edit,
                   Category = "Buses", MaxElements = 8, DisplayName = "Bus Effect Overrides",
                   Help = "Buses whose effects change while the listener is inside the zone.")
    Array<ZoneBusOverride> busOverrideAssets_;
    ROCKS_SETTER(AssignBusOverrideAssets, busOverrideAssets_)
    ROCKS_PROPERTY(ReadOnly, Apply = "RestartBusSendLoad", Name = "busSends", Edit,
                   Category = "Buses", MaxElements = 8,
                   Help = "Bus sends added to sounds inside the zone.")
    Array<ZoneBusSend> busSendAssets_;
    ROCKS_SETTER(AssignBusSendAssets, busSendAssets_)

    // 자리마다 로드한 값이다(효과는 교체 × audio::MaxBusEffects 자리).
    ROCKS_NATIVE() MixBusRef loadedOverrideBuses_[MaxZoneBusOverrides];
    ROCKS_NATIVE()
    SharedPtr<const BusEffectValue> loadedEffects_[MaxZoneBusOverrides * audio::MaxBusEffects];
    ROCKS_NATIVE() MixBusRef loadedSendBuses_[MaxZoneBusSends];
    ROCKS_NATIVE() SharedPtr<const TangentCurve> loadedSendCurves_[MaxZoneBusSends];
    // 지금 값이 에셋에서 왔다(해제하면 비운다 — 다시 등록하면 다시 로드한다).
    ROCKS_NATIVE() bool presetFromAsset_ = false;
    ROCKS_NATIVE() bool overridesFromAssets_ = false;
    ROCKS_NATIVE() bool sendsFromAssets_ = false;
    ROCKS_NATIVE() bool awaitingFirstLoad_ = false;
    // 생성 allocator다(참조 목록의 복사본을 만든다).
    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    ROCKS_NATIVE() Optional<ReverbPresetValue> preset_;
    ROCKS_NATIVE() uint32 overrideCount_ = 0;
    ROCKS_NATIVE() ZoneBusOverrideValue overrides_[MaxZoneBusOverrides];
    ROCKS_NATIVE() uint32 sendCount_ = 0;
    ROCKS_NATIVE() ZoneBusSendValue sends_[MaxZoneBusSends];
    ROCKS_NATIVE() uint64 zone_ = 0;
    // 마지막으로 등록·갱신한 값이다(같은 값의 갱신을 건너뛴다).
    ROCKS_NATIVE() ReverbZoneValue sent_;
    ROCKS_NATIVE() bool parentWarned_ = false;
};

} // namespace rocks
