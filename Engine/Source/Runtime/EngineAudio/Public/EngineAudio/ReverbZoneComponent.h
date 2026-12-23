#pragma once

#include <Core/Containers/Span.h>
#include <EngineAudio/ReverbZone.h>
#include <World/SceneComponent.h>

// 리버브 존 컴포넌트다(Docs/Design/AudioSystem 3.48.5절 AU7h2a, UE AAudioVolume·AudioGameplayVolume
// UReverbVolumeComponent). 영역은 부착 부모 ShapeComponent의 형상이다(PostProcessComponent와 같은
// 규칙 — 부모가 Shape가 아니면 등록하지 않는다). 리스너가 안이면 그 리버브·효과 교체를 쓰고, 겹치면
// priority가 높은 영역이다.
//
// 프리셋·버스 같은 에셋 값은 스냅숏 setter로 받는다(AudioComponent::SetSound와 같다). 속성을 바꾼
// 뒤에는 RefreshZone이 다시 등록한다(부모 Shape의 크기·다시 부착도 RefreshZone — 변환은 자동).
// 값이 같으면 형상만 다시 보낸다(효과 교체를 다시 걸지 않는다). 상태를 만들 때 World 오디오나
// 부모 형상이 없으면 다음 RefreshZone까지 등록하지 않는다(부모 Warning은 컴포넌트마다 한 번).
//
// 사용 예:
//   zone.priority = 1.0f;
//   zone.SetReverbPreset(caveValue);
//   (void)zone.RefreshZone();
//
// 스레드: World의 게임 스레드 전용이다.
namespace rocks {

class AudioWorldSubsystem;

ROCKS_CLASS(DisplayName = "Reverb Zone", Category = "Audio")
class ROCKS_ENGINEAUDIO_API ReverbZoneComponent final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit ReverbZoneComponent(Allocator& allocator) noexcept;

    // 꺼지면 등록하지 않는다(UE bEnabled).
    ROCKS_PROPERTY(Edit, Category = "Audio Volume", DisplayName = "Enabled")
    bool zoneEnabled = true;
    ROCKS_PROPERTY(Edit, Category = "Audio Volume",
                   Help = "Higher priority zones win where zones overlap.")
    float priority = 0.0f;
    // 리버브(UE FReverbSettings — 거짓이면 World 기본 리버브, volume [0, 1], fade s)다.
    ROCKS_PROPERTY(Edit, Category = "Reverb",
                   Help = "Use the reverb of this zone. Off uses the world reverb.")
    bool applyReverb = true;
    ROCKS_PROPERTY(Edit, Category = "Reverb", Min = 0, Max = 1, DisplayName = "Volume")
    float reverbVolume = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Reverb", Min = 0, Units = "Seconds", DisplayName = "Fade Time")
    float reverbFadeTime = 2.0f;
    // 안팎 설정(AU7h2b)이다.
    ROCKS_PROPERTY(Edit, Category = "Ambient Zone", DisplayName = "Ambient Zone Settings")
    ZoneInteriorSettings interior;

    // 리버브 프리셋 스냅숏(ReverbPreset::MakeValue — 없으면 리버브 없음)이다.
    void SetReverbPreset(Optional<ReverbPresetValue> preset) noexcept;
    // 영역 안 효과 교체다(앞 MaxZoneBusOverrides개). 오류: 수 초과 CapacityExceeded.
    Result<void> SetBusOverrides(Span<const ZoneBusOverrideValue> overrides) noexcept;
    // 영역 안 재생(분류 applyAmbientVolumes)의 버스 send다(앞 MaxZoneBusSends개 — AU7h2b). 오류: 수
    // 초과 CapacityExceeded.
    Result<void> SetBusSends(Span<const ZoneBusSendValue> sends) noexcept;
    // 지금 속성·스냅숏·부모 형상으로 다시 등록한다. 오류: 값 검사 실패(그 전 등록은 둔다), 영역
    // 표가 차면 CapacityExceeded. 등록 전·꺼짐·부모가 Shape가 아님은 Success(등록하지 않음).
    Result<void> RefreshZone() noexcept;
    // 등록된 영역 id다(0 = 등록되지 않음).
    uint64 ZoneId() const noexcept {
        return zone_;
    }

protected:
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;
    void OnTransformUpdated() noexcept override;

private:
    AudioWorldSubsystem* Subsystem() const noexcept;
    Result<ReverbZoneValue> MakeValue() const noexcept;
    bool TryParentShape(VolumeShape& shape) noexcept;
    void Unregister() noexcept;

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
